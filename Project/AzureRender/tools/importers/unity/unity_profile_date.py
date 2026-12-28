"""Resolve optional, one-time profile dates from a pair of serialized dialogs."""
from __future__ import annotations

from unity_desk import _field
from unity_source import local


def profile_menus(canvas):
    for menu in canvas.options.get("menus", []):
        spec = menu.get("anniversary")
        if not spec:
            yield menu
            continue
        data = canvas.options["master"]
        messages = spec["messages"]
        docs = canvas.documents
        if "calendar" not in data.get("episodes", {}) or menu.get("form") or menu.get("panel"):
            raise ValueError("A date dialog needs a profile menu and calendar")
        for lang in data["languages"]:
            if not all(data["text"].get(k, {}).get(lang, "").strip() for k in messages.values()):
                raise ValueError("Missing date label in " + lang)
            prompt = data["text"][messages["question"]][lang]
            if prompt.count("{0}") != 1 or prompt.count("{1}") != 1:
                raise ValueError("Invalid month and day prompt in " + lang)
        owner, = [d.data for d in docs.values() if spec["dialog"] in d.data and spec["confirmation"] in d.data]
        panel = docs[local(owner[spec["dialog"]])].data
        confirm = docs[local(owner[spec["confirmation"]])].data
        source = local(panel["m_GameObject"])
        link = local(confirm["m_GameObject"])
        fields = [docs[local(panel[name])].data for name in ("monthInputField", "dayInputField")]
        if (source == link or fields[0] is fields[1] or any(int(v["m_CharacterValidation"]) != 1
                or int(v["m_CharacterLimit"]) != 2 for v in fields)):
            raise ValueError("Expected distinct two-digit month and day fields")
        title = messages["title"]
        entry = dict(id=link, op="menu", value="unity-"+source, label=title)
        yield dict(menu, items=[*menu["items"], entry])
        yield dict(source=source, title=title, form="birthday", trigger=link, messages=messages)


def birthday_menu(writer, view, title, messages):
    if "account" not in view or "panels" not in view:
        raise ValueError("Expected a profile and panel input host")
    writer.entry.update(form="birthday", messages=messages)
    writer.canvas.css.extend([
        ".profile-date{left:32vw;top:13vw;width:36vw;height:23vw;border-radius:0.9vw;"
        "border:1px #b8b7d66b;background-color:#151529f5;}",
        ".profile-date .form-title{padding-left:1.65vw;font-size:1.45vw;}",
        ".profile-body,.profile-warning,.profile-fields,.profile-submit{display:block;margin:0 auto;"
        "text-align:center;width:32.8vw;font-size:1.1vw;line-height:1.55vw;white-space:pre-wrap;word-break:break-word;}",
        ".profile-body{height:4.8vw;}.profile-fields{height:4vw;}",
        ".profile-warning{position:absolute;top:13vw;left:1.6vw;font-size:1.02vw;color:#f6d9af;}",
        ".profile-part{display:inline-block;width:14vw;vertical-align:top;}",
        ".profile-name{display:block;font-size:1vw;color:#d0cfea;}",
        ".profile-part .panel-field{width:8vw;margin:0.25vw auto 0 auto;text-align:center;font-size:1.3vw;}",
        ".profile-submit{position:absolute;left:1.6vw;bottom:1.55vw;}",
        ".profile-submit .form-button{width:13vw;margin:0 0.4vw;}",
    ])
    html = [writer.begin("unity-form profile-date", title), writer.label("body", "", "profile-body"),
            f'<div id="{writer.element("fields")}" class="profile-fields">']
    for i, name in enumerate(("first", "second"), 1):
        html += ['<div class="profile-part">', writer.label("label"+str(i), "", "profile-name"),
                 _field(writer, name, '<input id="{}" type="text" maxlength="2" class="panel-field" />'), '</div>']
    html.extend(["</div>", writer.label("warning", messages["warning"], "profile-warning"),
                 '<div class="profile-submit">'])
    for op in ("review", "edit", "save"):
        start = '' if op == "review" else ' style="display:none"'
        html.append(writer.button(op, messages[op], "form-button", op, True, start))
    return "".join([*html, "</div></div>"])
