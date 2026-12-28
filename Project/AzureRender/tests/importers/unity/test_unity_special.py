"""Independent campaign thresholds, dates and main progression boundaries."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3]/"tools"/"importers"/"unity"))
from unity_special import series, calendar, boundaries


class SpecialTests(unittest.TestCase):
    def test_dates_from_definitions(self):
        util = "returnDateTime.Now.IsBetween(MyDefine.From,MyDefine.To);"
        defs = "DateTimeFrom=newDateTime(2024,2,29);DateTimeTo=newDateTime(2024,3,8,23,59,59);"
        self.assertEqual(calendar(util, defs), ["20240229000000", "20240308235959"])
        self.assertFalse(calendar("returntrue;", ""))
        for data in (defs.replace("2024", "2023"), defs.replace("2024,3", "2023,3"), ""):
            with self.assertRaises(ValueError):
                calendar(util, data)

    def test_working_before_the_first_episode(self):
        campaign = {"nextLevelNecessaryExp": "12"}
        chapters = [dict(type="Book", episode=1)]
        self.assertEqual(series(chapters, "Book", campaign, "LevelData.CurrentLevel>=2")[2], [2])
        with self.assertRaises(ValueError):
            series(chapters, "Book", campaign, "LevelData.CurrentLevel>=4")

    def test_multistage_work(self):
        campaign = {"nextLevelNecessaryExpArray": [12, 8]}
        chapters = [dict(type="Book", episode=x) for x in (2, 1, 3)]
        rule = "x.LastReadEpisodeNumber==0||(x.LastReadEpisodeNumber<3&&x.LevelData.CurrentLevel>=x.LastReadEpisodeNumber+1)"
        self.assertEqual(series(chapters, "Book", campaign, rule), ([2, 1, 3], [12, 8], [1, 2, 3]))
        with self.assertRaises(ValueError):
            series(chapters, "Book", campaign, rule.replace("<3", "<4"))

    def test_main_level_before_the_interruption(self):
        levels = "if(FinishReadMainEpisodeNumber<6f){floatnum=x.CalculateTargetLevelNecessaryExp(_masterDataLoader,7);}"
        service = "if(FinishReadMainEpisodeNumber==5f){Select();Lock();}elseif(FinishReadMainEpisodeNumber==7f){Unlock();}"
        self.assertEqual(boundaries(levels, service), dict(untilEpisode=6, maximum=7, pause=5, resume=7))
