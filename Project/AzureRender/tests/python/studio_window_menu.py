"""Use real Window menu items and verify the project-scoped registration."""
from editor_test_host import EditorHost


class StudioHost(EditorHost):
    observations = {"document.dirty", "plugin.describe", "ui.describe", "ui.measure"}

    def edit(self, command, passed=True, **parameters):
        # Asset refresh can race the version query. Repeat observations only.
        if not passed or command not in self.observations or parameters:
            return super().edit(command, passed, **parameters)
        for attempt in range(3):
            try:
                return super().edit(command)
            except AssertionError as error:
                if "StaleVersion" not in str(error) or attempt == 2:
                    raise
                self.frames(4)


CATEGORIES = {"General": "general", "Rendering": "render", "Animation": "animation",
              "Audio": "audio", "UI Toolkit": "ui", "Narrative": "narrative",
              "Effects": "effects", "Analysis": "analysis"}


def open_plugin_panel(host, panel):
    groups = host.edit("plugin.describe")["windowGroups"]
    categories = [name for name, panels in groups.items() if panel in panels]
    assert len(categories) == 1, (panel, groups)
    host.click("menu.View")
    host.click("menu.window." + CATEGORIES[categories[0]])
    assert "panel." + panel in host.workspace()["widgets"], (panel, groups)
    host.click("panel." + panel)
