#include "printsender.h"

#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QUrl>

namespace {

constexpr int brokerPort = 8883;
// How long the printer has to say it took the job, and then to start it.
constexpr int answerTimeout = 20000;
constexpr int startTimeout = 45000;

} // namespace

PrintSender::PrintSender(QObject *parent) : QObject(parent) {
    m_timeout.setSingleShot(true);
    connect(&m_timeout, &QTimer::timeout, this, [this] { fail(m_acknowledged ? "notStarted" : "noAnswer"); });

    connect(&m_mqtt, &MqttClient::connected, this, [this] {
        m_mqtt.subscribe("device/" + m_printer.serial + "/report");
        const QJsonObject request = printRequest(m_cardName, m_md5, m_options);
        m_mqtt.publish("device/" + m_printer.serial + "/request", QJsonDocument(request).toJson(QJsonDocument::Compact));
    });
    connect(&m_mqtt, &MqttClient::message, this, [this](const QString &, const QByteArray &payload) {
        const QJsonObject print = QJsonDocument::fromJson(payload).object().value("print").toObject();
        if (print.value("command").toString() == "push_status")
            for (auto it = print.begin(); it != print.end(); ++it)
                m_status.insert(it.key(), it.value());
        QString subtask = m_cardName;
        subtask.chop(QStringLiteral(".gcode.3mf").size());
        switch (readAnswer(print, m_status, subtask)) {
        case Answer::Waiting:
            if (m_status.value("gcode_state").toString() != "FAILED")
                m_staleFailed = false;
            return;
        case Answer::Acknowledged:
            // From here on only what the printer reports next counts; ask it
            // for everything, since it otherwise sends only what changed.
            m_acknowledged = true;
            m_failedSeen = m_staleFailed = false;
            m_status = {};
            m_timeout.start(startTimeout);
            m_mqtt.publish("device/" + m_printer.serial + "/request",
                           QJsonDocument(QJsonObject{{"pushing", QJsonObject{{"sequence_id", "0"}, {"command", "pushall"}}}})
                               .toJson(QJsonDocument::Compact));
            return;
        case Answer::Rejected:
            return fail("rejected", print.value("reason").toString());
        case Answer::Failed:
            // A job of the same name that failed or was cancelled earlier leaves
            // FAILED on the printer until the new one starts: the first FAILED
            // seen is that leftover, not this job. A later one is real.
            if (!m_failedSeen) {
                m_failedSeen = m_staleFailed = true;
                return;
            }
            if (m_staleFailed)
                return;
            return fail("failed", QString::number(m_status.value("print_error").toInteger()));
        case Answer::Started:
            m_timeout.stop();
            m_mqtt.disconnectFromHost();
            m_stage.clear();
            m_keepAlive.reset();
            emit sent();
            return;
        }
    });
    connect(&m_mqtt, &MqttClient::failed, this, [this](MqttClient::Failure failure) {
        if (m_stage != "starting")
            return;
        fail(failure == MqttClient::Refused ? "refused" : "unreachable");
    });
}

PrintSender::~PrintSender() {
    cancel();
}

QString PrintSender::cardName(const QString &file) {
    QString name = QFileInfo(file).fileName();
    static const QString suffix = ".gcode.3mf";
    if (name.endsWith(suffix, Qt::CaseInsensitive))
        name.chop(suffix.size());
    static const QRegularExpression unsafe("[^A-Za-z0-9 _.()-]");
    name.replace(unsafe, "_");
    name = name.trimmed();
    if (name.isEmpty())
        name = "plate";
    return name + suffix;
}

QString PrintSender::bedType(const QString &plateType) {
    if (plateType == "High Temp Plate")
        return "hot_plate";
    if (plateType == "Cool Plate")
        return "cool_plate";
    if (plateType == "Engineering Plate")
        return "eng_plate";
    return "textured_plate";
}

QJsonObject PrintSender::printRequest(const QString &cardName, const QByteArray &md5, const Options &options) {
    const bool ams = options.slot >= 0 || !options.amsSlots.isEmpty();
    QJsonArray mapping;
    if (!options.amsSlots.isEmpty())
        for (int slot : options.amsSlots)
            mapping << slot;
    else if (ams)
        mapping << options.slot;
    QString subtask = cardName;
    subtask.chop(QStringLiteral(".gcode.3mf").size());
    return QJsonObject{{"print", QJsonObject{
        {"sequence_id", "0"},
        {"command", "project_file"},
        {"param", "Metadata/plate_1.gcode"},
        {"url", "file:///sdcard/" + cardName},
        {"md5", QString::fromLatin1(md5)},
        {"project_id", "0"},
        {"profile_id", "0"},
        {"task_id", "0"},
        {"subtask_id", "0"},
        {"subtask_name", subtask},
        {"bed_type", bedType(options.plateType)},
        {"bed_leveling", options.levelBed},
        {"bed_levelling", options.levelBed},
        {"flow_cali", true},
        {"vibration_cali", true},
        {"layer_inspect", false},
        {"timelapse", options.timelapse},
        {"use_ams", ams},
        {"ams_mapping", mapping},
    }}};
}

PrintSender::Answer PrintSender::readAnswer(const QJsonObject &print, const QJsonObject &status, const QString &subtask) {
    if (print.value("command").toString() == "project_file") {
        const QString result = print.value("result").toString().toUpper();
        if (result.startsWith("FAIL"))
            return Answer::Rejected;
        if (result == "SUCCESS")
            return Answer::Acknowledged;
        return Answer::Waiting;
    }
    if (status.value("subtask_name").toString() != subtask)
        return Answer::Waiting;
    const QString state = status.value("gcode_state").toString();
    if (state == "PREPARE" || state == "RUNNING" || state == "PAUSE" || state == "SLICING")
        return Answer::Started;
    if (state == "FAILED")
        return Answer::Failed;
    return Answer::Waiting;
}

int PrintSender::uploadPercent(const QByteArray &progress) {
    // curl redraws its bar with carriage returns: "###   42.7%".
    static const QRegularExpression percent("(\\d{1,3}(?:\\.\\d)?)%");
    int found = -1;
    auto matches = percent.globalMatch(QString::fromLatin1(progress));
    while (matches.hasNext())
        found = int(matches.next().captured(1).toDouble());
    return found;
}

void PrintSender::setStage(const QString &stage) {
    m_stage = stage;
    emit stageChanged(stage);
}

void PrintSender::cancel() {
    m_timeout.stop();
    if (m_curl) {
        m_curl->disconnect(this);
        m_curl->kill();
        m_curl->waitForFinished(1000);
        m_curl->deleteLater();
        m_curl = nullptr;
    }
    m_mqtt.disconnectFromHost();
    m_stage.clear();
    m_keepAlive.reset();
}

void PrintSender::fail(const QString &kind, const QString &detail) {
    cancel();
    emit failed(kind, detail);
}

void PrintSender::send(const Printer &printer, const QString &file, const Options &options) {
    cancel();
    m_printer = printer;
    m_options = options;
    m_file = file;
    m_cardName = cardName(file);

    QFile input(file);
    if (!input.open(QIODevice::ReadOnly))
        return fail("unreadable", file);
    QCryptographicHash hash(QCryptographicHash::Md5);
    hash.addData(&input);
    m_md5 = hash.result().toHex().toUpper();

    // A job going to the printer finishes going even if the window closes.
    m_keepAlive = std::make_unique<QEventLoopLocker>();
    setStage("uploading");
    emit progress(0);

    m_curl = new QProcess(this);
    m_curlErrors.clear();
    connect(m_curl, &QProcess::readyReadStandardError, this, [this] {
        const QByteArray chunk = m_curl->readAllStandardError();
        m_curlErrors += chunk;
        const int percent = uploadPercent(chunk);
        if (percent >= 0)
            emit progress(percent);
    });
    connect(m_curl, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            fail("missingTool", "curl");
    });
    connect(m_curl, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        // curl's own error is the line that starts "curl: (", among the
        // redraws of its progress bar.
        QString message;
        for (const QByteArray &line : m_curlErrors.split('\n'))
            if (const int at = line.indexOf("curl: ("); at >= 0)
                message = QString::fromUtf8(line.mid(at)).trimmed();
        m_curl->deleteLater();
        m_curl = nullptr;
        if (status != QProcess::NormalExit || code != 0)
            return fail("uploadFailed", message.isEmpty() ? QString("curl %1").arg(code) : message);
        emit progress(100);
        startPrint();
    });

    // The printer's FTP server speaks TLS from the first byte (port 990), with
    // a certificate of its own that no authority signed. The password goes in
    // a config on stdin, so it isn't in the process list.
    const QString url = "ftps://" + printer.host + ":990/" + QString::fromUtf8(QUrl::toPercentEncoding(m_cardName));
    // Nothing in the code may end the quoted value or start a new option.
    QString code = printer.accessCode;
    code.remove('"').remove('\\').remove('\n').remove('\r');
    QByteArray config = "user = \"bblp:" + code.toUtf8() + "\"\n";
    m_curl->start("curl", {"--insecure", "--progress-bar", "--show-error", "--connect-timeout", "10",
                           "--config", "-", "--upload-file", file, url});
    m_curl->write(config);
    m_curl->closeWriteChannel();
}

void PrintSender::startPrint() {
    setStage("starting");
    m_acknowledged = false;
    m_failedSeen = m_staleFailed = false;
    m_status = {};
    m_timeout.start(answerTimeout);
    const QString clientId = QString("plate-%1").arg(QRandomGenerator::global()->generate(), 8, 16, QChar('0'));
    m_mqtt.connectToHost(m_printer.host, brokerPort, clientId, "bblp", m_printer.accessCode);
}
