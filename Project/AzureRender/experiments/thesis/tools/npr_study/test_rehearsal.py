import unittest

from rehearsal import monitored,coverage


class HostSamplingTests(unittest.TestCase):
    def test_known_tools(self):
        for process in ["AzureRender.exe","AzurePlayer.EXE","AzureEditorTests.exe","CTest.exe",
                        "cl.exe","glslc.exe","ninja.exe","qrenderdoc.exe"]:
            self.assertTrue(monitored(process))
        self.assertFalse(monitored("notazure.exe"))

    def result(self,*samples):
        return coverage(dict(rows=[[float(i*100),e,x] for i,(e,x) in enumerate(samples)],elapsedMs=len(samples)*100))

    def test_single(self):
        state = self.result(([],[]),([2],[]),([2],[]),([],[]))
        self.assertTrue(state["isolated"])
        self.assertEqual(state["editorSamples"],2)

    def test_concurrent(self):
        state = self.result(([],[4]),([2],[7]),([2],[]),([],[]))
        self.assertTrue(state["complete"])
        self.assertFalse(state["isolated"])
        self.assertEqual(state["overlap"],1)
        self.assertEqual(state["otherPids"],2)

    def test_gap_or_restart(self):
        data = dict(rows=[[0,[],[]],[100,[3],[]],[610,[3],[]],[700,[],[]]],elapsedMs=800)
        self.assertFalse(coverage(data)["complete"])
        self.assertFalse(self.result(([],[]),([3],[]),([4],[]),([],[]))["isolated"])
        self.assertFalse(self.result(([],[]),([3],[]),([],[]),([3],[]),([],[]))["complete"])

    def test_invalid_time(self):
        with self.assertRaises(ValueError):
            coverage(dict(rows=[[0,[],[]],[200,[3],[]],[100,[3],[]],[400,[],[]]],elapsedMs=500))


if __name__=="__main__":
    unittest.main()
