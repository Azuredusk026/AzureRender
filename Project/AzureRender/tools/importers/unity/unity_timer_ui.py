"""Draw the template editor using the serialized slot order and input constraints."""
from unity_desk import _field


def preset_menu(w, view, title):
    timers = view.get("timers", {})
    storage = timers.get("storage")
    if (not storage or storage["panel"] != w.key or w.entry.get("edit") != timers["interval"]["idle"]
            or w.entry["trigger"] != timers["interval"]["edit"]):
        raise ValueError("Timer templates require the matching interval panel")
    labels = w.canvas.options["timers"]["persistence"]["labels"]
    w.entry["form"] = "timerPresets"
    w.canvas.css.extend([
        ".timer-selected{pointer-events:none;}",
        ".timer-book.unity-form{left:16vw;top:8vw;width:60vw;height:32vw;border-radius:0.9vw;"
        "background-color:#171830ed;}",
        ".timer-line{display:block;height:3.55vw;margin-left:1.8vw;white-space:nowrap;}",
        ".timer-head{height:2.45vw;}",
        ".timer-rows{height:18.3vw;overflow-y:auto;overflow-x:hidden;}",
        ".timer-line .timer-cell{display:inline-block;vertical-align:top;box-sizing:border-box;"
        "width:7.55vw;height:2.6vw;margin:0 0.68vw 0 0;line-height:2.4vw;text-align:center;"
        "font-size:1.06vw;color:#d8d8ef;white-space:nowrap;overflow:hidden;text-overflow:ellipsis;}",
        ".timer-line .timer-name{width:21vw;text-align:left;}",
        ".timer-line input.timer-cell{font-family:Noto Sans CJK SC;line-height:1.45vw;"
        "color:#ffffff;background-color:#343454;pointer-events:auto;border:1px #8182aa;"
        "border-radius:0.35vw;padding:0.42vw 0.5vw;}",
        ".timer-line input.timer-cell:focus{border-color:#dec6ff;}",
        ".timer-line .timer-start{width:8.55vw;background-color:#584e85;color:#fff;}",
        ".timer-line .timer-start:hover{background-color:#7869a3;}",
        ".timer-foot{display:block;position:absolute;bottom:1.45vw;right:2.3vw;}",
        ".timer-save.form-button{width:12vw;}",
        ".timer-error{display:inline-block;width:36vw;color:#ffc6c0;font-size:1.03vw;"
        "line-height:2.35vw;vertical-align:top;}",
    ])
    out = [w.begin("unity-form timer-book", title), '<div class="timer-line timer-head">']
    fields = ("name", "loops", "work", "rest")
    for field in fields:
        out.append(w.label("head-" + field, labels[field], "timer-cell timer-" + field))
    out.append('</div><div class="timer-rows">')
    for index, slot in enumerate(storage["slots"], 1):
        out.append('<div class="timer-line">')
        for field in fields:
            out.append(_field(w, slot + "-" + field, '<input type="text" id="{}" class="timer-cell timer-'
                              + field + '" maxlength="' + str(storage["lengths"][field])
                              + '" data-action-on-blur="{blur}"/>', "ui.click:" + w.key + "-blur"))
        out.append(w.button(slot + "-start", labels["play"], "form-button timer-cell timer-start", "start", index))
        out.append("</div>")
    out.append('</div><div class="timer-foot">')
    out.append(w.label("error", labels["error"], "timer-error"))
    out.append(w.button("save", labels["confirm"], "form-button timer-save", "save", True))
    out.append("</div></div>")
    return "".join(out)
