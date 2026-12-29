"""Exercise checkpoint reads while the Windows save file is being replaced."""
import errno
import json
from pathlib import Path
import tempfile
import sys
import unittest
from unittest.mock import patch

from test_choice_room_player import checkpoint


class CheckpointReadTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.profile = Path(directory.name)
        project = self.profile / "project-fixture"
        project.mkdir()
        (project / "save-work-conversation.json").touch()

    def test_retry_transient_replacement_lock(self):
        payload = json.dumps({"schemaVersion": 1, "payload": [1, 7, 2, 0]}).encode()
        locked = PermissionError(errno.EACCES, "sharing violation")
        locked.winerror = 32
        with patch.object(Path, "read_bytes", side_effect=(locked, payload)) as read:
            self.assertEqual(checkpoint(self.profile, 2, timeout=.25), [1, 7, 2, 0])
            self.assertEqual(read.call_count, 2)

    @unittest.skipUnless(sys.platform == "win32", "Windows CRT may report EACCES without winerror")
    def test_retry_windows_crt_eacces(self):
        payload = json.dumps({"schemaVersion": 1, "payload": [1, 7, 2, 0]}).encode()
        locked = PermissionError(errno.EACCES, "permission denied")
        with patch.object(Path, "read_bytes", side_effect=(locked, payload)):
            self.assertEqual(checkpoint(self.profile, 2, timeout=.25), [1, 7, 2, 0])

    def test_timeout_preserves_lock_error(self):
        locked = PermissionError(errno.EACCES, "sharing violation")
        locked.winerror = 32
        with patch.object(Path, "read_bytes", side_effect=locked):
            with self.assertRaisesRegex(AssertionError, "did not reach stage 2") as error:
                checkpoint(self.profile, 2, timeout=.03)
        self.assertIs(error.exception.__cause__, locked)
