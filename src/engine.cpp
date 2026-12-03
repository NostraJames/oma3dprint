#include "engine.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStandardPaths>
#include <algorithm>

namespace {

const QString printer = "Bambu Lab A1 0.4 nozzle";
const QString suffix = " @BBL A1";

QStringList presets(const QString &folder) {
    QStringList names;
    const QStringList files = QDir(folder).entryList({"*" + suffix + ".json"}, QDir::Files, QDir::Name);
    for (const QString &file : files)
        names << file.chopped(5);
    return names;
}

} // namespace

QString presetLabel(const QString &name) {
    return name.endsWith(suffix) ? name.chopped(suffix.size()) : name;
}

QString Engine::machineFile() const {
    return vendorDir() + "/machine/" + printer + ".json";
}

QStringList Engine::qualities() const {
    QStringList names = presets(vendorDir() + "/process");
    // Layer height first, so the list runs from finest to roughest.
    std::stable_sort(names.begin(), names.end(), [](const QString &a, const QString &b) {
        return a.section("mm", 0, 0).toDouble() < b.section("mm", 0, 0).toDouble();
    });
    return names;
}

QStringList Engine::filaments() const {
    QStringList names = presets(vendorDir() + "/filament");
    // Bambu's own first, then the generic ones, then other brands.
    auto rank = [](const QString &name) { return name.startsWith("Bambu ") ? 0 : name.startsWith("Generic ") ? 1 : 2; };
    std::stable_sort(names.begin(), names.end(), [&](const QString &a, const QString &b) { return rank(a) < rank(b); });
    return names;
}

QJsonObject Engine::resolvedPreset(const QString &folder, const QString &name) const {
    // Presets are named for their files; BBL.json lists the few that aren't.
    auto fileFor = [&](const QString &preset) {
        const QString direct = vendorDir() + "/" + folder + "/" + preset + ".json";
        if (QFileInfo::exists(direct))
            return direct;
        QFile manifest(resources + "/profiles/BBL.json");
        if (manifest.open(QIODevice::ReadOnly)) {
            const QJsonObject vendor = QJsonDocument::fromJson(manifest.readAll()).object();
            const QString list = folder == "machine" ? "machine_list" : folder + "_list";
            for (const QJsonValue &entry : vendor.value(list).toArray())
                if (entry.toObject().value("name").toString() == preset)
                    return vendorDir() + "/" + entry.toObject().value("sub_path").toString();
        }
        return QString();
    };

    // From the preset up to the root it all comes from; each one's own
    // settings win over its parent's. Twenty is far deeper than any chain.
    QList<QJsonObject> chain;
    for (QString preset = name; !preset.isEmpty() && chain.size() < 20;) {
        QFile file(fileFor(preset));
        if (!file.open(QIODevice::ReadOnly))
            return {};
        const QJsonObject settings = QJsonDocument::fromJson(file.readAll()).object();
        if (settings.isEmpty())
            return {};
        chain << settings;
        preset = settings.value("inherits").toString();
    }
    QJsonObject merged;
    for (auto it = chain.crbegin(); it != chain.crend(); ++it)
        for (auto setting = it->begin(); setting != it->end(); ++setting)
            merged.insert(setting.key(), setting.value());
    merged.remove("inherits");
    merged.remove("instantiation");
    return merged;
}

QString Engine::resourcesFor(const QString &program, const QString &home) {
    const QString homeDir = home.isEmpty() ? QDir::homePath() : home;
    const QDir bin = QFileInfo(QFileInfo(program).canonicalFilePath()).absoluteDir();
    const QStringList candidates{
        // A build run in place, and a portable bundle such as the AppImage's.
        bin.absoluteFilePath("../resources"),
        bin.absoluteFilePath("../../resources"),
        bin.absoluteFilePath("resources"),
        // Installed the way packages do it (SLIC3R_FHS), under /usr or ~/.local.
        bin.absoluteFilePath("../share/OrcaSlicer"),
        bin.absoluteFilePath("../../share/OrcaSlicer"),
        "/usr/share/OrcaSlicer",
        homeDir + "/.local/share/OrcaSlicer",
    };
    for (const QString &candidate : candidates)
        if (QFileInfo::exists(candidate + "/profiles/BBL/machine/" + printer + ".json"))
            return QDir::cleanPath(candidate);
    return {};
}

Engine Engine::find(const QString &home) {
    const QString homeDir = home.isEmpty() ? QDir::homePath() : home;
    QStringList programs;
    // OMA3DPRINT_ORCA_SLICER names it; Plate's PLATE_ORCA_SLICER works too.
    for (const char *variable : {"OMA3DPRINT_ORCA_SLICER", "PLATE_ORCA_SLICER"})
        if (const QString chosen = qEnvironmentVariable(variable); !chosen.isEmpty())
            programs << chosen;
    if (home.isEmpty())
        if (const QString onPath = QStandardPaths::findExecutable("orca-slicer"); !onPath.isEmpty())
            programs << onPath;
    programs << homeDir + "/.local/lib/OrcaSlicer/orca-slicer" << homeDir + "/.local/bin/orca-slicer"
             << "/usr/lib/OrcaSlicer/orca-slicer";

    for (const QString &program : std::as_const(programs)) {
        const QFileInfo info(program);
        if (!info.isFile() || !info.isExecutable())
            continue;
        const QString resources = resourcesFor(program, homeDir);
        if (!resources.isEmpty())
            return {program, resources};
    }
    return {};
}
