"""wine_fix.py - numpy under older Wine (Linux players; found on Wine 10.0, 2027-01-01).

numpy 2's core module calls crealf, cimagf ... (real / imaginary part of a complex), which Wine 10.0's ucrtbase does
not implement: "Call to unimplemented function ucrtbase.dll.crealf, aborting" and the extractor's process dies on
"import numpy". apply() loads that module before numpy does and points those imports at our own few bytes of code.
Windows: does nothing.
Import this before anything that imports numpy (extract.py does, for the run and for every worker)."""
import ctypes
import os
import struct
import sys
from pathlib import Path

# x64: a float complex (8 bytes) comes in rcx itself, a double one (16 bytes) as a pointer in rcx; long double = double
_RE, _IM = b"\xf2\x0f\x10\x01\xc3", b"\xf2\x0f\x10\x41\x08\xc3"  # movsd xmm0, [rcx] / [rcx+8]; ret
CODE = {b"crealf": b"\x66\x0f\x6e\xc1\xc3",                     # movd xmm0, ecx; ret
        b"cimagf": b"\x48\xc1\xe9\x20\x66\x0f\x6e\xc1\xc3",     # shr rcx, 32; movd xmm0, ecx; ret
        b"creal": _RE, b"creall": _RE, b"cimag": _IM, b"cimagl": _IM}


def _import_slots(base, wanted):
    """{name: address of its import-table slot} of a loaded x64 module, for the wanted function names."""
    def u32(a):
        return ctypes.c_uint32.from_address(a).value
    d = base + u32(base + 0x3C) + 24 + 112 + 8  # optional header's data directory 1: imports
    d = base + u32(d)
    found = {}
    while u32(d + 12):
        names, slots = base + u32(d), base + u32(d + 16)
        i = 0
        while (v := ctypes.c_uint64.from_address(names + 8 * i).value):
            if not v >> 63 and (name := ctypes.string_at(base + v + 2)) in wanted:
                found[name] = slots + 8 * i
            i += 1
        d += 20
    return found


def apply():
    if sys.platform != "win32" or struct.calcsize("P") != 8 or "numpy" in sys.modules:
        return False
    if not hasattr(ctypes.WinDLL("ntdll"), "wine_get_version"):
        return False
    for p in map(Path, sys.path):
        pyd = next(iter((p / "numpy" / "_core").glob("_multiarray_umath*.pyd")), None)
        if pyd:
            break
    else:
        return False
    libs = p / "numpy.libs"
    if libs.is_dir():
        os.add_dll_directory(str(libs.resolve()))
    slots = _import_slots(ctypes.WinDLL(str(pyd.resolve()))._handle, CODE)
    if not slots:
        return False
    k = ctypes.WinDLL("kernel32")
    k.VirtualAlloc.restype = ctypes.c_void_p
    k.VirtualAlloc.argtypes = (ctypes.c_void_p, ctypes.c_size_t, ctypes.c_uint32, ctypes.c_uint32)
    k.VirtualProtect.argtypes = (ctypes.c_void_p, ctypes.c_size_t, ctypes.c_uint32, ctypes.c_void_p)
    page = k.VirtualAlloc(None, 16 * len(slots), 0x3000, 0x40)  # commit + reserve, execute + write
    if not page:
        return False
    for i, (name, slot) in enumerate(slots.items()):
        code, old = page + 16 * i, ctypes.c_uint32()
        ctypes.memmove(code, CODE[name], len(CODE[name]))
        if k.VirtualProtect(slot, 8, 0x04, ctypes.byref(old)):
            ctypes.c_uint64.from_address(slot).value = code
            k.VirtualProtect(slot, 8, old.value, ctypes.byref(old))
    return True


try:
    applied = apply()
except Exception:  # noqa: BLE001 - only a workaround: without it numpy loads as it always did
    applied = False
