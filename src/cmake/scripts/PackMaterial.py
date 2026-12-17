import json
import math
import re
import struct
import zlib


def color(value):
    if not isinstance(value, str) or not re.fullmatch("#[0-9a-fA-F]{6}", value):
        raise ValueError(f"Expected #RRGGBB, got {value!r}")
    return int(value[1:], 16)


def rgba(value):
    if value is None:
        return bytes(4)
    if not isinstance(value, str) or not re.fullmatch("#[0-9a-fA-F]{6}(?:[0-9a-fA-F]{2})?", value):
        raise ValueError(f"Expected #RRGGBB or #RRGGBBAA, got {value!r}")
    return bytes.fromhex(value[1:] + ("ff" if len(value) == 7 else ""))


def unique(pairs):
    result = {}
    for name, value in pairs:
        if name in result:
            raise ValueError(f"Duplicate material property {name}")
        result[name] = value
    return result


def compile_material(data: bytes, *, ps1=False) -> bytes:
    material = json.loads(data, object_pairs_hook=unique)
    if not isinstance(material, dict) or material.keys() - {"pixels", "palette", "tint", "colors"}:
        raise ValueError("Expected pixels, palette and optional tint and colors")
    rows = material.get("pixels")
    if not isinstance(rows, list) or not 1 <= len(rows) <= 256 or not isinstance(rows[0], str):
        raise ValueError("Expected 1 to 256 rows of pixels")
    width = len(rows[0])
    if not 1 <= width <= 256 or any(not isinstance(row, str) or len(row) != width for row in rows):
        raise ValueError("Expected equal row widths of 1 to 256 pixels")
    palette = material.get("palette")
    if not isinstance(palette, dict) or any(len(c) != 1 for c in palette):
        raise ValueError("Expected single-character palette keys")
    pixels = {key: rgba(value) for key, value in palette.items()}
    colors = material.get("colors", [])
    if not isinstance(colors, list):
        raise ValueError("Expected an array of colors")
    try:
        image = [pixels[key] for row in rows for key in row]
    except KeyError as error:
        raise ValueError(f"Missing palette color {error.args[0]!r}") from error
    return encode_texture(width, len(rows), image, color(material.get("tint", "#ffffff")), colors, ps1=ps1)


def encode_texture(width, height, image, tint=0xffffff, colors=(), *, ps1=False):
    body = bytearray()
    for value in colors:
        body.extend(struct.pack("<I", color(value)))
    if ps1:
        image = [bytes((r & 248, g & 248, b & 248, 255)) if a >= 128 else bytes(4)
                 for r, g, b, a in image]
    table = {pixel: i for i, pixel in enumerate(dict.fromkeys(image))}
    if ps1 and (len(table) > 256 or 2 + len(table) * 4 >= len(image)):
        for r, g, b, a in image:
            pixel = (0x8000 | (r >> 3) | (g << 2) | (b << 7)) if a else 0
            body.extend(struct.pack("<H", pixel))
        return struct.pack("<4sHHIII", b"AMT1", width, height, zlib.crc32(body) or 1,
                           tint, len(colors)) + body
    if len(table) <= 256:
        body.extend(struct.pack("<H", len(table)))
        body.extend(b"".join(table))
        body.extend(table[pixel] for pixel in image)
    else:
        body.extend(struct.pack("<H", 0))
        body.extend(b"".join(image))
    return struct.pack("<4sHHIII", b"AMT2", width, height, zlib.crc32(body) or 1,
                       tint, len(colors)) + body


def compile_png(file, *, ps1=False):
    try:
        from PIL import Image
    except ImportError as error:
        raise ValueError("Install Pillow for Python to pack PNG textures") from error
    try:
        with Image.open(file, formats=["PNG"]) as image:
            image = image.convert("RGBA")
            image.thumbnail((256, 256), getattr(Image, "Resampling", Image).LANCZOS)
            pixels = [pixel for pixel, in struct.iter_unpack("4s", image.tobytes())]
            return encode_texture(image.width, image.height, pixels, ps1=ps1)
    except (OSError, Image.DecompressionBombError) as error:
        raise ValueError(f"Invalid PNG texture: {error}") from error


def literal(value):
    if isinstance(value, str):
        value = value.encode()
    return '"' + "".join(f"\\x{byte:02x}" for byte in value) + '"'


def number(value):
    if type(value) not in (int, float) or abs(value) > 3.4028234663852886e38 or not math.isfinite(value):
        raise ValueError("Expected a finite float")
    return struct.unpack("<f", struct.pack("<f", value))[0]


def text(value, empty=False):
    if not isinstance(value, str) or "\0" in value or (not value and not empty):
        raise ValueError("Invalid material string")
    return value


def asset_path(value, empty=False):
    path = text(value, empty).replace("\\", "/")
    if path.startswith("/") or ":" in path or ".." in path.split("/"):
        raise ValueError("Expected a relative asset path")
    normalized = "/".join(part for part in path.split("/") if part not in ("", "."))
    if path and not normalized:
        raise ValueError("Missing asset filename")
    return normalized


def names(values, empty=False):
    if not isinstance(values, list) or (not values and not empty):
        raise ValueError("Expected a list of names")
    result = [text(value) for value in values]
    if len(set(result)) != len(result):
        raise ValueError("Duplicate material name")
    return result


def fields(value, allowed):
    if not isinstance(value, dict):
        raise ValueError("Expected a material object")
    unknown = value.keys() - set(allowed)
    if unknown:
        raise ValueError(f"Unknown material property {min(unknown)}")


def choice(value, choices):
    if text(value) not in choices:
        raise ValueError(f"Invalid material option {value}")
    return value


def raster(target, state):
    compare = ("auto", "never", "less", "equal", "lessEqual", "greater", "notEqual", "greaterEqual", "always", "off")
    ops = ("keep", "zero", "replace", "increment", "decrement", "invert", "incrementWrap", "decrementWrap")
    enums = {"cull": ("none", "front", "back"), "depth": compare, "stencil": compare,
             "fail": ops, "depthFail": ops, "pass": ops}
    flags = ("clockwise", "wireframe", "depthWrite")
    fields(state, (*enums, *flags, "reference", "readMask", "writeMask", "colorMask"))
    yield f"{target}.state.emplace();"
    for key, value in state.items():
        member = f"{target}.state->{key}"
        if key in enums:
            option = choice(value, enums[key])
            value = f"decltype({member})::{option[0].upper()}{option[1:]}"
        elif key in flags:
            if type(value) is not bool:
                raise ValueError(f"Expected a boolean for {key}")
            value = str(value).lower()
        elif type(value) is not int or not 0 <= value <= (15 if key == "colorMask" else 255):
            raise ValueError(f"Invalid material {key}")
        yield f"{member} = {value};"


def program(target, material):
    if "shader" in material:
        yield f'{target}.shader = {literal(asset_path(material["shader"]))};'
    if "component" in material or "components" in material:
        if "component" in material and "components" in material:
            raise ValueError("Choose either component or components")
        if "shader" not in material and "variants" not in material:
            raise ValueError("Material components require a shader")
        for name in names(material.get("components", [material.get("component")])):
            yield f"{target}.components.push_back({literal(name)});"
    if "state" in material:
        yield from raster(target, material["state"])


def parameters(values):
    if not isinstance(values, dict):
        raise ValueError("Expected an object of material parameters")
    for name, value in values.items():
        if not re.fullmatch("[A-Za-z_][A-Za-z_0-9]*", name):
            raise ValueError(f"Invalid material parameter name {name!r}")
        key = literal(name)
        if isinstance(value, bool):
            yield f"setBool({key}, {str(value).lower()})"
        elif isinstance(value, int):
            if not -(1 << 31) <= value < (1 << 31):
                raise ValueError("Material integer out of range")
            yield f"setInt({key}, {value})"
        elif isinstance(value, float):
            yield f"setFloat({key}, {number(value)}f)"
        elif isinstance(value, str):
            yield f"setTexture({key}, {literal(asset_path(value))})"
        elif isinstance(value, list) and value and isinstance(value[0], list):
            width = len(value[0])
            for i, row in enumerate(value):
                if not isinstance(row, list) or not 1 <= width == len(row) <= 4:
                    raise ValueError("Inconsistent material row width")
                args = ", ".join(f"{number(v)}f" for v in row)
                yield f"setRow({key}, {i}, {args})"
        elif isinstance(value, list) and 2 <= len(value) <= 4:
            args = ", ".join(f"{number(v)}f" for v in value)
            yield f"setVec{len(value)}({key}, {args})"
        else:
            raise ValueError(f"Invalid parameter {name}")


def describe_material(data, bindings=None):
    material = json.loads(data, object_pairs_hook=unique)
    common = ("component", "components", "shader", "state")
    floats = ("r", "g", "b", "a", "offsetU", "offsetV", "scaleU", "scaleV")
    fields(material, (*common, *floats, "texture", "blend", "filter", "parameters", "variants"))
    texture = asset_path(material.get("texture", ""), empty=True)
    blend = choice(material.get("blend", "alpha"), ("alpha", "additive", "opaque", "premultiplied", "multiply", "screen"))
    filtering = choice(material.get("filter", "linear"), ("linear", "nearest"))
    lines = [f'm.blend = "{blend}";', f'm.filter = "{filtering}";']
    if texture:
        lines.append(f"m.texture = {literal(texture)};")
    for key in floats:
        if key not in material:
            continue
        val = number(material[key])
        if len(key) == 1 and not 0 <= material[key] <= 1:
            raise ValueError(f"Invalid material color channel {key}")
        lines.append(f"m.{key} = {val}f;")
    for axis in "UV":
        number(number(material.get("offset" + axis, 0)) + number(material.get("scale" + axis, 1)))
    lines.extend(program("m", material))
    if "variants" in material:
        variants = material["variants"]
        if not isinstance(variants, list) or not variants:
            raise ValueError("Expected a nonempty list of variants")
        for variant in variants:
            fields(variant, (*common, "requires"))
            if "shader" not in variant:
                raise ValueError("A material variant requires a shader")
            features = names(variant.get("requires", []), empty=True)
            allowed = {"vulkan", "opengl", "compute", "geometry", "tessellation", "wireframe", "stencil"}
            if set(features) - allowed or {"opengl", "vulkan"} <= set(features):
                raise ValueError("Invalid material feature requirements")
            lines.append("{ std::remove_reference_t<decltype(m.variants[0])> v{};")
            lines.extend(program("v", variant))
            lines.extend(f"v.features.push_back({literal(feature)});" for feature in features)
            lines.append("m.variants.push_back(v); }")
    for call in parameters(material.get("parameters", {})):
        lines.append(f"if (auto status = m.{call}; !status) return fail(status.error());")
    if bindings is not None and ("components" in material or "component" in material):
        bindings.extend(names(material.get("components", [material.get("component")])))
    return texture, lines
