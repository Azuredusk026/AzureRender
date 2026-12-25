"""Check the character time summaries and boundary rejection without a device."""
from pathlib import Path
import sys
from unittest import TestCase

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE/'tools/remeasure'))
from audit_character import boundary, fixed_diagnostics


def fixture():
    rows = []
    for block in range(1, 13):
        for pos, path in enumerate('TTSDT',1):
            rows.append(dict(block=block, path=path, position=pos,
                             role='comparison' if pos in (2,3,4) else 'reference',
                             before_tempC=51, after_tempC=70,
                             frameGpu_mean=10, localGpu_mean=(1+block if path=='D' else 1),
                             cpuRecording_mean=pos, localGpu_driftPercent=-10))
    return rows


class CharacterTests(TestCase):
    def test_guard(self):
        state = dict(ok=True, power=1, device='GPU', driver='595.79',
                     hw='Not Active', sw='Not Active', temp=85)
        boundary(state,'GPU')
        for key, value in [('power',0), ('hw','Active'), ('sw','Active'), ('temp',86),
                           ('driver','unknown'), ('device','wrong'), ('ok',False)]:
            with self.assertRaises(ValueError):
                boundary({**state,key:value},'GPU')

    def test_complete_block_sensitivity(self):
        rows = fixture()
        rows[0].update(after_tempC=86,localGpu_driftPercent=-10.01)
        rows[2].update(before_tempC=87,after_tempC=87)
        original = [r.copy() for r in rows]
        diagnostics = fixed_diagnostics(rows)
        self.assertEqual(diagnostics['excludedInSensitivityOnly'],[1])
        self.assertEqual(diagnostics['remainingBlocks'],11)
        self.assertEqual(diagnostics['hotBoundaryRuns'],2)
        self.assertEqual(diagnostics['largeLocalDrift'],1)
        self.assertEqual(diagnostics['remainingDRLRMinusSubpasses']['localGpu'],7)
        self.assertEqual(diagnostics['medianLocalSharePercent']['D'],75)
        self.assertEqual(rows,original)
        for r in rows:
            r['before_tempC']=86
        result = fixed_diagnostics(rows)
        self.assertEqual(result['remainingBlocks'],0)
        self.assertIsNone(result['remainingDRLRMinusSubpasses']['localGpu'])

    def test_incomplete_study(self):
        for rows in (fixture()[:-1], fixture()[5:], list(reversed(fixture()))):
            with self.assertRaises(ValueError):
                fixed_diagnostics(rows)
        rows = fixture()
        rows[2]['path']='T'
        with self.assertRaises(ValueError):
            fixed_diagnostics(rows)
