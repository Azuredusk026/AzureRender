"""Bind the two environment grids to the same local purchase and grant records."""

import hashlib
from pathlib import Path
import re

from .room_desk_book import local_input
from .room_parity_audit import checked, load, require
from .room_story_windows import AMBIENT, AMBIENT_SHA, scope_city


WALLET = Path(__file__).resolve().parents[2] / "examples/npr-room/assets/room-wallet.lua"
OFFERS = Path(__file__).with_name("room_window_offer.lua")
GRANT = "Assets/Scripts/Assembly-CSharp/Bulbul/OneTimePointGrantService.cs"
CATALOG = "source-lock/unlock-catalog.json"
GRANT_HASH = "873007f90106130831f819151f22d2ba9a6ae844720318d0bed45536c1c55050"
CATALOG_HASH = "326bb0be2016dbf1a3d8ba7f3e2b81c1de39c2e96a6762ae08da3121dca3afea"


def digest(text):
    return hashlib.sha256(text.encode("utf8")).hexdigest()


def bind(program, catalog):
    require(digest(program) == AMBIENT_SHA, "Unexpected environment controller")
    wallet_line, = [line for line in program.splitlines() if line.startswith("local wallet_catalog = ")]
    prices = {name: int(price) for name, price in re.findall(r'\["(\w+)"\]=\{(\d+),""\}', wallet_line)}
    rules = catalog["environment"]
    purchases = {name: rule["cost"] for name, rule in rules.items() if rule["policy"] == "purchase"}
    require(len(rules) == 46 and len(prices) == 7 and prices == purchases, "Environment price mismatch")

    def edit(old, new):
        nonlocal program
        require(program.count(old) == 1, "Ambiguous environment binding: " + old[:60])
        program = program.replace(old, new)

    begin = program.index("function new_room_wallet(")
    end = program.index("local environment_access = ", begin)
    edit(program[begin:end], WALLET.read_text(encoding="utf8").rstrip() + "\n\n")
    edit("local access, wallet, confirmPurchase, cityWindow",
         "local access, wallet, confirmPurchase, cityWindow, firstPoints, grantPending")
    edit("if new_room_wallet and wallet_catalog then wallet = new_room_wallet(self, wallet_catalog) end",
         """firstPoints = new_room_first_points(self, "20251225000000", 10000)
    grantPending = true
    wallet = new_room_wallet(self, wallet_catalog, function() return firstPoints:credit() end)""")
    edit("if access then access:refresh() end\n            displayPage(0)",
         "firstPoints:ensure()\n            if access then access:refresh() end\n            displayPage(0)")
    edit("local scenery_catalog\n", "local scenery_catalog\n" + OFFERS.read_text(encoding="utf8") + "\n")
    # Staged script initialization cannot commit a conditional save.
    edit("    normal_ambient_update(dt)", """    if grantPending then
        grantPending = false
        firstPoints:ensure()
    end
    if not updateWindowOffer() then normal_ambient_update(dt) end""")
    edit("local refresh_window_menu = self:pressed(\"room-window-options-toggle\")",
         """local refresh_window_menu = self:pressed("room-window-options-toggle")
        or self:pressed("ambient-purchase-confirm")""")
    edit("if self:pressed(action) then scenery_catalog:select(id); break end",
         "if self:pressed(action) then chooseWindow(id); break end")
    edit('self:find("room-buy-item"):audio_play()', 'self:find("room-buy-item"):try_audio_play()')
    require(len(program.encode("utf8")) < 128 * 1024, "Environment script budget exceeded")
    return program


def assemble(source, dev, sources, edits):
    checked(local_input(source, GRANT), GRANT_HASH)
    lock = local_input(dev, CATALOG)
    checked(lock, CATALOG_HASH)
    require(AMBIENT in sources and AMBIENT not in edits, "Expected one environment controller")
    text = scope_city(bind(sources[AMBIENT].read_text(encoding="utf8"), load(lock)))
    return {**edits, AMBIENT: text}, digest(text)


def verify(inventory, files):
    name = inventory["environmentShop"]
    overrides = inventory["overrides"]
    require(type(overrides) is list and type(name) is str and re.fullmatch("[0-9a-f]{64}", name)
            and files.get(AMBIENT) == name
            and name != AMBIENT_SHA and inventory.get("storyWindows") is True and overrides.count(AMBIENT) == 1,
            "Missing environment shop bindings")
    return dict(inventory, overrides=[key for key in overrides if key != AMBIENT])
