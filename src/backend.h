#pragma once

#include <QFileSystemWatcher>
#include <QObject>
#include <QThreadPool>
#include <QTimer>
#include <QVariantList>
#include <QVector3D>

#include "engine.h"
#include "linegeometry.h"
#include "mesh.h"
#include "meshgeometry.h"
#include "modelfetcher.h"
#include "printsender.h"
#include "slicer.h"
#include "toolpath.h"

// One plate for a Bambu Lab A1: the model on it, how to slice it, the sliced
// result, and sending it to the printer. Models arrive in the inbox folder,
// where Blender exports them, or are opened by name.
class Backend : public QObject {
    Q_OBJECT
    // Whether OrcaSlicer was found, and where it is.
    Q_PROPERTY(bool engineReady READ engineReady NOTIFY engineChanged)
    Q_PROPERTY(QString enginePath READ enginePath NOTIFY engineChanged)
    Q_PROPERTY(QString inbox READ inbox CONSTANT)

    // The model: "none", "loading", "ready", or why it couldn't be read:
    // "unreadable", "notAModel", "empty", "missingTool".
    Q_PROPERTY(QString model READ model NOTIFY modelChanged)
    Q_PROPERTY(QString modelName READ modelName NOTIFY modelChanged)
    Q_PROPERTY(QString modelPath READ modelPath NOTIFY modelChanged)
    // Its size in millimetres, and whether that fits the A1's build volume.
    Q_PROPERTY(QVector3D modelSize READ modelSize NOTIFY modelChanged)
    Q_PROPERTY(bool modelFits READ modelFits NOTIFY modelChanged)
    Q_PROPERTY(int triangles READ triangles NOTIFY modelChanged)

    // The choices, as the window lists them.
    Q_PROPERTY(QStringList qualities READ qualities NOTIFY engineChanged)
    Q_PROPERTY(QStringList filaments READ filaments NOTIFY engineChanged)
    Q_PROPERTY(int quality READ quality WRITE setQuality NOTIFY settingsChanged)
    Q_PROPERTY(int filament READ filament WRITE setFilament NOTIFY settingsChanged)
    Q_PROPERTY(int infill READ infill WRITE setInfill NOTIFY settingsChanged)
    Q_PROPERTY(bool supports READ supports WRITE setSupports NOTIFY settingsChanged)
    // 0 textured PEI, 1 smooth PEI, 2 cool plate.
    Q_PROPERTY(int plateType READ plateType WRITE setPlateType NOTIFY settingsChanged)
    // -1 the spool on the side, 0 to 3 an AMS lite slot.
    Q_PROPERTY(int slot READ slot WRITE setSlot NOTIFY settingsChanged)
    // The settings worth tuning by hand, on top of the quality preset, by
    // OrcaSlicer's own keys and values (see tunableKeys()): `tuned` holds what
    // the next slice uses for each, the preset's own unless changed, and
    // `tunedKeys` the ones changed.
    Q_PROPERTY(QVariantMap tuned READ tuned NOTIFY settingsChanged)
    Q_PROPERTY(QStringList tunedKeys READ tunedKeys NOTIFY settingsChanged)
    // The filament's temperatures in °C: what the next slice uses, the
    // filament's own unless changed (for the bed, the chosen plate's), and
    // whether either was changed. A filament change puts them back.
    // How many of the model go on the plate (1 to 20).
    Q_PROPERTY(int copies READ copies WRITE setCopies NOTIFY settingsChanged)
    // Whether the model has been turned by Orient since it was loaded.
    Q_PROPERTY(bool oriented READ oriented NOTIFY modelChanged)
    Q_PROPERTY(int nozzleTemp READ nozzleTemp WRITE setNozzleTemp NOTIFY settingsChanged)
    Q_PROPERTY(int bedTemp READ bedTemp WRITE setBedTemp NOTIFY settingsChanged)
    Q_PROPERTY(bool tempsTuned READ tempsTuned NOTIFY settingsChanged)
    // A model of more than one colour: its colours ("#rrggbb"), and the AMS
    // lite slot (0 to 3) each prints from. Empty for a model of one colour,
    // which prints from `slot`.
    Q_PROPERTY(QStringList modelColors READ modelColors NOTIFY modelChanged)
    Q_PROPERTY(QVariantList colorSlots READ colorSlots NOTIFY colorSlotsChanged)

    // The slice: "idle" (nothing sliced for what's on the plate now),
    // "slicing", "ready", or "failed".
    Q_PROPERTY(QString slice READ slice NOTIFY sliceChanged)
    Q_PROPERTY(QString sliceError READ sliceError NOTIFY sliceChanged)
    Q_PROPERTY(QString sliceDetail READ sliceDetail NOTIFY sliceChanged)
    Q_PROPERTY(QString slicedFile READ slicedFile NOTIFY sliceChanged)
    // From the sliced file: how long it prints, and how much filament.
    Q_PROPERTY(int printMinutes READ printMinutes NOTIFY sliceChanged)
    Q_PROPERTY(double filamentGrams READ filamentGrams NOTIFY sliceChanged)
    Q_PROPERTY(int layers READ layers NOTIFY sliceChanged)
    // The layer the preview is filled up to, from 1; layers shows them all.
    Q_PROPERTY(int previewLayer READ previewLayer WRITE setPreviewLayer NOTIFY previewChanged)
    Q_PROPERTY(double previewHeight READ previewHeight NOTIFY previewChanged)
    Q_PROPERTY(double layerHeight READ layerHeight NOTIFY sliceChanged)

    // The printer, shared with Print HUD.
    Q_PROPERTY(QString host READ host NOTIFY printerChanged)
    Q_PROPERTY(QString serial READ serial NOTIFY printerChanged)
    Q_PROPERTY(QString accessCode READ accessCode NOTIFY printerChanged)
    Q_PROPERTY(bool printerReady READ printerReady NOTIFY printerChanged)
    // Sending: "idle", "uploading", "starting", "sent", or "failed".
    Q_PROPERTY(QString send READ send NOTIFY sendChanged)
    Q_PROPERTY(QString sendError READ sendError NOTIFY sendChanged)
    Q_PROPERTY(QString sendDetail READ sendDetail NOTIFY sendChanged)
    Q_PROPERTY(int uploadPercent READ uploadPercent NOTIFY sendChanged)

    // What Escape does now: "cancel" (stop what's running), "back" (undo the
    // last step), or "" (nothing to do). See goBack().
    Q_PROPERTY(QString backAction READ backAction NOTIFY stepChanged)
    // The model Escape took off the plate, which Space puts back, or "".
    Q_PROPERTY(QString previousModel READ previousModel NOTIFY stepChanged)

    Q_PROPERTY(QQuick3DGeometry *mesh READ mesh CONSTANT)
    Q_PROPERTY(QQuick3DGeometry *toolpath READ toolpath CONSTANT)
    Q_PROPERTY(QQuick3DGeometry *bed READ bed CONSTANT)
    Q_PROPERTY(double bedSize READ bedSize CONSTANT)

public:
    // The A1's build volume, a cube this many millimetres on a side.
    static constexpr double buildSize = 256;

    struct Paths {
        QString config;  // Plate's settings folder
        QString printHudConfig;  // Print HUD's printer.json
        QString inbox;
        QString sliced;
        QString printed;  // where a model goes once the printer has it
    };
    static Paths defaultPaths();

    explicit Backend(const Paths &paths = defaultPaths(), QObject *parent = nullptr);

    bool engineReady() const { return m_slicer.engine().isValid(); }
    QString enginePath() const { return m_slicer.engine().program; }
    QString inbox() const { return m_paths.inbox; }
    void setEngine(const Engine &engine);

    QString model() const { return m_model; }
    QString modelName() const;
    QString modelPath() const { return m_modelPath; }
    QVector3D modelSize() const { return m_mesh.size(); }
    bool modelFits() const;
    int triangles() const { return m_mesh.triangleCount(); }

    QStringList qualities() const;
    QStringList filaments() const;
    int quality() const { return m_quality; }
    int filament() const { return m_filament; }
    int infill() const { return m_infill; }
    bool supports() const { return m_supports; }
    int plateType() const { return m_plateType; }
    int slot() const { return m_slot; }
    QStringList modelColors() const { return m_mesh.colors; }
    QVariantList colorSlots() const;
    void setQuality(int index);
    void setFilament(int index);
    void setInfill(int percent);
    void setSupports(bool on);
    void setPlateType(int index);
    void setSlot(int slot);
    int copies() const { return m_copies; }
    bool oriented() const { return !m_unoriented.isEmpty(); }
    void setCopies(int count);
    int nozzleTemp() const;
    int bedTemp() const;
    bool tempsTuned() const { return m_nozzleTemp > 0 || m_bedTemp > 0; }
    // A value the filament has anyway, or one out of range (nozzle 150 to
    // 300, bed 0 to 100), puts the filament's back.
    void setNozzleTemp(int degrees);
    void setBedTemp(int degrees);
    QVariantMap tuned() const;
    QStringList tunedKeys() const { return m_tuned.keys(); }
    // Sets one; a value the preset has anyway, or one out of range, puts the
    // preset's back.
    Q_INVOKABLE void setTuned(const QString &key, const QString &value);
    // Back to the preset's own for all of them, the temperatures too.
    Q_INVOKABLE void resetTuned();
    // wall_loops, top_shell_layers, bottom_shell_layers (numbers), and
    // sparse_infill_pattern, brim_type, ironing_type, seam_position (one of
    // tunableValues()).
    static QStringList tunableKeys();
    static QStringList tunableValues(const QString &key);
    // Whether `value` is one `key` takes.
    static bool tunableValue(const QString &key, const QString &value);
    // Picks the slot one of the model's colours prints from.
    Q_INVOKABLE void setColorSlot(int color, int slot);
    // What the printer says is in its spool holders, as Monitor::spools()
    // gives it: until a slot is picked by hand, each colour follows the
    // spool closest to it.
    void setSpools(const QVariantList &spools);
    // For each colour, the AMS lite slot whose spool is closest to it, each
    // slot used once while there are enough; slots the printer hasn't
    // described fill in after, in order.
    static QList<int> matchSlots(const QStringList &colors, const QVariantList &spools);
    // Whether two colours ("#rrggbb") look alike enough to print one with
    // the other's spool.
    Q_INVOKABLE static bool colorsClose(const QString &a, const QString &b);

    QString slice() const { return m_slice; }
    QString sliceError() const { return m_sliceError; }
    QString sliceDetail() const { return m_sliceDetail; }
    QString slicedFile() const { return m_slicedFile; }
    int printMinutes() const { return m_printSeconds / 60; }
    double filamentGrams() const { return m_filamentGrams; }
    int layers() const { return int(m_path.layerTops.size()); }
    int previewLayer() const { return m_previewLayer; }
    void setPreviewLayer(int layer);
    double previewHeight() const;
    double layerHeight() const;

    QString host() const { return m_printer.host; }
    QString serial() const { return m_printer.serial; }
    QString accessCode() const { return m_printer.accessCode; }
    bool printerReady() const { return m_printer.isValid(); }
    QString send() const { return m_send; }
    QString sendError() const { return m_sendError; }
    QString sendDetail() const { return m_sendDetail; }
    int uploadPercent() const { return m_uploadPercent; }
    QString backAction() const;
    QString previousModel() const;

    QQuick3DGeometry *mesh() { return &m_meshGeometry; }
    QQuick3DGeometry *toolpath() { return &m_toolpathGeometry; }
    QQuick3DGeometry *bed() { return &m_bedGeometry; }
    double bedSize() const { return buildSize; }

    // Puts a model on the plate.
    Q_INVOKABLE void openModel(const QString &path);
    // Turns the model to print best (least support, biggest flat base, lowest);
    // calling it again puts the model back as it was loaded.
    Q_INVOKABLE void toggleOrient();
    // Slices what's on the plate with the chosen settings.
    Q_INVOKABLE void sliceModel();
    Q_INVOKABLE void cancelSlice();
    // Escape: stops a load, slice or upload that's running; with nothing
    // running, steps back once: a send's outcome, then the slice, then the
    // model off the plate (the file stays where it is). A print command that
    // has gone out can't be taken back. False when there was nothing to do.
    Q_INVOKABLE bool goBack();
    // Puts the model goBack() took off the plate back on it.
    Q_INVOKABLE bool putBack();
    // Sends the sliced plate to the printer and starts it.
    Q_INVOKABLE void printSliced();
    Q_INVOKABLE void setPrinter(const QString &host, const QString &serial, const QString &accessCode);
    // Moves the model on the plate out of the inbox into the printed folder,
    // and clears the plate, so the next export is the next job.
    void archiveModel();
    QString printedFolder() const { return m_paths.printed; }
    // Opens the inbox in the file manager.
    Q_INVOKABLE void showInbox();

    // Starts watching the inbox, and loads the newest model in it.
    void watchInbox();
    // The newest model in `folder` changed since `since`, or empty.
    static QString newestModel(const QString &folder, const QDateTime &since = {});
    // Where the slice of `model` goes.
    QString slicedPathFor(const QString &model) const;
    // Reads slice_info.config: the print's seconds and grams.
    static bool parseSliceInfo(const QByteArray &xml, int *seconds, double *grams);

    static QStringList plateTypes() { return {"Textured PEI Plate", "High Temp Plate", "Cool Plate"}; }

signals:
    void engineChanged();
    void modelChanged();
    void settingsChanged();
    void sliceChanged();
    void previewChanged();
    void printerChanged();
    void sendChanged();
    void stepChanged();
    void colorSlotsChanged();

private:
    void loadSettings();
    void saveSettings();
    void settingChanged();
    void setModelState(const QString &state);
    void setSlice(const QString &state, const QString &error = {}, const QString &detail = {});
    void setSend(const QString &state, const QString &error = {}, const QString &detail = {});
    void readSliceInfo(const QString &file);
    void checkInbox();
    // Takes everything off the plate, leaving the files alone.
    void clearPlate();
    void matchColorSlots();

    Paths m_paths;
    QString m_model = "none";
    QString m_modelPath;
    QString m_previousModel;
    QDateTime m_inboxSeen;
    Mesh m_mesh;
    // The mesh as loaded, while Orient has turned it; empty otherwise.
    Mesh m_unoriented;
    int m_meshGeneration = 0;

    int m_quality = -1, m_filament = -1;
    QString m_qualityName = "0.20mm Standard @BBL A1", m_filamentName = "Bambu PLA Basic @BBL A1";
    int m_infill = 15;
    bool m_supports = false;
    int m_plateType = 0;
    int m_slot = -1;
    QJsonObject m_tuned;
    // 0 where the filament's own is used.
    int m_nozzleTemp = 0, m_bedTemp = 0;
    int m_copies = 1;
    // What the filament preset has for a temperature setting, as a number.
    int filamentTemp(const QString &key) const;
    mutable QString m_filamentPresetName;
    mutable QJsonObject m_filamentPreset;
    // The quality preset, read once per quality.
    QJsonObject qualityPreset() const;
    // What the quality preset has for a tunable setting.
    QString presetValue(const QString &key) const;
    mutable QString m_presetName;
    mutable QJsonObject m_preset;
    QList<int> m_colorSlots;
    bool m_colorSlotsPicked = false;
    QVariantList m_spools;

    Slicer m_slicer;
    QString m_slice = "idle";
    QString m_sliceError, m_sliceDetail;
    QString m_slicedFile;
    int m_printSeconds = 0;
    double m_filamentGrams = 0;
    ModelFetcher m_gcode;
    Toolpath m_path;
    int m_previewLayer = 0;

    Printer m_printer;
    PrintSender m_sender;
    QString m_send = "idle";
    QString m_sendError, m_sendDetail;
    int m_uploadPercent = 0;

    QFileSystemWatcher m_watcher;
    QTimer m_settle;

    MeshGeometry m_meshGeometry;
    LineGeometry m_toolpathGeometry;
    LineGeometry m_bedGeometry;
    // Last, so it is destroyed first: it waits for a mesh load still running,
    // which posts its result back to this object.
    QThreadPool m_pool;
};
