"""Read a Player save without interfering with atomic replacement."""
import ctypes
from ctypes import wintypes
import os
import sys


def read_save_bytes(path):
    if sys.platform != "win32":
        return path.read_bytes()
    import msvcrt

    # Let ReplaceFileW publish a new snapshot while this handle reads the old one.
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    create_file = kernel.CreateFileW
    create_file.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, ctypes.c_void_p,
                            wintypes.DWORD, wintypes.DWORD, wintypes.HANDLE]
    create_file.restype = wintypes.HANDLE
    generic_read = 0x80000000
    share_read_write_delete = 1 | 2 | 4
    open_existing = 3
    handle = create_file(str(path), generic_read, share_read_write_delete, None, open_existing, 0, None)
    if handle == ctypes.c_void_p(-1).value:
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        fd = msvcrt.open_osfhandle(handle, os.O_RDONLY | os.O_BINARY)
    except OSError:
        kernel.CloseHandle.argtypes = [wintypes.HANDLE]
        kernel.CloseHandle(handle)
        raise
    with os.fdopen(fd, "rb") as stream:
        return stream.read()
