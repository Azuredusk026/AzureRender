"""Check the launcher independently from the private character inputs."""
import unittest

from study_window import layout


class DisplayTests(unittest.TestCase):
    def test_rehearsal_and_projector(self):
        self.assertEqual(layout(2560,1368,144),(1920,1080,1))
        self.assertEqual(layout(1920,1008,144),(1600,900,.82))
        self.assertEqual(layout(1920,1040,96),(1600,900,1))

    def test_high_dpi_compact_panel(self):
        self.assertEqual(layout(1536,864,144),(1360,765,.90))
        self.assertEqual(layout(1366,800,144),(1280,720,.85))
        self.assertEqual(layout(1366,728,144),(1152,648,.78))

    def test_work_area(self):
        for width,height in [(3840,2064),(1920,1040),(1536,816),(1366,728),(1280,680)]:
            for dpi in (96,120,144,192):
                w,h,s = layout(width,height,dpi)
                self.assertLessEqual(w+24*dpi//96,width)
                self.assertLessEqual(h+48*dpi//96,height)
                self.assertEqual(9*w,16*h)
                self.assertLessEqual(h,1080)
                self.assertTrue(.75<=s<=1.0)

    def test_invalid_metrics(self):
        for args in [(0,1080,96),(1920,0,96),(1280,720,0)]:
            with self.assertRaises(ValueError):
                layout(*args)


if __name__=="__main__":
    unittest.main()
