from pathlib import Path
import os
import re
import struct
import sys
import tempfile
import zlib

from PackModel import compile_model, model_bindings
from PackMaterial import compile_material, compile_png, describe_material, literal


def key(name):
    value = 2166136261
    for byte in name:
        value = ((value ^ byte) * 16777619) & 0xffffffff
    return value


def assets(root, *, ps1=False):
    if "\0" in str(root):
        raise ValueError("Invalid asset directory")
    if not root.exists():
        return
    if root.is_symlink() or not root.is_dir():
        raise ValueError(f"Invalid asset directory {root}")
    for file in root.rglob("*"):
        path = file.relative_to(root)
        if path.parts[0] in {"desktop", "shaders"} or any(s.startswith(".") for s in path.parts):
            continue
        if path.name == "graphics.json" or path.suffix.lower() in {".shade", ".slang", ".slangh", ".ashader", ".spv"}:
            continue
        if file.is_symlink():
            raise ValueError(f"Symlinked asset {path}")
        if file.is_dir():
            continue
        name = path.as_posix()
        if not file.is_file() or ":" in name or "\\" in name:
            raise ValueError(f"Unsupported asset path {name}")
        if path.suffix.lower() == ".obj":
            content = compile_model(file)
            yield name.encode(), file, file.stat().st_size
            yield (name + ".amodel").encode(), content, len(content)
        elif name.endswith(".material.json") or path.suffix.lower() == ".png":
            png = path.suffix.lower() == ".png"
            if png:
                yield name.encode(), file, file.stat().st_size
            else:
                name = name[:-len(".material.json")]
            name += ".amaterial"
            if (root / name).is_dir():
                raise ValueError(f"Asset is also a directory: {name}")
            try:
                content = compile_png(file, ps1=ps1) if png else compile_material(file.read_bytes(), ps1=ps1)
            except ValueError as error:
                raise ValueError(f"{path}: {error}") from error
            yield name.encode(), content, len(content)
        else:
            yield name.encode(), file, file.stat().st_size


def material_bindings(entries, output):
    lines = ["#pragma once", "#include <Alpha/Engine/GameMaterial.hpp>", "#include <Alpha/Engine/FixedArchive.hpp>",
             "#include <cstring>", "#include <type_traits>", "namespace Alpha::Engine::GameMaterials {"]
    used = set()
    keys = {}
    textures = {}
    resolved = {}
    png_sources = {name for name, _, _ in entries if name.lower().endswith(b".png")}
    descriptions = []
    materials = []
    catalog = []
    for name, content, size in entries:
        if name.lower().endswith(b".mat"):
            try:
                components = []
                texture, fields = describe_material(content.read_bytes(), components)
                if components:
                    catalog.append((name, components))
            except ValueError as error:
                raise ValueError(f"{name.decode()}: {error}") from error
            materials.append((name, texture.encode(), fields))
            continue
        if not name.endswith(b".amaterial"):
            continue
        base = name[:-len(b".amaterial")]
        if isinstance(content, bytes):
            source = base if base in png_sources else base + b".material.json"
            header = content[:20]
        else:
            source = name
            with content.open("rb") as file:
                header = file.read(20)
        if len(header) != 20:
            raise ValueError(f"Invalid material header: {name.decode()}")
        magic, width, height, _, _, colors = struct.unpack("<4sHHIII", header)
        if magic not in (b"AMT1", b"AMT2") or not 1 <= width <= 256 or not 1 <= height <= 256 or colors > (size - 20) // 4:
            raise ValueError(f"Invalid material header: {name.decode()}")
        path = base.decode()
        if path.startswith("materials/"):
            path = path[len("materials/"):]
        symbol = re.sub("[^A-Za-z0-9]+", "_", path).strip("_")
        if not symbol or not symbol[0].isalpha():
            symbol = "asset_" + symbol
        if symbol in used:
            raise ValueError(f"Material identifier collision: {symbol}")
        used.add(symbol)
        ns = symbol + "Material"
        lines.extend([f"namespace {ns} {{",
                      f"using Type = GameMaterial<{width * height}, {colors}>;",
                      f"inline constexpr char path[] = {literal(name)};",
                      f"inline constexpr char source[] = {literal(source)};",
                      "inline Result<Type*> get(auto& resources) { return resources.template load<Type>(path); }",
                      "inline Result<Type*> load(auto& resources, GameAssets& assets) {",
                      "    return resources.template load<Type>(assets, path);",
                      "}", "}"])
        texture = "key" if source in png_sources else f"{ns}::path"
        descriptions.append([f"m.texture = {texture};"])
        resolved[ns] = [len(descriptions)]
        for alias in (source, name):
            textures[alias] = ns
            keys[alias] = len(descriptions)

    count = len(descriptions)
    for name, texture, fields in materials:
        descriptions.append(fields)
        keys[name] = len(descriptions)
        if texture in textures:
            resolved[textures[texture]].append(len(descriptions))
        elif texture.lower().endswith((b".png", b".material.json", b".amaterial")):
            raise ValueError(f"{name.decode()}: missing packed texture {texture.decode()}")

    sources = {}
    for alias, index in sorted(keys.items()):
        sources.setdefault(key(alias), []).append((alias, index))
    lines.extend(["template<class Has> inline Result<const char*> match([[maybe_unused]] Has&& has) {",
                  "    const char* result = nullptr;"])
    for size in sorted({len(names) for _, names in catalog}, reverse=True):
        for path, names in catalog:
            if len(names) != size:
                continue
            condition = " && ".join(f"has({literal(n)})" for n in names)
            lines.extend([f"    if ({condition}) {{",
                          '        if (result) return fail("Ambiguous materials, set Material.source explicitly");',
                          f"        result = {literal(path)};", "    }"])
        lines.append("    if (result) return result;")
    lines.extend(["    return result;", "}"])
    lines.extend([f"inline constexpr unsigned count = {len(descriptions)};",
                  "inline unsigned index(const char* name) {",
                  "    if (!name) return 0;",
                  "    switch (fixed_detail::hash(name)) {"])
    for hash_value, matches in sorted(sources.items()):
        lines.append(f"    case {hash_value}u:")
        for alias, index in matches:
            lines.append(f"        if (!std::strcmp(name, {literal(alias)})) return {index};")
        lines.append("        break;")
    lines.extend(["    }", "    return 0;", "}",
                  "inline bool contains(const char* key) { return index(key) != 0; }",
                  "inline bool isTexture(const char* key) {",
                  "    const auto id = index(key);",
                  f"    return id && id <= {count};", "}",
                  "template<class T> [[nodiscard]] Result<T> describe(const char* key) {",
                  "    T m{};",
                  "    switch (index(key)) {"])
    for i, fields in enumerate(descriptions, 1):
        lines.append(f"    case {i}:")
        lines.extend("        " + field for field in fields)
        lines.append("        break;")
    lines.extend(['    default: return fail("Unknown material source");', "    }",
                  "    if constexpr (requires { m.valid(); })",
                  '        if (!m.valid()) return fail("Invalid material or storage exceeded");',
                  "    return m;", "}",
                  "template<class Visitor>",
                  "[[nodiscard]] inline Status resolve(const char* name, [[maybe_unused]] Visitor&& visitor) {",
                  "    switch (index(name)) {"])
    for ns, indices in resolved.items():
        lines.extend(f"    case {i}:" for i in indices)
        lines.append(f"        return visitor.template operator()<{ns}::Type>({ns}::path);")
    lines.extend(["    }", '    return fail("Unknown material texture");', "}"])
    lines.extend(model_bindings(entries, key))
    lines.append("}")
    data = ("\n".join(lines) + "\n").encode()
    output.parent.mkdir(parents=True, exist_ok=True)
    if not output.exists() or output.read_bytes() != data:
        output.write_bytes(data)


def pack(root, dest, bindings=None, *, ps1=False, keep_sources=True):
    catalog = sorted(assets(root, ps1=ps1), key=lambda entry: (key(entry[0]), entry[0]))
    entries = catalog if keep_sources else [
        entry for entry in catalog if not entry[0].lower().endswith((b".obj", b".png"))
    ]
    start = 16 + len(entries) * 24
    payload = (start + sum(len(name) for name, _, _ in entries) + 3) & ~3
    size = payload + sum((length + 3) & ~3 for _, _, length in entries)
    if size > 0x7fffffff // 2048 * 2044:
        raise ValueError("Game archive exceeds supported size")
    index = bytearray(struct.pack("<4sIII", b"APK2", size, len(entries), payload))
    names = {name for name, _, _ in entries}
    previous = None
    for name, _, length in entries:
        if b"\0" in name:
            raise ValueError("NUL in asset path")
        if name == previous:
            raise ValueError(f"Duplicate asset {name.decode()}")
        parent = name.rpartition(b"/")[0]
        while parent:
            if parent in names:
                raise ValueError(f"Asset is also a directory: {parent.decode()}")
            parent = parent.rpartition(b"/")[0]
        index += struct.pack("<5I", key(name), start, len(name), payload, length)
        previous = name
        start += len(name)
        payload += (length + 3) & ~3
    for ordinal in sorted(range(len(entries)), key=lambda i: entries[i][0]):
        index += struct.pack("<I", ordinal)
    for name, _, _ in entries:
        index += name
    index += bytes(-len(index) % 4)

    dest.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=dest.parent) as scratch:
        temp = Path(scratch) / "assets"
        with temp.open("wb") as output:
            pending = bytearray()

            def emit(data):
                pending.extend(data)
                offset = 0
                while len(pending) - offset >= 2044:
                    block = pending[offset:offset + 2044]
                    output.write(block)
                    output.write(struct.pack("<I", zlib.crc32(block)))
                    offset += 2044
                del pending[:offset]

            emit(index)
            for _, source, length in entries:
                if isinstance(source, bytes):
                    emit(source)
                else:
                    with source.open("rb") as file:
                        while chunk := file.read(65536):
                            emit(chunk)
                        if file.tell() != length:
                            raise ValueError(f"Asset changed during packing: {source}")
                emit(bytes(-length % 4))
            if pending:
                emit(bytes(2044 - len(pending)))
        if bindings is not None:
            material_bindings(catalog, bindings)
        os.replace(temp, dest)


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser()
    parser.add_argument("root", type=Path)
    parser.add_argument("dest", type=Path)
    parser.add_argument("bindings", type=Path, nargs="?")
    parser.add_argument("--ps1", action="store_true")
    parser.add_argument("--omit-sources", action="store_false", dest="keep_sources")
    try:
        pack(**vars(parser.parse_args()))
    except (ValueError, OSError) as error:
        sys.exit(str(error))
