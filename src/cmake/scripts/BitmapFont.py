import argparse
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont, features


def build(args):
    font = ImageFont.truetype(str(args.font), args.size)
    ascent, descent = font.getmetrics()
    chars = "".join(map(chr, range(32, 127))) + "".join(map(chr, range(0x400, 0x460)))
    chars += "№₽…•–—«»©®™°×±÷→←↑↓↔↕▶·“”‘’"
    if args.extra:
        chars += args.extra.read_text(encoding="utf-8")
    chars = sorted({c for c in chars if c.isprintable()})

    shapes = [(c, font.getbbox(c, anchor="ls")) for c in chars]
    shapes.sort(key=lambda item: item[1][3] - item[1][1], reverse=True)
    x = y = 1
    row = 0
    glyphs = []
    for char, (left, top, right, bottom) in shapes:
        w, h = right - left, bottom - top
        if w + 2 > args.width:
            raise ValueError(f"Glyph {char} exceeds the atlas width")
        if x + w + 1 > args.width:
            x, y, row = 1, y + row + 2, 0
        glyphs.append((char, x, y, w, h, left, top))
        x += w + 2
        row = max(row, h)

    height = y + row + 1
    if height > 16384:
        raise ValueError("Too many glyphs for a single atlas. Increase --width or reduce --size")
    mask = Image.new("L", (args.width, height))
    draw = ImageDraw.Draw(mask)
    page = args.output.with_suffix(".png")
    lines = [
        f'info face="{font.getname()[0]}" size={args.size} unicode=1',
        f"common lineHeight={ascent + descent} base={ascent} scaleW={args.width} scaleH={height} pages=1 packed=0",
        f'page id=0 file="{page.name}"', f"chars count={len(glyphs)}",
    ]
    advances = {c: font.getlength(c) for c in chars}
    for char, x, y, w, h, left, top in glyphs:
        draw.text((x - left, y - top), char, font=font, anchor="ls", fill=255)
        lines.append(f"char id={ord(char)} x={x} y={y} width={w} height={h} xoffset={left} "
                     f"yoffset={ascent + top} xadvance={round(advances[char])} page=0 chnl=15")
    pairs = []
    if not args.no_kerning:
        options = {"features": ["-liga", "-calt"]} if features.check_feature("raqm") else {}
        for a in chars:
            for b in chars:
                delta = round(font.getlength(a + b, **options) - advances[a] - advances[b])
                if delta:
                    pairs.append(f"kerning first={ord(a)} second={ord(b)} amount={delta}")
    lines.append(f"kernings count={len(pairs)}")
    lines.extend(pairs)
    atlas = Image.new("RGBA", mask.size, "white")
    atlas.putalpha(mask)
    page.parent.mkdir(parents=True, exist_ok=True)
    atlas.save(page, optimize=True)
    args.output.write_text("\n".join(lines) + "\n", encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description='Bake a one-page text BMFont and RGBA atlas. Only this offline tool needs Pillow.')
    parser.add_argument("font", type=Path, help="Input TTF or OTF file")
    parser.add_argument("output", type=Path, help="Output .fnt file")
    parser.add_argument("--size", type=int, default=36, help="Font size in pixels")
    parser.add_argument("--width", type=int, default=512, help="Atlas width in pixels")
    parser.add_argument("--extra", type=Path, help="Include all printable characters in this UTF-8 file")
    parser.add_argument("--no-kerning", action="store_true", help="Skip pair metrics for large alphabets")
    args = parser.parse_args()
    if args.output.suffix != ".fnt" or not 1 <= args.size <= 1024 or not 1 <= args.width <= 16384:
        parser.error("Expected a .fnt file, size in [1,1024] and width in [1,16384]")
    build(args)
