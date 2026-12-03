#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>

// Where OrcaSlicer is on this computer, and the A1 presets it ships. Plate
// doesn't slice by itself: it hands each job to OrcaSlicer's command line,
// the same engine Bambu Studio's slicing came from.
struct Engine {
    QString program;
    // OrcaSlicer's resources folder, holding profiles/BBL.
    QString resources;

    bool isValid() const { return !program.isEmpty() && !resources.isEmpty(); }
    QString vendorDir() const { return resources + "/profiles/BBL"; }
    QString machineFile() const;

    // The print presets made for the A1 with a 0.4 mm nozzle, finest first
    // ("0.08mm Extra Fine @BBL A1"), and the filaments made for it.
    QStringList qualities() const;
    QStringList filaments() const;

    // A preset with everything it inherits merged in, so OrcaSlicer needs
    // nothing else to read it: `folder` is "process", "filament" or
    // "machine". Empty when the preset, or one it inherits, isn't there.
    QJsonObject resolvedPreset(const QString &folder, const QString &name) const;

    // Finds OrcaSlicer: $PLATE_ORCA_SLICER first, then orca-slicer on the
    // PATH, then the places a build of it installs to. `home` stands in for
    // the user's home folder in tests.
    static Engine find(const QString &home = {});
    // The resources folder beside an orca-slicer binary, wherever its build
    // or package put them.
    static QString resourcesFor(const QString &program, const QString &home = {});
};

// What the window says about a preset: "0.20mm Standard @BBL A1" is
// "0.20mm Standard", and "Bambu PLA Basic @BBL A1" is "Bambu PLA Basic".
QString presetLabel(const QString &name);
