import json
from pathlib import Path
import re
import struct
import subprocess
import sys


packet, cross, mode = sys.argv[1:]
data = Path(packet).read_bytes()
magic, version, _, count, source_size, binary_size = struct.unpack_from("<4s5I", data)
assert (magic, version) == (b"ASHA", 5)
offset = 24
fields = {}
for _ in range(count):
    kind, word, length, elements, stride, rows = struct.unpack_from("<6I", data, offset)
    offset += 24
    assert (elements, stride, rows) == (1, 0, 1)
    fields[data[offset:offset + length].decode("ascii")] = kind, word
    offset += length

assert offset + source_size + binary_size == len(data)
push, = struct.unpack_from("<I", data, offset)
expected = {"gain": (0, push), "color": (4, push + 4)}
if mode == "mixed":
    assert push == 4
    expected["opacity"] = 0, 0
else:
    assert push == 0
assert fields == expected, fields

reflection = json.loads(subprocess.check_output([cross, "-", "--reflect"], input=data[-binary_size:]))
block, = reflection["push_constants"]
members = reflection["types"][block["type"]]["members"]
assert {m["name"]: m["offset"] for m in members} == {"gain": 80, "color": 96}, members
if mode == "mixed":
    ubo, = reflection["ubos"]
    assert (ubo["set"], ubo["binding"]) == (1, 0)
    opacity, = reflection["types"][ubo["type"]]["members"]
    assert (opacity["name"], opacity["offset"]) == ("opacity", 0)
else:
    assert not reflection.get("ubos")

offset = data.index(b"#version 120", offset)
for version in (120, 130, 150, 330):
    length, = struct.unpack_from("<I", data, offset - 4)
    source = data[offset:offset + length].decode("ascii")
    assert source.startswith(f"#version {version}\n") and "push_constant" not in source, source
    uniforms = re.findall(r"\buniform\s+\w+\s+(\w+)\s*;", source)
    for name in fields:
        assert any(f"{instance}.{name}" in source for instance in uniforms), (name, source)
    offset += length + 4
assert offset - 4 == len(data) - binary_size
