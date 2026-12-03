#include "backend.h"

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <QXmlStreamReader>
#include <memory>

namespace {

const QVector2D bedCenter(Backend::buildSize / 2, Backend::buildSize / 2);

QJsonObject readJson(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

bool writeJson(const QString &path, const QJsonObject &object) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    return file.open(QIODevice::WriteOnly) && file.write(QJsonDocument(object).toJson()) >= 0 && file.commit();
}

// The model moved so its footprint is in the middle of the plate and it
// stands on it, where OrcaSlicer's arrange puts it.
Mesh placeOnBed(Mesh mesh) {
    if (mesh.isEmpty())
        return mesh;
    const QVector3D shift(bedCenter.x() - (mesh.min.x() + mesh.max.x()) / 2,
                          bedCenter.y() - (mesh.min.y() + mesh.max.y()) / 2, -mesh.min.z());
    for (QVector3D &corner : mesh.corners)
        corner += shift;
    mesh.min += shift;
    mesh.max += shift;
    return mesh;
}

} // namespace

Backend::Paths Backend::defaultPaths() {
    const QString config = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    const QString prints = QDir::homePath() + "/Prints";
    // Its own settings; a printer already set up in Print HUD is used until
    // one is saved here.
    return {config + "/oma3dprint", config + "/printhud/printer.json", prints + "/inbox", prints + "/sliced", prints + "/printed"};
}

Backend::Backend(const Paths &paths, QObject *parent) : QObject(parent), m_paths(paths) {
    m_pool.setMaxThreadCount(1);
    m_bedGeometry.setGrid(float(buildSize), 16);
    loadSettings();
    setEngine(Engine::find());

    connect(&m_slicer, &Slicer::finished, this, [this](const QString &output) {
        m_slicedFile = output;
        m_path = {};
        m_toolpathGeometry.clear();
        m_gcode.loadFile(output, 1);
        readSliceInfo(output);
    });
    connect(&m_slicer, &Slicer::failed, this, [this](const QString &kind, const QString &detail) {
        setSlice("failed", kind, detail);
    });
    connect(&m_gcode, &ModelFetcher::loaded, this, [this](const Toolpath &path) {
        m_path = path;
        m_toolpathGeometry.setToolpath(m_path, bedCenter);
        m_previewLayer = layers();
        setSlice("ready");
        emit previewChanged();
    });
    connect(&m_gcode, &ModelFetcher::failed, this, [this] { setSlice("failed", "noGcode"); });

    connect(&m_sender, &PrintSender::stageChanged, this, [this](const QString &stage) { setSend(stage); });
    connect(&m_sender, &PrintSender::progress, this, [this](int percent) {
        m_uploadPercent = percent;
        emit sendChanged();
    });
    connect(&m_sender, &PrintSender::sent, this, [this] {
        archiveModel();
        setSend("sent");
    });
    connect(&m_sender, &PrintSender::failed, this, [this](const QString &kind, const QString &detail) {
        setSend("failed", kind, detail);
    });

    m_settle.setSingleShot(true);
    // An export is written over a moment; the model is read once the folder
    // has been quiet for a little while.
    m_settle.setInterval(600);
    connect(&m_settle, &QTimer::timeout, this, &Backend::checkInbox);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { m_settle.start(); });
}

void Backend::setEngine(const Engine &engine) {
    m_slicer.setEngine(engine);
    const QStringList qualityNames = engine.qualities(), filamentNames = engine.filaments();
    m_quality = int(qualityNames.indexOf(m_qualityName));
    if (m_quality < 0)
        m_quality = int(qualityNames.indexOf("0.20mm Standard @BBL A1"));
    m_filament = int(filamentNames.indexOf(m_filamentName));
    if (m_filament < 0)
        m_filament = int(filamentNames.indexOf("Bambu PLA Basic @BBL A1"));
    emit engineChanged();
    emit settingsChanged();
}

// Settings

void Backend::loadSettings() {
    const QJsonObject saved = readJson(m_paths.config + "/settings.json");
    if (saved.contains("quality"))
        m_qualityName = saved.value("quality").toString();
    if (saved.contains("filament"))
        m_filamentName = saved.value("filament").toString();
    m_infill = qBound(0, saved.value("infill").toInt(m_infill), 100);
    m_supports = saved.value("supports").toBool(m_supports);
    m_plateType = qBound(0, int(plateTypes().indexOf(saved.value("plate").toString())), int(plateTypes().size()) - 1);
    m_slot = qBound(-1, saved.value("slot").toInt(m_slot), 3);

    // Its own printer once one is saved; until then the one set up in Print
    // HUD, or failing that in Plate, both of which sit beside its config.
    QJsonObject printer = readJson(m_paths.config + "/printer.json");
    if (printer.isEmpty())
        printer = readJson(m_paths.printHudConfig);
    if (printer.isEmpty())
        printer = readJson(QFileInfo(m_paths.config).absolutePath() + "/plate/printer.json");
    m_printer = {printer.value("host").toString(), printer.value("serial").toString(),
                 printer.value("accessCode").toString()};
}

void Backend::saveSettings() {
    writeJson(m_paths.config + "/settings.json",
              {{"quality", m_qualityName}, {"filament", m_filamentName}, {"infill", m_infill},
               {"supports", m_supports}, {"plate", plateTypes().value(m_plateType)}, {"slot", m_slot}});
}

void Backend::settingChanged() {
    saveSettings();
    emit settingsChanged();
    // A slice made with other settings no longer shows what would print.
    if (m_slice == "slicing")
        sliceModel();
    else if (m_slice != "idle")
        setSlice("idle");
}

QStringList Backend::qualities() const {
    QStringList labels;
    for (const QString &name : m_slicer.engine().qualities())
        labels << presetLabel(name);
    return labels;
}

QStringList Backend::filaments() const {
    QStringList labels;
    for (const QString &name : m_slicer.engine().filaments())
        labels << presetLabel(name);
    return labels;
}

void Backend::setQuality(int index) {
    const QStringList names = m_slicer.engine().qualities();
    if (index == m_quality || index < 0 || index >= names.size())
        return;
    m_quality = index;
    m_qualityName = names[index];
    settingChanged();
}

void Backend::setFilament(int index) {
    const QStringList names = m_slicer.engine().filaments();
    if (index == m_filament || index < 0 || index >= names.size())
        return;
    m_filament = index;
    m_filamentName = names[index];
    settingChanged();
}

void Backend::setInfill(int percent) {
    percent = qBound(0, percent, 100);
    if (percent == m_infill)
        return;
    m_infill = percent;
    settingChanged();
}

void Backend::setSupports(bool on) {
    if (on == m_supports)
        return;
    m_supports = on;
    settingChanged();
}

void Backend::setPlateType(int index) {
    if (index == m_plateType || index < 0 || index >= plateTypes().size())
        return;
    m_plateType = index;
    settingChanged();
}

void Backend::setSlot(int slot) {
    slot = qBound(-1, slot, 3);
    if (slot == m_slot)
        return;
    // The slot only matters when sending, so the slice stays.
    m_slot = slot;
    saveSettings();
    emit settingsChanged();
}

// The model

QString Backend::modelName() const {
    return QFileInfo(m_modelPath).completeBaseName();
}

bool Backend::modelFits() const {
    const QVector3D size = m_mesh.size();
    return !m_mesh.isEmpty() && size.x() <= buildSize && size.y() <= buildSize && size.z() <= buildSize;
}

void Backend::setModelState(const QString &state) {
    m_model = state;
    emit modelChanged();
}

void Backend::openModel(const QString &path) {
    const QString absolute = QFileInfo(path).absoluteFilePath();
    m_slicer.cancel();
    m_gcode.cancel();
    m_modelPath = absolute;
    m_mesh = {};
    m_meshGeometry.clear();
    m_path = {};
    m_toolpathGeometry.clear();
    m_slicedFile.clear();
    setSlice("idle");
    if (m_send != "uploading" && m_send != "starting")
        setSend("idle");
    setModelState("loading");

    const int generation = ++m_meshGeneration;
    m_pool.start([this, generation, absolute] {
        auto error = std::make_shared<MeshError>();
        auto mesh = std::make_shared<Mesh>(placeOnBed(loadMesh(absolute, error.get())));
        QMetaObject::invokeMethod(this, [this, generation, error, mesh] {
            if (generation != m_meshGeneration)
                return;
            m_mesh = std::move(*mesh);
            m_meshGeometry.setMesh(m_mesh, bedCenter);
            switch (*error) {
            case MeshError::None: setModelState("ready"); break;
            case MeshError::Unreadable: setModelState("unreadable"); break;
            case MeshError::NotAModel: setModelState("notAModel"); break;
            case MeshError::Empty: setModelState("empty"); break;
            case MeshError::MissingTool: setModelState("missingTool"); break;
            }
        }, Qt::QueuedConnection);
    });
}

// The inbox

QString Backend::newestModel(const QString &folder, const QDateTime &since) {
    QString newest;
    QDateTime newestTime = since;
    const QFileInfoList files = QDir(folder).entryInfoList(QDir::Files | QDir::Readable, QDir::Time);
    for (const QFileInfo &file : files) {
        if (!isModelFile(file.fileName()) || file.size() == 0)
            continue;
        if (!newestTime.isValid() || file.lastModified() > newestTime) {
            newest = file.absoluteFilePath();
            newestTime = file.lastModified();
        }
    }
    return newest;
}

void Backend::watchInbox() {
    QDir().mkpath(m_paths.inbox);
    if (!m_watcher.directories().contains(m_paths.inbox))
        m_watcher.addPath(m_paths.inbox);
    checkInbox();
}

void Backend::checkInbox() {
    // A model saved again under the same name counts as new.
    const QString newest = newestModel(m_paths.inbox, m_inboxSeen);
    if (newest.isEmpty())
        return;
    m_inboxSeen = QFileInfo(newest).lastModified();
    openModel(newest);
}

void Backend::archiveModel() {
    if (!m_modelPath.isEmpty() && QFileInfo(m_modelPath).absolutePath() == QFileInfo(m_paths.inbox).absoluteFilePath()) {
        QDir().mkpath(m_paths.printed);
        const QFileInfo model(m_modelPath);
        QString target = m_paths.printed + "/" + model.fileName();
        for (int n = 2; QFileInfo::exists(target); ++n)
            target = QString("%1/%2-%3.%4").arg(m_paths.printed, model.completeBaseName()).arg(n).arg(model.suffix());
        QFile::rename(m_modelPath, target);
    }
    m_slicer.cancel();
    m_gcode.cancel();
    ++m_meshGeneration;
    m_modelPath.clear();
    m_mesh = {};
    m_meshGeometry.clear();
    m_path = {};
    m_toolpathGeometry.clear();
    m_slicedFile.clear();
    setSlice("idle");
    setModelState("none");
}

void Backend::showInbox() {
    QDir().mkpath(m_paths.inbox);
    QDesktopServices::openUrl(QUrl::fromLocalFile(m_paths.inbox));
}

// Slicing

QString Backend::slicedPathFor(const QString &model) const {
    QString name = QFileInfo(model).completeBaseName();
    if (name.isEmpty())
        name = "plate";
    return m_paths.sliced + "/" + name + ".gcode.3mf";
}

void Backend::setSlice(const QString &state, const QString &error, const QString &detail) {
    m_slice = state;
    m_sliceError = error;
    m_sliceDetail = detail;
    if (state == "idle" || state == "slicing") {
        m_printSeconds = 0;
        m_filamentGrams = 0;
    }
    emit sliceChanged();
    emit previewChanged();
}

void Backend::sliceModel() {
    if (m_model != "ready")
        return;
    if (!engineReady())
        return setSlice("failed", "missingEngine");
    if (!modelFits())
        return setSlice("failed", "tooBig");
    m_gcode.cancel();
    m_path = {};
    m_toolpathGeometry.clear();
    setSlice("slicing");
    SliceJob job;
    job.model = m_modelPath;
    job.output = slicedPathFor(m_modelPath);
    job.quality = m_qualityName;
    job.filament = m_filamentName;
    job.infill = m_infill;
    job.supports = m_supports;
    job.plateType = plateTypes().value(m_plateType);
    m_slicer.slice(job);
}

void Backend::cancelSlice() {
    if (m_slice != "slicing")
        return;
    m_slicer.cancel();
    m_gcode.cancel();
    setSlice("idle");
}

bool Backend::parseSliceInfo(const QByteArray &xml, int *seconds, double *grams) {
    QXmlStreamReader reader(xml);
    bool found = false;
    *seconds = 0;
    *grams = 0;
    while (!reader.atEnd()) {
        if (reader.readNext() != QXmlStreamReader::StartElement || reader.name() != u"metadata")
            continue;
        const QString key = reader.attributes().value("key").toString();
        const QString value = reader.attributes().value("value").toString();
        if (key == "prediction") {
            *seconds = value.toInt();
            found = true;
        } else if (key == "weight") {
            *grams = value.toDouble();
            found = true;
        }
    }
    return found;
}

void Backend::readSliceInfo(const QString &file) {
    auto *bsdtar = new QProcess(this);
    connect(bsdtar, &QProcess::finished, this, [this, bsdtar, file] {
        bsdtar->deleteLater();
        if (file != m_slicedFile)
            return;
        int seconds;
        double grams;
        if (parseSliceInfo(bsdtar->readAllStandardOutput(), &seconds, &grams)) {
            m_printSeconds = seconds;
            m_filamentGrams = grams;
            emit sliceChanged();
        }
    });
    connect(bsdtar, &QProcess::errorOccurred, bsdtar, &QObject::deleteLater);
    bsdtar->start("bsdtar", {"-xOf", file, "Metadata/slice_info.config"});
}

void Backend::setPreviewLayer(int layer) {
    layer = qBound(1, layer, qMax(1, layers()));
    if (layer == m_previewLayer)
        return;
    m_previewLayer = layer;
    emit previewChanged();
}

double Backend::previewHeight() const {
    if (m_path.isEmpty())
        return -1;
    return m_path.topOfLayer(m_previewLayer);
}

double Backend::layerHeight() const {
    const auto &tops = m_path.layerTops;
    if (tops.size() < 2)
        return 0.2;
    return (tops.last() - tops.first()) / (tops.size() - 1);
}

// Printing

void Backend::setPrinter(const QString &host, const QString &serial, const QString &accessCode) {
    m_printer = {host.trimmed(), serial.trimmed().toUpper(), accessCode.trimmed()};
    const QString path = m_paths.config + "/printer.json";
    if (writeJson(path, {{"host", m_printer.host}, {"serial", m_printer.serial}, {"accessCode", m_printer.accessCode}}))
        // The access code is the printer's password: only its owner reads it.
        QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);
    emit printerChanged();
}

void Backend::setSend(const QString &state, const QString &error, const QString &detail) {
    m_send = state;
    m_sendError = error;
    m_sendDetail = detail;
    if (state == "uploading")
        m_uploadPercent = 0;
    emit sendChanged();
}

void Backend::printSliced() {
    if (m_slice != "ready" || !m_printer.isValid() || m_sender.busy())
        return;
    PrintSender::Options options;
    options.plateType = plateTypes().value(m_plateType);
    options.slot = m_slot;
    m_sender.send(m_printer, m_slicedFile, options);
}
