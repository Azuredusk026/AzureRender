"""Exercise the acquisition gates and exact inference on synthetic fixtures only."""
from itertools import permutations, product
from pathlib import Path
import sys
from types import SimpleNamespace
from unittest import TestCase
from unittest.mock import patch

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0,str(HERE/'tools/remeasure'))
import sphere
import results
import sensitivity


class RemeasureTests(TestCase):
    def test_orders_once_per_load(self):
        schedule = sphere.schedule()
        self.assertEqual(schedule,sphere.schedule())
        self.assertEqual([b['block'] for b in schedule],list(range(1,41)))
        for device in sphere.DEVICES:
            for width,mesh in sphere.WORK:
                rows = [b for b in schedule if (b['device'],b['width'],b['mesh'])==(device,width,mesh)]
                self.assertEqual([b['repeat'] for b in rows],list(range(1,6)))
                choices = {tuple(b['paths']) for b in rows}
                self.assertEqual(len(choices),5)
                self.assertLess(choices,set(permutations(sphere.PATHS)))

    def test_thermal_and_power_interlocks(self):
        phone = object.__new__(sphere.Phone)
        for usb,charge,temp,thermal,ok in [('true',20,389,0,True), ('true',20,390,0,False),
                                           ('true',19,310,0,False),('true',31,311,1,False),
                                           ('false',50,320,0,False)]:
            raw = f' USB powered: {usb}\n level: {charge}\n temperature: {temp}\nThermal Status: {thermal}'
            with patch.object(phone,'shell',return_value=raw):
                self.assertEqual(phone.state()['ok'],ok)
        with patch.object(phone,'shell',return_value='USB powered: true'):
            with self.assertRaises((AttributeError,TypeError,ValueError)):
                phone.state()

    def test_reject_mislabelling_or_non_timings(self):
        device = dict(name='fixture',driverVersion=21,apiVersion=4211023,timestampPeriodNs=1)
        raw = dict(device='fixture',driverVersion=21,apiVersion=4211023,timestampPeriodNs=1,width=1920,
                   height=1080,complexity='low',path='drlr',warmup=1,scene='',group='C',triangles=960,
                   validationEnabled=False,validationErrors=0,captureEnabled=False,presentationWorkMs=[],
                   dynamicRenderingLocalReadEnabled=True,storeNormal=True,storeAlbedo=False,timestampValidBits=64,
                   gpuMs=[1,2,3],cpuRecordingMs=[.1,.2,.3],geometryDraws=4,toonDraws=4,contourDraws=4,
                   nextSubpassCalls=0,beginRenderingCalls=4)
        def verify(**update):
            return sphere.verify({**raw,**update},device,'drlr',1920,'low',1,3)
        self.assertEqual(verify()['gpu']['meanMs'],2)
        for change in [dict(driverVersion=22),dict(storeAlbedo=True),dict(storeNormal=False),
                       dict(dynamicRenderingLocalReadEnabled=False),dict(beginRenderingCalls=0),
                       dict(gpuMs=[1,2]),dict(gpuMs=[1,float('inf'),3]),dict(cpuRecordingMs=[1,0,2]),
                       dict(captureEnabled=True),dict(presentationWorkMs=[1]),dict(validationErrors=1)]:
            with self.subTest(change=change), self.assertRaises(ValueError):
                verify(**change)

    def test_tied_signed_ranks(self):
        # Magnitudes 1, 1, 2, 2 receive midranks 1.5, 1.5, 3.5, 3.5.
        blocks = [SimpleNamespace(runs=((3,),(3+v,),(7,)),load=i,order=sphere.PATHS)
                  for i,v in enumerate([1,-1,2,2])]
        row = results.rank_pair(blocks,0,1,0)
        scores = [sum(a*b for a,b in zip(s,(3,3,7,7))) for s in product((-1,1),repeat=4)]
        self.assertEqual(row['statistic'],1.5)
        self.assertEqual(row['ties'],2)
        self.assertEqual(row['effect'],.7)
        self.assertEqual(row['tail'],sum(abs(v)>=14 for v in scores))
        self.assertEqual(row['independentP'],row['tail']/16)
        blocks[0].runs = ((3,),(3,),(7,))
        with self.assertRaises(ValueError):
            results.rank_pair(blocks,0,1,0)

    def test_stratified_complete_separation(self):
        groups = [[SimpleNamespace(load=load,percent=lambda a,b,x=n:x)
                   for load in results.LOADS for n in range(i,i+5)] for i in (5,0)]
        row = sensitivity.stratified(groups,2,1)
        self.assertEqual(row['rankEffect'],1)
        self.assertEqual(row['tail'],2)
        self.assertEqual(row['assignments'],252**4)
        with self.assertRaises(ValueError):
            sensitivity.stratified([groups[0],groups[0]],2,1)
