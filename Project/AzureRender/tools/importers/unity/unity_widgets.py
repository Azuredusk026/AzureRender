"""Form controls share the same initially hidden RmlUi and input binding contract."""
import html
import re


class MenuWriter:
    def __init__(self, canvas, ids, entry):
        self.canvas, self.ids, self.entry = canvas, ids, entry
        self.key = entry["id"]

    def element(self, suffix):
        name = self.key + "-" + suffix
        if name in self.ids or not re.fullmatch(r"unity-[a-zA-Z0-9_-]{1,80}", name):
            raise ValueError("Invalid or duplicate form element " + name)
        self.ids.add(name)
        return name

    def label(self, suffix, caption, style, tag="div"):
        key = self.element(suffix)
        text = self.canvas.text.bind(key, caption) if caption else ""
        return f'<{tag} id="{key}" class="{style}">{html.escape(text)}</{tag}>'

    def button(self, suffix, caption, style, op, value, attributes=""):
        key = self.element(suffix)
        action = "ui.click:" + key
        text = self.canvas.text.bind(key, caption) if caption else ""
        self.entry["items"].append({"id": key, "op": op, "value": value})
        self.canvas.controls.append({"id": key, "source": self.key.removeprefix("unity-"), "name": suffix,
                                     "kind": "button", "initiallyVisible": False, "action": action, "menu": self.key})
        return (f'<button id="{key}" data-action="{action}" class="{style}"{attributes}>'
                f'{html.escape(text)}</button>')

    def begin(self, style, title):
        return (f'<div id="{self.key}" class="{style}" style="display:none">'
                f'<div id="{self.key}-title" class="form-title">{html.escape(title)}</div>'
                f'<button id="{self.key}-close" class="form-x" data-action="ui.close">×</button>')


def shared_styles(canvas):
    canvas.css.extend([
        ".unity-form{position:absolute;left:18.6vw;top:0;width:62.8vw;height:43vw;color:#ffffff;"
        "font-family:Noto Sans CJK SC;pointer-events:auto;z-index:15;background-color:#090b19d9;}",
        ".form-title{display:block;line-height:3.8vw;height:3.8vw;font-size:1.8vw;padding-left:2.1vw;}",
        ".form-x,.form-key,.form-tab,.form-button{background-color:#292a46bb;color:#f5f5ff;"
        "font-family:Noto Sans CJK SC;box-sizing:border-box;text-align:center;border-width:0;"
        "border-radius:0.4vw;padding:0;white-space:nowrap;overflow:hidden;text-overflow:ellipsis;"
        "pointer-events:auto;vertical-align:top;}",
        ".form-x{position:absolute;top:0.5vw;right:0.6vw;width:1.65vw;height:1.65vw;"
        "line-height:1.5vw;font-size:1.6vw;border-radius:1vw;}",
        ".form-key,.form-tab,.form-button{display:inline-block;background-color:#22223cda;"
        "border:1px #9096ad75;font-size:1.12vw;line-height:2.1vw;height:2.35vw;}",
        ".form-key{width:2.6vw;font-size:1.45vw;}",
        ".form-tab{border-width:1px;border-color:transparent;height:2.65vw;line-height:2.46vw;}",
        ".form-tab.selected,.form-button.selected,.form-key.selected{background-color:#363455;"
        "border-color:#52ccdf #ee6abf #877ec7 #57cadd;}",
        ".form-x:hover,.form-tab:hover,.form-key:hover,.form-button:hover{background-color:#524e73;color:#fff;}",
        ".form-key.boundary{opacity:0.42;pointer-events:none;}",
        ".form-tab:active,.form-key:active,.form-button:active{background-color:#69648a;}",
        ".form-foot{position:absolute;bottom:1.2vw;left:2vw;width:58.8vw;text-align:center;"
        "font-size:1.08vw;line-height:1.6vw;white-space:normal;color:#dfdff5;}",
    ])
