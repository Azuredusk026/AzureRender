import unittest

from tools.npr_room.book_decoration_room import menu_labels
from tools.npr_room.room_language import FIELDS


class BookMenuTests(unittest.TestCase):
    def test_menu_labels_follow_the_saved_language_number(self):
        keys = ("ui_decoration_book", "ui_decoration_locked_contents")
        rows = [{"ID": key, **{field: f"{key}/{field}" for field in reversed(FIELDS)}} for key in keys]
        labels = menu_labels(rows, keys[0])
        for name, key in zip(("category", "locked"), keys):
            self.assertEqual(labels[name], [f"{key}/{field}" for field in FIELDS])
