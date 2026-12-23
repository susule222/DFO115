"""Windows x64: one local full dump of the exact DFO client. Does not enable privileges."""
import ctypes as c
from ctypes import wintypes as w
from datetime import datetime
import hashlib
import json
import msvcrt
import os
from pathlib import Path
import struct
import sys
import time

TARGET = Path(r"D:\DNF\client\115US\DFO261006.zip\DFO.exe")
OUT = Path(__file__).resolve().parents[1] / "evidence" / "DFO261006-runtime"
FLAGS = 0x2 | 0x800 | 0x1000  # FullMemory, FullMemoryInfo, ThreadInfo
k = c.WinDLL("kernel32", use_last_error=True, winmode=0x800)
d = c.WinDLL("dbghelp", use_last_error=True, winmode=0x800)


def bind(dll, name, result, *params):
    fn = getattr(dll, name)
    fn.argtypes, fn.restype = params, result
    return fn


class Entry(c.Structure):
    _fields_ = [("size", w.DWORD), ("usage", w.DWORD), ("pid", w.DWORD),
                ("heap", c.c_size_t), ("module", w.DWORD), ("threads", w.DWORD),
                ("parent", w.DWORD), ("priority", w.LONG), ("flags", w.DWORD),
                ("exe", w.WCHAR * 260)]


snapshot = bind(k, "CreateToolhelp32Snapshot", w.HANDLE, w.DWORD, w.DWORD)
first = bind(k, "Process32FirstW", w.BOOL, w.HANDLE, c.POINTER(Entry))
advance = bind(k, "Process32NextW", w.BOOL, w.HANDLE, c.POINTER(Entry))
open_process = bind(k, "OpenProcess", w.HANDLE, w.DWORD, w.BOOL, w.DWORD)
close = bind(k, "CloseHandle", w.BOOL, w.HANDLE)
query = bind(k, "QueryFullProcessImageNameW", w.BOOL, w.HANDLE, w.DWORD, w.LPWSTR, c.POINTER(w.DWORD))
dump = bind(d, "MiniDumpWriteDump", w.BOOL, w.HANDLE, w.DWORD, w.HANDLE, w.DWORD,
            c.c_void_p, c.c_void_p, c.c_void_p)


def named_pids():
    handle = snapshot(2, 0)
    if handle == w.HANDLE(-1).value:
        raise c.WinError(c.get_last_error())
    try:
        ent = Entry()
        ent.size = c.sizeof(ent)
        ok = first(handle, c.byref(ent))
        pids = []
        while ok:
            if ent.exe.casefold() == TARGET.name.casefold():
                pids.append(ent.pid)
            ok = advance(handle, c.byref(ent))
        return pids
    finally:
        close(handle)


def matches(handle):
    n = w.DWORD(32768)
    buf = c.create_unicode_buffer(n.value)
    return bool(query(handle, 0, buf, c.byref(n))) and Path(buf.value) == TARGET


def verify(path, pid):
    size = path.stat().st_size
    with path.open("rb") as f:
        def unpack(fmt, pos):
            f.seek(pos)
            return struct.unpack(fmt, f.read(struct.calcsize(fmt)))
        sig, _, count, directory, _, _, flags = unpack("<4sIIIIIQ", 0)
        if sig != b"MDMP" or flags & 2 == 0 or not 0 < count <= 1024 or directory + 12*count > size:
            raise ValueError("not a full-memory minidump")
        streams = {}
        for i in range(count):
            kind, length, off = unpack("<III", directory + 12*i)
            if off + length > size:
                raise ValueError("stream past EOF")
            streams[kind] = (off, length)
        off, length = streams[9]  # Memory64ListStream
        ranges, data = unpack("<QQ", off)
        if not ranges or 16 + ranges*16 > length or data < 32:
            raise ValueError("invalid Memory64List")
        total = sum(unpack("<QQ", off + 16 + i*16)[1] for i in range(ranges))
        if not total or data + total > size:
            raise ValueError("truncated process memory")
        mods = unpack("<I", streams[4][0])[0]
        mod_start, mod_length = streams[4]
        if 4 + mods*108 > mod_length:
            raise ValueError("invalid module list")
        names = []
        for i in range(mods):
            name_off, = unpack("<I", mod_start + 4 + i*108 + 20)
            n, = unpack("<I", name_off)
            if n > 65536 or n % 2 or name_off+4+n > size:
                raise ValueError("invalid module name")
            names.append(Path(f.read(n).decode("utf-16-le")))
        if TARGET not in names:
            raise ValueError("target executable not found in dump module list")
        threads = unpack("<I", streams[3][0])[0]
        if not threads:
            raise ValueError("empty thread list")
        if 15 in streams and streams[15][1] >= 12:
            _, mask, recorded_pid = unpack("<III", streams[15][0])
            if mask & 1 and recorded_pid != pid:
                raise ValueError("dump PID mismatch")
        f.seek(0)
        return dict(flags=hex(flags), bytes=size, memory_ranges=ranges, process_memory_bytes=total,
                    modules=mods, threads=threads, embedded_module_path=str(TARGET),
                    sha256=hashlib.file_digest(f, "sha256").hexdigest())


def main():
    # Caller creates a unique request directory; never overwrite another acquisition.
    run = OUT / sys.argv[1]
    if not sys.argv[1].isascii() or not sys.argv[1].isdigit() or not run.is_dir():
        raise ValueError("invalid request directory")
    def status(state, **extra):
        tmp = run / "status.tmp"
        tmp.write_text(json.dumps(dict(state=state, time=datetime.now().astimezone().isoformat(),
                                       **extra), ensure_ascii=False, indent=2), encoding="utf-8")
        tmp.replace(run / "status.json")
    try:
        if c.sizeof(c.c_void_p) != 8:
            raise ValueError("64-bit interpreter required")
        status("waiting", target=str(TARGET))
        end = time.monotonic()+180
        while time.monotonic() < end:
            for pid in named_pids():
                q = open_process(0x1000, False, pid)
                if not q:
                    continue
                try:
                    if not matches(q):
                        continue
                    h = open_process(0x0410, False, pid)  # QUERY_INFORMATION | VM_READ
                    if not h:
                        err = c.get_last_error()
                        if err == 87:
                            continue
                        raise c.WinError(err)
                finally:
                    close(q)
                try:
                    if not matches(h):
                        continue
                    final = run / f"DFO-{pid}-full.dmp"
                    partial = final.with_suffix(".partial")
                    status("writing", pid=pid)
                    with partial.open("xb") as f:
                        if not dump(h, pid, msvcrt.get_osfhandle(f.fileno()), FLAGS, None, None, None):
                            raise OSError(f"MiniDumpWriteDump HRESULT 0x{c.get_last_error() & 0xffffffff:08x}")
                finally:
                    close(h)
                status("verifying", pid=pid)
                result = verify(partial, pid)
                partial.rename(final)
                status("verified", pid=pid, path=str(final), **result)
                return
            time.sleep(.35)
        raise TimeoutError("No matching DFO.exe during this 180-second watch")
    except Exception as exc:
        status("failed", error=str(exc))
        raise


if __name__ == "__main__":
    main()
