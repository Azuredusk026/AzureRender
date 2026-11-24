"""Install the localized player birthday controls into a prepared private room."""
import argparse
import json
from pathlib import Path
import shutil
import tempfile

from tools.npr_room.build_voice_room import localized_text_config
from tools.npr_room.catalog_storage import publish_directory
from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_geometry import copy_room_asset
from tools.npr_room.room_language import FIELDS, ui_strings

UI = {"title": "ui_profile_birthday_setting_title", "body": "ui_profile_birthday_setting_body",
      "confirm": "ui_profile_birthday_setting_comfirm", "warning": "ui_profile_birthday_setting_warning",
      "confirmed": "ui_profile_birthday_setting_confirmed", "ok": "ui_common_confirm_ok",
      "cancel": "ui_common_confirm_cancel", "month": "ui_label_month", "day": "ui_label_day",
      "error": "ui_common_error_body"}


def install(room, output, source, inventory):
    if output.exists() or output.resolve().is_relative_to(room.resolve()):
        raise ValueError("Expected a fresh destination outside the input room")
    story_hash = digest(inventory)
    if json.loads((room / "language-receipt.json").read_bytes())["storySHA256"] != story_hash:
        raise ValueError("Expected a localized room built from this story inventory")
    examples = Path(__file__).resolve().parents[2] / "examples/npr-room/assets"
    labels = ui_strings(json.loads(inventory.read_bytes())["localization"], UI.values())
    config = ["local birthday_config = {"]
    for name, key in UI.items():
        config.append(f"    {name} = {localized_text_config(labels[key], FIELDS)},")
    config.append("}")
    source_files = ("SettingBirthdayService.cs", "SetBirthdayDialog.cs", "SetBirthdayConfirmDialog.cs",
                    "PlayerProfileView.cs", "ProfileData.cs", "BirthdayUtility.cs", "LanguageSupplier.cs")
    scripts = source / "Assets/Scripts/Assembly-CSharp"
    origins = {}
    for name in source_files:
        original, = scripts.rglob(name)
        origins[name] = digest(original)
    program = (room / "assets/pomodoro.lua").read_text(encoding="utf-8")
    if "local birthday_config =" in program:
        raise ValueError("The room already contains birthday controls")
    for before, after in (
        ("local roomVoice\n", "local roomVoice, birthday\n"),
        ("    if new_work_choice then", "    if birthday_config then birthday = new_room_birthday(self, birthday_config, translate) end\n    if new_work_choice then"),
        ("    local languageChanged = roomLanguage and roomLanguage:update()",
         "    local languageChanged = roomLanguage and roomLanguage:update()\n    if birthday then birthday:update(languageChanged) end"),
    ):
        # Freshly assembled localized projects already include these optional module hooks.
        if after in program or ("birthday = new_room_birthday(" in program and before.strip() == "if new_work_choice then"):
            continue
        if program.count(before) != 1:
            raise ValueError(f"Missing birthday integration point: {before}")
        program = program.replace(before, after)
    program = "\n".join(config) + "\n" + (examples / "birthday-profile.lua").read_text(encoding="utf-8") + "\n" + program
    ui = (room / "assets/timer.rml").read_text(encoding="utf-8")
    style, panel = (examples / "birthday-profile.rml").read_text(encoding="utf-8").split("</style>\n", 1)
    anchor = '<div id="timer-controls">'
    if ui.count(anchor) != 1 or ui.count("</body>") != 1:
        raise ValueError("Expected the normal localized timer panel")
    ui = ui.replace("</style>", style + "</style>", 1).replace("</body>", panel + "\n</body>")
    ui = ui.replace(anchor, '<button id="birthday-open" data-action="birthday-open"></button>'
                    '<span id="birthday-date" style="display: none;"></span>\n' + anchor)
    descriptor = json.loads((room / "project.azureproject").read_bytes())
    controls = descriptor["runtime"]["input"]
    for action in ("open", "edit", "review", "ack", "submit", "cancel"):
        controls["birthday-" + action] = []
    with tempfile.TemporaryDirectory(prefix="birthday-profile-", dir=output.parent) as temporary:
        project = Path(temporary) / "room"
        assets = project / "assets"
        shutil.copytree(room / "assets", assets, copy_function=copy_room_asset, ignore=shutil.ignore_patterns(".azure"))
        for item in room.glob("*-receipt.json"):
            shutil.copyfile(item, project / item.name)
        write(project / "project.azureproject", descriptor)
        (assets / "pomodoro.lua").write_text(program, encoding="utf-8", newline="\n")
        (assets / "timer.rml").write_text(ui, encoding="utf-8", newline="\n")
        write(project / "birthday-receipt.json", {"schemaVersion": 1, "storySHA256": story_hash,
                                                  "sourceSHA256": origins, "ui": UI})
        publish_directory(project, output)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    for name in ("room", "output", "source", "inventory"):
        cli.add_argument("--" + name, type=Path, required=True)
    install(**vars(cli.parse_args()))
