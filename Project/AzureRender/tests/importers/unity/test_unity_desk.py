import sys
from pathlib import Path
from types import SimpleNamespace
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3]/"tools"/"importers"/"unity"))
from unity_widgets import MenuWriter
from unity_ui_text import LocalizedText
from unity_desk import desk_options, calendar_menu


class DeskTests(unittest.TestCase):
    def fixture(self):
        labels = ["Sun","Mon","Tue","Wed","Thu","Fri","Sat"]
        forms = [{"source": str(i), "panel": dict(kind=kind, daily=daily,slot="desk-"+str(i))}
                 for i, (kind,daily) in enumerate([("memo",False),("list",False),("list",True)])]
        canvas = SimpleNamespace(css=[],controls=[],text=LocalizedText({}),options={
            "menus": forms, "journal": {"week":labels,"work":"Hours","todo":"Done","habits":"Habits",
                "diary":"Diary","save":"Save","today":"Now"}})
        return canvas

    def test_date_grid_bindings_derive_from_configured_panels(self):
        canvas=self.fixture()
        view={"account": {}}
        desk_options(canvas,view)
        self.assertEqual(view["journal"]["tasks"]["slot"],"desk-1")
        self.assertEqual(view["journal"]["habits"]["slot"],"desk-2")
        entry={"id":"unity-test","items":[]}
        markup=calendar_menu(MenuWriter(canvas,set(),entry),view,"Days")
        self.assertIn('id="unity-test-day-42"',markup)
        self.assertEqual(len([x for x in entry["items"] if x["op"]=="date"]),42)
        self.assertEqual(len([x for x in canvas.controls if x["kind"]=="input"]),2)
        self.assertIn('id="unity-test-work"',markup)
        self.assertIn('id="unity-test-diary"',markup)
        rows = markup.split('<div class="date-row">')[1:]
        self.assertEqual(len(rows), 7)
        self.assertEqual(rows[0].split("</div>")[0].count('class="date-week"'), 7)
        self.assertTrue(all(line.split("</div>")[0].count('class="date-cell"') == 7 for line in rows[1:]))
        self.assertIn(".date-nav,.date-row{display:block", "".join(canvas.css))

    def test_reject_missing_weekday_or_shared_slots(self):
        c=self.fixture()
        c.options["journal"]["week"].pop()
        with self.assertRaisesRegex(ValueError,"seven"):
            desk_options(c,{"account":{}})
        c=self.fixture()
        c.options["menus"][1]["panel"]["slot"]="desk-0"
        with self.assertRaisesRegex(ValueError,"slot"):
            desk_options(c,{"account":{}})
