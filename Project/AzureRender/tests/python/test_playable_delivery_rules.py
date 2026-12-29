"""Keep the delivery gate sensitive to duration, leaks and budget failures."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import copy
import json
from pathlib import Path
import tempfile
import unittest
from run_playable_long_run import evaluate, inputs, periodic_statistics
from delivery_fixtures import passing_delivery


class DeliveryRules(unittest.TestCase):
    def test_generated_replay_fits_player_budget_and_keeps_complete_routes(self):
        with tempfile.TemporaryDirectory() as directory:
            path=Path(directory)/'input.json'
            actions=inputs(path)
            document=json.loads(path.read_text(encoding='utf-8'))
        self.assertEqual(document['schemaVersion'],1)
        self.assertEqual(document['actions'],actions)
        self.assertLessEqual(len(actions),8192)
        self.assertEqual(actions,sorted(actions,key=lambda event:event['frame']))
        loads=[event for event in actions if event['action']=='load-level']
        self.assertGreaterEqual(len(loads),20)
        self.assertEqual(len(loads)%2,0)
        self.assertEqual([event['reference'] for event in loads],
            ['assets:/alternate.azurelevel','assets:/exploration.azurelevel']*(len(loads)//2))
        self.assertGreater(actions[-1]['frame'],1800*240)
        held=set()
        for event in actions:
            if event['action']=='key':
                if event['down']:held.add(event['key'])
                else:held.discard(event['key'])
        self.assertEqual(held,set())

    def test_valid_real_time_delivery(self):
        evaluate(passing_delivery())

    def test_thermal_environment_is_required_for_long_run(self):
        data=passing_delivery();del data['environment']
        with self.assertRaises(AssertionError):evaluate(data)
        data=passing_delivery();data['environment']['final']['thermalSlowdown']['software']=True
        with self.assertRaises(AssertionError):evaluate(data)

    def test_duration_cannot_be_replaced_by_simulated_frames(self):
        for field,value in (('actualSeconds',1799),('realTime',False)):
            data=passing_delivery();data[field]=value
            with self.assertRaises(AssertionError):evaluate(data)

    def test_missing_cycles_or_window_recovery_rejects_delivery(self):
        for field in ('switches','restarts'):
            data=passing_delivery();data[field]=9
            with self.assertRaises(AssertionError):evaluate(data)
        data=passing_delivery();data['windowChecks']['restored']=False
        with self.assertRaises(AssertionError):evaluate(data)

    def test_resource_and_working_set_growth_rejects_delivery(self):
        for field in passing_delivery()['residencyGrowth']:
            data=passing_delivery();data['residencyGrowth'][field]=.051
            with self.assertRaises(AssertionError):evaluate(data)
        data=passing_delivery();data['workingSetGrowth']=.051
        with self.assertRaises(AssertionError):evaluate(data)

    def test_whole_run_budget_and_shutdown_errors_reject_delivery(self):
        changes=[('gpu',{'p95':16.7}),('cpu',{'p95':8.1}),('physics',{'p95':2.1}),
            ('periodicCpu',{'p95':8.1}),('gpuWindows',[{'p95':16.7}]),
            ('commitExtra',{'p99':8.1}),('commitFrame',{'p99':33.4}),
            ('validationErrors',1),('released',False),('loadErrors',['failed'])]
        for field,value in changes:
            data=copy.deepcopy(passing_delivery());data[field]=value
            with self.assertRaises(AssertionError):evaluate(data)

    def test_commit_diagnostics_do_not_change_regular_frame_sampling(self):
        rows=[dict(frame=i*240,workMs=2,waitMs=.1,physicsMaxMs=.5,committed=False,commitMs=0) for i in range(2,102)]
        rows += [dict(frame=i*1200+1,workMs=10,waitMs=.1,physicsMaxMs=.8,committed=True,commitMs=4) for i in range(1,21)]
        result=periodic_statistics(rows,0)
        self.assertEqual(result['periodicCpu']['p95'],2)
        self.assertEqual(result['periodicSampleCount'],100)
        self.assertEqual(result['commitExtra']['p99'],4)
        self.assertAlmostEqual(result['commitFrame']['p99'],10.1)


if __name__=='__main__':unittest.main()
