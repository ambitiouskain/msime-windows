"""Start a Server copy suspended, resume, and when PrivateUsage jumps by >= THRESH MiB,
suspend and print symbolized stacks of every thread (dbghelp, PDB next to original exe).
usage: stackcatch.py <folder> <exe> <data> [thresh_mib] [extra args...]"""
import ctypes as c, ctypes.wintypes as w, os, subprocess, sys, time

k = c.WinDLL('kernel32', use_last_error=True)
ps = c.WinDLL('psapi')
nt = c.WinDLL('ntdll')
dh = c.WinDLL(r'C:\Windows\System32\dbghelp.dll')
k.OpenThread.restype = w.HANDLE
k.CreateToolhelp32Snapshot.restype = w.HANDLE


class Mem(c.Structure):
    _fields_ = [('cb', w.DWORD), ('PageFaultCount', w.DWORD)] + [(x, c.c_size_t) for x in
        ['a', 'WorkingSetSize', 'b', 'c2', 'd', 'e', 'PagefileUsage', 'f', 'PrivateUsage']]


def private(h):
    m = Mem(); m.cb = c.sizeof(m)
    ps.GetProcessMemoryInfo(h, c.byref(m), c.sizeof(m))
    return m.PrivateUsage


class CONTEXT(c.Structure):
    _pack_ = 16
    _fields_ = [('P1Home', c.c_uint64)] * 0 + [
        ('P', c.c_uint64 * 6), ('ContextFlags', w.DWORD), ('MxCsr', w.DWORD),
        ('Seg', w.WORD * 6), ('EFlags', w.DWORD), ('Dr', c.c_uint64 * 6),
        ('Rax', c.c_uint64), ('Rcx', c.c_uint64), ('Rdx', c.c_uint64), ('Rbx', c.c_uint64),
        ('Rsp', c.c_uint64), ('Rbp', c.c_uint64), ('Rsi', c.c_uint64), ('Rdi', c.c_uint64),
        ('R', c.c_uint64 * 8), ('Rip', c.c_uint64), ('Flt', c.c_byte * 512),
        ('Vec', c.c_byte * (26 * 16)), ('VectorControl', c.c_uint64), ('Dbg', c.c_uint64 * 5)]


class ADDRESS64(c.Structure):
    _fields_ = [('Offset', c.c_uint64), ('Segment', w.WORD), ('Mode', c.c_int)]


class STACKFRAME64(c.Structure):
    _fields_ = [('AddrPC', ADDRESS64), ('AddrReturn', ADDRESS64), ('AddrFrame', ADDRESS64),
                ('AddrStack', ADDRESS64), ('AddrBStore', ADDRESS64), ('FuncTableEntry', c.c_void_p),
                ('Params', c.c_uint64 * 4), ('Far', w.BOOL), ('Virtual', w.BOOL),
                ('Reserved', c.c_uint64 * 3), ('KdHelp', c.c_byte * 0x80)]


class SYMBOL_INFO(c.Structure):
    _fields_ = [('SizeOfStruct', w.ULONG), ('TypeIndex', w.ULONG), ('Reserved', c.c_uint64 * 2),
                ('Index', w.ULONG), ('Size', w.ULONG), ('ModBase', c.c_uint64), ('Flags', w.ULONG),
                ('Value', c.c_uint64), ('Address', c.c_uint64), ('Register', w.ULONG), ('Scope', w.ULONG),
                ('Tag', w.ULONG), ('NameLen', w.ULONG), ('MaxNameLen', w.ULONG), ('Name', c.c_char * 1024)]


class TE(c.Structure):
    _fields_ = [('dwSize', w.DWORD), ('cntUsage', w.DWORD), ('tid', w.DWORD), ('pid', w.DWORD),
                ('b', w.LONG), ('d', w.LONG), ('f', w.DWORD)]


def thread_ids(pid):
    s = k.CreateToolhelp32Snapshot(4, 0); e = TE(); e.dwSize = c.sizeof(e); out = []
    ok = k.Thread32First(w.HANDLE(s), c.byref(e))
    while ok:
        if e.pid == pid: out.append(e.tid)
        ok = k.Thread32Next(w.HANDLE(s), c.byref(e))
    k.CloseHandle(w.HANDLE(s)); return out


def stacks(hproc, pid, sympath):
    dh.SymSetOptions(0x2 | 0x10 | 0x4)  # UNDNAME | LOAD_LINES | DEFERRED
    dh.SymInitializeW(hproc, c.c_wchar_p(sympath), True)
    fta = dh.SymFunctionTableAccess64; gmb = dh.SymGetModuleBase64
    dh.StackWalk64.argtypes = [w.DWORD, w.HANDLE, w.HANDLE, c.c_void_p, c.c_void_p, c.c_void_p, c.c_void_p, c.c_void_p, c.c_void_p]
    for tid in thread_ids(pid):
        th = k.OpenThread(0x0008 | 0x0010 | 0x0040, False, tid)
        ctx = CONTEXT(); ctx.ContextFlags = 0x10000B  # CONTEXT_FULL (AMD64)
        if not k.GetThreadContext(w.HANDLE(th), c.byref(ctx)):
            continue
        sf = STACKFRAME64(); sf.AddrPC.Offset = ctx.Rip; sf.AddrPC.Mode = 3
        sf.AddrFrame.Offset = ctx.Rsp; sf.AddrFrame.Mode = 3; sf.AddrStack.Offset = ctx.Rsp; sf.AddrStack.Mode = 3
        frames = []
        for _ in range(48):
            if not dh.StackWalk64(0x8664, hproc, w.HANDLE(th), c.byref(sf), c.byref(ctx), None,
                                  c.cast(fta, c.c_void_p), c.cast(gmb, c.c_void_p), None):
                break
            si = SYMBOL_INFO(); si.SizeOfStruct = 88; si.MaxNameLen = 1000
            disp = c.c_uint64()
            if dh.SymFromAddr(hproc, c.c_uint64(sf.AddrPC.Offset), c.byref(disp), c.byref(si)):
                frames.append(si.Name.decode(errors='replace'))
            else:
                frames.append(hex(sf.AddrPC.Offset))
        interesting = [f for f in frames if not f.startswith(('Nt', 'Zw', 'Rtl', 'Ldr', 'Tpp', 'Tp', '0x'))]
        print(f'-- thread {tid}:')
        for f in frames[:40]: print('   ', f)
        k.CloseHandle(w.HANDLE(th))
    dh.SymCleanup(hproc)


def main():
    folder, exe, data = sys.argv[1:4]
    thresh = float(sys.argv[4]) if len(sys.argv) > 4 else 40
    extra = sys.argv[5:]
    env = dict(os.environ, METASEQUOIA_IME_DATA_DIR=data, METASEQUOIA_IME_CONFIG_DIR=data)
    p = subprocess.Popen([os.path.join(folder, exe), '--watchdog-managed'] + extra, cwd=folder, env=env,
                         creationflags=0x08000000 | 0x4)
    h = w.HANDLE(int(p._handle))
    try:
        base = private(h)
        nt.NtResumeProcess(h)
        deadline = time.perf_counter() + 20
        while time.perf_counter() < deadline:
            cur = private(h)
            if cur - base >= thresh * 2 ** 20:
                nt.NtSuspendProcess(h)
                print(f'caught: private {base/2**20:.1f} -> {cur/2**20:.1f} MiB')
                stacks(h, p.pid, sys.argv[0] and r'D:\Code\workspace\MSIMEZHJA\msime-windows-0.11.1-zhja\server\build-release\bin\Release')
                return
            base = min(base, cur) if False else base
        print('not caught')
    finally:
        p.kill()


main()
