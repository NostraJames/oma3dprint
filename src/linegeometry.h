#pragma once

#include <QQuick3DGeometry>
#include <QVector2D>

#include "toolpath.h"

// Lines for Qt Quick 3D, built in C++: the toolpath of the print, or the grid
// under it. Each vertex carries a color whose red channel says whether its
// segment is outer wall, which the toolpath shader reads.
class LineGeometry : public QQuick3DGeometry {
    Q_OBJECT

public:
    explicit LineGeometry(QQuick3DObject *parent = nullptr);

    // The toolpath, moved so `center` on the plate sits on the origin and
    // turned so its height runs up Quick 3D's y axis.
    void setToolpath(const Toolpath &path, const QVector2D &center);
    // A square grid on the floor, `size` across with a line every `step`.
    void setGrid(float size, float step);
    void clear();
};
