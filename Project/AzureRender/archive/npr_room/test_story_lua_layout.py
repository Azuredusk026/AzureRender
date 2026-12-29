import unittest

from tools.npr_room.story_lua_layout import encode_story_chapters


class StoryLuaLayoutTest(unittest.TestCase):
    def test_rows_with_same_keys_use_one_constructor(self):
        chapters = [{"group": "main_01", "commands": [
            {"row": 1, "arguments": [0, -0.0, False]},
            {"row": 2, "arguments": [0, -0.0, False]},
            {"row": 3},
        ]}]
        encoded = encode_story_chapters(chapters)
        self.assertEqual(encoded.count("local function r"), 2)
        self.assertIn("r1(1,{0,-0.0,false}),r1(2,{0,-0.0,false}),r2(3)", encoded)
        self.assertIn('["group"]="main_01"', encoded)


if __name__ == "__main__":
    unittest.main()
