"""Author a point-purchased window and replay its purchase, toggles and restored flags."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import argparse
from copy import deepcopy
import json
import math
import os
from pathlib import Path

from PIL import Image, ImageDraw
from test_editor_decoration_shop import funded, play, slot_folder
from test_editor_reply_locales import component, write_tone
from project_data import digest, read, save
from test_editor_valentine_window import FIXTURE, author, image_at, panel, project_with_window
from test_editor_window_deadline import landscape

NAME = "FerrisWheel"
PRICE = 1000
LABELS = ["", "Wheel on", "Wheel off", "Park on", "Park off", "Confirm", "Price: 1000", "Purchased",
          "Not enough points", "Selected", "Points: 0", "Points: 999", "Points: 1000"]


def fixture(root, rules):
    project = project_with_window(root, NAME, ["wheel", "park", "confirm"])
    assets = project.parent / "assets"
    level = read(assets / "menu.azurelevel")
    level["nodes"][0]["components"]["azure.audio-source"] = component(
        "azure.audio-source", asset="assets:/buy.wav", autoplay=False, loop=False)
    park = deepcopy(level["nodes"][1])
    park.update(id="Park")
    park["components"]["azure.transform"]["data"]["translation"] = [.8, 0, -1]
    park["components"]["azure.renderable"]["data"]["visible"] = True
    level["nodes"].append(park)
    save(assets / "menu.azurelevel", level)
    write_tone(assets / "buy.wav", 784)
    landscape(assets / "park.png", "#bfe8ee", "#399367", "#95ae75")
    art = Image.new("RGB", (160, 72), "#294566")
    draw = ImageDraw.Draw(art)
    draw.line([(66,69),(80,31),(95,69)], fill="#f0bb8f", width=3)
    draw.ellipse((54,5,106,57), outline="#fdde84", width=2)
    for i in range(8):
        a = i * math.tau / 8
        x, y = 80 + round(26*math.cos(a)), 31 + round(26*math.sin(a))
        draw.line((80,31,x,y), fill="#fdde84")
        draw.rectangle((x-3,y,x+3,y+4), fill="#fd876f")
    art.save(assets / "wheel.png")
    panel(assets, LABELS,
          '<button id="wheel" data-action="wheel" style="top:4px">Ferris wheel</button>'
          '<button id="park" data-action="park" style="top:28px">Park</button>'
          '<div class="line" style="top:52px"></div>'
          '<button id="confirm" data-action="confirm" style="top:52px">Confirm</button>'
          '<div class="line" id="balance" style="top:80px"></div>'
          '<div class="line" id="wheel-state" style="top:104px"></div>'
          '<div class="line" id="park-state" style="top:128px"></div>'
          '<div class="line" id="status" style="top:152px"></div>'
          '<img id="park-art" src="park.png"/><img id="wheel-art" src="wheel.png"/>')
    row = dict(ItemType=NAME, IsMobileDemoUserLockedTarget=0, ConditionsType="PointPurchase", UnlockExpire="0",
               Arg1=str(PRICE), Arg2="0", Arg3="0")
    fields = ", ".join(f"{key} = {json.dumps(value)}" for key, value in row.items())
    scripts = ["ambient-access.lua", "room-window.lua", "room-wallet.lua"]
    controller = (f"local item = {{{fields}}}\n"
                  'local expires = item.UnlockExpire == "0" and "" or item.UnlockExpire\n'
                  'local policies = {PointPurchase = "purchase"}\n'
                  'local environment_access = {{policies[item.ConditionsType], item.Arg1, expires, item.ItemType}}\n' +
                  "\n".join((rules / name).read_text(encoding="utf-8") for name in scripts) + "\n" +
                  (FIXTURE / "paid.lua").read_text(encoding="utf-8"))
    return project, row, controller, scripts


def run(editor, player, rules, root):
    root.mkdir(parents=True, exist_ok=False)
    os.environ["AZURERENDER_RESOURCE_ROOT"] = str(root)
    project, row, final, scripts = fixture(root, rules)
    assets = project.parent / "assets"
    field = f'Arg1 = "{PRICE}"'
    assert final.count(field) == 1
    edited = author(editor, project, root, final.replace(field, 'Arg1 = "1200"'), final)
    short, exact = root / "short-profile", root / "exact-profile"
    funded(short, project, PRICE-1)
    funded(exact, project, PRICE)
    short_dir, bought, swap, restored = [root / name for name in ("short", "purchase", "switch", "restored")]
    off, on = {NAME:False,"Park":True}, {NAME:True,"Park":False}
    rows = {}
    rows["short"] = play(player, project, short, short_dir, [
        ("wheel",{52:"",80:"Points: 999",104:"Wheel off",128:"Park on",152:"Not enough points"})], LABELS)
    assert rows["short"] == off and image_at(short_dir, 0, assets / "park.png")
    assert not (slot_folder(short, project) / "save-room-purchases.json").exists()
    rows["purchase"] = play(player, project, exact, bought, [
        ("wheel",{52:"Confirm",80:"Points: 1000",104:"Wheel off",128:"Park on",152:"Price: 1000"}),
        ("confirm",{52:"",80:"Points: 0",104:"Wheel on",128:"Park on",152:"Purchased"}),
        ("park",{80:"Points: 0",104:"Wheel on",128:"Park off"})], LABELS, expected_chimes=1)
    assert rows["purchase"] == on
    assert all(image_at(bought, i, assets / name) for i, name in enumerate(["park.png","wheel.png","wheel.png"]))
    buy_log = (bought / "player.log").read_text(encoding="utf-8")
    decoded = [Path(line.split("Decoded source: ", 1)[1]) for line in buy_log.splitlines() if "Decoded source: " in line]
    assert decoded == [assets / "buy.wav"], decoded
    slot = slot_folder(exact, project)
    ledger, pref = slot / "save-room-purchases.json", slot / "save-room-windows.json"
    expected = [1, [[NAME, PRICE]]]
    assert read(ledger)["payload"] == expected
    ledger_hash = digest(ledger)
    before = read(pref)["payload"]
    assert before == [1, [[NAME, True], ["Park",False]]]
    rows["switch"] = play(player, project, exact, swap, [
        (None,{80:"Points: 0",104:"Wheel on",128:"Park off"}),
        ("wheel",{52:"",80:"Points: 0",104:"Wheel off",128:"Park off"}),
        ("park",{80:"Points: 0",104:"Wheel off",128:"Park on"})], LABELS)
    assert rows["switch"] == off and image_at(swap, 0, assets / "wheel.png") and image_at(swap, 2, assets / "park.png")
    assert all(not image_at(swap, 1, assets / name) for name in ("wheel.png","park.png"))
    after = read(pref)["payload"]
    assert after == [1, [[NAME,False],["Park",True]]] and digest(ledger) == ledger_hash
    rows["restored"] = play(player, project, exact, restored, [
        (None,{80:"Points: 0",104:"Wheel off",128:"Park on"}),
        ("wheel",{52:"",80:"Points: 0",104:"Wheel on",128:"Park on",152:"Selected"})], LABELS)
    assert rows["restored"] == {NAME:True,"Park":True} and digest(ledger) == ledger_hash
    assert image_at(restored, 0, assets / "park.png") and image_at(restored, 1, assets / "wheel.png")
    assert read(pref)["payload"] == [1, [[NAME,True],["Park",True]]]
    save(root / "summary.json", dict(row=row, editor=edited, playerCases=rows, ledger=expected, ledgerSha256=ledger_hash,
         afterPurchase=before, afterSwitch=after, final=read(pref)["payload"], audioStarts=[0,1,0,0],
         purchaseSound=decoded[0].name, media={n:digest(assets/n) for n in ("wheel.png","park.png","buy.wav")},
         rules={name:digest(rules/name) for name in scripts}, editorSha256=digest(editor), playerSha256=digest(player)))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("editor","player","rules","output"):
        parser.add_argument("--" + key, type=Path, required=True)
    a = parser.parse_args()
    run(a.editor.resolve(), a.player.resolve(), a.rules.resolve(), a.output.resolve())
