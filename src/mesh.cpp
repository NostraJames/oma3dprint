#include "mesh.h"

#include <QFile>
#include <QHash>
#include <QMatrix4x4>
#include <QProcess>
#include <QXmlStreamReader>
#include <cstring>
#include <functional>
#include <limits>

void Mesh::updateBounds() {
    if (corners.isEmpty()) {
        min = max = {};
        return;
    }
    const float big = std::numeric_limits<float>::max();
    QVector3D lo(big, big, big), hi(-big, -big, -big);
    for (const QVector3D &p : std::as_const(corners)) {
        lo = QVector3D(qMin(lo.x(), p.x()), qMin(lo.y(), p.y()), qMin(lo.z(), p.z()));
        hi = QVector3D(qMax(hi.x(), p.x()), qMax(hi.y(), p.y()), qMax(hi.z(), p.z()));
    }
    min = lo;
    max = hi;
}

QVector<Mesh> Mesh::splitByColor() const {
    if (colors.size() < 2 || colorOf.size() != triangleCount())
        return {*this};
    QVector<Mesh> parts(colors.size());
    for (int t = 0; t < triangleCount(); ++t) {
        Mesh &part = parts[qBound(0, colorOf[t], int(colors.size()) - 1)];
        part.corners << corners[3 * t] << corners[3 * t + 1] << corners[3 * t + 2];
    }
    for (Mesh &part : parts)
        part.updateBounds();
    return parts;
}

QByteArray toBinaryStl(const Mesh &mesh) {
    QByteArray data(80, ' ');
    data.replace(0, 10, "oma3dprint");
    const quint32 count = quint32(mesh.triangleCount());
    data.append(reinterpret_cast<const char *>(&count), sizeof count);
    data.reserve(84 + qsizetype(count) * 50);
    for (int t = 0; t < mesh.triangleCount(); ++t) {
        const QVector3D a = mesh.corners[3 * t], b = mesh.corners[3 * t + 1], c = mesh.corners[3 * t + 2];
        const QVector3D normal = QVector3D::normal(a, b, c);
        for (const QVector3D &v : {normal, a, b, c})
            for (float f : {v.x(), v.y(), v.z()})
                data.append(reinterpret_cast<const char *>(&f), sizeof f);
        data.append(2, '\0');
    }
    return data;
}

bool isModelFile(const QString &path) {
    const QString lower = path.toLower();
    if (lower.endsWith(".gcode.3mf"))
        return false;
    return lower.endsWith(".stl") || lower.endsWith(".3mf");
}

namespace {

float readFloat(const char *at) {
    float value;
    std::memcpy(&value, at, sizeof value);
    return value;
}

Mesh parseAsciiStl(const QByteArray &data) {
    Mesh mesh;
    for (const QByteArray &rawLine : data.split('\n')) {
        const QByteArray line = rawLine.trimmed();
        if (!line.startsWith("vertex"))
            continue;
        const QList<QByteArray> parts = line.simplified().split(' ');
        if (parts.size() < 4)
            return {};
        mesh.corners.append(QVector3D(parts[1].toFloat(), parts[2].toFloat(), parts[3].toFloat()));
    }
    if (mesh.corners.size() % 3 != 0)
        return {};
    mesh.updateBounds();
    return mesh;
}

// The 3MF transform "m00 m01 m02 m10 m11 m12 m20 m21 m22 m30 m31 m32": row
// vectors, so a point is multiplied from the left.
QMatrix4x4 parseTransform(const QString &text) {
    const QStringList parts = text.simplified().split(' ', Qt::SkipEmptyParts);
    if (parts.size() != 12)
        return {};
    float m[12];
    for (int i = 0; i < 12; ++i)
        m[i] = parts[i].toFloat();
    return QMatrix4x4(m[0], m[3], m[6], m[9],
                      m[1], m[4], m[7], m[10],
                      m[2], m[5], m[8], m[11],
                      0, 0, 0, 1);
}

} // namespace

Mesh parseStl(const QByteArray &data) {
    // A binary STL is an 80-byte header, a count, and 50 bytes a triangle. A
    // text one starts with "solid", but so do some binary ones, so the size
    // decides.
    if (data.size() >= 84) {
        quint32 count;
        std::memcpy(&count, data.constData() + 80, sizeof count);
        if (qint64(84) + qint64(count) * 50 == data.size()) {
            Mesh mesh;
            mesh.corners.reserve(int(count) * 3);
            for (quint32 t = 0; t < count; ++t) {
                const char *at = data.constData() + 84 + t * 50 + 12;
                for (int c = 0; c < 3; ++c, at += 12)
                    mesh.corners.append(QVector3D(readFloat(at), readFloat(at + 4), readFloat(at + 8)));
            }
            mesh.updateBounds();
            return mesh;
        }
    }
    if (data.trimmed().startsWith("solid"))
        return parseAsciiStl(data);
    return {};
}

namespace {

// "#RRGGBB" or "#RRGGBBAA" as "#rrggbb"; "" for anything else.
QString colorName(const QString &text) {
    const QString t = text.trimmed();
    if (!t.startsWith('#') || (t.size() != 7 && t.size() != 9))
        return {};
    bool ok = false;
    t.mid(1, 6).toUInt(&ok, 16);
    return ok ? t.left(7).toLower() : QString();
}

} // namespace

Mesh parse3mfModel(const QByteArray &xml) {
    struct Object {
        QVector<QVector3D> vertices;
        QVector<int> triangles;
        // Each triangle's colour, "" for none of its own.
        QStringList triangleColors;
        QString color;
        QVector<QPair<QString, QMatrix4x4>> components;
    };
    QHash<QString, Object> objects;
    QVector<QPair<QString, QMatrix4x4>> items;
    // Property groups: base materials and colour groups, by id, each a list
    // of colours by index.
    QHash<QString, QStringList> groups;
    QString group;
    float unitScale = 1;

    QXmlStreamReader reader(xml);
    QString current;
    QString objectGroup, objectIndex;
    while (!reader.atEnd()) {
        const auto token = reader.readNext();
        if (token == QXmlStreamReader::EndElement) {
            const auto name = reader.name();
            if (name == u"basematerials" || name == u"colorgroup")
                group.clear();
            continue;
        }
        if (token != QXmlStreamReader::StartElement)
            continue;
        const auto name = reader.name();
        const auto attributes = reader.attributes();
        auto colorAt = [&](const QString &pid, const QString &index) {
            const QStringList colors = groups.value(pid);
            const int i = index.isEmpty() ? 0 : index.toInt();
            return i >= 0 && i < colors.size() ? colors[i] : QString();
        };
        if (name == u"model") {
            const QString unit = attributes.value("unit").toString();
            unitScale = unit == "micron" ? 0.001f : unit == "centimeter" ? 10.0f : unit == "inch" ? 25.4f
                      : unit == "foot" ? 304.8f : unit == "meter" ? 1000.0f : 1.0f;
        } else if (name == u"basematerials" || name == u"colorgroup") {
            group = attributes.value("id").toString();
            groups.insert(group, {});
        } else if (name == u"base" && !group.isEmpty()) {
            groups[group].append(colorName(attributes.value("displaycolor").toString()));
        } else if (name == u"color" && !group.isEmpty()) {
            groups[group].append(colorName(attributes.value("color").toString()));
        } else if (name == u"object") {
            current = attributes.value("id").toString();
            objectGroup = attributes.value("pid").toString();
            objectIndex = attributes.value("pindex").toString();
            objects.insert(current, {});
            objects[current].color = colorAt(objectGroup, objectIndex);
        } else if (name == u"vertex" && !current.isEmpty()) {
            objects[current].vertices.append(QVector3D(attributes.value("x").toFloat(), attributes.value("y").toFloat(),
                                                       attributes.value("z").toFloat()));
        } else if (name == u"triangle" && !current.isEmpty()) {
            Object &object = objects[current];
            object.triangles << attributes.value("v1").toInt() << attributes.value("v2").toInt()
                             << attributes.value("v3").toInt();
            // A triangle may name its own property: pid (or the object's),
            // and p1 the index for its first corner, which colours it here.
            QString color;
            if (attributes.hasAttribute("p1"))
                color = colorAt(attributes.hasAttribute("pid") ? attributes.value("pid").toString() : objectGroup,
                                attributes.value("p1").toString());
            object.triangleColors << color;
        } else if (name == u"component" && !current.isEmpty()) {
            objects[current].components.append(
                {attributes.value("objectid").toString(), parseTransform(attributes.value("transform").toString())});
        } else if (name == u"item") {
            items.append({attributes.value("objectid").toString(), parseTransform(attributes.value("transform").toString())});
        }
    }
    if (reader.hasError())
        return {};

    Mesh mesh;
    QStringList triangleColors;
    // Components can nest; the depth limit stops a file that refers to itself.
    // A part with no colour of its own takes the colour of what it is part of.
    std::function<void(const QString &, const QMatrix4x4 &, const QString &, int)> add =
        [&](const QString &id, const QMatrix4x4 &transform, const QString &inherited, int depth) {
        if (depth > 16 || !objects.contains(id))
            return;
        const Object &object = objects[id];
        const QString color = object.color.isEmpty() ? inherited : object.color;
        for (int i = 0; i + 2 < object.triangles.size(); i += 3) {
            for (int c = 0; c < 3; ++c) {
                const int v = object.triangles[i + c];
                if (v < 0 || v >= object.vertices.size())
                    return;
                mesh.corners.append(transform.map(object.vertices[v]) * unitScale);
            }
            const QString own = object.triangleColors.value(i / 3);
            triangleColors << (own.isEmpty() ? color : own);
        }
        for (const auto &component : object.components)
            add(component.first, transform * component.second, color, depth + 1);
    };
    for (const auto &item : std::as_const(items))
        add(item.first, item.second, QString(), 0);
    mesh.updateBounds();

    // Colours in the order first used; parts with none count as grey.
    for (const QString &color : std::as_const(triangleColors)) {
        const QString c = color.isEmpty() ? QStringLiteral("#9a9a9a") : color;
        int index = int(mesh.colors.indexOf(c));
        if (index < 0) {
            index = int(mesh.colors.size());
            mesh.colors << c;
        }
        mesh.colorOf << index;
    }
    if (mesh.colors.size() < 2) {
        mesh.colors.clear();
        mesh.colorOf.clear();
    }
    return mesh;
}

Mesh loadMesh(const QString &path, MeshError *error) {
    *error = MeshError::None;
    if (path.endsWith(".3mf", Qt::CaseInsensitive)) {
        QProcess bsdtar;
        bsdtar.start("bsdtar", {"-xOf", path, "3D/3dmodel.model"});
        if (!bsdtar.waitForStarted()) {
            *error = MeshError::MissingTool;
            return {};
        }
        bsdtar.waitForFinished(60000);
        const QByteArray xml = bsdtar.readAllStandardOutput();
        if (bsdtar.exitCode() != 0 || xml.isEmpty()) {
            *error = QFile::exists(path) ? MeshError::NotAModel : MeshError::Unreadable;
            return {};
        }
        Mesh mesh = parse3mfModel(xml);
        if (mesh.isEmpty())
            *error = MeshError::Empty;
        return mesh;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = MeshError::Unreadable;
        return {};
    }
    const QByteArray data = file.readAll();
    Mesh mesh = parseStl(data);
    if (mesh.isEmpty())
        *error = data.isEmpty() ? MeshError::Empty : MeshError::NotAModel;
    return mesh;
}
