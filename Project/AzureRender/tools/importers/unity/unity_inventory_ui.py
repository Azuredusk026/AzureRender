"""Compile item cards from serialized controller/image references, without item identifiers in code."""
from __future__ import annotations

from collections import defaultdict
from html import escape

from unity_source import local


def catalog_icons(canvas, rows, spec):
    documents = {k: obj.data for k, obj in canvas.documents.items()}
    selectors = defaultdict(list)
    links = set()
    key, selector = spec["index"], spec["selector"]
    for ident, data in documents.items():
        if key in data and selector in data:
            selectors[str(data[key])].append(ident)
        if "controller" in spec:
            prefix, suffix = spec["controller"]
            for name, value in data.items():
                if isinstance(value, dict) and name.startswith(prefix) and name.endswith(suffix):
                    links.add(local(value))
    result = {}
    for row in rows:
        options = selectors[str(row["id"])]
        if len(options) > 1:
            options = [k for k in options if k in links]
            if len(options) != 1:
                raise ValueError("Ambiguous catalog icon " + row["key"])
        if not options:
            raise ValueError("Missing catalog controller " + row["key"])
        ui = documents.get(local(documents[options[0]][selector]), {})
        images = ui.get(spec["images"], [])
        image = documents.get(local(images[-1]), {}) if images else {}
        sprite = image.get("m_Sprite")
        asset = canvas.resolver(sprite) if sprite and local(sprite) != "0" else None
        if not asset:
            raise ValueError("Missing catalog sprite " + row["key"])
        result[row["key"]] = "assets:/" + asset
    return result


def bind_inventory(canvas, view):
    options = canvas.options
    config = options.get("inventory")
    if not config:
        return
    if "account" not in view:
        raise ValueError("A catalog needs project progress")
    view["inventory"] = {name: catalog_icons(canvas, options["master"][name], source)
                         for name, source in config["icons"].items()}
    view["inventory"]["messages"] = config["messages"]
    view["inventory"]["periods"] = list(options.get("residentLighting", []))
    canvas.css.extend([
        ".unity-form.inventory{left:2.1vw;top:0;width:31.5vw;height:43.3vw;background-color:#060818ce;}",
        ".inventory .form-title{padding-left:1.35vw;font-size:1.63vw;height:3.45vw;line-height:3.45vw;}",
        ".inv-tabs,.inv-time,.inv-footer,.inv-page,.inv-change{display:block;text-align:center;width:100%;}",
        ".inv-tabs,.inv-time{height:3.25vw;border-bottom:1px #9da8b973;}",
        ".inv-tabs .form-tab{width:14.3vw;margin-right:0.25vw;}",
        ".inv-quick,.inv-tile{display:inline-block;vertical-align:top;box-sizing:border-box;background-color:#242339bd;"
        "border:1px #6c6993ac;pointer-events:auto;padding:0;overflow:hidden;}",
        ".inv-quick{width:2.8vw;height:2.8vw;border-radius:1.4vw;margin:0 0.44vw;}",
        ".inv-quick:hover,.inv-tile:hover,.inv-quick.selected,.inv-tile.selected{background-color:#44436a;"
        "border-color:#63e5ed #f277c2 #b77fe5 #69e7f5;}",
        ".inv-grid{width:30.7vw;margin-top:0.24vw;margin-left:0.45vw;height:21.1vw;}",
        ".inv-tile{width:7.36vw;height:6.72vw;background-color:#1415244b;margin:0.11vw;"
        "border-color:transparent;border-radius:0.53vw;}",
        ".inv-tile.active{background-color:#65566c92;}",
        ".inv-tile.locked .inv-icon{opacity:0.45;}",
        ".inv-icon,.inv-symbol,.inv-caption{pointer-events:none;display:block;}",
        ".inv-icon{width:3.85vw;height:3.85vw;margin:0.13vw auto 0 auto;}",
        ".inv-quick .inv-symbol{width:2.2vw;height:2.2vw;margin:0 auto;}",
        ".inv-caption{width:100%;height:2.35vw;line-height:1.11vw;white-space:normal;word-break:break-word;"
        "text-align:center;font-size:0.97vw;color:#fff;overflow:hidden;}",
        ".inv-page{height:2.65vw;}",
        ".inv-number,.inv-point,.inv-value{display:inline-block;text-align:center;vertical-align:top;"
        "width:7vw;font-size:1.22vw;line-height:2.35vw;color:#eeeaff;}",
        ".inv-point{width:10vw;color:#ffdda9;}",
        ".inv-change .form-button{width:13vw;margin-left:0.7vw;}",
        ".inv-change{height:2.65vw;}",
        ".inv-footer{font-size:1vw;height:3.95vw;margin-top:0.24vw;"
        "line-height:1.28vw;color:#eaebfc;white-space:normal;word-break:break-word;overflow:hidden;}",
    ])


def _icon(w, suffix, op, value, uri, tile=False):
    path = escape(uri.removeprefix("assets:/"), quote=True)
    label = w.label(suffix+"-name", "", "inv-caption", "span") if tile else ""
    sprite = w.element(suffix+"-icon")
    image = f'<img id="{sprite}" class="{"inv-icon" if tile else "inv-symbol"}" src="{path}" />'
    button = w.button(suffix, "", "inv-tile" if tile else "inv-quick", op, value)
    return button.removesuffix("</button>") + image + label + "</button>"


def grid(w, icon):
    body = ['<div class="inv-grid">']
    for i in range(1, 13):
        body.append(_icon(w, f"choice-{i}", "select", i, icon, True))
    body.extend(['</div><div class="inv-page">', w.button("prev", "‹", "form-key", "page", -1),
                 w.label("page", "", "inv-number", "span"), w.button("next", "›", "form-key", "page", 1),
                 w.label("points", "", "inv-point", "span"), '</div><div class="inv-change">',
                 w.button("down", "–", "form-key", "delta", -1), w.label("value", "", "inv-value", "span"),
                 w.button("up", "+", "form-key", "delta", 1),
                 w.button("accept", "", "form-button", "accept", 1), "</div>", w.label("detail", "", "inv-footer"),
                 "</div>"])
    return "".join(body)


def environment_menu(w, view, title):
    config = w.canvas.options["inventory"]
    w.entry["form"] = "environment"
    icons = view["inventory"]["environments"]
    times = {name.casefold(): uri for name, uri in icons.items()}
    body = [w.begin("unity-form inventory", title), '<div class="inv-tabs">']
    for tab in ("windows", "sound"):
        body.append(w.button(tab, config[tab], "form-tab", "catalog", tab))
    body.append('</div><div class="inv-time">')
    for name in w.canvas.options["residentLighting"]:
        body.append(_icon(w, "time-"+name, "lighting", name, times[name.casefold()]))
    body += ["</div>", grid(w, next(iter(icons.values())))]
    return "".join(body)

def equipment_icons(master, models, resolver):
    names = {item["id"]: item["key"] for item in master["models"]}
    icons = {}
    for skin in master["skins"]:
        icon = models[names[skin["model"]]]
        if skin.get("thumbnail"):
            asset = resolver({"guid": skin["thumbnail"], "fileID": skin["fileID"]})
            if not asset:
                raise ValueError("Missing equipment thumbnail " + skin["key"])
            icon = "assets:/" + asset
        icons[skin["key"]] = icon
    return icons


def equipment_menu(w, view, title):
    inv = view["inventory"]
    if "skins" in inv:
        raise ValueError("Only one equipment menu is allowed")
    w.entry["form"] = "equipment"
    icons = inv["skins"] = equipment_icons(w.canvas.options["master"], inv["models"], w.canvas.resolver)
    w.canvas.css.extend([
        ".inv-sub{display:block;text-align:center;height:3.12vw;}",
        ".inv-sub .form-button{width:10vw;margin:0 0.6vw;}",
        ".inv-sub .inv-caption{display:inline-block;width:16vw;height:2.55vw;line-height:2.45vw;"
        "vertical-align:top;font-size:1.16vw;}",
        ".inventory .inv-sub .boundary{opacity:0;pointer-events:none;}",
        ".inventory .inv-change .boundary{opacity:0;pointer-events:none;}",
        ".inventory .inv-change .form-key{margin:0 0.3vw;}",
        ".inventory .inv-tile.active{border-color:#e9afdf;}",
        ".inventory .inv-tile.selected{border-color:#63e5ed #f277c2 #b77fe5 #69e7f5;}",
    ])
    return "".join([w.begin("unity-form inventory", title), '<div class="inv-sub">',
                    w.button("back", "‹", "form-key", "back", True),
                    w.label("slot", "", "inv-caption", "span"),
                    w.button("remove", inv["messages"]["remove"], "form-button", "remove", True),
                    '</div><div class="inv-sub">',
                    w.label("current", "", "inv-caption", "span"), "</div>", grid(w, next(iter(icons.values())))])
