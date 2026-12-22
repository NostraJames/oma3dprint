#pragma once

#include <QEventLoopLocker>
#include <QJsonObject>
#include <QObject>
#include <QProcess>
#include <QTemporaryDir>
#include <memory>

#include "engine.h"
#include "mesh.h"

// What to slice and how: the choices the window offers, on top of one of the
// A1's own presets.
struct SliceJob {
    QString model;
    QString output;
    QString quality;
    QString filament;
    int infill = 15;
    bool supports = false;
    // Settings tuned by hand, by OrcaSlicer's keys, over the preset's.
    QJsonObject tuned;
    // OrcaSlicer's name for the plate: "Textured PEI Plate", "High Temp Plate"
    // (smooth PEI), "Cool Plate".
    QString plateType = "Textured PEI Plate";
    // How many of the model go on the plate, arranged to fit together.
    int copies = 1;
    // The filament's own temperatures, in °C, replaced when above 0: the
    // nozzle's, and the bed's for the plate chosen above (all layers).
    int nozzleTemp = 0;
    int bedTemp = 0;
    // A model of more than one colour: one mesh per colour, each printed
    // with its own filament (1, 2, ...), all with the `filament` preset. They
    // go to OrcaSlicer as STLs assembled into one object, in place of `model`.
    QVector<Mesh> parts;
    // The model turned by Orient, written as an STL in place of `model`;
    // empty when the model is sliced as loaded.
    Mesh turned;
    // Where slice() wrote those STLs, for arguments().
    QStringList partFiles;
};

// One slice at a time through OrcaSlicer's command line, writing a
// .gcode.3mf: the plate's G-code and the project together, the file the
// printer prints and Bambu Studio opens.
class Slicer : public QObject {
    Q_OBJECT

public:
    explicit Slicer(QObject *parent = nullptr);
    ~Slicer() override;

    void setEngine(const Engine &engine) { m_engine = engine; }
    const Engine &engine() const { return m_engine; }

    void slice(const SliceJob &job);
    void cancel();
    bool busy() const { return m_process != nullptr; }

    // The print preset Plate writes: the chosen A1 preset (`base`, with all
    // it inherits merged in), with the window's infill, supports and plate on
    // top. It inherits nothing, because OrcaSlicer's command line only finds
    // the parents of presets saved in its own window.
    static QJsonObject processPreset(const QJsonObject &base, const SliceJob &job);
    // The arguments OrcaSlicer gets for `job`, its presets written to `dir`.
    static QStringList arguments(const Engine &engine, const SliceJob &job, const QString &processFile,
                                 const QString &dataDir);
    // The filament preset Plate writes when the job sets a temperature: the
    // chosen one (`base`, all it inherits merged in) with the nozzle and
    // bed temperatures over it, for the first layer and the rest alike.
    static QJsonObject filamentPreset(const QJsonObject &base, const SliceJob &job);
    // Whether `job` changes the filament's temperatures, so it needs its own file.
    static bool tunesFilament(const SliceJob &job) { return job.nozzleTemp > 0 || job.bedTemp > 0; }
    // The setting holding the bed temperature for a plate ("Textured PEI Plate").
    static QString bedTempKey(const QString &plateType);
    // OrcaSlicer's own words when it fails: result.json's error_string, or
    // the last line it printed that says what went wrong.
    static QString failureReason(const QByteArray &resultJson, const QByteArray &output);

signals:
    void finished(const QString &output);
    // `kind` says what went wrong, for the window to put in words:
    // "missingEngine", "cantWrite" (detail: the folder), "wontStart",
    // "engine" (detail: OrcaSlicer's own message), or "stopped" (detail: its
    // exit code).
    void failed(const QString &kind, const QString &detail);

private:
    Engine m_engine;
    QProcess *m_process = nullptr;
    std::unique_ptr<QTemporaryDir> m_work;
    std::unique_ptr<QEventLoopLocker> m_keepAlive;
};
