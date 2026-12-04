#pragma once

#include <QString>
#include <QStringList>
#include <QVector>
#include <QVector3D>

// A model to print, as plain triangles in millimetres: x and y across the
// plate, z up, the way STL and 3MF files store them.
struct Mesh {
    // Three corners per triangle.
    QVector<QVector3D> corners;
    QVector3D min, max;
    // For a model of more than one colour: the colours ("#rrggbb", in the
    // order the file first uses them) and each triangle's index into them.
    // Both empty for a model of one colour.
    QStringList colors;
    QVector<int> colorOf;

    bool isEmpty() const { return corners.isEmpty(); }
    int triangleCount() const { return int(corners.size() / 3); }
    QVector3D size() const { return max - min; }
    void updateBounds();
    // One mesh per colour, in the order of `colors`; just this one when it
    // has a single colour.
    QVector<Mesh> splitByColor() const;
};

// Why a model couldn't be read, for the window to say.
enum class MeshError { None, Unreadable, NotAModel, Empty, MissingTool };

// Reads an STL (binary or text) or a 3MF. A 3MF is unpacked with bsdtar, the
// same tool Print HUD reads sliced files with. Blocks: run it off the GUI
// thread.
Mesh loadMesh(const QString &path, MeshError *error);

// Parses STL bytes, either kind.
Mesh parseStl(const QByteArray &data);
// Parses a 3MF's 3D/3dmodel.model: every build item, with its transform and
// the components it is made of, and the colour of each part, from the 3MF
// core's base materials or the materials extension's colour groups.
Mesh parse3mfModel(const QByteArray &xml);

// A binary STL of the mesh, for handing parts to the slicer.
QByteArray toBinaryStl(const Mesh &mesh);

// Whether a file is a model Plate can load, not a sliced job.
bool isModelFile(const QString &path);
