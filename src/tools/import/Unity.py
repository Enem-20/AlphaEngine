from pathlib import Path
from collections import defaultdict
import json
import re
import struct
import subprocess
import tempfile
import yaml


def documents(path):
    parts = re.split(r'^--- !u!\d+ &(-?\d+).*\n', path.read_text(encoding='utf-8-sig'), flags=re.M)
    return {int(tag): next(iter(read(block).items())) for tag, block in zip(parts[1::2], parts[2::2])}


def resources(root, pattern):
    result = {}
    for meta in sorted(root.rglob(pattern + '.meta')):
        entry = read(meta.read_text())
        result[entry['guid']] = (meta.with_suffix(''), entry)
    return result


def read(text):
    return yaml.load(text, Loader=getattr(yaml, 'CSafeLoader', yaml.SafeLoader))


def scene(path):
    objects = defaultdict(dict)
    for tag, (key, item) in documents(path).items():
        owner = item.get('m_GameObject', {}).get('fileID', tag)
        if key == 'MonoBehaviour':
            objects[owner].setdefault('scripts', []).append(item)
        else:
            objects[owner][key] = item
    return [o for o in objects.values() if 'GameObject' in o and ('Transform' in o or 'RectTransform' in o)]


def cell_data(tilemap):
    for chunk in tilemap.get('m_TileChunks', []):
        cx, cy = xy(chunk['m_ChunkCoord'])
        for item in chunk['m_Tiles']:
            row, col = divmod(item['m_LocalIndex'], 16)
            yield cx * 16 + col, cy * 16 + row, item['m_Tile']
    for entry in tilemap.get('m_Tiles', []):
        x, y = xy(entry['first'])
        yield x, y, entry['second']


def safe_name(name):
    if not name or name in ('.', '..') or any(c in name for c in '/\\:\0'):
        raise ValueError('Invalid asset name: ' + name)
    return name


def save(path, obj):
    path.write_text(json.dumps(obj, indent=2, ensure_ascii=False) + '\n')


def xy(vector):
    return vector['x'], vector['y']


def bake(tilemap, name, compiler, textures, materials):
    safe_name(name)
    cells = []
    sprites = tilemap['m_TileSpriteArray']
    atlas_id = next(s['m_Data']['guid'] for s in sprites if 'guid' in s['m_Data'])
    atlas, importer = textures[atlas_id]
    table = {sprite['internalID']: sprite['rect'] for sprite in importer['spriteSheet']['sprites']}
    for x, y, tile in cell_data(tilemap):
        ref = sprites[tile['m_TileSpriteIndex']]['m_Data']
        if tile['m_TileMatrixIndex'] != 0 or ref.get('guid', atlas_id) != atlas_id:
            raise ValueError('Expected unrotated tiles from one atlas')
        u = v = -1
        if 'guid' in ref:
            rect = table[ref['fileID']]
            if rect['width'] != rect['height'] or rect['width'] != importer['spritePixelsToUnits']:
                raise ValueError('Expected a square, one-unit tile')
            u, v = xy(rect)
        color = tilemap['m_TileColorArray'][tile['m_TileColorIndex']]['m_Data']
        tint = ' '.join(str(round(max(0, min(1, color[k])) * 255)) for k in 'rgba')
        cells.append((x, y, u, v, tint))
    left, bottom = map(min, zip(*[item[:2] for item in cells]))
    right, top = map(max, zip(*[item[:2] for item in cells]))
    width, height = right - left + 1, top - bottom + 1
    size = int(importer['spritePixelsToUnits'])
    data = [f'{width} {height} {size}'] + [f'{x-left} {y-bottom} {u} {v} {tint}' for x, y, u, v, tint in cells]
    subprocess.run([compiler, atlas, materials / (name + '.png')], input='\n'.join(data), text=True, check=True)
    print(name, len(cells), 'tiles')
    return left + width / 2, bottom + height / 2, width, height


def component(component_type, **fields):
    return dict(type=component_type, fields=[dict(name=k, value=round(v, 6)) for k, v in fields.items()])


def pair(v):
    return [v['x'], v['y']]


def rgba(color):
    return '#' + ''.join(f'{round(color[channel] * 255):02x}' for channel in 'rgba')


def layout(path):
    blocks = {tag: item for tag, (_, item) in documents(path).items()}
    controls = {}
    for tid, rect in blocks.items():
        if 'm_AnchorMin' not in rect:
            continue
        obj = blocks[rect['m_GameObject']['fileID']]
        parent = rect['m_Father']['fileID']
        owner = blocks[blocks[parent]['m_GameObject']['fileID']]['m_Name'] if parent else ''
        key = obj['m_Name'] if obj['m_Name'] != 'Text (TMP)' else owner + 'Text'
        field = dict(parent=owner, anchorMin=pair(rect['m_AnchorMin']), anchorMax=pair(rect['m_AnchorMax']),
                     sizeDelta=pair(rect['m_SizeDelta']), pivot=pair(rect['m_Pivot']),
                     position=pair(rect['m_AnchoredPosition']))
        for ref in obj['m_Component']:
            item = blocks[ref['component']['fileID']]
            kind = item.get('m_EditorClassIdentifier','').split('.')[-1]
            if kind == 'Image':
                field['visible'] = bool(item['m_Enabled'])
                field['color'] = rgba(item['m_Color'])
                field['sprite'] = item['m_Sprite']['fileID']
            elif kind == 'TextMeshProUGUI':
                field['fontSize'] = item['m_fontSize']
                if item.get('m_enableAutoSizing'):
                    field['minFontSize'] = item['m_fontSizeMin']
                    field['fontSize'] = item['m_fontSizeMax']
                if item.get('m_TextWrappingMode') == 0:
                    field['wrapText'] = False
                if item.get('m_text'):
                    field['text'] = item['m_text']
                field['color'] = rgba(item['m_fontColor'])
                field['align'] = item['m_HorizontalAlignment']
                field['vertical'] = item['m_VerticalAlignment']
            elif kind == 'Button':
                for state in ['Normal', 'Highlighted', 'Pressed', 'Selected', 'Disabled']:
                    field[state.lower()] = rgba(item['m_Colors']['m_'+state+'Color'])
                field['fade'] = item['m_Colors']['m_FadeDuration']
            elif kind == 'VerticalLayoutGroup':
                field['spacing'] = item['m_Spacing']
                field['padding'] = [item['m_Padding']['m_'+k] for k in ('Left','Top','Right','Bottom')]
                field['expandHeight'] = bool(item['m_ChildForceExpandHeight'])
                field['controlHeight'] = bool(item['m_ChildControlHeight'])
                field['alignment'] = item['m_ChildAlignment']
        if key in controls:
            raise ValueError('Duplicate widget name: ' + key)
        controls[key] = field
    return controls


def widgets_from(prefabs, ui, name, font, builtin=None, scaler=None):
    widgets = {}
    for prefab in prefabs:
        nodes = layout(prefab)
        if widgets.keys() & nodes.keys():
            raise ValueError('Duplicate widget names across prefabs')
        widgets.update(nodes)
    ui.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as temp:
        exe = Path(temp) / 'font'
        flags = subprocess.check_output(['pkg-config', '--libs', '--cflags', 'libpng', 'freetype2'], text=True).split()
        subprocess.run(['c++', '-std=c++20', Path(__file__).with_name('Font.cpp'), '-o', exe, *flags], check=True)
        subprocess.run([exe, font, ui / (font.stem + '.png'), ui / (font.stem + '.fnt')], check=True)
        for node in widgets.values():
            if node.get('sprite') == 0:
                node.pop('sprite')
        if builtin:
            builtins(builtin, exe, widgets, ui)
        if any(isinstance(node.get('sprite'), int) for node in widgets.values()):
            raise ValueError('Missing or unsupported Unity UI sprite')
    if scaler is not None and scaler['m_UiScaleMode'] == 0:
        widgets['$pixelScale'] = scaler['m_ScaleFactor']
    save(ui / (safe_name(name) + '.ui.json'), widgets)


def builtins(builtin, exe, widgets, ui):
    with builtin.open('rb') as f:
        start = struct.unpack_from('>Q',f.read(48),32)[0]
        header = f.read(start-48)
        def record(tag):
            loc = header.index(struct.pack('<q',tag))
            off, length = struct.unpack_from('<QI',header,loc+8)
            f.seek(start + off)
            return start + off, f.read(length)
        for sprite in [10905,10907]:
            if not any(widget.get('sprite') == sprite for widget in widgets.values()):
                continue
            _, data = record(sprite)
            size = struct.unpack_from('<I', data, 40)[0]
            name = data[44:44+size].decode()
            pos = 44 + (size+3)//4*4
            x,y,w,h,_,_,l,b,r,t,ppu = struct.unpack_from('<11f',data,pos)
            if not (w == h == 32 and name in ['UISprite','Background']):
                raise ValueError('Unsupported Unity sprite format')
            tex, buf = record(sprite-1)
            assert buf[44:44+size] == name.encode()
            desc = buf.index(struct.pack('<III',32,32,5460))
            assert struct.unpack_from('<I',buf,desc+16)[0] == 4
            location = tex + buf.index(struct.pack('<I',5460),desc+12) + 4
            subprocess.run([exe,builtin,ui/(name+'.png')],input=str(location),text=True,check=True)
            for widget in widgets.values():
                if widget.get('sprite') == sprite:
                    widget['sprite'] = 'ui/'+name+'.png'
                    widget['spriteSize'] = [w*100/ppu, h*100/ppu]
                    widget['border'] = [k*100/ppu for k in (l,t,r,b)]


def write_scenes(dest, scenes):
    folder = dest / 'scenes'
    folder.mkdir(parents=True, exist_ok=True)
    names = [safe_name(scene['name']) for scene in scenes]
    if len({name.lower() for name in names}) != len(names):
        raise ValueError('Duplicate scene name')
    refs = []
    for name, item in zip(names, scenes):
        stem = name if re.fullmatch(r'[A-Za-z0-9_. -]+', name) and '..' not in name else 'scene-' + name.encode().hex()
        ref = f'scenes/{stem}.json'
        if ref.lower() in {path.lower() for path in refs}:
            raise ValueError('Duplicate scene path: ' + ref)
        refs.append(ref)
    for ref, item in zip(refs, scenes):
        save(dest / ref, item)
    save(dest / 'scenes.json', dict(scenes=refs))


if __name__ == '__main__':
    import argparse
    parser = argparse.ArgumentParser()
    parser.add_argument('output', type=Path)
    parser.add_argument('prefabs', nargs='+', type=Path)
    parser.add_argument('--font', required=True, type=Path)
    parser.add_argument('--builtin', type=Path)
    args = parser.parse_args()
    widgets_from(args.prefabs, args.output.parent, args.output.name.removesuffix('.ui.json'), args.font, args.builtin)
