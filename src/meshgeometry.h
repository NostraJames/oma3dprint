#pragma once

#include <QQuick3DGeometry>
#include <QVector2D>

#include "mesh.h"

// A model's triangles for Qt Quick 3D, flat shaded, in the same space as the
// toolpath: plate x stays x, height goes up y, and plate y comes toward the
// viewer as -z, all measured from `center` on the plate.
class MeshGeometry : public QQuick3DGeometry {
    Q_OBJECT

public:
    explicit MeshGeometry(QQuick3DObject *parent = nullptr);

    void setMesh(const Mesh &mesh, const QVector2D &center);
    void clear();
};
