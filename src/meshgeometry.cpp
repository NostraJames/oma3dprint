#include "meshgeometry.h"

namespace {

constexpr int floatsPerVertex = 6; // x, y, z, then the normal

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
        for (const QVector3D &p : {a, b, c}) {
            *out++ = p.x();
            *out++ = p.y();
            *out++ = p.z();
            *out++ = normal.x();
            *out++ = normal.y();
            *out++ = normal.z();
        }
    }
    setVertexData(data);
    setBounds(place(QVector3D(mesh.min.x(), mesh.max.y(), mesh.min.z())),
              place(QVector3D(mesh.max.x(), mesh.min.y(), mesh.max.z())));
    update();
}
