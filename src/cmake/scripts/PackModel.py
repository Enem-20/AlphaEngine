from math import hypot, isfinite
import struct

from PackMaterial import literal


def unit(vector):
    length = hypot(*vector)
    if not length or not isfinite(length):
        raise ValueError("Invalid model normal or degenerate face")
    return tuple(value / length for value in vector)


def vector(words, width):
    if len(words) < width:
        raise ValueError("Incomplete model vertex attribute")
    values = tuple(float(value) for value in words[:width])
    if not all(abs(x) <= 3.4028234663852886e38 for x in values):
        raise ValueError("Invalid model vertex attribute")
    return values


def attribute(values, word):
    index = int(word)
    if not index or not -len(values) <= index <= len(values):
        raise ValueError("Model attribute index out of bounds")
    return values[index - 1 if index > 0 else index]


def corner(token, points, uv, normals):
    indices = token.split('/')
    if len(indices) > 3 or not indices[0]:
        raise ValueError("Invalid model face corner")
    indices.extend([''] * (3 - len(indices)))
    return (attribute(points, indices[0]),
            attribute(uv, indices[1]) if indices[1] else (0., 0.),
            attribute(normals, indices[2]) if indices[2] else None)


def triangles(face):
    if len(face) < 3:
        raise ValueError("A face requires at least three vertices")
    if len(face) == 3:
        yield face
        return
    if len(face) > 4096:
        raise ValueError("Model polygon exceeds triangulation limit")
    points = [c[0] for c in face]
    area = [sum(a[i-2]*b[i-1] - a[i-1]*b[i-2] for a, b in zip(points, points[1:] + points[:1]))
            for i in range(3)]
    axis = max(range(3), key=lambda i: abs(area[i]))
    sign = 1 if area[axis] > 0 else -1
    xy = [(p[axis-2], p[axis-1]) for p in points]

    def turn(i, j, k):
        x, y = xy[i]
        u, v = xy[j]
        a, b = xy[k]
        return sign * ((u-x)*(b-y) - (v-y)*(a-x))

    active = list(range(len(face)))
    while len(active) > 3:
        for n, i in enumerate(active):
            j, k = active[n-2], active[n-1]
            if turn(j, k, i) <= 0:
                continue
            if any(turn(j, k, p) >= 0 and turn(k, i, p) >= 0 and turn(i, j, p) >= 0
                   for p in active if p not in (i, j, k)):
                continue
            yield face[j], face[k], face[i]
            del active[n-1]
            break
        else:
            raise ValueError("Cannot triangulate model face")
    yield tuple(face[i] for i in active)


def compile_model(file):
    points, uv, normals = [], [], []
    vertices, indices = {}, []
    with file.open(encoding='utf-8-sig') as source:
        for line, raw in enumerate(source, 1):
            words = raw.partition('#')[0].split()
            if not words:
                continue
            kind, values = words[0], words[1:]
            try:
                if kind == 'v':
                    points.append(vector(values, 3))
                elif kind == 'vt':
                    uv.append(vector(values, 2))
                elif kind == 'vn':
                    normals.append(unit(vector(values, 3)))
                elif kind == 'f':
                    face = [corner(token, points, uv, normals) for token in values]
                    for tri in triangles(face):
                        a, b, c = (item[0] for item in tri)
                        u, v = [tuple(q - p for q, p in zip(point, a)) for point in (b, c)]
                        flat = unit(tuple(u[i-2]*v[i-1] - u[i-1]*v[i-2] for i in range(3)))
                        for point, texcoord, normal in tri:
                            data = struct.pack('<8f', *point, *(normal or flat), *texcoord)
                            indices.append(vertices.setdefault(data, len(vertices)))
            except ValueError as error:
                raise ValueError(f"{file.name}:{line}: {error}") from error
    if not indices:
        raise ValueError(f"{file.name}: no triangles in model")
    return (struct.pack('<4sII', b'AMO1', len(vertices), len(indices)) +
            b''.join(vertices) + struct.pack(f'<{len(indices)}I', *indices))


def model_bindings(entries, key):
    groups = {}
    for name, content, _ in entries:
        if name.endswith(b'.amodel') and isinstance(content, bytes):
            source = name[:-len(b'.amodel')]
            _, nv, ni = struct.unpack_from('<4sII', content)
            groups.setdefault(key(source), []).append((source, name, nv, ni))
    yield "template<class Visitor>"
    yield "[[nodiscard]] inline Result<Asset<Model>> resolveModel(const char* key, [[maybe_unused]] Visitor&& visit) {"
    yield "    if (key) switch (fixed_detail::hash(key)) {"
    for digest, files in sorted(groups.items()):
        yield f"    case {digest}u:"
        for source, path, nv, ni in files:
            yield f"        if (!std::strcmp(key, {literal(source)}))"
            yield f"            return visit.template operator()<{nv}, {ni}>({literal(path)});"
        yield "        break;"
    yield "    }"
    yield '    return fail("Unknown packed model");'
    yield "}"
