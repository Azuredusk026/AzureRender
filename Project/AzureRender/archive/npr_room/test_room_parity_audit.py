"""Regression tests for the room evidence reader. No local package required."""

import hashlib
import unittest
from pathlib import Path

from tools.npr_room.room_parity_audit import checked, controls, fixture, selected_rate


class RoomParityAuditTests(unittest.TestCase):
    def test_click_and_blur_are_distinct(self):
        markup = ('<button id="display-resolution" data-action="settings-resolution-menu"></button>'
                  '<input id="display-frame-active" data-action-on-blur="display-frame-active"/>'
                  '<button id="music"/>')
        bindings = controls(markup, {"settings-resolution-menu": [], "display-frame-active": []})
        self.assertEqual(bindings, {"display-resolution": "settings-resolution-menu",
                                    "display-frame-active": "display-frame-active"})

    def test_missing_project_mapping(self):
        with self.assertRaisesRegex(ValueError, "Missing project actions"):
            controls('<button data-action="unbound" id="settings-close"></button>', {})

    def test_duplicate_or_inert_control(self):
        for markup in ('<button id="settings-close"/>',
                       '<input id="display-frame-active" data-action="x"/>',
                       '<button id="settings-close" data-action="x"></button>' * 2):
            with self.subTest(markup=markup), self.assertRaisesRegex(ValueError, "Duplicate or unbound"):
                controls(markup, {"x": []})

    def test_untrusted_text_cannot_become_lua(self):
        with self.assertRaisesRegex(ValueError, "Unsafe binding"):
            fixture({"display-toggle": 'x"\nprint("unexpected")'})

    def test_digest_rejects_changed_bytes(self):
        path = Path(__file__)
        with self.assertRaisesRegex(ValueError, "SHA-256 mismatch"):
            checked(path, "0" * 64)
        digest = hashlib.sha256(path.read_bytes()).hexdigest()
        self.assertEqual(checked(path, digest), digest)

    def test_rate_highlights(self):
        self.assertEqual(selected_rate([13.67, 199.46]), 60)
        self.assertEqual(selected_rate([195.67, 35.12]), 30)
        for row in ([20, 30], [160, 210], [20, 150], [80, 190], [12, 40, 180]):
            with self.subTest(row=row), self.assertRaisesRegex(ValueError, "Ambiguous"):
                selected_rate(row)


if __name__ == "__main__":
    unittest.main()
