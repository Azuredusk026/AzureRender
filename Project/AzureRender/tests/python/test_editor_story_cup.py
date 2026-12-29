"""Author a story-gated decoration and verify cancellation, completion and persistence."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import argparse
import os
from pathlib import Path
import shutil

from PIL import ImageChops
from editor_test_host import EditorHost
from test_editor_decoration_shop import BASIC, PAID, FIXTURE, hud, mug, play, slot_folder, view
from test_editor_reply_locales import component
from project_data import digest, read, save

REWARD = "MugCup_2"
GROUP = "smalltalk_01"
LABELS = ["Points: 0", PAID, REWARD, "Choose a cup", "Finish the conversation", "I found your pencil.",
          "Keep it for your next sketch.", "Left conversation", "Read complete", "Cup selected"]


def prepare_cabinet(project, wallet):
    assets = project.parent / "assets"
    config = read(project)
    buttons = [("read", "Read conversation"), ("reward", "Story cup"), ("turn-page", "Next page"),
               ("finish", "Finish"), ("leave", "Leave")]
    config["runtime"]["input"].update({action: [] for action, _ in buttons})
    save(project, config)
    controls = '<div class="line" id="story-line" style="top:198px"></div>'
    controls += "".join(f'<button id="{action}" data-action="{action}" style="top:{224+i*25}px">{label}</button>'
                        for i, (action, label) in enumerate(buttons))
    hud(assets, LABELS, extra=controls)
    mug(assets / (REWARD+".gltf"), (.51,.20,.72), .34, .81)
    scene = read(assets / "menu.azurelevel")
    scene["resources"].append(dict(id=REWARD, asset="assets:/"+REWARD+".gltf"))
    scene["nodes"].append(dict(id=REWARD, resourceId=REWARD, components={
        "azure.transform": component("azure.transform", translation=[1,.72,-1]),
        "azure.renderable": component("azure.renderable", visible=False)}))
    save(assets / "menu.azurelevel", scene)
    script = wallet.read_text(encoding="utf-8") + "\n" + (FIXTURE / "story-cabinet.lua").read_text(encoding="utf-8")
    (assets / "cabinet.lua").write_text(script, encoding="utf-8")


def run(editor, player, wallet, source, source_profile, output):
    output.mkdir(parents=True, exist_ok=False)
    os.environ["AZURERENDER_RESOURCE_ROOT"] = str(output)
    root = output / "小剧场"
    shutil.copytree(source.parent, root, ignore=shutil.ignore_patterns(".azure"))
    project = root / source.name
    prepare_cabinet(project, wallet)
    with EditorHost(editor, project, output / "author") as host:
        host.edit("node.select", id="observer")
        host.edit("component.field", type="azure.script", field="asset", value="assets:/cabinet.lua")
        host.edit("node.select", id=REWARD)
        host.edit("component.field", type="azure.transform", field="translation", value=[0,.72,-1])
        host.click("save")
        assert not host.workspace()["dirty"]
    with EditorHost(editor, project, output / "reopen-editor") as host:
        host.edit("node.select", id=REWARD)
        assert not host.workspace()["dirty"]
    scene = read(root / "assets/menu.azurelevel")
    controller = next(n for n in scene["nodes"] if n["id"] == "observer")
    assert controller["components"]["azure.script"]["data"]["asset"] == "assets:/cabinet.lua"
    profile = output / "profile"
    shutil.copytree(source_profile, profile)
    slot = slot_folder(profile, project)
    ledger = slot / "save-room-purchases.json"
    old_ledger = ledger.read_bytes()
    assert read(ledger)["payload"] == [1, [[PAID,3000]]]
    progress = slot / "save-room-unlocks.json"
    existing = [1, ["smalltalk_02"], ["City"], []]
    save(progress, dict(schemaVersion=1, payload=existing))
    old_progress = progress.read_bytes()
    closed = play(player, project, profile, output / "left", [
        ("desk",{146:PAID}), ("reward",{171:"Finish the conversation"}),
        ("read",{198:"I found your pencil."}), ("leave",{171:"Left conversation"}),
        ("reward",{121:"Points: 0",146:PAID,171:"Finish the conversation"})], LABELS)
    assert closed == {BASIC:False, PAID:True, REWARD:False} and progress.read_bytes() == old_progress
    finished = play(player, project, profile, output / "completed", [
        ("desk",{146:PAID}), ("read",{198:"I found your pencil."}), ("turn-page",{198:"Keep it for your next sketch."}),
        ("finish",{146:PAID,171:"Read complete"}), ("reward",{121:"Points: 0",146:REWARD,171:"Cup selected"})], LABELS)
    assert finished == {BASIC:False, PAID:False, REWARD:True}
    assert read(progress)["payload"] == [1, ["smalltalk_02",GROUP], ["City"], []]
    assert read(slot/"save-desk-cup.json")["payload"] == [1,REWARD]
    saved_progress = progress.read_bytes()
    reopened = play(player, project, profile, output / "reopened", [
        (None,{146:REWARD}), ("desk",{146:REWARD}), ("paid",{146:PAID}), ("reward",{146:REWARD}),
        ("read",{198:"I found your pencil."}), ("turn-page",{198:"Keep it for your next sketch."}),
        ("finish",{121:"Points: 0",146:REWARD,171:"Read complete"})], LABELS)
    assert reopened == finished and progress.read_bytes() == saved_progress and ledger.read_bytes() == old_ledger
    after = view(output/"completed",4)
    assert ImageChops.difference(after,view(output/"reopened",0)).getbbox() is None
    assert ImageChops.difference(after,view(output/"reopened",3)).getbbox() is None
    assert ImageChops.difference(view(output/"left",4),view(output/"reopened",2)).getbbox() is None
    assert ImageChops.difference(after,view(output/"reopened",2)).getbbox() is not None
    save(output/"summary.json",dict(item=REWARD,requiredGroup=GROUP,initialProgress=existing,finalProgress=read(progress),
         left=closed,completed=finished,reopened=reopened,ledgerSha256=digest(ledger),
         selected=read(slot/"save-desk-cup.json"),sceneSha256=digest(root/"assets/menu.azurelevel"),
         walletSha256=digest(wallet),editorSha256=digest(editor),playerSha256=digest(player)))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("editor","player","wallet","project","profile","output"):
        parser.add_argument("--"+name, type=Path, required=True)
    args = parser.parse_args()
    run(args.editor.resolve(),args.player.resolve(),args.wallet.resolve(),args.project.resolve(),args.profile.resolve(),
        args.output.resolve())
