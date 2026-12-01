"""Run isolated bench Server copy and break down committed memory and threads."""
import ctypes as c, ctypes.wintypes as w, os, sys, subprocess, time, json, collections
from pathlib import Path
k=c.WinDLL('kernel32',use_last_error=True); u=c.WinDLL('user32'); ps=c.WinDLL('psapi'); nt=c.WinDLL('ntdll')
class MBI(c.Structure):
    _fields_=[('BaseAddress',c.c_void_p),('AllocationBase',c.c_void_p),('AllocationProtect',w.DWORD),('PartitionId',w.WORD),('RegionSize',c.c_size_t),('State',w.DWORD),('Protect',w.DWORD),('Type',w.DWORD)]
k.VirtualQueryEx.argtypes=[w.HANDLE,c.c_void_p,c.POINTER(MBI),c.c_size_t]; k.VirtualQueryEx.restype=c.c_size_t
k.OpenProcess.restype=w.HANDLE; k.OpenThread.restype=w.HANDLE
ps.GetMappedFileNameW.argtypes=[w.HANDLE,c.c_void_p,w.LPWSTR,w.DWORD]
class Mem(c.Structure):
    _fields_=[('cb',w.DWORD),('PageFaultCount',w.DWORD)]+[(x,c.c_size_t) for x in ['a','WorkingSetSize','b','c','d','e','PagefileUsage','f','PrivateUsage']]
def regions(h):
    addr=0; m=MBI(); out=[]
    while k.VirtualQueryEx(h,c.c_void_p(addr),c.byref(m),c.sizeof(m)):
        out.append((m.BaseAddress or 0,m.AllocationBase or 0,m.RegionSize,m.State,m.Protect,m.Type))
        addr=(m.BaseAddress or 0)+m.RegionSize
        if addr>=0x7fffffffffff: break
    return out
def modname(h,a):
    buf=c.create_unicode_buffer(520)
    if ps.GetMappedFileNameW(h,c.c_void_p(a),buf,520): return buf.value.split(chr(92))[-1]
    return None
class TE(c.Structure):
    _fields_=[('dwSize',w.DWORD),('cntUsage',w.DWORD),('tid',w.DWORD),('pid',w.DWORD),('b',w.LONG),('d',w.LONG),('f',w.DWORD)]
k.CreateToolhelp32Snapshot.restype=w.HANDLE
def threads(pid,h,mods):
    s=k.CreateToolhelp32Snapshot(4,0); e=TE(); e.dwSize=c.sizeof(e); res=collections.Counter()
    ok=k.Thread32First(w.HANDLE(s),c.byref(e))
    while ok:
        if e.pid==pid:
            th=k.OpenThread(0x0040|0x0800,False,e.tid)
            start=c.c_void_p()
            nt.NtQueryInformationThread(w.HANDLE(th),9,c.byref(start),c.sizeof(start),None)
            buf=c.create_unicode_buffer(256); desc=c.c_wchar_p()
            name=''
            try:
                if k.GetThreadDescription(w.HANDLE(th),c.byref(desc))>=0 and desc.value: name=desc.value
            except Exception: pass
            sa=start.value or 0
            mod=None
            for base,size,mn in mods:
                if base<=sa<base+size: mod=mn;off=sa-base;break
            res[(mod or hex(sa)) + ('|'+name if name else '')]+=1
            k.CloseHandle(w.HANDLE(th))
        ok=k.Thread32Next(w.HANDLE(s),c.byref(e))
    k.CloseHandle(w.HANDLE(s)); return res
def analyze(pid,label):
    h=k.OpenProcess(0x0410,False,pid)
    rs=regions(h)
    mods={}
    for base,ab,size,st,pr,ty in rs:
        if ty==0x1000000:  # MEM_IMAGE
            mods.setdefault(ab,[0,None]); mods[ab][0]=max(mods[ab][0],base+size-ab)
    modlist=[(ab,v[0],modname(h,ab)) for ab,v in mods.items()]
    priv=collections.Counter(); bysize=[]
    alloc=collections.defaultdict(int)
    for base,ab,size,st,pr,ty in rs:
        if st==0x1000 and ty==0x20000: alloc[ab]+=size
    tot=sum(alloc.values())
    big=sorted(alloc.items(),key=lambda x:-x[1])[:25]
    m=Mem(); m.cb=c.sizeof(m); ps.GetProcessMemoryInfo(w.HANDLE(h),c.byref(m),c.sizeof(m))
    print(f"== {label}: PrivateUsage={m.PrivateUsage/2**20:.2f} MiB WS={m.WorkingSetSize/2**20:.2f} committed MEM_PRIVATE={tot/2**20:.2f} MiB")
    for ab,sz in big: print(f"  {ab:#x} {sz/2**20:8.2f} MiB")
    # mapped committed
    mapped=sum(size for base,ab,size,st,pr,ty in rs if st==0x1000 and ty==0x40000)
    print(f"  committed MEM_MAPPED={mapped/2**20:.2f} MiB")
    # image private (copy-on-write written) not counted
    th=threads(pid,h,modlist)
    print(f"  threads={sum(th.values())}")
    for kx,v in th.most_common(): print(f"   {v:3d} {kx}")
    k.CloseHandle(w.HANDLE(h))
if __name__=='__main__':
    if sys.argv[1]=='pid':
        analyze(int(sys.argv[2]),'pid'); sys.exit()
    folder=Path(sys.argv[1]); exe=folder/sys.argv[2]; data=Path(sys.argv[3])
    env=dict(os.environ,METASEQUOIA_IME_DATA_DIR=str(data),METASEQUOIA_IME_CONFIG_DIR=str(data))
    p=subprocess.Popen([str(exe),'--watchdog-managed'],cwd=folder,env=env,creationflags=0x08000000)
    try:
        u.WaitForInputIdle(w.HANDLE(int(p._handle)),30000); time.sleep(float(sys.argv[4]) if len(sys.argv)>4 else 8)
        analyze(p.pid,'idle')
    finally:
        p.terminate(); p.wait(10)

def heaps(pid):
    h=k.OpenProcess(0x0410,False,pid)
    class PBI(c.Structure):
        _fields_=[('r1',c.c_void_p),('Peb',c.c_void_p),('r2',c.c_void_p*2),('pid',c.c_void_p),('r3',c.c_void_p)]
    pbi=PBI(); nt.NtQueryInformationProcess(w.HANDLE(h),0,c.byref(pbi),c.sizeof(pbi),None)
    def rd(addr,n):
        b=(c.c_char*n)(); got=c.c_size_t()
        k.ReadProcessMemory(w.HANDLE(h),c.c_void_p(addr),b,n,c.byref(got)); return bytes(b)
    import struct
    peb=rd(pbi.Peb,0x100)
    num=struct.unpack_from('<I',peb,0xE8)[0]; arr=struct.unpack_from('<Q',peb,0xF0)[0]; ph=struct.unpack_from('<Q',peb,0x30)[0]
    hs=struct.unpack_from('<%dQ'%num,rd(arr,8*num))
    print('process heap',hex(ph),'heaps',[hex(x) for x in hs])
