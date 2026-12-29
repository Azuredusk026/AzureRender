"""Observe a scene from Play to Stop using public editor validation calls."""

import json
import time


def value(snapshot, group, name):
    rows = [f for f in snapshot["fields"] if f["group"] == group and f["name"] == name]
    if len(rows) != 1:
        raise AssertionError((group, name, snapshot))
    return rows[0]


def read(host):
    current = host.edit("script.watch")
    if not (current["playing"] and current["enabled"] and not current["truncated"] and not current["skipped"]):
        raise AssertionError(current)
    return current


class EditorPlayback:
    def __init__(self, host, level, proof):
        self.host = host
        self.level = level
        self.steps = proof.setdefault("play", [])
        host.click("story.play-story")
        deadline = time.monotonic() + 30
        while True:
            state = self._state()
            if state["levelReference"] == level and not state["loading"]:
                self.revision = state["levelRevision"]
                break
            assert time.monotonic() < deadline, state
            host.frames()

    def _state(self):
        state = json.loads(self.host.query("game.state"))
        assert not state["scriptErrors"] and not state["loadError"] and not state["presentationErrors"], state
        return state

    def expect(self, node, frozen, action=None, frames=10, **variables):
        if action:
            result = self.host.call("input", domain="game-ui", event={"action": "click", "target": action})
            assert result["clicked"] == action, result
        self.host.frames(frames)
        state = self._state()
        assert not state["loading"] and state["levelReference"] == self.level, state
        assert self.revision == state["levelRevision"], state
        watch = read(self.host)
        assert value(watch, "story", "node")["value"] == node, watch
        assert value(watch, "story", "frozen")["value"] is frozen, watch
        for name, expected in variables.items():
            observed = value(watch, "variables", name)["value"]
            assert observed == expected and isinstance(observed, bool) == isinstance(expected, bool), watch
        seconds = value(watch, "story", "seconds")["value"]
        assert not frozen or seconds == 0, watch
        self.steps.append(dict(revision=self.revision, action=action, node=node, variables=variables,
                               frozen=frozen, time=seconds))

    def stop(self):
        self.host.click("stop")
        assert self.host.workspace()["previewMode"] == "edit" and not self.host.edit("script.watch")["fields"]
