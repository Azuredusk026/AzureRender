"""Check scheduling independently of Vulkan and the capture fixtures."""
import engine_paths  # Shared tool imports for direct runs and discovery.
from threading import Event, Lock
from unittest.mock import patch
import os
import unittest

from gpu_capture_batch import ordered_captures


class CaptureBatchTests(unittest.TestCase):
    def setUp(self):
        mode = patch.dict(os.environ, {'AZURE_DISPATCH_SERIAL': '0'})
        mode.start()
        self.addCleanup(mode.stop)

    def test_dispatch_serializes_requested_parallel_captures(self):
        with patch.dict(os.environ, {'AZURE_DISPATCH_SERIAL': '1'}), patch(
                'gpu_capture_batch.ThreadPoolExecutor', side_effect=AssertionError('concurrent')):
            touched = []
            jobs = ordered_captures(range(8), touched.append, 5)
            next(jobs)
            self.assertEqual(touched, [0])
            list(jobs)
            self.assertEqual(touched, list(range(8)))

    def test_serial_and_empty(self):
        self.assertEqual(list(ordered_captures([], self.fail, 3)), [])
        touched = []
        results = ordered_captures(range(4), touched.append)
        self.assertIsNone(next(results))
        self.assertEqual(touched, [0])
        results.close()
        self.assertEqual(touched, [0])

    def test_limits(self):
        for limit in (True, 0, -1, 6, 1.5):
            with self.subTest(limit=limit), self.assertRaises(ValueError):
                list(ordered_captures([1], self.fail, limit))

    def test_out_of_order_workers(self):
        for limit in (2, 3, 4, 5):
            release = Event()
            started = []
            lock = Lock()

            def capture(value):
                with lock:
                    started.append(value)
                    if len(started) == limit:
                        release.set()
                if value == 0:
                    self.assertTrue(release.wait(5))
                return value * value

            jobs = iter(range(9))
            results = ordered_captures(jobs, capture, limit)
            self.assertEqual(next(results), 0)
            self.assertEqual(sorted(started), list(range(limit)))
            self.assertEqual(list(results), [n * n for n in range(1, 9)])
            self.assertEqual(sorted(started), list(range(9)))

    def test_failure_stops_submission(self):
        jobs = iter(range(10))

        def fail(value):
            if value == 0:
                raise RuntimeError("capture failed")
            return value

        with self.assertRaisesRegex(RuntimeError, "capture failed"):
            list(ordered_captures(jobs, fail, 3))
        self.assertEqual(next(jobs), 3)


if __name__ == "__main__":
    unittest.main()
