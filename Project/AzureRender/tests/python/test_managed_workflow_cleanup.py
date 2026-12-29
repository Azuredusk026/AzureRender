"""Exercise package restoration with real Windows directory leases."""
import engine_paths
import ctypes
from ctypes import wintypes
import os
from pathlib import Path
import tempfile
import threading
import time
import unittest
from test_managed_workflows import move_directory, verify_isolated_package


@unittest.skipUnless(os.name == 'nt', 'Windows directory sharing contract')
class ManagedWorkflowCleanupTests(unittest.TestCase):
    def setUp(self):
        parent=engine_paths.ROOT/'build/runs'
        parent.mkdir(parents=True,exist_ok=True)
        self.temporary=tempfile.TemporaryDirectory(prefix='managed-restore-',dir=parent)
        self.addCleanup(self.temporary.cleanup)
        self.root=Path(self.temporary.name)
        self.source=self.root/'moved';self.source.mkdir()
        (self.source/'payload.txt').write_text('retained payload',encoding='utf-8')
        self.target=self.root/'package'
        self.kernel=ctypes.WinDLL('kernel32',use_last_error=True)
        self.kernel.CreateFileW.argtypes=[wintypes.LPCWSTR,wintypes.DWORD,wintypes.DWORD,ctypes.c_void_p,wintypes.DWORD,wintypes.DWORD,ctypes.c_void_p]
        self.kernel.CreateFileW.restype=wintypes.HANDLE
        self.kernel.CloseHandle.argtypes=[wintypes.HANDLE]
        self.kernel.CloseHandle.restype=wintypes.BOOL

    def lease(self, directory=None):
        handle=self.kernel.CreateFileW(str(directory or self.source),1,3,None,3,0x02000000,None)
        if handle==ctypes.c_void_p(-1).value:raise ctypes.WinError(ctypes.get_last_error())
        return handle

    def test_restores_after_directory_lease_is_released(self):
        handle=self.lease();released=threading.Event()
        def release():
            if not released.is_set():
                self.kernel.CloseHandle(handle);released.set()
        timer=threading.Timer(.1,release);timer.start()
        try:
            move_directory(self.source,self.target,timeout=1)
            self.assertEqual((self.target/'payload.txt').read_text(encoding='utf-8'),'retained payload')
            self.assertFalse(self.source.exists())
        finally:
            timer.cancel();timer.join();release()

    def test_permanent_lease_preserves_source_and_respects_deadline(self):
        handle=self.lease();start=time.monotonic()
        try:
            with self.assertRaises(OSError):move_directory(self.source,self.target,timeout=.1)
            elapsed=time.monotonic()-start
            self.assertGreaterEqual(elapsed,.09)
            self.assertLess(elapsed,1)
            self.assertTrue(self.source.exists())
            self.assertFalse(self.target.exists())
        finally:self.kernel.CloseHandle(handle)

    def test_existing_destination_is_preserved(self):
        self.target.mkdir();(self.target/'user.txt').write_text('keep',encoding='utf-8')
        with self.assertRaises(OSError):move_directory(self.source,self.target,timeout=.1)
        self.assertEqual((self.target/'user.txt').read_text(encoding='utf-8'),'keep')
        self.assertTrue(self.source.exists())

    def input_tree(self):
        root = self.root / 'inputs'
        root.mkdir()
        (root / 'annotation').mkdir()
        (root / 'engine').mkdir()
        return root

    def assert_package_restored(self):
        self.assertEqual((self.source / 'payload.txt').read_text(encoding='utf-8'), 'retained payload')

    def test_transient_install_lease_reaches_isolated_check(self):
        root = self.input_tree()
        handle = self.lease(root / 'engine')
        timer = threading.Timer(.1, self.kernel.CloseHandle, args=(handle,))
        timer.start()
        checked = []

        def check(moved):
            self.assertIn(' ', moved.name)
            self.assertFalse(self.source.exists())
            self.assertFalse((root / 'annotation').exists())
            self.assertFalse((root / 'engine').exists())
            self.assertTrue((moved / 'payload.txt').is_file())
            checked.append(moved)

        try:
            attempts = verify_isolated_package(root, self.source, check, timeout=1)
        finally:
            timer.join()
        self.assertEqual(len(checked), 1)
        self.assertGreaterEqual(attempts, 1)
        self.assert_package_restored()

    def test_failed_install_isolation_restores_package(self):
        root = self.input_tree()
        handle = self.lease(root / 'engine')
        try:
            with self.assertRaises(OSError):
                verify_isolated_package(root, self.source, self.fail, timeout=.1)
        finally:
            self.kernel.CloseHandle(handle)
        self.assert_package_restored()

    def test_failed_check_preserves_previous_evidence_and_restores_package(self):
        root = self.input_tree()
        previous = self.root / 'Moved managed game with spaces'
        previous.mkdir()
        (previous / 'log.txt').write_text('previous', encoding='utf-8')

        def reject(moved):
            raise ValueError('launch rejected')

        with self.assertRaisesRegex(ValueError, 'launch rejected'):
            verify_isolated_package(root, self.source, reject)
        self.assert_package_restored()
        self.assertEqual((previous / 'log.txt').read_text(encoding='utf-8'), 'previous')


if __name__=='__main__':unittest.main()
