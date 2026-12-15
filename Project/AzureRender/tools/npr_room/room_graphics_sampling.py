"""Opt-in scene sampling requests for the detached Room graphics preview."""

from copy import deepcopy

from .room_graphics_options import assemble_preview
from .room_ui_project import replace_once


WINDOW = "room-display-window"
PRESENTATION = "azure.window-presentation"
SAMPLING = "azure.scene-sampling"

# The host owns explicit configuration precedence and target allocation.
# Only run this preview against a host that registers azure.scene-sampling.
PUBLISH = """
local function publishSavedScale()
    local sampling = "azure.scene-sampling"
    if window:has(sampling) and window:get(sampling, "scalePercent") ~= percent then
        window:set(sampling, "scalePercent", percent)
    end
end

"""


def attach_sampling(level):
    """Return a detached level with exactly one sampling request source."""
    result = deepcopy(level)
    nodes = result.get("nodes")
    if not isinstance(nodes, list) or not all(isinstance(n, dict) and isinstance(n.get("components", {}), dict)
                                               for n in nodes):
        raise ValueError("Expected level nodes")
    windows = [n for n in nodes if n.get("id") == WINDOW]
    if len(windows) != 1:
        raise ValueError("Expected one display window")
    components = windows[0].get("components", {})
    window = components.get(PRESENTATION)
    if not isinstance(window, dict) or window.get("type") != PRESENTATION or window.get("version") != 1:
        raise ValueError("Expected window presentation v1")
    if any(SAMPLING in n.get("components", {}) for n in nodes):
        raise ValueError("Existing scene sampling request")
    components[SAMPLING] = {"type": SAMPLING, "version": 1, "data": {"scalePercent": 100}}
    return result


def sampling_controller(program):
    marker = "local function loadOptions()"
    program = replace_once(program, marker, PUBLISH + marker)
    loaded = "        quality, percent = math.floor(data[2]), math.floor(data[3])"
    program = replace_once(program, loaded, loaded + "\n        publishSavedScale()")
    committed = "        if persist(graphicsSlot, {1, selected, scale}) then\n            quality, percent = selected, scale"
    return replace_once(program, committed, committed + "\n            publishSavedScale()")


def assemble_sampling_preview(project, level, document, controller):
    candidate, markup, program = assemble_preview(project, document, controller)
    return candidate, attach_sampling(level), markup, sampling_controller(program)
