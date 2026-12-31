"""Exercise the desktop-input gate without sending Windows input."""
from ctypes import wintypes
import unittest
from unittest.mock import Mock, patch

import test_editor_native_viewport as native


class EditorFocusTests(unittest.TestCase):
    def setUp(self):
        self.window = Mock(handle=73, pid=801)
        self.owner_pid = self.window.pid
        self.api = self.window.user
        self.api.GetWindowThreadProcessId.side_effect = self.owner
        self.api.GetForegroundWindow.return_value = self.window.handle
        self.api.IsWindowVisible.return_value = True
        self.api.IsIconic.return_value = False
        self.events = []
        sleeper = patch.object(native.time, "sleep")
        self.sleep = sleeper.start()
        self.addCleanup(sleeper.stop)

    def owner(self, handle, address):
        self.assertEqual(handle, self.window.handle)
        address._obj.value = self.owner_pid
        return 117

    def tearDown(self):
        self.api.AttachThreadInput.assert_not_called()
        self.api.SendInput.assert_not_called()

    def test_active_editor_needs_no_activation(self):
        native.activate_editor(self.window, self.events)
        self.api.SetForegroundWindow.assert_not_called()
        self.api.ShowWindow.assert_not_called()
        self.sleep.assert_not_called()

    def test_visibility_and_actual_focus_decide_success(self):
        self.api.IsWindowVisible.side_effect = [False, True, True]
        self.api.IsIconic.return_value = True
        self.api.GetForegroundWindow.side_effect = [31, 31, 73]
        self.api.SetForegroundWindow.return_value = False
        native.activate_editor(self.window, self.events)
        self.api.ShowWindow.assert_called_once_with(self.window.handle, 9)
        self.assertTrue(self.events[-1]["activated"])

    def test_visible_background_editor_needs_a_real_focus_transition(self):
        self.api.GetForegroundWindow.side_effect = [31, 73]
        self.api.SetForegroundWindow.return_value = False
        native.activate_editor(self.window, self.events)
        self.api.ShowWindow.assert_called_once_with(self.window.handle, 5)
        self.assertTrue(self.events[-1]["activated"])

    def test_activation_return_value_does_not_override_foreground(self):
        self.api.GetForegroundWindow.return_value = 31
        self.api.SetForegroundWindow.return_value = True
        with self.assertRaisesRegex(AssertionError, "input withheld"):
            native.activate_editor(self.window, self.events)
        self.assertFalse(self.events[-1]["activated"])
        self.sleep.assert_called()
        self.assertLessEqual(sum(c.args[0] for c in self.sleep.call_args_list), 2.01)

    def test_invalid_window_is_left_alone(self):
        self.api.GetWindowThreadProcessId.side_effect = None
        self.api.GetWindowThreadProcessId.return_value = 0
        with self.assertRaises(RuntimeError):
            native.activate_editor(self.window, self.events)
        self.api.ShowWindow.assert_not_called()
        self.api.SetForegroundWindow.assert_not_called()

    def test_reused_handle_is_rejected_after_activation(self):
        self.api.GetForegroundWindow.side_effect = [31, 73]
        self.api.SetForegroundWindow.side_effect = lambda _: setattr(self, "owner_pid", 802)
        with self.assertRaises(RuntimeError):
            native.activate_editor(self.window, self.events)

    def test_cursor_restoration_requires_our_foreground(self):
        position = wintypes.POINT(8, 12)
        self.api.GetForegroundWindow.return_value = 31
        native.restore_cursor(self.window, position)
        self.api.SetCursorPos.assert_not_called()
        self.api.GetForegroundWindow.return_value = self.window.handle
        native.restore_cursor(self.window, position)
        self.api.SetCursorPos.assert_called_once_with(8, 12)


if __name__ == "__main__":
    unittest.main()
