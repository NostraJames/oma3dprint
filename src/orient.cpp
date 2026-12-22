#include "orient.h"

#include <QHash>
#include <QQuaternion>
#include <algorithm>
#include <cmath>

namespace {

struct Face {
    QVector3D normal;
    float area;
};

// How much worse a way of standing the model is, lower being better.
// `down` is the direction that points at the plate.
float cost(const Mesh &mesh, const QVector<Face> &faces, const QVector3D &down, float totalArea, float extent) {
    const QVector3D up = -down;
    float low = 1e30f, high = -1e30f;
    for (const QVector3D &corner : mesh.corners) {
        const float h = QVector3D::dotProduct(corner, up);
        low = std::min(low, h);
        high = std::max(high, h);
    }
    // A face counts as the base if it points down within a couple of degrees
    // and is within a fifth of a millimetre of the lowest point.
    constexpr float baseDot = 0.999f, overhangDot = 0.7071f, baseDepth = 0.2f;
    float base = 0, overhang = 0;
    for (int t = 0; t < faces.size(); ++t) {
        const float facing = QVector3D::dotProduct(faces[t].normal, down);
        if (facing < overhangDot)
            continue;
        const float lowest = std::min({QVector3D::dotProduct(mesh.corners[3 * t], up),
                                       QVector3D::dotProduct(mesh.corners[3 * t + 1], up),
                                       QVector3D::dotProduct(mesh.corners[3 * t + 2], up)});
        const float highest = std::max({QVector3D::dotProduct(mesh.corners[3 * t], up),
                                        QVector3D::dotProduct(mesh.corners[3 * t + 1], up),
                                        QVector3D::dotProduct(mesh.corners[3 * t + 2], up)});
        if (facing >= baseDot && highest - low < baseDepth)
            base += faces[t].area;
        else if (lowest - low >= baseDepth || facing < baseDot)
            overhang += faces[t].area;
    }
    return overhang / totalArea + 0.25f * (high - low) / extent - 0.5f * base / totalArea;
}

} // namespace

Mesh orientForPrinting(const Mesh &mesh) {
    if (mesh.isEmpty())
        return mesh;
    QVector<Face> faces;
    faces.reserve(mesh.triangleCount());
    float totalArea = 0;
    // Triangle normals grouped to 0.05 of a unit, so a curved face doesn't
    // offer a thousand candidates; each group's area ranks it.
    QHash<quint64, QPair<QVector3D, float>> groups;
    for (int t = 0; t < mesh.triangleCount(); ++t) {
        const QVector3D a = mesh.corners[3 * t], b = mesh.corners[3 * t + 1], c = mesh.corners[3 * t + 2];
        const QVector3D cross = QVector3D::crossProduct(b - a, c - a);
        const float area = cross.length() / 2;
        if (area <= 1e-9f) {
            faces.append({QVector3D(), 0});
            continue;
        }
        const QVector3D normal = cross.normalized();
        faces.append({normal, area});
        totalArea += area;
        const auto q = [](float v) { return quint64(int(std::lround(v * 20)) + 32); };
        auto &group = groups[q(normal.x()) | q(normal.y()) << 8 | q(normal.z()) << 16];
        group.first += normal * area;
        group.second += area;
    }
    if (totalArea <= 0)
        return mesh;

    QVector<QPair<QVector3D, float>> ranked;
    for (const auto &group : groups)
        ranked.append({group.first.normalized(), group.second});
    std::sort(ranked.begin(), ranked.end(), [](const auto &l, const auto &r) { return l.second > r.second; });
    QVector<QVector3D> candidates{{0, 0, -1}, {0, 0, 1}, {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}};
    for (int i = 0; i < std::min<int>(48, ranked.size()); ++i)
        candidates.append(ranked[i].first);

    const QVector3D size = mesh.size();
    const float extent = std::max({size.x(), size.y(), size.z(), 1e-3f});
    QVector3D best(0, 0, -1);
    float bestCost = 1e30f;
    for (const QVector3D &down : candidates) {
        const float c = cost(mesh, faces, down, totalArea, extent);
        // Ties go to the first, so a model already standing well stays put.
        if (c < bestCost - 1e-4f) {
            bestCost = c;
            best = down;
        }
    }

    Mesh turned = mesh;
    const QQuaternion turn = QQuaternion::rotationTo(best, QVector3D(0, 0, -1));
    for (QVector3D &corner : turned.corners)
        corner = turn.rotatedVector(corner);
    turned.updateBounds();
    return turned;
}
