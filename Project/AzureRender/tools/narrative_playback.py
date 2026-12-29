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

    def expect(self, node, frozen, action=None, frames=10, *, at_seconds=None, **variables):
        assert at_seconds is None or (not frozen and at_seconds >= 0)
        if action:
            result = self.host.call("input", domain="game-ui", event={"action": "click", "target": action})
            assert result["clicked"] == action, result
        self.host.frames(frames)
        # LevelSession also reports its periodic asset scan as loading.
        # Keep the scene identity fixed through every observation. Never
        # re-send input while waiting for a scan or an authored cue.
        deadline = time.monotonic() + 8
        scans = 0
        cue_seen = False
        while True:
            state = self._state()
            assert state["levelReference"] == self.level and state["levelRevision"] == self.revision, state
            if state["loading"]:
                scans += 1
            else:
                watch = read(self.host)
                assert value(watch, "story", "node")["value"] == node, watch
                assert value(watch, "story", "frozen")["value"] is frozen, watch
                seconds = value(watch, "story", "seconds")["value"]
                if at_seconds is None:
                    break
                # The module may run after the director took its watch
                # snapshot. Observe the next tick as well, then check the
                # exact values once, without waiting for a desired result.
                if cue_seen:
                    assert seconds >= at_seconds, watch
                    break
                cue_seen = seconds >= at_seconds
            assert time.monotonic() < deadline, (node, at_seconds, state)
            self.host.frames(2)
        for name, expected in variables.items():
            observed = value(watch, "variables", name)["value"]
            assert observed == expected and isinstance(observed, bool) == isinstance(expected, bool), watch
        assert not frozen or seconds == 0, watch
        self.steps.append(dict(revision=self.revision, action=action, node=node, variables=variables,
                               frozen=frozen, time=seconds, after=at_seconds, scanPolls=scans))

    def stop(self):
        self.host.click("stop")
        assert self.host.workspace()["previewMode"] == "edit" and not self.host.edit("script.watch")["fields"]
