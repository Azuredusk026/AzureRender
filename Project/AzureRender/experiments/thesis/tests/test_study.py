"""Regression tests use copied, measured evidence only."""
import itertools
from pathlib import Path
import shutil
import sys
from tempfile import TemporaryDirectory
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'tools'))
import study


class StudyTests(unittest.TestCase):
    def test_balance(self):
        blocks = study.schedule(9,1)
        self.assertEqual(blocks,study.schedule(9,1))
        for w,h in study.SIZES:
            groups = [b['specs'] for b in blocks if b['kind']=='main' and b['specs'][0][2]==w]
            self.assertCountEqual([tuple(s[0] for s in g[:3]) for g in groups],
                                  list(itertools.permutations(study.PATHS)))
            self.assertEqual([g[0][1] for g in groups],list('ACACAC'))

    def test_measured(self):
        data=study.audit(ROOT/'evidence/rtx-helmet-01')
        self.assertEqual((len(data['runs']),len(data['pairs'])),(107,88))
        self.assertAlmostEqual(data['pairs'][0]['ms'],.000070176)

    def test_rejections(self):
        with TemporaryDirectory() as tmp:
            root=Path(tmp)/'study'
            shutil.copytree(ROOT/'evidence/rtx-helmet-01',root)
            index=root/'index.json'
            original=index.read_bytes()
            for case in ['missing','repeat','digest','device','environment','retry']:
                idx=study.json.loads(original)
                attempts=idx['attempts']
                first=attempts[0]
                row=first['rows'][0]
                if case=='missing':
                    attempts.pop(0)
                elif case=='repeat':
                    attempts.insert(1,first)
                elif case=='digest':
                    row['sha256']='0'*64
                elif case=='device':
                    row['after']['device']='another GPU'
                elif case=='environment':
                    row['before']['temperature']=99
                    self.assertTrue(study.reasons(study.load(root/'plan.json'),dict(kind='reference'),[row]))
                else:
                    first['retry']=2
                study.save(index,idx)
                study.save(root/'seal.json',dict(plan=idx['plan'],index=study.digest(index)))
                with self.subTest(case=case),self.assertRaises(ValueError):
                    study.audit(root)
