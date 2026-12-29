"""Reimport a seasonal window's source row and replay the exact deadline in Player."""
import engine_paths
import argparse
import json
import os
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw
from editor_test_host import EditorHost
from test_editor_decoration_shop import play, slot_folder
from test_editor_reply_locales import component
from test_editor_story_choice import digest, prepare, read, save
from test_editor_window_deadline import reimport

FIXTURE = engine_paths.ROOT / "tests/fixtures/window_catalog"
NAME = "ValentineSweets"
GROUP = "special_valentine2026_scenario_002"
CUTOFF = "20260228235959"
LABELS = ["", "Story locked", NAME, "Clear sky"]
STAMP = ["20260228235958", CUTOFF, "20260301000000"]


def panel(assets, labels, controls):
    refs = "".join(f'<div class="ref" style="top:{4+23*i}px">{label}</div>' for i, label in enumerate(labels))
    (assets / "menu.rml").write_text(
        '<rml><head><style>body {font-family:LatoLatin; margin:0px;} '
        '.line,button,.ref {position:absolute; left:4px; width:176px; height:22px; padding:0px; '
        'margin:0px; border-width:0px; text-align:left; font-size:15px; background-color:#253040; color:white;} '
        '.ref {left:460px;} img {position:absolute; left:232px; top:80px; width:160px; height:72px;} '
        '</style></head><body>' + controls + refs + '</body></rml>', encoding="utf-8")


def project_with_window(root, name, actions):
    project = prepare(root)
    assets = project.parent / "assets"
    data = read(project)
    data["runtime"]["input"].update({key: [] for key in actions})
    save(project, data)
    level = read(assets / "menu.azurelevel")
    node = level["nodes"][1]
    node["id"] = name
    node["components"]["azure.renderable"] = component("azure.renderable", visible=False)
    save(assets / "menu.azurelevel", level)
    (assets / "settings").mkdir()
    return project


def author(editor, project, root, draft, final):
    ref = "assets:/settings/window.lua"
    script = project.parent / "assets/settings/window.lua"
    script.write_text(draft, encoding="utf-8")
    with EditorHost(editor, project, root / "author") as host:
        host.edit("script.attach", node="observer", asset=ref)
        host.click("save")
        assert not host.workspace()["dirty"]
        old = host.edit("asset.inspect", asset=ref)
        script.write_text(final, encoding="utf-8")
        host.edit("content.directory", mount="assets", path="settings", refresh=True)
        new = host.edit("asset.inspect", asset=ref)
        assert new["id"] == old["id"] and new["fingerprint"] != old["fingerprint"]
        reimport(host, ref, new["fingerprint"])
        host.edit("script.reload", backend="lua")
        host.click("save")
        assert not host.workspace()["dirty"]
    scene = project.parent / "assets/menu.azurelevel"
    scene_hash = digest(scene)
    with EditorHost(editor, project, root / "reopen") as host:
        assert host.edit("asset.inspect", asset=ref)["fingerprint"] == new["fingerprint"]
        assert not host.workspace()["dirty"]
    binding = read(scene)["nodes"][0]["components"]["azure.script"]["data"]["asset"]
    assert binding == ref and digest(scene) == scene_hash
    return dict(asset=ref, id=new["id"], before=old["fingerprint"], after=new["fingerprint"],
                sceneSha256=scene_hash, scriptSha256=digest(script))


def image_at(folder, index, asset):
    with Image.open(folder / "captures" / f"shop-{index}.png") as shot, Image.open(asset) as ref:
        actual = shot.convert("RGB").crop((232, 80, 392, 152))
        return ImageChops.difference(actual, ref.convert("RGB")).getbbox() is None


def fixture(root, rules):
    project = project_with_window(root, NAME, ["noop", "select"])
    assets = project.parent / "assets"
    panel(assets, LABELS, '<button id="slot" data-action="noop" style="top:30px"></button>'
          '<div class="line" id="locked" style="top:30px; pointer-events:none">Story locked</div>'
          f'<button id="select" data-action="select" style="top:30px">{NAME}</button>'
          '<div class="line" id="active" style="top:60px"></div><img id="art" src="sweets.png"/>')
    art = Image.new("RGB", (160, 72), "#49314a")
    draw = ImageDraw.Draw(art)
    for x, y in [(28, 28), (78, 46), (127, 21)]:
        draw.ellipse((x-14,y-14,x+14,y+14), fill="#f7aaa2")
        draw.ellipse((x-6,y-6,x+6,y+6), fill="#49314a")
    art.save(assets / "sweets.png")
    access = (rules / "ambient-access.lua").read_text(encoding="utf-8")
    window = (rules / "room-window.lua").read_text(encoding="utf-8")
    row = dict(ItemType=NAME, IsMobileDemoUserLockedTarget=0, ConditionsType="Scenario", UnlockExpire=CUTOFF,
               Arg1=GROUP, Arg2="0", Arg3="0")
    fields = ", ".join(f"{key} = {json.dumps(value)}" for key, value in row.items())
    controller = (f"local item = {{{fields}}}\n" +
                  "local environment_access = {{string.lower(item.ConditionsType), item.Arg1, item.UnlockExpire, item.ItemType}}\n"
                  "local function access_for(self)\nlocal new_ambient_access\n" + access +
                  "\nreturn new_ambient_access()\nend\n" + window + "\n" +
                  (FIXTURE / "seasonal.lua").read_text(encoding="utf-8"))
    return project, row, controller


def run(editor, player, rules, root):
    root.mkdir(parents=True, exist_ok=False)
    os.environ["AZURERENDER_RESOURCE_ROOT"] = str(root)
    project, row, controller = fixture(root, rules)
    assert controller.count(CUTOFF) == 1
    authored = author(editor, project, root, controller.replace(CUTOFF, "20260227235959"), controller)
    result = {}
    art = project.parent / "assets/sweets.png"
    for name, when, owned, label in [("before", STAMP[0], False, LABELS[1]), ("equal", STAMP[1], False, LABELS[1]),
                                     ("after", STAMP[2], False, ""), ("owned", STAMP[2], True, NAME)]:
        profile = root / (name + "-profile")
        slot = slot_folder(profile, project)
        slot.mkdir(parents=True)
        save(slot / "save-fixture-clock.json", dict(schemaVersion=1, payload=[when]))
        progress = slot / "save-room-unlocks.json"
        save(progress, dict(schemaVersion=1, payload=[1, [GROUP if owned else "other_story"], []]))
        progress_hash = digest(progress)
        folder = root / name
        checks = [(None, {30: label, 60: "Clear sky"}),
                  ("select" if owned else "slot", {30: label, 60: NAME if owned else "Clear sky"})]
        visible = play(player, project, profile, folder, checks, LABELS)
        assert visible == {NAME: owned} and not image_at(folder, 0, art) and image_at(folder, 1, art) == owned
        pref = slot / "save-room-windows.json"
        assert pref.exists() == owned and digest(progress) == progress_hash
        result[name] = dict(time=when, label=label, visible=visible, image=art.name if owned else None, audioStarts=0)
        if owned:
            assert read(pref)["payload"] == [1, [[NAME, True]]]
            reopened = root / "restored"
            toggled = play(player, project, profile, reopened,
                           [(None, {30: NAME, 60: NAME}), ("select", {30: NAME, 60: "Clear sky"})], LABELS)
            assert toggled == {NAME: False} and image_at(reopened, 0, art) and not image_at(reopened, 1, art)
            assert read(pref)["payload"] == [1, [[NAME, False]]] and digest(progress) == progress_hash
            result["restored"] = dict(initial=NAME, toggled=toggled, saved=read(pref)["payload"], audioStarts=0)
    save(root / "summary.json", dict(row=row, editor=authored, playerCases=result, imageSha256=digest(art),
         rules={name:digest(rules/name) for name in ("ambient-access.lua","room-window.lua")},
         editorSha256=digest(editor), playerSha256=digest(player)))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("editor", "player", "rules", "output"):
        parser.add_argument("--" + key, type=Path, required=True)
    a = parser.parse_args()
    run(a.editor.resolve(), a.player.resolve(), a.rules.resolve(), a.output.resolve())
