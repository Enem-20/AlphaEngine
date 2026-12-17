from pathlib import Path
import json
import struct
import subprocess
import sys
import tempfile
import zlib


reader = Path(sys.argv[1]).resolve(strict=True)
packer = Path(__file__).resolve().parents[1] / "src/cmake/scripts/PackAssets.py"

with tempfile.TemporaryDirectory(prefix="pack-", dir=Path.cwd()) as tmp:
    root = Path(tmp)
    assets = root / "game assets"
    (assets / "media").mkdir(parents=True)
    (assets / "shaders").mkdir()
    (assets / "shaders/test.slang").write_text("unused")
    (assets / "graphics.json").write_text("{}")
    (assets / "ignored.shade").write_text("unused")
    (assets / "empty").touch()
    (assets / "asset5458664af9f").write_bytes(b"a")
    (assets / "asset526efca37ae").write_bytes(b"b")
    (assets / "media/large.raw").write_bytes(bytes(i % 251 for i in range(18001)))
    material = assets / "media/test.material.json"
    material.write_text(json.dumps({"pixels": ["abcde"], "palette": {
        "a": "#f03d0a", "b": None, "c": "#713ba07f", "d": "#00000080", "e": "#f03d0aff"}}))
    legacy = struct.pack("<IHH", 0x123456, 0x8000 | 30 | 7 << 5 | 1 << 10, 0)
    (assets / "media/old.amaterial").write_bytes(
        struct.pack("<4sHHIII", b"AMT1", 2, 1, zlib.crc32(legacy), 0x88aa11, 1) + legacy)
    (assets / "media/invalid.amaterial").write_bytes(
        struct.pack("<4sHHIIIH4sB", b"AMT2", 1, 1, 1, 0xffffff, 0, 1, b"abcd", 1))
    for side in (16, 17):
        keys = [chr(0x100 + i) for i in range(side * side)]
        (assets / f"media/grid{side}.material.json").write_text(json.dumps({
            "pixels": ["".join(keys[i:i + side]) for i in range(0, len(keys), side)],
            "palette": {key: f"#{i:06x}c8" for i, key in enumerate(keys)},
            "colors": ["#55aa00"], "tint": "#8080ff"}))
    for name in ("media-folder", "media.attr", "media2", "ёжик"):
        (assets / name).touch()
    for i in range(156):
        (assets / f"item-{i}").write_bytes(bytes([i]))

    archive = root / "assets.pak"
    command = [sys.executable, "-B", packer, assets, archive]
    subprocess.run(command, check=True)
    data = archive.read_bytes()
    assert len(data) % 2048 == 0
    blocks = []
    for pos in range(0, len(data), 2048):
        blocks.append(data[pos:pos + 2044])
        assert zlib.crc32(blocks[-1]) == struct.unpack_from("<I", data, pos + 2044)[0]
    logical = b"".join(blocks)
    magic, size, count, payload = struct.unpack_from("<4sIII", logical)
    assert magic == b"APK2" and count == 169 and payload <= size <= len(logical)
    entries = {}
    for i in range(count):
        key, name, length, offset, n = struct.unpack_from("<5I", logical, 16 + i * 20)
        entries[logical[name:name + length].decode()] = (key, offset, n)
    assert entries["asset5458664af9f"][0] == entries["asset526efca37ae"][0]
    for side, palette_size in ((16, 256), (17, 0)):
        _, start, length = entries[f"media/grid{side}.amaterial"]
        image = logical[start:start + length]
        assert struct.unpack_from("<4sHHIII", image) == (b"AMT2", side, side, zlib.crc32(image[20:]), 0x8080ff, 1)
        assert struct.unpack_from("<IH", image, 20) == (0x55aa00, palette_size)
        assert len(image) == 26 + 4 * side * side + palette_size
    order_start = 16 + 20 * count
    order = struct.unpack_from(f"<{count}I", logical, order_start)
    names = [name.encode() for name in entries]
    assert [names[i] for i in order] == sorted(names)
    at = entries["media/large.raw"][1] + 10000
    broken = bytearray(data)
    broken[at + 4 * (at // 2044)] ^= 1
    (root / "broken.pak").write_bytes(broken)
    (root / "short.pak").write_bytes(data[:-1])
    forged = bytearray(logical)
    for i, (field, value) in enumerate(((4, 16), (8, 0), (8, 0xffffffff), (12, payload - 1), (16, 0xffffffff))):
        struct.pack_into("<I", forged, 16 + 20 * order[i] + field, value)
    name, = struct.unpack_from("<I", forged, 16 + 20 * order[5] + 4)
    forged[name + 1] = 0
    forged[16 + 20 * order[6]] ^= 1
    struct.pack_into("<I", forged, order_start + 4 * 7, count)
    bad_index = root / "bad-index.pak"
    with bad_index.open("wb") as file:
        for pos in range(0, len(forged), 2044):
            block = forged[pos:pos + 2044]
            file.write(block)
            file.write(struct.pack("<I", zlib.crc32(block)))
    subprocess.run([reader, archive, root / "broken.pak", root / "short.pak", bad_index], check=True, timeout=30)

    subprocess.run(command, check=True)
    assert archive.read_bytes() == data
    (assets / "media/test.amaterial").touch()
    assert subprocess.run(command, capture_output=True).returncode
    assert archive.read_bytes() == data
    conflict = assets / "media/test.amaterial"
    conflict.unlink()
    conflict.mkdir()
    assert subprocess.run(command, capture_output=True).returncode
    (conflict / "nested").mkdir()
    (conflict / "nested/item").touch()
    assert subprocess.run(command, capture_output=True).returncode
    assert archive.read_bytes() == data
    conflict.rename(assets / "media/other")
    material.write_text("{}")
    assert subprocess.run(command, capture_output=True).returncode
    assert archive.read_bytes() == data
