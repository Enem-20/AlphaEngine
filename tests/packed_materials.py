from pathlib import Path
import json
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

root = Path(__file__).resolve().parents[1]
packer = root / "src/cmake/scripts/PackAssets.py"
original = root / "src/examples/AlphaDemo/assets/materials"


def unpack(archive):
    raw = archive.read_bytes()
    logical = bytearray()
    for offset in range(0, len(raw), 2048):
        block = raw[offset:offset + 2044]
        assert zlib.crc32(block) == struct.unpack_from("<I", raw, offset + 2044)[0]
        logical.extend(block)
    magic, _, count, _ = struct.unpack_from("<4sIII", logical)
    assert magic == b"APK2"
    assets = {}
    for i in range(count):
        _, name, length, start, size = struct.unpack_from("<5I", logical, 16 + i * 20)
        assets[logical[name:name + length].decode()] = logical[start:start + size]
    return assets


def decode(image):
    magic, width, height, checksum, tint, colors, entries = struct.unpack_from("<4sHHIIIH", image)
    assert magic == b"AMT2" and checksum == (zlib.crc32(image[20:]) or 1)
    assert tint == 0xffffff and colors == 0
    pixels = image[22:]
    if entries:
        palette = [pixels[i:i+4] for i in range(0, entries * 4, 4)]
        pixels = b"".join(palette[i] for i in pixels[entries * 4:])
    assert len(pixels) == width * height * 4
    return width, height, pixels


with tempfile.TemporaryDirectory(prefix="packed-materials-", dir=Path.cwd()) as tmp:
    work = Path(tmp)
    assets = work / "assets"
    shutil.copytree(root / "tests/scene_materials", assets)
    archive = work / "test.pak"
    header = work / "GameMaterials.hpp"
    command = [sys.executable, "-B", packer, assets, archive, header]
    materials = assets / "materials"
    shutil.copy(original / "gem.mat", materials)
    model = assets / "concave.obj"
    points = "v 0 0 0\nv 2 0 0\nv 2 2 0\nv 1 1 0\nv 0 2 0\n"
    model.write_text(points + "vt .5 .25\nvn 0 0 2\nf -5/1/1 -4//1 -3//1 -2//1 -1//1\n")
    sample = materials / "nested.MAT"
    sample.write_text(json.dumps({
        "shader": "shaders/test", "component": "Wind",
        "state": {"pass": "incrementWrap", "colorMask": 15, "depthWrite": False},
        "parameters": {"rows": [[1, 0], [0, 1]], "map": "a.png", "count": 2, "color": [0, 0, 0, 1]},
    }))
    subprocess.run(command, check=True)
    packed = unpack(archive)
    compact = work / "compact.pak"
    compact_header = work / "Compact.hpp"
    ps1 = [sys.executable, "-B", packer, assets, compact, compact_header, "--ps1", "--omit-sources"]
    subprocess.run(ps1, check=True)
    optimized = unpack(compact)
    assert "concave.obj" not in optimized
    assert optimized["concave.obj.amodel"] == packed["concave.obj.amodel"]
    assert compact_header.read_bytes() == header.read_bytes()
    assert packed["concave.obj"] == model.read_bytes()
    image = packed["concave.obj.amodel"]
    assert struct.unpack_from("<4sII", image) == (b"AMO1", 5, 9)
    vertices = list(struct.iter_unpack("<8f", image[12:12 + 5 * 32]))
    assert (0, 0, 0, 0, 0, 1, .5, .25) in vertices
    indices = struct.unpack("<9I", image[12 + 5 * 32:])
    area = 0
    for i in range(0, 9, 3):
        a, b, c = (vertices[j] for j in indices[i:i + 3])
        twice = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])
        assert twice > 0
        area += twice / 2
    assert area == 3 and "operator()<5, 9>" in header.read_text()
    assert packed["materials/gem.mat"] == (original / "gem.mat").read_bytes()
    assert "materials/ship.amaterial" in packed
    assert "materials/ship.material.json" not in packed
    for code in ("setFloat(", "setVec2(", "setBool(", "setInt(", "setRow(", "setTexture(", "setVec4(",
                 "IncrementWrap", "LessEqual", "m.variants.push_back(", "m.components.push_back("):
        assert code in header.read_text(), code
    before = archive.read_bytes(), header.read_bytes()
    for invalid in ("f 0 1 2", "f 1 2 6", "f 1/1 2 3", "f 1 2 1", "f 1 2", "v nan 1 2\nf 1 2 6"):
        model.write_text(points + invalid)
        assert subprocess.run(command, capture_output=True).returncode, invalid
        assert before == (archive.read_bytes(), header.read_bytes())
    model.unlink()
    for invalid in ('{"r":1.2}', '{"shader":"../outside"}', '{"filter":"bad"}', '{"blend":"bad"}',
                    '{"components":["X"]}', '{"component":"A","components":["B"],"shader":"x"}',
                    '{"variants":[{"shader":"x","requires":["vulkan","opengl"]}]}',
                    '{"texture":"missing.png"}', '{"texture":"/absolute"}', '{"r":1,"r":0}',
                    '{"state":{"colorMask":16}}', '{"parameters":{"gain":1e999}}',
                    '{"parameters":{"data":[[0,1],[2]]}}', '{"parameters":{"bad name":4}}',
                    '{"a":true}', '{"unknown":true}'):
        sample.write_text(invalid)
        assert subprocess.run(command, capture_output=True).returncode, invalid
        assert before == (archive.read_bytes(), header.read_bytes())
    sample.unlink()

    try:
        from PIL import Image
    except ImportError:
        print("PNG round-trip requires Pillow")
    else:
        for name in ("crystal.mat", "shimmer.mat", "crystal.png"):
            shutil.copy(original / name, materials)
        Image.new("RGBA", (512, 64), (17, 29, 31, 255)).save(materials / "large.png")
        subprocess.run(command, check=True)
        packed = unpack(archive)
        assert packed["materials/crystal.png"] == (original / "crystal.png").read_bytes()
        with Image.open(original / "crystal.png") as image:
            assert decode(packed["materials/crystal.png.amaterial"]) == (*image.size, image.convert("RGBA").tobytes())
        assert decode(packed["materials/large.png.amaterial"]) == (256, 32, bytes((17, 29, 31, 255)) * (256 * 32))
        assert packed["materials/large.png"] == (materials / "large.png").read_bytes()
        before = archive.read_bytes(), header.read_bytes()
        subprocess.run(command, check=True)
        assert before == (archive.read_bytes(), header.read_bytes())
        subprocess.run(ps1, check=True)
        optimized = unpack(compact)
        assert compact_header.read_bytes() == header.read_bytes()
        assert "materials/crystal.png" not in optimized
        texture = "materials/crystal.png.amaterial"
        assert len(optimized[texture]) < len(packed[texture])
        width, height, source = decode(packed[texture])
        def psx(r, g, b, a):
            return 0 if a < 128 else 0x8000 | (r >> 3) | ((g >> 3) << 5) | ((b >> 3) << 10)
        def pixels(data):
            return [psx(*pixel) for pixel in struct.iter_unpack("4B", data)]
        assert pixels(decode(optimized[texture])[2]) == pixels(source)
        test_image = Image.new("RGBA", (2, 1))
        test_image.putdata([(255, 64, 15, 128), (255, 255, 255, 127)])
        test_image.save(materials / "small.png")
        subprocess.run(ps1, check=True)
        raw = unpack(compact)["materials/small.png.amaterial"]
        assert raw[:4] == b"AMT1" and struct.unpack_from("<HH", raw, 20) == (psx(255, 64, 15, 128), 0)
        assert struct.unpack_from("<I", raw, 8)[0] == zlib.crc32(raw[20:])
        (materials / "crystal.png").write_bytes(b"invalid png")
        assert subprocess.run(command, capture_output=True).returncode
        assert before == (archive.read_bytes(), header.read_bytes())
