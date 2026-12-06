"""Holds the hero of the running original (tools/original/run.sh) at a place: hold.py <seconds to wait> <x> <y> <z> [seconds].
The hero object's address is at 0x43B15C of the Xbox program; its place is at +0xF0 and, as the matrix's last row, at +0x90.
Works on the process from outside (Read / WriteProcessMemory), only on the test copy named original.exe."""
import ctypes
import ctypes.wintypes as W
import struct
import subprocess
import sys
import time

k = ctypes.WinDLL('kernel32', use_last_error=True)
k.OpenProcess.restype = W.HANDLE
k.ReadProcessMemory.argtypes = [W.HANDLE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.c_void_p]
k.WriteProcessMemory.argtypes = [W.HANDLE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.c_void_p]


class MBI(ctypes.Structure):
    _fields_ = [('base', ctypes.c_void_p), ('abase', ctypes.c_void_p), ('aprot', W.DWORD), ('part', W.WORD), ('size', ctypes.c_size_t),
                ('state', W.DWORD), ('prot', W.DWORD), ('type', W.DWORD)]


k.VirtualQueryEx.argtypes = [W.HANDLE, ctypes.c_void_p, ctypes.POINTER(MBI), ctypes.c_size_t]


def main():
    wait, pos = float(sys.argv[1]), struct.pack('<3f', *map(float, sys.argv[2:5]))
    secs = float(sys.argv[5]) if len(sys.argv) > 5 else 30
    time.sleep(wait)
    out = subprocess.run(['tasklist', '/fi', 'imagename eq original.exe', '/fo', 'csv', '/nh'], capture_output=True, text=True).stdout
    pid = int(out.split(',')[1].strip('"'))
    h = k.OpenProcess(0x0438, False, pid)

    def rd(a, n):
        b = ctypes.create_string_buffer(n)
        return b.raw if k.ReadProcessMemory(h, a, b, n, None) else None

    # the Xbox's memory: where its program's header ("XBEH") lies 0x10000 after the start
    m, a, base = MBI(), 0, None
    while k.VirtualQueryEx(h, a, ctypes.byref(m), ctypes.sizeof(m)):
        b = m.base or 0
        if m.state == 0x1000 and not m.prot & 0x101:
            for off in (0, 0x10000):
                if m.size > off + 4 and rd(b + off, 4) == b'XBEH':
                    c = b + off - 0x10000
                    p = rd(c + 0x43B15C, 4)
                    if p and struct.unpack('<I', p)[0]:
                        base = c
        a = b + m.size
    if base is None:
        sys.exit('no Xbox memory with a hero found')
    hero = struct.unpack('<I', rd(base + 0x43B15C, 4))[0]
    print('memory at %#x, hero %#x, at' % (base, hero), struct.unpack('<3f', rd(base + hero + 0xF0, 12)))
    o, end = base + hero, time.time() + secs
    while time.time() < end:
        k.WriteProcessMemory(h, o + 0xF0, pos, 12, None)
        k.WriteProcessMemory(h, o + 0x90, pos, 12, None)
        time.sleep(0.002)


main()
