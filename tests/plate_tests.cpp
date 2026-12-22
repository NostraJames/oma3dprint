#include <QQuaternion>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>
#include <QJsonArray>
#include <cstring>

#include "backend.h"
#include "orient.h"
#include "monitor.h"
#include "engine.h"
#include "mesh.h"
#include "printerlink.h"
#include "printsender.h"
#include "slicer.h"
#include "theme.h"
#include "translator.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

// Types `text` into the window's focused field, a key at a time.
void typeText(QWindow *window, const QString &text) {
    for (const QChar c : text)
        QTest::keyClick(window, c.toLatin1());
}

// A binary STL of one box, `x` by `y` by `z` millimetres, its corner at `at`.
QByteArray boxStl(float x, float y, float z, QVector3D at = {}) {
    const QVector3D c[8] = {at + QVector3D(0, 0, 0), at + QVector3D(x, 0, 0), at + QVector3D(x, y, 0), at + QVector3D(0, y, 0),
                            at + QVector3D(0, 0, z), at + QVector3D(x, 0, z), at + QVector3D(x, y, z), at + QVector3D(0, y, z)};
    const int faces[12][3] = {{0, 2, 1}, {0, 3, 2}, {4, 5, 6}, {4, 6, 7}, {0, 1, 5}, {0, 5, 4},
                              {1, 2, 6}, {1, 6, 5}, {2, 3, 7}, {2, 7, 6}, {3, 0, 4}, {3, 4, 7}};
    QByteArray data(80, ' ');
    const quint32 count = 12;
    data.append(reinterpret_cast<const char *>(&count), 4);
    for (const auto &face : faces) {
        const float normal[3] = {0, 0, 0};
        data.append(reinterpret_cast<const char *>(normal), 12);
        for (int corner : face) {
            const float p[3] = {c[corner].x(), c[corner].y(), c[corner].z()};
            data.append(reinterpret_cast<const char *>(p), 12);
        }
        data.append(2, '\0');
    }
    return data;
}

// An OrcaSlicer stand-in: the A1's presets in a resources folder, and an
// orca-slicer that writes the .gcode.3mf it is asked for, two layers of a
// square, and remembers its arguments. With FAIL in its folder it fails the
// way OrcaSlicer does, through result.json.
Engine fakeEngine(const QString &root) {
    const QString vendor = root + "/resources/profiles/BBL";
    for (const char *folder : {"machine", "process", "filament"})
        QDir().mkpath(vendor + "/" + QString(folder));
    write(vendor + "/machine/Bambu Lab A1 0.4 nozzle.json", "{}");
    for (const char *name : {"0.20mm Standard @BBL A1", "0.08mm Extra Fine @BBL A1", "0.28mm Extra Draft @BBL A1",
                                "0.06mm Fine @BBL A1 0.2 nozzle"})
        write(vendor + "/process/" + QString(name) + ".json",
              QString(R"({"name": "%1", "inherits": "fdm_process_single_0.20", "from": "system",
                          "instantiation": "true", "sparse_infill_density": "15%"})").arg(name).toUtf8());
    // The chain the A1's presets inherit, the last of it listed in BBL.json
    // under a file name that isn't its own.
    write(vendor + "/process/fdm_process_single_0.20.json",
          R"({"name": "fdm_process_single_0.20", "inherits": "fdm_process_common", "layer_height": "0.2",
              "wall_loops": "2"})");
    write(vendor + "/process/common.json", R"({"name": "fdm_process_common", "layer_height": "0.1",
                                              "wall_loops": "1", "enable_support": "0"})");
    write(root + "/resources/profiles/BBL.json",
          R"({"process_list": [{"name": "fdm_process_common", "sub_path": "process/common.json"}]})");
    for (const char *name : {"Generic PLA @BBL A1", "Bambu PLA Basic @BBL A1", "Bambu PETG HF @BBL A1",
                                "eSUN PLA+ @BBL A1"})
        write(vendor + "/filament/" + QString(name) + ".json", "{}");

    QDir().mkpath(root + "/bin");
    const QString program = root + "/bin/orca-slicer";
    QFile::remove(program);
    QFile::copy(QFINDTESTDATA("fake-orca-slicer"), program);
    QFile::setPermissions(program, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return {program, root + "/resources"};
}

Backend::Paths tempPaths(const QString &root) {
    return {root + "/config", root + "/printhud.json", root + "/inbox", root + "/sliced", root + "/printed"};
}

} // namespace

class PlateTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void readsBinaryAndTextStl() {
        const Mesh binary = parseStl(boxStl(20, 10, 5));
        QCOMPARE(binary.triangleCount(), 12);
        QCOMPARE(binary.size(), QVector3D(20, 10, 5));

        const Mesh text = parseStl("solid t\nfacet normal 0 0 1\nouter loop\nvertex 0 0 0\nvertex 4 0 0\n"
                                   "vertex 0 3 2\nendloop\nendfacet\nendsolid t\n");
        QCOMPARE(text.triangleCount(), 1);
        QCOMPARE(text.max, QVector3D(4, 3, 2));

        QVERIFY(parseStl("not a model at all").isEmpty());
    }

    void reads3mfItemsComponentsAndUnits() {
        // One triangle, used twice through a component: once moved 10 along x,
        // in centimetres, so 100 mm.
        const QByteArray xml = "<?xml version=\"1.0\"?>\n"
            "<model unit=\"centimeter\" xmlns=\"http://schemas.microsoft.com/3dmanufacturing/core/2015/02\">\n"
            " <resources>\n"
            "  <object id=\"1\" type=\"model\"><mesh>\n"
            "   <vertices><vertex x=\"0\" y=\"0\" z=\"0\"/><vertex x=\"1\" y=\"0\" z=\"0\"/><vertex x=\"0\" y=\"1\" z=\"1\"/></vertices>\n"
            "   <triangles><triangle v1=\"0\" v2=\"1\" v3=\"2\"/></triangles>\n"
            "  </mesh></object>\n"
            "  <object id=\"2\" type=\"model\"><components>\n"
            "   <component objectid=\"1\"/>\n"
            "   <component objectid=\"1\" transform=\"1 0 0 0 1 0 0 0 1 10 0 0\"/>\n"
            "  </components></object>\n"
            " </resources>\n"
            " <build><item objectid=\"2\"/></build>\n"
            "</model>";
        const Mesh mesh = parse3mfModel(xml);
        QCOMPARE(mesh.triangleCount(), 2);
        QCOMPARE(mesh.min, QVector3D(0, 0, 0));
        QCOMPARE(mesh.max, QVector3D(110, 10, 10));
    }

    void readsTheColoursOfA3mf() {
        // Base materials colour whole objects; a colour group colours single
        // triangles; a part with no colour takes its parent's.
        const QByteArray xml = "<?xml version=\"1.0\"?>\n"
            "<model unit=\"millimeter\" xmlns=\"http://schemas.microsoft.com/3dmanufacturing/core/2015/02\""
            " xmlns:m=\"http://schemas.microsoft.com/3dmanufacturing/material/2015/02\">\n"
            " <resources>\n"
            "  <basematerials id=\"9\"><base name=\"Black\" displaycolor=\"#1A1A1CFF\"/><base name=\"Yellow\" displaycolor=\"#F5B800\"/></basematerials>\n"
            "  <m:colorgroup id=\"8\"><m:color color=\"#C0392B\"/></m:colorgroup>\n"
            "  <object id=\"1\" type=\"model\" pid=\"9\" pindex=\"1\"><mesh>\n"
            "   <vertices><vertex x=\"0\" y=\"0\" z=\"0\"/><vertex x=\"1\" y=\"0\" z=\"0\"/><vertex x=\"0\" y=\"1\" z=\"0\"/></vertices>\n"
            "   <triangles><triangle v1=\"0\" v2=\"1\" v3=\"2\"/><triangle v1=\"0\" v2=\"2\" v3=\"1\" pid=\"8\" p1=\"0\"/></triangles>\n"
            "  </mesh></object>\n"
            "  <object id=\"2\" type=\"model\"><mesh>\n"
            "   <vertices><vertex x=\"0\" y=\"0\" z=\"0\"/><vertex x=\"1\" y=\"0\" z=\"0\"/><vertex x=\"0\" y=\"1\" z=\"0\"/></vertices>\n"
            "   <triangles><triangle v1=\"0\" v2=\"1\" v3=\"2\"/></triangles>\n"
            "  </mesh></object>\n"
            "  <object id=\"3\" type=\"model\" pid=\"9\" pindex=\"0\"><components>\n"
            "   <component objectid=\"2\"/>\n"
            "   <component objectid=\"1\" transform=\"1 0 0 0 1 0 0 0 1 10 0 0\"/>\n"
            "  </components></object>\n"
            " </resources>\n"
            " <build><item objectid=\"3\"/></build>\n"
            "</model>";
        const Mesh mesh = parse3mfModel(xml);
        QCOMPARE(mesh.triangleCount(), 3);
        QCOMPARE(mesh.colors, (QStringList{"#1a1a1c", "#f5b800", "#c0392b"}));
        QCOMPARE(mesh.colorOf, (QVector<int>{0, 1, 2}));

        const QVector<Mesh> parts = mesh.splitByColor();
        QCOMPARE(parts.size(), 3);
        QCOMPARE(parts[1].triangleCount(), 1);
        QCOMPARE(parts[1].min, QVector3D(10, 0, 0));
        // The STL a part goes to the slicer as reads back the same.
        const Mesh back = parseStl(toBinaryStl(parts[1]));
        QCOMPARE(back.corners, parts[1].corners);

        // A model all of one colour is just a model.
        QByteArray plain = xml;
        plain.replace("pindex=\"1\"", "pindex=\"0\"").replace(" pid=\"8\" p1=\"0\"", "");
        const Mesh one = parse3mfModel(plain);
        QCOMPARE(one.triangleCount(), 3);
        QVERIFY(one.colors.isEmpty());
        QCOMPARE(one.splitByColor().size(), 1);
    }

    void matchesColoursToTheAmsSpools() {
        auto spool = [](const QString &color) {
            return QVariantMap{{"known", true}, {"loaded", !color.isEmpty()}, {"color", color}};
        };
        // The side spool, then slots 1 to 4: white, red, empty, yellow.
        const QVariantList spools{spool("#202020"), spool("#f4f4f2"), spool("#c12e1f"), spool(""), spool("#f2c200")};
        // With no black loaded, black takes the closest there is; the window
        // says the colours don't match.
        QCOMPARE(Backend::matchSlots({"#1a1a1c", "#f5b800"}, spools), (QList<int>{1, 3}));
        QVERIFY(!Backend::colorsClose("#1a1a1c", "#c12e1f"));
        QVERIFY(Backend::colorsClose("#f5b800", "#f2c200"));
        QVERIFY(Backend::colorsClose("#1a1a1c", "#000000"));
        QVERIFY(!Backend::colorsClose("#1a1a1c", ""));
        QCOMPARE(Backend::matchSlots({"#f5b800", "#ffffff"}, spools), (QList<int>{3, 0}));
        // Each slot once: the closer red gets the red spool.
        QCOMPARE(Backend::matchSlots({"#ff0000", "#ee1111"}, spools), (QList<int>{3, 1}));
        // More colours than spools: the empty slot, then round again.
        QCOMPARE(Backend::matchSlots({"#ffffff", "#c12e1f", "#f2c200", "#000000", "#010101"}, spools),
                 (QList<int>{0, 1, 3, 2, 0}));
        // Knowing nothing of the AMS, colours take the slots in order.
        QCOMPARE(Backend::matchSlots({"#000000", "#ffffff", "#ff0000"}, {}), (QList<int>{0, 1, 2}));
        QCOMPARE(Backend::matchSlots({}, spools), QList<int>{});
    }

    void tellsModelsFromSlicedJobs() {
        QVERIFY(isModelFile("/a/Bracket.STL"));
        QVERIFY(isModelFile("bracket.3mf"));
        QVERIFY(!isModelFile("bracket.gcode.3mf"));
        QVERIFY(!isModelFile("bracket.blend"));
    }

    void findsTheEngineAndItsA1Presets() {
        QTemporaryDir dir;
        const Engine fake = fakeEngine(dir.path());
        QCOMPARE(Engine::resourcesFor(fake.program, dir.path()), QDir::cleanPath(dir.path() + "/resources"));
        // Finest first, and only the 0.4 mm nozzle's.
        QCOMPARE(fake.qualities(), (QStringList{"0.08mm Extra Fine @BBL A1", "0.20mm Standard @BBL A1",
                                                "0.28mm Extra Draft @BBL A1"}));
        // Bambu's own, then generic, then other brands.
        QCOMPARE(fake.filaments(), (QStringList{"Bambu PETG HF @BBL A1", "Bambu PLA Basic @BBL A1",
                                                "Generic PLA @BBL A1", "eSUN PLA+ @BBL A1"}));
        QCOMPARE(presetLabel("0.20mm Standard @BBL A1"), QString("0.20mm Standard"));

        QTemporaryDir empty;
        QVERIFY(!Engine::find(empty.path()).isValid() || qEnvironmentVariableIsSet("PLATE_ORCA_SLICER")
                || !QStandardPaths::findExecutable("orca-slicer").isEmpty());
    }

    void resolvesWhatAPresetInherits() {
        QTemporaryDir dir;
        const Engine fake = fakeEngine(dir.path());
        const QJsonObject standard = fake.resolvedPreset("process", "0.20mm Standard @BBL A1");
        // Each preset's own settings win over what it inherits.
        QCOMPARE(standard.value("name").toString(), QString("0.20mm Standard @BBL A1"));
        QCOMPARE(standard.value("layer_height").toString(), QString("0.2"));
        QCOMPARE(standard.value("wall_loops").toString(), QString("2"));
        QCOMPARE(standard.value("enable_support").toString(), QString("0"));
        QCOMPARE(standard.value("sparse_infill_density").toString(), QString("15%"));
        QVERIFY(!standard.contains("inherits"));
        QVERIFY(!standard.contains("instantiation"));

        QVERIFY(fake.resolvedPreset("process", "0.16mm Missing @BBL A1").isEmpty());
        QFile::remove(dir.filePath("resources/profiles/BBL/process/common.json"));
        QVERIFY(fake.resolvedPreset("process", "0.20mm Standard @BBL A1").isEmpty());
    }

    void writesAPresetOverTheA1s() {
        SliceJob job;
        job.quality = "0.16mm Optimal @BBL A1";
        job.infill = 140;
        job.supports = true;
        job.plateType = "Cool Plate";
        job.tuned = {{"wall_loops", "6"}, {"sparse_infill_pattern", "gyroid"}};
        const QJsonObject base{{"name", job.quality}, {"layer_height", "0.16"}, {"sparse_infill_density", "15%"},
                               {"wall_loops", "2"}, {"top_shell_layers", "6"}};
        const QJsonObject preset = Slicer::processPreset(base, job);
        QVERIFY(!preset.contains("inherits"));
        QCOMPARE(preset.value("name").toString(), QString("Plate"));
        QCOMPARE(preset.value("from").toString(), QString("User"));
        QCOMPARE(preset.value("layer_height").toString(), QString("0.16"));
        QCOMPARE(preset.value("sparse_infill_density").toString(), QString("100%"));
        QCOMPARE(preset.value("enable_support").toString(), QString("1"));
        QCOMPARE(preset.value("curr_bed_type").toString(), QString("Cool Plate"));
        // Tuned by hand over the preset; the rest stays the preset's.
        QCOMPARE(preset.value("wall_loops").toString(), QString("6"));
        QCOMPARE(preset.value("sparse_infill_pattern").toString(), QString("gyroid"));
        QCOMPARE(preset.value("top_shell_layers").toString(), QString("6"));

        QCOMPARE(Slicer::failureReason(R"({"return_code": -50, "error_string": "Nothing to be sliced"})", ""),
                 QString("Nothing to be sliced"));
        QCOMPARE(Slicer::failureReason("", "loading\nerror: object out of bed\ndone\n"),
                 QString("error: object out of bed"));
    }

    void setsTheFilamentsTemperatures() {
        QTemporaryDir dir;
        const Engine engine = fakeEngine(dir.path());
        const QString filaments = dir.filePath("resources/profiles/BBL/filament/");
        QVERIFY(write(filaments + "Bambu PLA Basic @BBL A1.json",
                      R"({"name": "Bambu PLA Basic @BBL A1", "inherits": "fdm_pla",
                          "textured_plate_temp": ["65"], "hot_plate_temp": ["55"]})"));
        QVERIFY(write(filaments + "fdm_pla.json",
                      R"({"name": "fdm_pla", "nozzle_temperature": ["220"], "cool_plate_temp": ["35"]})"));

        // The file written: the filament's own, with only the temperatures over it.
        SliceJob job;
        job.plateType = "High Temp Plate";
        job.nozzleTemp = 235;
        job.bedTemp = 70;
        const QJsonObject base = engine.resolvedPreset("filament", "Bambu PLA Basic @BBL A1");
        const QJsonObject preset = Slicer::filamentPreset(base, job);
        QVERIFY(!preset.contains("inherits"));
        QCOMPARE(preset.value("nozzle_temperature").toArray().at(0).toString(), QString("235"));
        QCOMPARE(preset.value("nozzle_temperature_initial_layer").toArray().at(0).toString(), QString("235"));
        QCOMPARE(preset.value("hot_plate_temp").toArray().at(0).toString(), QString("70"));
        QCOMPARE(preset.value("hot_plate_temp_initial_layer").toArray().at(0).toString(), QString("70"));
        QCOMPARE(preset.value("textured_plate_temp").toArray().at(0).toString(), QString("65"));
        QCOMPARE(preset.value("cool_plate_temp").toArray().at(0).toString(), QString("35"));
        QCOMPARE(Slicer::bedTempKey("Textured PEI Plate"), QString("textured_plate_temp"));
        QCOMPARE(Slicer::bedTempKey("Cool Plate"), QString("cool_plate_temp"));

        // With none set, OrcaSlicer reads the filament as it ships.
        SliceJob plain;
        plain.filament = "Bambu PLA Basic @BBL A1";
        QVERIFY(!Slicer::tunesFilament(plain));
        QVERIFY(Slicer::tunesFilament(job));
        const QString file = dir.filePath("work/filament.json");
        job.filament = plain.filament;
        const QStringList args = Slicer::arguments(engine, job, dir.filePath("work/process.json"), "data");
        QCOMPARE(args.value(args.indexOf("--load-filaments") + 1), file);

        // The window's side: the filament's own until changed, kept between runs,
        // dropped by a change of filament, plate or the reset.
        {
            Backend backend(tempPaths(dir.path()));
            backend.setEngine(engine);
            QCOMPARE(backend.nozzleTemp(), 220);
            QCOMPARE(backend.bedTemp(), 65);
            QVERIFY(!backend.tempsTuned());
            backend.setNozzleTemp(999);
            backend.setBedTemp(220);
            QVERIFY(!backend.tempsTuned());
            backend.setNozzleTemp(240);
            backend.setBedTemp(70);
            QCOMPARE(backend.nozzleTemp(), 240);
            QCOMPARE(backend.bedTemp(), 70);
            backend.setNozzleTemp(220);
            QCOMPARE(backend.nozzleTemp(), 220);
            QVERIFY(backend.tempsTuned());
            backend.setNozzleTemp(245);
        }
        Backend again(tempPaths(dir.path()));
        again.setEngine(engine);
        QCOMPARE(again.nozzleTemp(), 245);
        QCOMPARE(again.bedTemp(), 70);
        again.setPlateType(1);
        QCOMPARE(again.bedTemp(), 55);
        QCOMPARE(again.nozzleTemp(), 245);
        again.setBedTemp(60);
        again.resetTuned();
        QVERIFY(!again.tempsTuned());
        QCOMPARE(again.nozzleTemp(), 220);
        again.setNozzleTemp(250);
        again.setFilament(0);
        QVERIFY(!again.tempsTuned());
    }

    void orientsAModelOntoItsFlatFace() {
        // A 10 x 10 x 40 mm bar lying along x with a 10 x 40 face, then tipped
        // 30 degrees: Orient lays it back on a broad face, lowest height.
        Mesh bar;
        const auto quad = [&bar](QVector3D a, QVector3D b, QVector3D c, QVector3D d) {
            bar.corners << a << b << c << a << c << d;
        };
        const float x = 40, y = 10, z = 10;
        quad({0, 0, 0}, {0, y, 0}, {x, y, 0}, {x, 0, 0});
        quad({0, 0, z}, {x, 0, z}, {x, y, z}, {0, y, z});
        quad({0, 0, 0}, {x, 0, 0}, {x, 0, z}, {0, 0, z});
        quad({0, y, 0}, {0, y, z}, {x, y, z}, {x, y, 0});
        quad({0, 0, 0}, {0, 0, z}, {0, y, z}, {0, y, 0});
        quad({x, 0, 0}, {x, y, 0}, {x, y, z}, {x, 0, z});
        const QQuaternion tip = QQuaternion::fromAxisAndAngle(QVector3D(1, 1, 0).normalized(), 30);
        for (QVector3D &corner : bar.corners)
            corner = tip.rotatedVector(corner);
        bar.updateBounds();
        QVERIFY(bar.size().z() > 25);
        const Mesh turned = orientForPrinting(bar);
        QCOMPARE(turned.triangleCount(), bar.triangleCount());
        QVERIFY2(turned.size().z() < 10.5f, qPrintable(QString::number(turned.size().z())));
    }

    void clonesTheModelForCopies() {
        QTemporaryDir dir;
        const Engine engine = fakeEngine(dir.path());
        SliceJob job;
        QVERIFY(!Slicer::arguments(engine, job, dir.filePath("w/process.json"), "data").contains("--clone-objects"));
        job.copies = 4;
        const QStringList args = Slicer::arguments(engine, job, dir.filePath("w/process.json"), "data");
        QCOMPARE(args.value(args.indexOf("--clone-objects") + 1), QString("4"));
        {
            Backend backend(tempPaths(dir.path()));
            QCOMPARE(backend.copies(), 1);
            backend.setCopies(99);
            QCOMPARE(backend.copies(), 20);
            backend.setCopies(0);
            QCOMPARE(backend.copies(), 1);
            backend.setCopies(4);
        }
        Backend again(tempPaths(dir.path()));
        QCOMPARE(again.copies(), 4);
    }

    void asksThePrinterToPrintPlateOne() {
        QCOMPARE(PrintSender::cardName("/x/My bracket v2!.gcode.3mf"), QString("My bracket v2_.gcode.3mf"));
        QCOMPARE(PrintSender::cardName("/x/.gcode.3mf"), QString("plate.gcode.3mf"));

        PrintSender::Options options;
        options.slot = 2;
        options.plateType = "High Temp Plate";
        const QJsonObject print = PrintSender::printRequest("Bracket.gcode.3mf", "ABC", options).value("print").toObject();
        QCOMPARE(print.value("command").toString(), QString("project_file"));
        QCOMPARE(print.value("param").toString(), QString("Metadata/plate_1.gcode"));
        QCOMPARE(print.value("url").toString(), QString("file:///sdcard/Bracket.gcode.3mf"));
        QCOMPARE(print.value("subtask_name").toString(), QString("Bracket"));
        QCOMPARE(print.value("bed_type").toString(), QString("hot_plate"));
        QCOMPARE(print.value("use_ams").toBool(), true);
        QCOMPARE(print.value("ams_mapping").toArray(), QJsonArray{2});

        options.slot = -1;
        QCOMPARE(PrintSender::printRequest("a.gcode.3mf", "", options).value("print").toObject().value("use_ams").toBool(),
                 false);

        // Several colours: one slot per filament, in order.
        options.amsSlots = {2, 0};
        const QJsonObject multi = PrintSender::printRequest("a.gcode.3mf", "", options).value("print").toObject();
        QCOMPARE(multi.value("use_ams").toBool(), true);
        QCOMPARE(multi.value("ams_mapping").toArray(), (QJsonArray{2, 0}));

        QCOMPARE(PrintSender::uploadPercent("\r###      12.5%\r#######   48.0%"), 48);
        QCOMPARE(PrintSender::uploadPercent("nothing"), -1);
    }

    void countsASendOnlyOnceTheJobStarts() {
        using Answer = PrintSender::Answer;
        auto json = [](const char *text) { return QJsonDocument::fromJson(text).object().value("print").toObject(); };
        const QString job = "benchy_cannon";

        // What an A1 on 2026 firmware sent in cloud mode: "success", then the
        // previous job still finished. That is not a print.
        const QJsonObject ack = json(R"({"print":{"command":"project_file","result":"success","reason":"success","subtask_name":"benchy_cannon"}})");
        QCOMPARE(PrintSender::readAnswer(ack, {}, job), Answer::Acknowledged);
        const QJsonObject old = json(R"({"print":{"command":"push_status","gcode_state":"FINISH","subtask_name":"Pen case"}})");
        QCOMPARE(PrintSender::readAnswer(old, old, job), Answer::Waiting);

        // And in LAN Only mode with Developer Mode on: the job itself, running.
        const QJsonObject running = json(R"({"print":{"command":"push_status","gcode_state":"RUNNING","subtask_name":"benchy_cannon","mc_percent":0}})");
        QCOMPARE(PrintSender::readAnswer(running, running, job), Answer::Started);
        // Reports carry only what changed, so the state and name may come apart.
        const QJsonObject prepare = json(R"({"print":{"command":"push_status","gcode_state":"PREPARE"}})");
        QJsonObject merged = running;
        merged.insert("gcode_state", "PREPARE");
        QCOMPARE(PrintSender::readAnswer(prepare, merged, job), Answer::Started);

        merged.insert("gcode_state", "FAILED");
        QCOMPARE(PrintSender::readAnswer(prepare, merged, job), Answer::Failed);
        QCOMPARE(PrintSender::readAnswer(json(R"({"print":{"command":"project_file","result":"FAILED","reason":"busy"}})"), {}, job),
                 Answer::Rejected);
    }

    void sharesOnePrinterBetweenTheViews() {
        QTemporaryDir dir;
        // Print HUD's printer, found by the slicer on first run, goes to the
        // monitor too.
        QVERIFY(write(dir.filePath("printhud.json"),
                      R"({"host": "10.0.0.5", "serial": "01S00A", "accessCode": "1234"})"));
        Backend plate(tempPaths(dir.path()));
        Monitor monitor(dir.filePath("config/printer.json"));
        QVERIFY(monitor.host().isEmpty());
        linkPrinters(plate, monitor);
        QCOMPARE(monitor.host(), QString("10.0.0.5"));
        QCOMPARE(monitor.accessCode(), QString("1234"));

        // A change in either view reaches the other.
        monitor.connectPrinter("10.0.0.6", "01S00B", "5678");
        QCOMPARE(plate.host(), QString("10.0.0.6"));
        QCOMPARE(plate.accessCode(), QString("5678"));
        plate.setPrinter("10.0.0.7", "01S00C", "9999");
        QCOMPARE(monitor.host(), QString("10.0.0.7"));
        QCOMPARE(monitor.serial(), QString("01S00C"));

        // Saved where both read it, readable only by its owner.
        QCOMPARE(QFile::permissions(dir.filePath("config/printer.json")) & (QFile::ReadGroup | QFile::ReadOther),
                 QFile::Permissions());
    }

    void readsTheSliceInfo() {
        int seconds;
        double grams;
        QVERIFY(Backend::parseSliceInfo("<config><plate><metadata key=\"index\" value=\"1\"/>\n"
            "            <metadata key=\"prediction\" value=\"3725\"/><metadata key=\"weight\" value=\"8.51\"/></plate></config>",
                                        &seconds, &grams));
        QCOMPARE(seconds, 3725);
        QCOMPARE(grams, 8.51);
        QVERIFY(!Backend::parseSliceInfo("<config/>", &seconds, &grams));
    }

    void picksTheNewestModelInTheInbox() {
        QTemporaryDir dir;
        QVERIFY(write(dir.filePath("old.stl"), boxStl(1, 1, 1)));
        QFile old(dir.filePath("old.stl"));
        QVERIFY(old.open(QIODevice::ReadWrite));
        QVERIFY(old.setFileTime(QDateTime::currentDateTime().addSecs(-60), QFileDevice::FileModificationTime));
        old.close();
        QVERIFY(write(dir.filePath("new.3mf"), "x"));
        QVERIFY(write(dir.filePath("sliced.gcode.3mf"), "x"));
        QVERIFY(write(dir.filePath("notes.txt"), "x"));
        QCOMPARE(Backend::newestModel(dir.path()), dir.filePath("new.3mf"));
        // Nothing newer than what was already seen.
        QCOMPARE(Backend::newestModel(dir.path(), QFileInfo(dir.filePath("new.3mf")).lastModified()), QString());
    }

    void loadsAModelOntoTheMiddleOfThePlate() {
        QTemporaryDir dir;
        Backend backend(tempPaths(dir.path()));
        QVERIFY(write(dir.filePath("box.stl"), boxStl(40, 20, 10, QVector3D(-500, 7, 3))));
        backend.openModel(dir.filePath("box.stl"));
        QCOMPARE(backend.model(), QString("loading"));
        QTRY_COMPARE(backend.model(), QString("ready"));
        QCOMPARE(backend.modelName(), QString("box"));
        QCOMPARE(backend.modelSize(), QVector3D(40, 20, 10));
        QVERIFY(backend.modelFits());
        QCOMPARE(backend.triangles(), 12);

        QVERIFY(write(dir.filePath("huge.stl"), boxStl(300, 20, 10)));
        backend.openModel(dir.filePath("huge.stl"));
        QTRY_COMPARE(backend.model(), QString("ready"));
        QVERIFY(!backend.modelFits());

        QVERIFY(write(dir.filePath("junk.stl"), "garbage"));
        backend.openModel(dir.filePath("junk.stl"));
        QTRY_COMPARE(backend.model(), QString("notAModel"));
        backend.openModel(dir.filePath("missing.stl"));
        QTRY_COMPARE(backend.model(), QString("unreadable"));
    }

    void loadsWhatArrivesInTheInbox() {
        QTemporaryDir dir;
        Backend backend(tempPaths(dir.path()));
        backend.watchInbox();
        QVERIFY(QFileInfo(dir.filePath("inbox")).isDir());
        QCOMPARE(backend.model(), QString("none"));
        QVERIFY(write(dir.filePath("inbox/hook.stl"), boxStl(10, 10, 10)));
        QTRY_COMPARE_WITH_TIMEOUT(backend.model(), QString("ready"), 5000);
        QCOMPARE(backend.modelName(), QString("hook"));
    }

    void archivesWhatWasSentAndWaitsForTheNext() {
        QTemporaryDir dir;
        Backend backend(tempPaths(dir.path()));
        backend.watchInbox();
        QVERIFY(write(dir.filePath("inbox/hook.stl"), boxStl(10, 10, 10)));
        QVERIFY(write(dir.filePath("printed/hook.stl"), boxStl(5, 5, 5)));
        QTRY_COMPARE_WITH_TIMEOUT(backend.model(), QString("ready"), 5000);

        backend.archiveModel();
        QCOMPARE(backend.model(), QString("none"));
        QVERIFY(!QFileInfo::exists(dir.filePath("inbox/hook.stl")));
        QVERIFY(QFileInfo::exists(dir.filePath("printed/hook-2.stl")));

        // It stays empty, even when Plate opens again, until a new export.
        QTest::qWait(1000);
        QCOMPARE(backend.model(), QString("none"));
        Backend again(tempPaths(dir.path()));
        again.watchInbox();
        QCOMPARE(again.model(), QString("none"));
        QVERIFY(write(dir.filePath("inbox/boat.stl"), boxStl(10, 10, 10)));
        QTRY_COMPARE_WITH_TIMEOUT(again.model(), QString("ready"), 5000);
        QCOMPARE(again.modelName(), QString("boat"));
    }

    void slicesWithTheEngineAndPreviewsTheToolpath() {
        QTemporaryDir dir;
        Backend backend(tempPaths(dir.path()));
        backend.setEngine(fakeEngine(dir.filePath("orca")));
        QVERIFY(backend.engineReady());
        QCOMPARE(backend.qualities()[backend.quality()], QString("0.20mm Standard"));
        QCOMPARE(backend.filaments()[backend.filament()], QString("Bambu PLA Basic"));

        QVERIFY(write(dir.filePath("box.stl"), boxStl(20, 20, 0.4f)));
        backend.openModel(dir.filePath("box.stl"));
        QTRY_COMPARE(backend.model(), QString("ready"));
        backend.setInfill(35);
        backend.setSupports(true);
        backend.sliceModel();
        QCOMPARE(backend.slice(), QString("slicing"));
        QTRY_COMPARE_WITH_TIMEOUT(backend.slice(), QString("ready"), 10000);
        QCOMPARE(backend.slicedFile(), dir.filePath("sliced/box.gcode.3mf"));
        QVERIFY(QFileInfo::exists(backend.slicedFile()));
        QCOMPARE(backend.layers(), 2);
        QCOMPARE(backend.previewLayer(), 2);
        QTRY_COMPARE(backend.printMinutes(), 73);
        QCOMPARE(backend.filamentGrams(), 12.34);
        // Nothing of the work is left beside the result.
        QCOMPARE(QDir(dir.filePath("sliced")).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden),
                 QStringList{"box.gcode.3mf"});

        QFile args(dir.filePath("orca/bin/args"));
        QVERIFY(args.open(QIODevice::ReadOnly));
        const QStringList arguments = QString::fromUtf8(args.readAll()).split('\n');
        QVERIFY(arguments.contains("--slice"));
        QVERIFY(arguments.contains(dir.filePath("box.stl")));
        QVERIFY(arguments.contains(dir.filePath("orca/resources/profiles/BBL/filament/Bambu PLA Basic @BBL A1.json")));
        // The preset it got stands alone, with the window's choices on top.
        QFile process(dir.filePath("orca/bin/process.json"));
        QVERIFY(process.open(QIODevice::ReadOnly));
        const QJsonObject preset = QJsonDocument::fromJson(process.readAll()).object();
        QVERIFY(!preset.contains("inherits"));
        QCOMPARE(preset.value("wall_loops").toString(), QString("2"));
        QCOMPARE(preset.value("sparse_infill_density").toString(), QString("35%"));
        QCOMPARE(preset.value("enable_support").toString(), QString("1"));

        backend.setPreviewLayer(1);
        QCOMPARE(backend.previewLayer(), 1);
        QVERIFY(qAbs(backend.previewHeight() - 0.2) < 0.001);
        backend.setPreviewLayer(99);
        QCOMPARE(backend.previewLayer(), 2);

        // Other settings make the slice out of date.
        backend.setFilament(0);
        QCOMPARE(backend.slice(), QString("idle"));
        // The spool only matters when sending.
        backend.sliceModel();
        QTRY_COMPARE_WITH_TIMEOUT(backend.slice(), QString("ready"), 10000);
        backend.setSlot(1);
        QCOMPARE(backend.slice(), QString("ready"));
    }

    void slicesAModelOfSeveralColours() {
        QTemporaryDir dir;
        Backend backend(tempPaths(dir.path()));
        backend.setEngine(fakeEngine(dir.filePath("orca")));
        QDir().mkpath(dir.filePath("pack/3D"));
        QVERIFY(write(dir.filePath("pack/3D/3dmodel.model"),
            "<?xml version=\"1.0\"?>\n<model unit=\"millimeter\" xmlns=\"http://schemas.microsoft.com/3dmanufacturing/core/2015/02\">"
            "<resources><basematerials id=\"1\"><base name=\"Black\" displaycolor=\"#111111\"/><base name=\"Yellow\" displaycolor=\"#F5B800\"/></basematerials>"
            "<object id=\"2\" type=\"model\" pid=\"1\" pindex=\"0\"><mesh><vertices><vertex x=\"0\" y=\"0\" z=\"0\"/><vertex x=\"20\" y=\"0\" z=\"0\"/><vertex x=\"0\" y=\"20\" z=\"0\"/><vertex x=\"0\" y=\"0\" z=\"5\"/></vertices>"
            "<triangles><triangle v1=\"0\" v2=\"2\" v3=\"1\"/><triangle v1=\"0\" v2=\"1\" v3=\"3\"/><triangle v1=\"1\" v2=\"2\" v3=\"3\"/>"
            "<triangle v1=\"2\" v2=\"0\" v3=\"3\" p1=\"1\"/></triangles></mesh></object></resources>"
            "<build><item objectid=\"2\"/></build></model>"));
        QCOMPARE(QProcess::execute("bsdtar", {"--format", "zip", "-cf", dir.filePath("badge.3mf"), "-C", dir.filePath("pack"), "3D"}), 0);

        auto spool = [](const QString &color) {
            return QVariantMap{{"known", true}, {"loaded", !color.isEmpty()}, {"color", color}};
        };
        backend.setSpools({spool(""), spool("#f2c200"), spool(""), spool("#101010"), spool("")});
        backend.openModel(dir.filePath("badge.3mf"));
        QTRY_COMPARE(backend.model(), QString("ready"));
        QCOMPARE(backend.modelColors(), (QStringList{"#111111", "#f5b800"}));
        // Black from slot 3, yellow from slot 1.
        QCOMPARE(backend.colorSlots(), (QVariantList{2, 0}));
        // The printer saying something new doesn't undo a pick by hand.
        backend.setColorSlot(1, 3);
        backend.setSpools({spool(""), spool("#f2c200"), spool("#101010"), spool(""), spool("")});
        QCOMPARE(backend.colorSlots(), (QVariantList{2, 3}));

        backend.sliceModel();
        QTRY_COMPARE_WITH_TIMEOUT(backend.slice(), QString("ready"), 10000);
        QFile args(dir.filePath("orca/bin/args"));
        QVERIFY(args.open(QIODevice::ReadOnly));
        const QStringList arguments = QString::fromUtf8(args.readAll()).split('\n');
        const QString pla = dir.filePath("orca/resources/profiles/BBL/filament/Bambu PLA Basic @BBL A1.json");
        QCOMPARE(arguments.value(arguments.indexOf("--load-filaments") + 1), pla + ";" + pla);
        QCOMPARE(arguments.value(arguments.indexOf("--load-filament-ids") + 1), QString("1,2"));
        QVERIFY(arguments.contains("--assemble"));
        QVERIFY(!arguments.contains(dir.filePath("badge.3mf")));
        // One STL per colour, where the parts were.
        QFile black(dir.filePath("orca/bin/part_1.stl")), yellow(dir.filePath("orca/bin/part_2.stl"));
        QVERIFY(black.open(QIODevice::ReadOnly) && yellow.open(QIODevice::ReadOnly));
        QCOMPARE(parseStl(black.readAll()).triangleCount(), 3);
        QCOMPARE(parseStl(yellow.readAll()).triangleCount(), 1);

        // A model of one colour goes as it is, with one filament.
        QVERIFY(write(dir.filePath("box.stl"), boxStl(20, 20, 0.4f)));
        backend.openModel(dir.filePath("box.stl"));
        QTRY_COMPARE(backend.model(), QString("ready"));
        QVERIFY(backend.modelColors().isEmpty());
        QVERIFY(backend.colorSlots().isEmpty());
        backend.sliceModel();
        QTRY_COMPARE_WITH_TIMEOUT(backend.slice(), QString("ready"), 10000);
        args.close();
        QVERIFY(args.open(QIODevice::ReadOnly));
        const QStringList plain = QString::fromUtf8(args.readAll()).split('\n');
        QVERIFY(!plain.contains("--assemble"));
        QCOMPARE(plain.value(plain.indexOf("--load-filaments") + 1), pla);
    }

    void escapeCancelsThenStepsBack() {
        QTemporaryDir dir;
        Backend backend(tempPaths(dir.path()));
        backend.setEngine(fakeEngine(dir.filePath("orca")));
        QCOMPARE(backend.backAction(), QString());
        QVERIFY(!backend.goBack());

        QVERIFY(write(dir.filePath("box.stl"), boxStl(20, 20, 0.4f)));
        backend.openModel(dir.filePath("box.stl"));
        QCOMPARE(backend.backAction(), QString("cancel"));
        QTRY_COMPARE(backend.model(), QString("ready"));
        QCOMPARE(backend.backAction(), QString("back"));

        // A slice that's running stops; then the back steps begin.
        backend.sliceModel();
        QCOMPARE(backend.backAction(), QString("cancel"));
        QVERIFY(backend.goBack());
        QCOMPARE(backend.slice(), QString("idle"));
        QCOMPARE(backend.model(), QString("ready"));
        backend.sliceModel();
        QTRY_COMPARE_WITH_TIMEOUT(backend.slice(), QString("ready"), 10000);

        // An upload that's under way stops, and the slice stays.
        backend.setPrinter("192.0.2.1", "01S00A", "1234");
        backend.printSliced();
        QCOMPARE(backend.send(), QString("uploading"));
        QCOMPARE(backend.backAction(), QString("cancel"));
        QVERIFY(backend.goBack());
        QCOMPARE(backend.send(), QString("idle"));
        QCOMPARE(backend.slice(), QString("ready"));

        // A failed send goes back to the slice, the slice to the model, the
        // model off the plate, and Space's putBack puts it back.
        backend.setPrinter("127.0.0.1", "01S00A", "1234");
        backend.printSliced();
        QTRY_COMPARE_WITH_TIMEOUT(backend.send(), QString("failed"), 15000);
        QVERIFY(backend.goBack());
        QCOMPARE(backend.send(), QString("idle"));
        QCOMPARE(backend.slice(), QString("ready"));
        QVERIFY(backend.goBack());
        QCOMPARE(backend.slice(), QString("idle"));
        QCOMPARE(backend.layers(), 0);
        QCOMPARE(backend.model(), QString("ready"));
        QVERIFY(backend.goBack());
        QCOMPARE(backend.model(), QString("none"));
        QCOMPARE(backend.previousModel(), QString("box"));
        QVERIFY(QFileInfo::exists(dir.filePath("box.stl")));
        QCOMPARE(backend.backAction(), QString());
        QVERIFY(!backend.goBack());
        QVERIFY(backend.putBack());
        QTRY_COMPARE(backend.model(), QString("ready"));
        QCOMPARE(backend.modelName(), QString("box"));
        QCOMPARE(backend.previousModel(), QString());
    }

    void saysWhyASliceFailed() {
        QTemporaryDir dir;
        Backend backend(tempPaths(dir.path()));
        backend.setEngine(fakeEngine(dir.filePath("orca")));
        QVERIFY(write(dir.filePath("orca/bin/FAIL"), ""));
        QVERIFY(write(dir.filePath("box.stl"), boxStl(20, 20, 2)));
        backend.openModel(dir.filePath("box.stl"));
        QTRY_COMPARE(backend.model(), QString("ready"));
        backend.sliceModel();
        QTRY_COMPARE_WITH_TIMEOUT(backend.slice(), QString("failed"), 10000);
        QCOMPARE(backend.sliceError(), QString("engine"));
        QCOMPARE(backend.sliceDetail(), QString("Nothing to be sliced"));

        backend.setEngine({});
        backend.sliceModel();
        QCOMPARE(backend.sliceError(), QString("missingEngine"));
    }

    void keepsSettingsAndSharesPrintHudsPrinter() {
        QTemporaryDir dir;
        QVERIFY(write(dir.filePath("printhud.json"), R"({"host": "10.0.0.9", "serial": "03919A", "accessCode": "1234"})"));
        {
            Backend backend(tempPaths(dir.path()));
            backend.setEngine(fakeEngine(dir.filePath("orca")));
            QCOMPARE(backend.host(), QString("10.0.0.9"));
            QVERIFY(backend.printerReady());
            backend.setQuality(0);
            backend.setInfill(40);
            backend.setPlateType(2);
            backend.setSlot(3);
            backend.setPrinter(" 10.0.0.20 ", "abc", "9999");
            // Tuning: in range it sticks, out of range or unknown it doesn't,
            // and the preset's own value is no change at all.
            backend.setTuned("wall_loops", "6");
            backend.setTuned("brim_type", "no_brim");
            backend.setTuned("top_shell_layers", "99");
            backend.setTuned("seam_position", "sideways");
            backend.setTuned("layer_height", "0.4");
            QCOMPARE(backend.tunedKeys(), (QStringList{"brim_type", "wall_loops"}));
            const QString presetSeam = backend.tuned().value("seam_position").toString();
            backend.setTuned("seam_position", presetSeam);
            QCOMPARE(backend.tunedKeys(), (QStringList{"brim_type", "wall_loops"}));
        }
        Backend again(tempPaths(dir.path()));
        again.setEngine(fakeEngine(dir.filePath("orca")));
        QCOMPARE(again.qualities()[again.quality()], QString("0.08mm Extra Fine"));
        QCOMPARE(again.infill(), 40);
        QCOMPARE(again.plateType(), 2);
        QCOMPARE(again.slot(), 3);
        QCOMPARE(again.tuned().value("wall_loops").toString(), QString("6"));
        QCOMPARE(again.tuned().value("brim_type").toString(), QString("no_brim"));
        // Setting the preset's own back clears it; reset clears the rest.
        again.setTuned("wall_loops", "2");
        QCOMPARE(again.tunedKeys(), QStringList{"brim_type"});
        QCOMPARE(again.tuned().value("wall_loops").toString(), QString("2"));
        again.resetTuned();
        QVERIFY(again.tunedKeys().isEmpty());
        QCOMPARE(again.host(), QString("10.0.0.20"));
        QCOMPARE(again.serial(), QString("ABC"));
        // The access code is a password: nobody but its owner reads the file.
        const QFile::Permissions others = QFile::ReadGroup | QFile::WriteGroup | QFile::ExeGroup | QFile::ReadOther
                                          | QFile::WriteOther | QFile::ExeOther;
        QCOMPARE(QFile::permissions(dir.filePath("config/printer.json")) & others, QFile::Permissions());
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        // Once on start, and once more when the event socket connects.
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        // Before the first pick there is no ~/.config/omarchy to watch.
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", "{\"%n clips\": {\"one\": \"%n clip\", \"other\": \"%n clips\"},\n"
            "                                                   \"%n files\": {\"one\": \"%n file\", \"other\": \"%n files\"}}"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        // An untranslated counted string falls back to English, with English rules.
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        // en.json is what translators work from: every text the sources
        // translate is in it, as itself or, when counted, as its English
        // plural forms, and nothing else is.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        // A catalog may lack a string (it shows in English meanwhile), but what
        // it has translates something in en.json, with the same placeholders,
        // and a counted string has every form its language uses.
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            // Some languages reach a form only at a million ("many" in French).
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    // A form other than "other" may say its number in words.
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void windowWalksFromModelToPrint() {
        // A temp language and theme, so the test never depends on the desktop's.
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(tempPaths(dir.path()));
        backend.setEngine({});

        Monitor monitor(dir.filePath("monitor/printer.json"));
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("monitor", &monitor);
        engine.rootContext()->setContextProperty("startOnPrinter", false);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto *view = item(window->contentItem(), "plateView");
        QVERIFY(view);

        auto *activity = item(view, "activity");
        auto *news = item(view, "news");
        QVERIFY(activity && news);
        QCOMPARE(activity->property("text").toString(), QString("No slicer"));
        QVERIFY(news->property("text").toString().contains("OrcaSlicer"));

        backend.setEngine(fakeEngine(dir.filePath("orca")));
        QCOMPARE(activity->property("text").toString(), QString("Empty plate"));
        QVERIFY(news->property("text").toString().contains(backend.inbox()));

        QVERIFY(write(dir.filePath("box.stl"), boxStl(20, 20, 0.4f)));
        backend.openModel(dir.filePath("box.stl"));
        QTRY_COMPARE(activity->property("text").toString(), QString("Ready to slice"));
        QCOMPARE(news->property("text").toString(), QString());

        // E opens the settings, which change the backend at once.
        auto *settings = view->findChild<QObject *>("settingsDialog");
        QTest::keyClick(window, 'e');
        QTRY_VERIFY(settings->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!settings->property("visible").toBool());

        // Space slices, then shows the time and the layers.
        QTest::keyClick(window, Qt::Key_Space);
        QTRY_COMPARE_WITH_TIMEOUT(activity->property("text").toString(), QString("Sliced"), 10000);
        QTRY_COMPARE(item(view, "printTime")->property("text").toString(), QString("1 h 13 min"));
        // The layers play by themselves; picking one pauses them, L plays on.
        auto *layer = item(view, "layer");
        auto *play = item(view, "playToggle");
        QCOMPARE(play->property("text").toString(), QString("Pause"));
        QTest::keyClick(window, Qt::Key_End);
        QCOMPARE(play->property("text").toString(), QString("Play"));
        QCOMPARE(layer->property("text").toString(), QString("Layer 2 of 2"));
        QTest::qWait(300);
        QCOMPARE(layer->property("text").toString(), QString("Layer 2 of 2"));
        QTest::keyClick(window, 'l');
        QCOMPARE(play->property("text").toString(), QString("Pause"));
        QTest::keyClick(window, Qt::Key_Down);
        QCOMPARE(play->property("text").toString(), QString("Play"));
        QCOMPARE(layer->property("text").toString(), QString("Layer 1 of 2"));
        QTest::keyClick(window, Qt::Key_End);
        QCOMPARE(backend.previewLayer(), 2);

        // With no printer, Space asks for one rather than printing.
        auto *printer = view->findChild<QObject *>("printerDialog");
        QTest::keyClick(window, Qt::Key_Space);
        QTRY_VERIFY(printer->property("opened").toBool());
        typeText(window, "10.0.0.5");
        QTest::keyClick(window, Qt::Key_Return);
        typeText(window, "01S00A");
        QTest::keyClick(window, Qt::Key_Return);
        typeText(window, "1234");
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!printer->property("visible").toBool());
        QCOMPARE(backend.host(), QString("10.0.0.5"));
        QCOMPARE(backend.serial(), QString("01S00A"));

        // Then Space asks before printing, and Escape leaves it unsent.
        auto *confirm = view->findChild<QObject *>("confirm");
        QTest::keyClick(window, Qt::Key_Space);
        QTRY_VERIFY(confirm->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!confirm->property("visible").toBool());
        QCOMPARE(backend.send(), QString("idle"));

        // With nothing open, Escape goes back a step at a time, and Space
        // puts the model back on the plate.
        auto *back = item(view, "cancelButton");
        QCOMPARE(back->property("text").toString(), QString("Back"));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(activity->property("text").toString(), QString("Ready to slice"));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(activity->property("text").toString(), QString("Empty plate"));
        QVERIFY(news->property("text").toString().contains("put box back"));
        QVERIFY(!back->property("visible").toBool());
        QCOMPARE(item(view, "mainButton")->property("text").toString(), QString("Put back"));
        QTest::keyClick(window, Qt::Key_Space);
        QTRY_COMPARE(activity->property("text").toString(), QString("Ready to slice"));
        QTest::keyClick(window, Qt::Key_Space);
        QTRY_COMPARE_WITH_TIMEOUT(activity->property("text").toString(), QString("Sliced"), 10000);

        // The caption reads on the accent: black on the fallback yellow.
        auto *button = item(view, "mainButton");
        QCOMPARE(button->property("contentItem").value<QQuickItem *>()->property("color").value<QColor>(),
                 theme.accentForeground());

        auto *help = view->findChild<QObject *>("help");
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        // Tab shows the printer, which asks for one when none is set, and
        // the plate's keys rest while it shows.
        auto *printerView = item(window->contentItem(), "printerView");
        QTest::keyClick(window, Qt::Key_Tab);
        QTRY_VERIFY(printerView->isVisible());
        QVERIFY(!view->isVisible());
        auto *printerSettings = printerView->findChild<QObject *>("settings");
        QTRY_VERIFY(printerSettings->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!printerSettings->property("visible").toBool());
        // That Escape only closed the settings; the next goes back to the
        // plate, which keeps its slice.
        QTest::qWait(100);
        QVERIFY(printerView->isVisible());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(view->isVisible());
        QVERIFY(!printerView->isVisible());
        QCOMPARE(backend.slice(), QString("ready"));

        // In a narrow window the model moves out from under the text: beside
        // it in a wide tile, below it in a tall one.
        auto *view3d = item(view, "view");
        auto *summary = item(view, "settingsSummary");
        window->resize(740, 460);
        QTRY_VERIFY(view3d->x() > 0);
        QVERIFY(view3d->x() >= summary->mapToScene({summary->implicitWidth(), 0}).x());
        QCOMPARE(view3d->y(), 0.0);
        window->resize(560, 760);
        QTRY_COMPARE(view3d->x(), 0.0);
        QVERIFY(view3d->y() >= summary->mapToScene({0, summary->height()}).y());
        window->resize(1100, 760);
        QTRY_COMPARE(view3d->width(), 1100.0);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(PlateTests)
#include "plate_tests.moc"
