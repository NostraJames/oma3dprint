#include "meshgeometry.h"

#include <QColor>

namespace {

constexpr int floatsPerVertex = 10; // x, y, z, the normal, then the colour

} // namespace

MeshGeometry::MeshGeometry(QQuick3DObject *parent) : QQuick3DGeometry(parent) {
    clear();
}

void MeshGeometry::clear() {
    QQuick3DGeometry::clear();
    setStride(floatsPerVertex * sizeof(float));
    setPrimitiveType(PrimitiveType::Triangles);
    addAttribute(Attribute::PositionSemantic, 0, Attribute::F32Type);
    addAttribute(Attribute::NormalSemantic, 3 * sizeof(float), Attribute::F32Type);
    addAttribute(Attribute::ColorSemantic, 6 * sizeof(float), Attribute::F32Type);
    setVertexData({});
    update();
}

void MeshGeometry::setMesh(const Mesh &mesh, const QVector2D &center) {
    clear();
    if (mesh.isEmpty())
        return;
    auto place = [&](const QVector3D &p) { return QVector3D(p.x() - center.x(), p.z(), -(p.y() - center.y())); };

    QByteArray data;
    data.resize(qsizetype(mesh.corners.size()) * floatsPerVertex * sizeof(float));
    auto *out = reinterpret_cast<float *>(data.data());
    for (int t = 0; t < mesh.triangleCount(); ++t) {
        const QVector3D a = place(mesh.corners[3 * t]), b = place(mesh.corners[3 * t + 1]),
                        c = place(mesh.corners[3 * t + 2]);
        const QVector3D normal = QVector3D::normal(a, b, c);
        // White for a model of one colour, which the material colours.
        QColor color = mesh.colors.isEmpty() ? QColor(Qt::white) : QColor(mesh.colors.value(mesh.colorOf.value(t)));
        // Black plastic on a dark plate would vanish: very dark colours are
        // lifted a little, for the preview only.
        if (color.lightnessF() < 0.34)
            color = QColor::fromHslF(color.hslHueF() < 0 ? 0 : color.hslHueF(), color.hslSaturationF(), 0.34);
        // Passed as the file gives them: Qt Quick 3D's own colours are sRGB too.
        const float rgb[3] = {float(color.redF()), float(color.greenF()), float(color.blueF())};
        for (const QVector3D &p : {a, b, c}) {
            *out++ = p.x();
            *out++ = p.y();
            *out++ = p.z();
            *out++ = normal.x();
            *out++ = normal.y();
            *out++ = normal.z();
            *out++ = rgb[0];
            *out++ = rgb[1];
            *out++ = rgb[2];
            *out++ = 1;
        }
    }
    setVertexData(data);
    setBounds(place(QVector3D(mesh.min.x(), mesh.max.y(), mesh.min.z())),
              place(QVector3D(mesh.max.x(), mesh.min.y(), mesh.max.z())));
    update();
}
