"""Exercise search recovery and property layout through production input."""
import engine_paths
import argparse
import json
import shutil
import uuid
from pathlib import Path
from PIL import Image
from test_editor_workspace import launch
from create_playable_project import create


def check_tool_keys(shot, widgets, dpi):
    """Find the clear gap between each icon and shortcut, including compact DPI layouts."""
    with Image.open(shot) as frame:
        rgb = frame.convert('RGB')
    for key in ('mode.Hand', 'mode.Move', 'mode.Rotate', 'mode.Scale'):
        x, y, width, height = map(round, widgets[key])
        # All three channels are brighter than the plate, even on the blue segment.
        ink = [i for i in range(width)
               if any(min(rgb.getpixel((x+i, y+j))) > 124 for j in range(1, height-1))]
        clear = max((b - a - 1 for a, b in zip(ink, ink[1:])
                     if .30 * width < a and b < .87 * width), default=0)
        assert clear >= 3 * dpi, (key, dpi, width, ink)


def check_high_scale(executable, work):
    """Even the smallest default dock must show numbers and the full primary action."""
    actions = [
        dict(frame=9, action='click', target='node.asset-a'),
        dict(frame=13, action='mouse', target='component.azure.transform', down=False),
        dict(frame=17, action='wheel', y=-10),
        dict(frame=22, action='mouse', target='menu.Help', offset=[110, 0], down=False),
        dict(frame=27, action='click', target='component.add'),
    ]
    data = launch(executable, work, 'high-scale', (1280, 720), 2, actions, close_policy='discard')
    capture = work / 'high-scale' / 'capture'
    panel = data['panels']['inspector']
    widgets = data['widgets']
    assert panel['scrollMax'][0] <= 1 and panel['scrollMax'][1] > 0, panel
    assert 'component.add.search' in widgets
    assert widgets['play'][0] - sum(widgets['gizmo.options'][::2]) >= 19
    assert widgets['menu.commands'][0] - sum(widgets['step'][::2]) >= 19
    check_tool_keys(capture / 'frame_000012.png', widgets, 2)
    # After scrolling to the bottom, add the measured scroll offset back to
    # sample the original slots. An ellipsis has no ink on the midline.
    with Image.open(capture / 'frame_000012.png') as frame:
        pixels = frame.convert('RGB')
    for field in ('translation', 'rotation', 'scale'):
        for axis in range(3):
            key = f'axis.value.azure.transform.{field}.{axis}'
            x, y, width, height = map(round, widgets[key])
            mid = y + round(panel['scrollMax'][1]) + height // 2
            assert any(min(pixels.getpixel((u, mid))) > 145
                       for u in range(x + round(width * .43), x + width - 2)), (key, mid)
    with Image.open(capture / 'frame_000025.png') as frame:
        pixels = frame.convert('RGB')
    x, y, width, height = map(round, widgets['component.add'])
    ink = [i for i in range(width)
           if any(min(pixels.getpixel((x+i, y+j))) > 210 for j in range(5, height-5))]
    assert ink and min(ink) >= 8 and width - max(ink) >= 8, (width, ink)
    assert abs(min(ink) + max(ink) + 1 - width) <= 4, (width, ink)


def run(executable, root):
    root = root / ('run-' + uuid.uuid4().hex[:8])
    root.mkdir(parents=True)
    results = []
    for workflow in ('scene_inspector', 'exploration'):
        work = root / workflow
        if workflow == 'exploration':
            create(work / 'game')
        else:
            shutil.copytree(engine_paths.ROOT / 'assets_public/scene_inspector', work / 'game', ignore=shutil.ignore_patterns('.azure'))
            check_high_scale(executable, work)
        search = [dict(frame=25, action='click', target='outliner.search'),
                  dict(frame=29, action='text', text='没有匹配的对象_UI6')]
        empty = launch(executable, work, 'empty-search', (1280,720), 1, search, capture=True)
        assert 'outliner.clear-search' in empty['widgets'], 'Empty hierarchy search must provide an actionable recovery control'
        assert not any(k.startswith('node.') for k in empty['widgets']), 'Unmatched search must hide node rows'
        restored = launch(executable, work, 'restored-search', (1280,720), 1, search + [dict(frame=35, action='click', target='outliner.clear-search')], capture=False)
        assert any(k.startswith('node.') for k in restored['widgets']) and not restored['dirty']
        node = 'observer' if workflow == 'scene_inspector' else 'hero:body'
        for name, size, dpi in [('normal', (1920, 1080), 1), ('compact', (1280, 720), 1),
                                ('scaled', (1280, 720), 1.5)]:
            data = launch(executable, work, 'properties-'+name, size, dpi, [dict(frame=25, action='click', target='node.'+node)], capture=True)
            capture = work / ('properties-' + name) / 'capture'
            check_tool_keys(max(capture.glob('frame_*.png')), data['widgets'], dpi)
            rect = data['panels']['inspector']['rect']
            previous = data['widgets']['component.azure.transform']
            for field in ('translation', 'rotation', 'scale'):
                slots = [data['widgets'][f'axis.value.azure.transform.{field}.{i}'] for i in range(3)]
                assert len({(y, w, h) for x, y, w, h in slots}) == 1, slots
                assert slots[0][2] >= 36*dpi, (size, dpi, slots)
                for a, b in zip(slots, slots[1:]):
                    assert 0 < b[0] - a[0] - a[2] <= 4 * dpi, slots
                assert rect[0] < slots[0][0] and sum(slots[-1][::2]) <= rect[0] + rect[2], (rect, slots)
                assert 0 <= slots[0][1] - previous[1] - previous[3] <= 8*dpi, (previous, slots)
                previous = slots[0]
            add = data['widgets']['component.add']
            script = data['widgets']['script.attach-picker']
            # The editable column excludes the scrollbar on short displays.
            start, _, width, _ = data['widgets']['inspector.search']
            width += 1  # Search uses ImGui's -1 width convention.
            assert abs(add[0] + add[2] / 2 - start - width / 2) <= 1
            assert abs(add[2] / width - .76) <= .01
            assert add[::2] == script[::2], (add, script)
            assert 10*dpi <= script[1] - add[1] - add[3] <= 13*dpi, (add, script)
            assert data['feedback']==[] and not data['dirty']
        focus = launch(executable, work, 'search-focus', (1280,720), 1, search + [
            dict(frame=34,action='key',key='Delete',down=True),dict(frame=35,action='key',key='Delete',down=False)], capture=False)
        assert focus['nodeCount']==empty['nodeCount'] and not focus['dirty'], 'Search focus must protect scene editing shortcuts'
        results.append(dict(workflow=workflow,searchRecovery=True,axisBounds=True,toolKeys=True,focusProtection=True))
    result=dict(passed=True,workflows=results,highScaleInspector=True,input='production ImGui replay',physicalInput='not performed')
    (root/'summary.json').write_text(json.dumps(result,ensure_ascii=False,indent=2),encoding='utf-8')
    print(json.dumps(result))


if __name__=='__main__':
    p=argparse.ArgumentParser(__doc__)
    p.add_argument('--executable',required=True,type=Path)
    p.add_argument('--output',required=True,type=Path)
    args=p.parse_args()
    run(args.executable.resolve(),args.output.resolve())
