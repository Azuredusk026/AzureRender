"""Calendar activation is extracted from the referenced source, never the machine date."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))
from unity_calendar_events import activation, anniversary, countdown, event_book


RULE = """
bool IsActivateConditionMet(){
 if (Data.Player.IsFirstLogin || Data.Player.IsNeedTutorial) { return false; }
 if (Data.Story.NextEpisodeNumber==7f) { return false; }
 if (Data.Story.NextEpisodeNumber<=2f) { return false; }
 DateTime left=new DateTime(2040,2,29);
 DateTime right=new DateTime(2040,3,3);
 if(DateTime.Now>=left && DateTime.Now<right){return true;}
 return false;
}
"""
TIMER = """
if (DateTime.Now.Year != 2031 || DateTime.Now.Month != 10 || DateTime.Now.Day != 9){return false;}
DateTime end=new DateTime(2031,10,10,0,0,0);
int early=24;
DateTime begin=end.Subtract(TimeSpan.FromSeconds(early));
return DateTime.Now>=begin;
"""
STATE = """when=new DateTime(2031,10,10,0,0,0).Subtract(TimeSpan.FromSeconds(8.0));
if(DateTime.Now>=when){return true;}
ScenarioType variant=ScenarioType.Closing;
First(x=>x.Scenario==variant&&x.EpisodeNumber==3f);
StartReady(variant,book.ID,Reader.Mode.Auto,isTalkLog:false);
"""
DATE = """
if(month==0||day==0){return false;}
(month==2&&day==29&&!DateTime.IsLeapYear(date.Year))?new DateTime(date.Year,3,1):new DateTime(date.Year,month,day);
"""
FORM = """if(IsBirthdaySet()){return;}
return day<=DateTime.DaysInMonth(2024,month);
profile.SetBirthday(month,day);SaveProfileData();
"""


class CalendarEvents(unittest.TestCase):
    def test_closed_start_and_open_end_preserve_the_guards(self):
        self.assertEqual(activation(RULE), dict(exclude=7, after=2, period=["20400229", "20400303"]))
        for old, new in [("2040,2", "2041,2"), ("DateTime.Now<right", "DateTime.Now<=right"),
                         ("||", "&&"), ("2040,3", "2039,3"), ("<=2f", "<2f"), ("==7f", "!=7f")]:
            with self.subTest(old=old), self.assertRaises(ValueError):
                activation(RULE.replace(old, new))

    def test_countdown_requires_one_deadline_and_arms_before_the_first_line(self):
        self.assertEqual(countdown(TIMER, STATE),
                         dict(arm="20311009235936", begin="20311009235952", end="20311010000000",
                              scenario="Closing", episode=3))
        for bad in ("2031,10,11", "2030,10,10"):
            with self.assertRaises(ValueError):
                countdown(TIMER.replace("2031,10,10", bad), STATE)
        for old, new in [("8.0", "25"), ("8.0", "0"), ("Now>=when", "Now>when"),
                         ("2031,10,10", "2031,10,11"), (".Auto", ".Manual")]:
            with self.subTest(old=old), self.assertRaises(ValueError):
                countdown(TIMER, STATE.replace(old, new))

    def test_anniversary_rejects_mutable_profiles_and_invalid_fallback(self):
        self.assertEqual(anniversary(DATE, FORM), dict(reference="2024", leap="0229", fallback="0301"))
        with self.assertRaises(ValueError):
            anniversary(DATE, FORM.replace("IsBirthdaySet()", "false"))
        with self.assertRaises(ValueError):
            anniversary(DATE.replace("3,1", "2,30"), FORM)
        with self.assertRaises(ValueError):
            anniversary(DATE, FORM.replace("2024", "2100"))

    def test_master_identity_includes_episode_and_a_readable_body(self):
        books = [dict(type="Other", episode=2), dict(type="Talk", episode=1),
                 dict(type="Talk", episode=2, rows=[dict(op="Text", text="X")])]
        self.assertEqual(event_book(books, "Talk", 2), 3)
        for bad in [books[:-1], books+[books[-1]], books[:-1]+[dict(books[-1], rows=[])]]:
            with self.assertRaises(ValueError):
                event_book(bad, "Talk", 2)

    def test_dialog_link_follows_the_component_and_preserves_locale_order(self):
        from types import SimpleNamespace
        from unity_profile_date import profile_menus
        data = dict(episodes=dict(calendar={}), languages=["en", "de"],
                    text={"t": dict(en="Date", de="Datum"), "q": dict(en="{0}/{1}", de="{1}.{0}")})
        rule = dict(dialog="open", confirmation="save", messages={"title": "t", "question": "q"})
        menu = dict(source="P", items=[], anniversary=rule)
        obj = lambda **fields: SimpleNamespace(data=fields)
        ref = lambda key: dict(fileID=key)
        docs = dict(owner=obj(open=ref("fields"), save=ref("prompt")),
                    fields=obj(m_GameObject=ref("daily"), monthInputField=ref("a"), dayInputField=ref("b")),
                    prompt=obj(m_GameObject=ref("assign")), a=obj(m_CharacterValidation=1, m_CharacterLimit=2),
                    b=obj(m_CharacterValidation=1, m_CharacterLimit=2))
        canvas = SimpleNamespace(options=dict(menus=[menu], master=data), documents=docs)
        parent, dialog = profile_menus(canvas)
        self.assertEqual(parent["items"][0]["id"], dialog["trigger"])
        self.assertEqual(parent["items"][0]["value"], "unity-daily")
        self.assertEqual(menu["items"], [])
        docs["b"].data["m_CharacterLimit"] = 1
        with self.assertRaises(ValueError):
            list(profile_menus(canvas))
        docs["b"].data["m_CharacterLimit"] = 2
        data["text"]["q"]["de"] = "{1} / {1}"
        with self.assertRaises(ValueError):
            list(profile_menus(canvas))
