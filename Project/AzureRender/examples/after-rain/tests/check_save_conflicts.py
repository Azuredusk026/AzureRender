"""Exercise manual save conflicts with a separate Player process and real slot files."""
import base64
from pathlib import Path
import subprocess
import time

import numpy as np
from PIL import Image

from test_replay import read, sha, write


class SaveConflicts:
    def __init__(self, source, output, project, captures):
        self.output, self.captures = output, captures
        folder = "project-" + read(project)["id"].encode().hex()
        settings = read(project.parent / "assets/story.azluadata")["value"]
        assert settings["saveSlot"] == "rain"
        self.first, self.second = [source / folder / name for name in ("save-rain.json", "save-rain-2.json")]
        for path, expected in [(self.first, "answer"), (self.second, "relay")]:
            assert path.resolve(strict=True).is_relative_to(source)
            point = read(path)["payload"]
            assert point[1:4] == [settings["id"], settings["revision"], expected], "Use the read/continue profile"
        self.originals = [sha(self.first), sha(self.second)]
        self.folder = output / "profile" / folder
        self.folder.mkdir(parents=True)
        self.corrupt = self.folder / "save-rain.json"
        self.future = self.folder / "save-rain-2.json"
        self.target = self.folder / "save-rain-3.json"
        self.corrupt.write_bytes(b'{"schemaVersion":1,"payload":[')
        write(self.future, {"schemaVersion": 99, "payload": [1, 2, 3]})
        self.protected = [sha(self.corrupt), sha(self.future)]
        self.events = []

    @staticmethod
    def schedule(replay):
        # A screenshot is a readback barrier. Give the other process a window
        # for publishing the next complete file while the Player displays it.
        replay.send("start", 42, "save", "@guard-empty", "card-1", "@guard-damaged",
                    "card-2", "@guard-future", 40, "card-3", "@guard-arrived", 14,
                    "card-3", "@guard-confirm", 40, "confirm-yes", "@guard-changed", 14,
                    "card-3", "@guard-approve", 14, "confirm-yes", "@guard-saved", 10,
                    "save", "@guard-verified")

    def publish(self, file):
        assert self.target.parent.resolve() == self.folder and not self.target.is_symlink()
        candidate = self.folder / "peer.tmp"
        with candidate.open("xb") as stream:
            stream.write(file.read_bytes())
        candidate.replace(self.target)
        assert sha(file) == sha(self.target)

    def run(self, cmd, **launch):
        limit = time.monotonic() + 104
        with subprocess.Popen(cmd, **launch) as child:
            def reached(label):
                while not (self.captures / ("guard-" + label + ".png")).is_file():
                    if child.poll() is not None or time.monotonic() >= limit:
                        raise RuntimeError("Missing conflict checkpoint " + label)
                    time.sleep(.01)
                assert self.protected == [sha(self.corrupt), sha(self.future)]
                if self.target.exists():
                    state = read(self.target)["payload"]
                    self.events.append(dict(at=label, node=state[3], reply=dict(state[7])["reply"],
                                            sha256=sha(self.target)))

            try:
                reached("future")
                assert not self.target.exists()
                self.publish(self.first)
                reached("arrived")
                assert sha(self.target) == self.originals[0], "Stale vacancy replaced new progress"
                reached("confirm")
                assert sha(self.target) == self.originals[0]
                self.publish(self.second)
                reached("changed")
                assert sha(self.target) == self.originals[1], "Old confirmation replaced a competitor"
                reached("approve")
                assert sha(self.target) == self.originals[1]
                reached("verified")
                child.wait(timeout=max(1, limit-time.monotonic()))
            finally:
                if child.poll() is None:
                    child.terminate()
                    child.wait(timeout=8)
            return child

    def verify(self, pictures):
        assert [sha(self.first), sha(self.second)] == self.originals
        assert [sha(self.corrupt), sha(self.future)] == self.protected
        state = read(self.target)["payload"]
        assert state[3] == "call" and dict(state[7])["reply"] == 0
        assert state[14].startswith("rgb1:") and len(base64.b64decode(state[14][5:], validate=True)) == 192*108*3
        images, pixels = {}, {}
        for label in pictures:
            with Image.open(self.captures / (label+".png")) as img:
                images[label.removeprefix("guard-")] = np.asarray(img.convert("RGB"), dtype=np.int16)
        # Check the notification, the third card, and the approval dialog separately.
        for a, b, rect in [("empty", "damaged", (.32,.075,.68,.15)), ("empty", "arrived", (.64,.21,.88,.48)),
                           ("arrived", "changed", (.64,.21,.88,.48)), ("confirm", "changed", (.33,.35,.65,.63)),
                           ("changed", "verified", (.64,.21,.88,.48))]:
            h, w = images[a].shape[:2]
            x, y, right, bottom = [round(v * scale) for v, scale in zip(rect, (w,h,w,h))]
            diff = np.abs(images[a][y:bottom, x:right] - images[b][y:bottom, x:right])
            count = int((diff.max(axis=2) > 16).sum())
            assert count >= 50, (a, b, count)
            pixels[a+"-"+b] = dict(rect=rect, changedAbove16=count)
        write(self.output/"conflicts.json", dict(passed=True, physicalInput=False, original=self.originals,
              protected=self.protected, observations=self.events, previews=[192,108], pixels=pixels))
