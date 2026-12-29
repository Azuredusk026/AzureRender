"""Windowed Player sessions for save, media and narrative replay."""
from contextlib import contextmanager
import json
import os
from pathlib import Path
import secrets
import subprocess
import time

from run_playable_long_run import NativeWindow
from validation_endpoint import exchange, wait_for_endpoint


def startup_level(project, override):
    if override is not None:
        return override
    return json.loads(Path(project).read_bytes())["startupScene"]


class PlayerSession:
    def __init__(self, process, address, token, output, resources, expected_errors, observe):
        self.process = process
        self.address = address
        self.token = token
        self.output = output
        self.resources = resources
        self.expected_errors = expected_errors
        self.observe = observe
        self.window = NativeWindow(process.pid)

    def request(self, op, **fields):
        return exchange(self.address, self.token, dict(op=op, **fields))

    def call(self, op, **fields):
        reply = self.request(op, **fields)
        if not reply["passed"]:
            raise AssertionError(reply)
        return reply.get("value")

    def state(self, payload):
        state = json.loads(payload)
        unexpected = [error for error in state["presentationErrors"] if error not in self.expected_errors]
        if state["scriptErrors"] or state["loadError"] or unexpected:
            raise AssertionError(state)
        return state

    def check(self):
        state = self.state(self.call("query", name="game.state"))
        if self.observe is not None:
            self.observe(state)
        return state

    def wait(self, level, deadline):
        while self.process.poll() is None and time.monotonic() < deadline:
            try:
                reply = self.request("query", name="game.state")
            except (TimeoutError, ConnectionError):
                continue
            if not reply["passed"] and reply.get("code") == "Timeout":
                continue
            if not reply["passed"]:
                raise AssertionError(reply)
            state = self.state(reply["value"])
            if state["levelReference"] == level and not state["loading"]:
                break
            time.sleep(.05)
        else:
            raise AssertionError((self.process.poll(), "Player did not load the requested level", level))
        if not self.window.find():
            raise AssertionError(f"Missing Player window for PID {self.process.pid}")
        title = self.window.title()
        if title != "AzureRender":
            raise AssertionError((self.process.pid, title))
        self.call("wait-frames", frames=5)

    def click(self, target, wait=0):
        deadline = time.monotonic() + wait
        while True:
            reply = self.request("input", domain="game-ui", event={"action": "click", "target": target})
            if reply["passed"]:
                break
            retryable = (reply.get("code") == "InvalidRequest"
                         and reply.get("message") in ("Game UI target is outside the viewport",
                                                      "Game UI target has no pointer interaction"))
            if not retryable or time.monotonic() >= deadline:
                raise AssertionError(reply)
            if self.observe is not None:
                self.check()
            time.sleep(.25)
        if reply["value"]["clicked"] != target:
            raise AssertionError((target, reply))
        self.call("wait-frames", frames=4)
        self.check()

    def press(self, key, domain="game-ui"):
        for down in (True, False):
            self.call("input", domain=domain, event={"action": "key", "key": key, "down": down})
            if domain == "game":
                self.call("wait-frames", frames=2)

    def type_text(self, value):
        for character in value:
            if character == "\n":
                self.press(257)
            else:
                self.call("input", domain="game-ui", event={"action": "character", "value": ord(character)})

    def screenshot(self, filename="player.png"):
        label = "player-session-" + secrets.token_hex(8)
        if not self.call("screenshot", label=label)["scheduled"]:
            raise AssertionError(f"Player rejected capture {label}")
        capture = self.resources / "captures" / (label + ".png")
        deadline = time.monotonic() + 12
        while not capture.is_file():
            if self.process.poll() is not None:
                raise AssertionError(f"Player exited before capture {label}")
            if time.monotonic() >= deadline:
                raise TimeoutError(f"No Player screenshot at {capture}")
            time.sleep(.03)
        self.call("wait-frames", frames=1)
        return capture.rename(self.output / filename)

    def finish(self, expected_audio_starts, exit_target):
        state = self.check()
        if expected_audio_starts is not None and state["audioStarts"] != expected_audio_starts:
            raise AssertionError(state)
        if not self.window.find():
            raise AssertionError(f"Player window for PID {self.process.pid} closed unexpectedly")
        if exit_target is None:
            self.window.close()
        else:
            event = {"action": "click", "target": exit_target}
            result = self.call("input", domain="game-ui", event=event)
            if result["clicked"] != exit_target:
                raise AssertionError((exit_target, result))
        code = self.process.wait(timeout=45)
        if code:
            raise AssertionError(f"Player exited with status {code}")


@contextmanager
def playing(player, project, resources, profile, output, expected_audio_starts=None,
            level_reference=None, *, on_ready=None, on_state=None, player_args=(),
            expected_presentation_errors=(), exit_target=None, startup_timeout=None):
    level = startup_level(project, level_reference)
    output.mkdir()
    endpoint = output / "endpoint.json"
    token = secrets.token_hex(32)
    env = dict(os.environ, AZURE_PLAYER_TEST_TOKEN=token)
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = 0
    command = [
        str(player), "--project", str(project), "--resource-root", str(resources), "--save-root", str(profile),
        "--width", "1280", "--height", "720", "--validation-token-env", "AZURE_PLAYER_TEST_TOKEN",
        "--validation-endpoint", str(endpoint), *player_args,
    ]
    stdout = output / "stdout.log"
    with stdout.open("w", encoding="utf-8") as out, (output / "stderr.log").open("w", encoding="utf-8") as err:
        process = subprocess.Popen(command, cwd=output, env=env, stdout=out, stderr=err, startupinfo=startup)
        try:
            timeout = 90 if startup_timeout is None else startup_timeout
            deadline = time.monotonic() + timeout
            address = wait_for_endpoint(endpoint, process, timeout)
            session = PlayerSession(process, address, token, output, resources, expected_presentation_errors, on_state)
            session.wait(level, deadline)
            if on_ready is not None:
                on_ready(session.window, session.call)
            if on_state is not None:
                session.check()
            yield session.click, session.press, session.type_text, session.screenshot
            session.finish(expected_audio_starts, exit_target)
        finally:
            if process.poll() is None:
                process.kill()
                process.wait(timeout=15)
    if "Allocator after unload: buffers=0 images=0" not in stdout.read_text(encoding="utf-8"):
        raise AssertionError(f"Player did not confirm resource release in {stdout}")
