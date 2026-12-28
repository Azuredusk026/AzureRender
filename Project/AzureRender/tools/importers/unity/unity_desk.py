"""Generate a month grid and day editor from shared, declarative tool bindings."""
from __future__ import annotations


def desk_options(canvas, view):
    config = canvas.options.get("journal")
    if not config:
        return
    if "account" not in view or len(config["week"]) != 7 or len(set(config["week"])) != 7:
        raise ValueError("A journal requires an account and seven distinct weekdays")
    roles, used = {}, set()
    for menu in canvas.options["menus"]:
        panel = menu.get("panel", {})
        if panel.get("kind") not in ("memo", "list"):
            continue
        key = "notes" if panel["kind"] == "memo" else "habits" if panel.get("daily") else "tasks"
        if key in roles or panel["slot"] in used:
            raise ValueError("Expected distinct journal slots")
        used.add(panel["slot"])
        roles[key] = {"slot": panel["slot"], "id": "unity-" + menu["source"],
                      "limit": panel.get("limit", 48 if key == "notes" else 5)}
    if set(roles) != {"notes", "tasks", "habits"}:
        raise ValueError("Incomplete calendar tool bindings")
    view["journal"] = dict(roles, week=config["week"])


def _field(w, name, element, blur=None):
    key = w.element(name)
    w.canvas.controls.append({"source": w.key.removeprefix("unity-"), "id": key, "kind": "input",
                              "name": name, "initiallyVisible": False, "menu": w.key})
    if blur:
        w.canvas.controls[-1]["action"] = blur
    return element.format(key, blur=blur)


def calendar_menu(w, view, title):
    if not view.get("journal") or view["journal"].get("calendar"):
        raise ValueError("Expected one linked calendar")
    config = w.canvas.options["journal"]
    w.entry["form"] = "calendar"
    view["journal"]["calendar"] = w.key
    w.canvas.css.extend([
        ".date-grid{position:absolute;left:1.8vw;top:5vw;width:31.7vw;}",
        ".date-nav,.date-row{display:block;width:100%;white-space:nowrap;}",
        ".date-nav{height:4.2vw;text-align:center;}",
        ".date-row{line-height:0;}",
        ".date-nav .form-button{width:13vw;margin-left:1.3vw;margin-right:1.3vw;}",
        ".date-week,.date-cell{display:inline-block;box-sizing:border-box;width:4.25vw;margin-right:0.2vw;"
        "text-align:center;vertical-align:top;color:#e8eaff;font-size:1.1vw;white-space:nowrap;overflow:hidden;}",
        ".date-week{height:2.4vw;line-height:2.4vw;color:#bec5ea;}",
        ".date-cell{height:3.8vw;line-height:3.6vw;margin-bottom:0.3vw;border-radius:0.6vw;font-size:1.28vw;"
        "border:1px transparent;background-color:#212338bd;pointer-events:auto;padding:0;}",
        ".date-cell:hover{background-color:#575272;}",
        ".date-cell.blank{background-color:transparent;pointer-events:none;}",
        ".date-cell.today{border-color:#84d1f8;}",
        ".date-cell.recorded{color:#ffc890;}",
        ".date-cell.selected{background-color:#a69de8;color:#161326;}",
        ".date-detail{position:absolute;top:4.35vw;right:2.1vw;width:24.5vw;}",
        ".date-heading,.date-section,.date-lines,.date-feedback{display:block;line-height:1.7vw;font-size:1.05vw;}",
        ".date-heading{font-size:1.56vw;line-height:2.5vw;}",
        ".date-section{margin-top:0.38vw;color:#cad0fb;}",
        ".date-lines{height:4.1vw;overflow:auto;white-space:pre-wrap;word-break:break-word;}",
        ".date-detail textarea.panel-field{height:6vw;}",
        ".date-detail .form-button{width:48%;margin-top:0.65vw;margin-right:1%;}",
        ".date-detail .date-feedback{font-size:0.98vw;}",
        ".date-grid .date-today{width:10vw;margin:1vw 10.5vw;}",
    ])
    out = [w.begin("unity-form calendar", title),
           '<div class="date-grid"><div class="date-nav">',
           w.button("prev", "‹", "form-key", "month", -1),
           w.button("month", "", "form-button", "month", 0),
           w.button("next", "›", "form-key", "month", 1), "</div>"]
    out.append('<div class="date-row">')
    for i in range(7):
        out.append(w.label("weekday-" + str(i), "", "date-week", "span"))
    out.append("</div>")
    for week in range(6):
        out.append('<div class="date-row">')
        for i in range(week * 7 + 1, week * 7 + 8):
            out.append(w.button("day-" + str(i), "", "date-cell", "date", i))
        out.append("</div>")
    out.extend([w.button("today", config["today"], "form-button date-today", "month", 0), "</div>",
                '<div class="date-detail">', w.label("selected", "", "date-heading"),
                w.label("work-title", config["work"], "date-section"),
                _field(w, "work", '<input type="text" id="{}" class="panel-field" maxlength="8" />')])
    for area in ("todo", "habits"):
        out.extend([w.label(area+"-title", config[area], "date-section"), w.label(area, "", "date-lines")])
    out.extend([w.label("diary-title", config["diary"], "date-section"),
                _field(w, "diary", '<textarea id="{}" class="panel-field" maxlength="1000"></textarea>'),
                w.button("save", config["save"], "form-button", "save", True),
                w.button("revert", config.get("revert", "↶"), "form-button", "revert", True),
                w.label("status", "", "date-feedback"), "</div></div>"])
    return "".join(out)
