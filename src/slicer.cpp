#include "slicer.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>

Slicer::Slicer(QObject *parent) : QObject(parent) {}

Slicer::~Slicer() {
    cancel();
}

QJsonObject Slicer::processPreset(const QJsonObject &base, const SliceJob &job) {
    QJsonObject preset = base;
    const QJsonObject choices{
        {"type", "process"},
        {"name", "Plate"},
        {"from", "User"},
        {"print_settings_id", job.quality},
        {"sparse_infill_density", QString::number(qBound(0, job.infill, 100)) + "%"},
        {"enable_support", job.supports ? "1" : "0"},
        {"support_type", "tree(auto)"},
        {"curr_bed_type", job.plateType},
    };
    for (auto it = choices.begin(); it != choices.end(); ++it)
        preset.insert(it.key(), it.value());
    for (auto it = job.tuned.begin(); it != job.tuned.end(); ++it)
        preset.insert(it.key(), it.value().toString());
    preset.remove("inherits");
    return preset;
}

QString Slicer::bedTempKey(const QString &plateType) {
    if (plateType == "High Temp Plate")
        return "hot_plate_temp";
    if (plateType == "Cool Plate")
        return "cool_plate_temp";
    return "textured_plate_temp";
}

QJsonObject Slicer::filamentPreset(const QJsonObject &base, const SliceJob &job) {
    QJsonObject preset = base;
    // Filament settings are lists with a value for each extruder; there is one.
    auto set = [&](const QString &key, int degrees) {
        preset.insert(key, QJsonArray{QString::number(degrees)});
    };
    if (job.nozzleTemp > 0) {
        set("nozzle_temperature", job.nozzleTemp);
        set("nozzle_temperature_initial_layer", job.nozzleTemp);
    }
    if (job.bedTemp > 0) {
        const QString key = bedTempKey(job.plateType);
        set(key, job.bedTemp);
        set(key + "_initial_layer", job.bedTemp);
    }
    preset.remove("inherits");
    return preset;
}

QStringList Slicer::arguments(const Engine &engine, const SliceJob &job, const QString &processFile,
                              const QString &dataDir) {
    const QString outputDir = QFileInfo(processFile).absolutePath();
    // The preset itself, or Plate's copy of it when the job sets temperatures.
    const QString filament = tunesFilament(job) ? outputDir + "/filament.json"
                                                : engine.vendorDir() + "/filament/" + job.filament + ".json";
    QStringList filaments{filament}, ids;
    if (!job.partFiles.isEmpty()) {
        filaments.clear();
        for (int i = 0; i < job.partFiles.size(); ++i) {
            filaments << filament;
            ids << QString::number(i + 1);
        }
    }
    QStringList arguments{
        "--datadir", dataDir,
        "--load-settings", engine.machineFile() + ";" + processFile,
        "--load-filaments", filaments.join(';'),
    };
    // Each colour's part gets its own filament, and the parts are put
    // together as one object, where they were relative to each other.
    if (!ids.isEmpty())
        arguments << "--load-filament-ids" << ids.join(',') << "--assemble";
    // One object, however many parts it was assembled from, cloned.
    if (job.copies > 1)
        arguments << "--clone-objects" << QString::number(job.copies);
    arguments << // Places the model in the middle of the plate, as it was exported;
                 // it isn't turned, so it prints standing the way it was modelled.
                 "--arrange" << "1"
              << "--orient" << "0"
              << "--slice" << "0"
              << "--outputdir" << outputDir
              << "--export-3mf" << "plate.gcode.3mf";
    if (job.partFiles.isEmpty())
        arguments << job.model;
    else
        arguments << job.partFiles;
    return arguments;
}

QString Slicer::failureReason(const QByteArray &resultJson, const QByteArray &output) {
    const QString reason = QJsonDocument::fromJson(resultJson).object().value("error_string").toString().trimmed();
    if (!reason.isEmpty() && reason != "Success.")
        return reason;
    const QList<QByteArray> lines = output.split('\n');
    for (auto it = lines.crbegin(); it != lines.crend(); ++it) {
        const QString line = QString::fromUtf8(it->trimmed());
        if (line.contains("error", Qt::CaseInsensitive) || line.contains("fail", Qt::CaseInsensitive)
            || line.contains("can not", Qt::CaseInsensitive))
            return line;
    }
    return {};
}

void Slicer::cancel() {
    if (!m_process)
        return;
    m_process->disconnect(this);
    m_process->kill();
    m_process->waitForFinished(2000);
    m_process->deleteLater();
    m_process = nullptr;
    m_work.reset();
    m_keepAlive.reset();
}

void Slicer::slice(const SliceJob &job) {
    cancel();
    if (!m_engine.isValid())
        return emit failed("missingEngine", {});
    const QJsonObject base = m_engine.resolvedPreset("process", job.quality);
    if (base.isEmpty())
        return emit failed("engine", "Can't read the preset " + job.quality);

    // The work happens in a folder beside the output, so the finished file
    // moves into place in one step and a failed slice leaves nothing half
    // written where the old one was.
    const QString outputDir = QFileInfo(job.output).absolutePath();
    if (!QDir().mkpath(outputDir))
        return emit failed("cantWrite", outputDir);
    m_work = std::make_unique<QTemporaryDir>(outputDir + "/.plate-XXXXXX");
    if (!m_work->isValid())
        return emit failed("cantWrite", outputDir);

    const QString processFile = m_work->filePath("process.json");
    QFile preset(processFile);
    if (!preset.open(QIODevice::WriteOnly) || preset.write(QJsonDocument(processPreset(base, job)).toJson()) < 0)
        return emit failed("cantWrite", outputDir);
    preset.close();
    if (tunesFilament(job)) {
        const QJsonObject filament = m_engine.resolvedPreset("filament", job.filament);
        if (filament.isEmpty())
            return emit failed("engine", "Can't read the preset " + job.filament);
        QFile file(m_work->filePath("filament.json"));
        if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(filamentPreset(filament, job)).toJson()) < 0)
            return emit failed("cantWrite", outputDir);
    }
    QDir().mkpath(m_work->filePath("data"));

    SliceJob run = job;
    run.partFiles.clear();
    if (!job.turned.isEmpty()) {
        const QString file = m_work->filePath("turned.stl");
        QFile turned(file);
        if (!turned.open(QIODevice::WriteOnly) || turned.write(toBinaryStl(job.turned)) < 0)
            return emit failed("cantWrite", outputDir);
        run.model = file;
    }
    if (job.parts.size() > 1) {
        for (int i = 0; i < job.parts.size(); ++i) {
            const QString file = m_work->filePath(QString("part_%1.stl").arg(i + 1));
            QFile part(file);
            if (!part.open(QIODevice::WriteOnly) || part.write(toBinaryStl(job.parts[i])) < 0)
                return emit failed("cantWrite", outputDir);
            run.partFiles << file;
        }
    }

    m_process = new QProcess(this);
    m_process->setProcessChannelMode(QProcess::MergedChannels);
    m_process->setWorkingDirectory(m_work->path());
    // Closing the window mid-slice lets the slice finish and land first.
    m_keepAlive = std::make_unique<QEventLoopLocker>();

    connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return;
        cancel();
        emit failed("wontStart", m_engine.program);
    });
    connect(m_process, &QProcess::finished, this, [this, output = job.output](int code, QProcess::ExitStatus status) {
        const QByteArray log = m_process->readAll();
        const QString sliced = m_work->filePath("plate.gcode.3mf");
        QFile result(m_work->filePath("result.json"));
        const QByteArray resultJson = result.open(QIODevice::ReadOnly) ? result.readAll() : QByteArray();
        QString kind, detail;
        if (status != QProcess::NormalExit || code != 0 || !QFileInfo::exists(sliced)) {
            detail = failureReason(resultJson, log);
            kind = detail.isEmpty() ? "stopped" : "engine";
            if (detail.isEmpty())
                detail = QString::number(code);
        } else {
            QFile::remove(output);
            if (!QFile::rename(sliced, output)) {
                kind = "cantWrite";
                detail = QFileInfo(output).absolutePath();
            }
        }
        m_process->deleteLater();
        m_process = nullptr;
        m_work.reset();
        m_keepAlive.reset();
        if (kind.isEmpty())
            emit finished(output);
        else
            emit failed(kind, detail);
    });
    m_process->start(m_engine.program, arguments(m_engine, run, processFile, m_work->filePath("data")));
}
