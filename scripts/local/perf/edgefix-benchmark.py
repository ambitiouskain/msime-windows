"""Temporary full-Server measurement; does not register TSF or stop the installed IME.

Copies keep Release machine code intact. Equal-length UTF-16 Win32 object-name
substitutions isolate mutexes, pipes, mappings, events and HWND lookup strings.
These modified test copies are never packaged. Only disposable benchmark copies have uiAccess=false; shipping remains signed uiAccess=true.
"""
import ctypes as c
from ctypes import wintypes as w
import json
import os
from pathlib import Path
import shutil
import subprocess
import time

ROOT = Path(__file__).resolve().parents[2]
WORK = ROOT / ".work/lite/edgefix-perf"
kernel = c.WinDLL('kernel32', use_last_error=True)
user = c.WinDLL('user32', use_last_error=True)
psapi = c.WinDLL('psapi', use_last_error=True)
user.WaitForInputIdle.argtypes = [w.HANDLE, w.DWORD]
user.FindWindowW.argtypes = [w.LPCWSTR, w.LPCWSTR]
user.FindWindowW.restype = w.HWND
kernel.GetProcessTimes.argtypes = [w.HANDLE] + [c.POINTER(w.FILETIME)] * 4
kernel.GetProcessHandleCount.argtypes = [w.HANDLE, c.POINTER(w.DWORD)]
psapi.QueryWorkingSet.argtypes = [w.HANDLE, c.c_void_p, w.DWORD]

class Memory(c.Structure):
    _fields_ = [('cb', w.DWORD), ('PageFaultCount', w.DWORD)] + [
        (key, c.c_size_t) for key in ['PeakWorkingSetSize', 'WorkingSetSize', 'QuotaPeakPagedPoolUsage',
        'QuotaPagedPoolUsage', 'QuotaPeakNonPagedPoolUsage', 'QuotaNonPagedPoolUsage', 'PagefileUsage',
        'PeakPagefileUsage', 'PrivateUsage']]
psapi.GetProcessMemoryInfo.argtypes = [w.HANDLE, c.POINTER(Memory), w.DWORD]

def isolated(source, target, flavor):
    substitutions = [('Fany', 'Pef1' if flavor == 'before' else 'Pef2'),
        ('Metasequoia', 'BenchBefore' if flavor == 'before' else 'BenchAfterX'),
        ('metasequoia', 'benchbefore' if flavor == 'before' else 'benchafterx'),
        ('metaseuqoia', 'benchbeforx' if flavor == 'before' else 'benchaftexx')]
    data = source.read_bytes()
    counts = {}
    for old, new in substitutions:
        assert len(old) == len(new)
        old_bytes, new_bytes = old.encode('utf-16le'), new.encode('utf-16le')
        counts[old] = data.count(old_bytes)
        data = data.replace(old_bytes, new_bytes)
    target.write_bytes(data)
    return counts

class ThreadEntry(c.Structure):
    _fields_ = [('dwSize',w.DWORD),('cntUsage',w.DWORD),('th32ThreadID',w.DWORD),('th32OwnerProcessID',w.DWORD),('tpBasePri',w.LONG),('tpDeltaPri',w.LONG),('dwFlags',w.DWORD)]
kernel.CreateToolhelp32Snapshot.argtypes=[w.DWORD,w.DWORD]
kernel.CreateToolhelp32Snapshot.restype=w.HANDLE
kernel.Thread32First.argtypes=[w.HANDLE,c.POINTER(ThreadEntry)]
kernel.Thread32Next.argtypes=[w.HANDLE,c.POINTER(ThreadEntry)]
kernel.CloseHandle.argtypes=[w.HANDLE]
def threads(pid):
    handle=kernel.CreateToolhelp32Snapshot(4,0)
    if handle==c.c_void_p(-1).value:raise c.WinError(c.get_last_error())
    entry=ThreadEntry();entry.dwSize=c.sizeof(entry);count=0
    try:
        ok=kernel.Thread32First(handle,c.byref(entry))
        while ok:
            count+=entry.th32OwnerProcessID==pid
            ok=kernel.Thread32Next(handle,c.byref(entry))
    finally:kernel.CloseHandle(handle)
    return count

def sample(process):
    handle = w.HANDLE(int(process._handle))
    memory = Memory()
    memory.cb = c.sizeof(memory)
    if not psapi.GetProcessMemoryInfo(handle, c.byref(memory), c.sizeof(memory)):
        raise c.WinError(c.get_last_error())
    times = [w.FILETIME() for _ in range(4)]
    if not kernel.GetProcessTimes(handle, *(c.byref(value) for value in times)):
        raise c.WinError(c.get_last_error())
    ticks = lambda value: (value.dwHighDateTime << 32) | value.dwLowDateTime
    pages = (c.c_size_t * 524288)()
    if not psapi.QueryWorkingSet(handle, c.byref(pages), c.sizeof(pages)):
        raise c.WinError(c.get_last_error())
    private_pages = sum(not (pages[i] & 0x100) for i in range(1, pages[0] + 1))
    handles = w.DWORD()
    if not kernel.GetProcessHandleCount(handle, c.byref(handles)):
        raise c.WinError(c.get_last_error())
    return dict(pid=process.pid, private_bytes=memory.PrivateUsage, working_set=memory.WorkingSetSize,
        private_working_set=private_pages * 4096, cpu_ms=(ticks(times[2]) + ticks(times[3])) / 10000,
        handles=handles.value, threads=threads(process.pid))

def emit(output, **values):
    output.write(json.dumps(dict(utc=time.time(), **values), ensure_ascii=False) + '\n')
    output.flush()


def main():
 import sys
 flavor=sys.argv[1]; origin=WORK/"before-bin" if flavor=="before" else ROOT/"server/build-release/bin/Release"
 folder=WORK/("bench-"+flavor);folder.mkdir(exist_ok=True)
 for p in origin.iterdir():
  if p.is_file() and p.suffix.lower()==".dll": shutil.copy2(p,folder/p.name)
  elif p.is_dir(): shutil.copytree(p,folder/p.name,dirs_exist_ok=True)
 executable=folder/("BenchBeforeImeServer.exe" if flavor=="before" else "BenchAfterXImeServer.exe")
 isolated(origin/"MetasequoiaImeServer.exe",executable,flavor)
 # Only isolated measurement copies use asInvoker/no UIAccess. Shipping binary stays true + signed.
 mt=r"C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\mt.exe"
 manifest=WORK/"benchmark-only.manifest"
 manifest.write_text((ROOT/"server/MetasequoiaImeServer.manifest").read_text().replace('uiAccess="true"','uiAccess="false"'))
 subprocess.run([mt,"-nologo","-manifest",str(manifest),"-outputresource:"+str(executable)+";1"],check=True,capture_output=True)
 data=WORK/("data-"+flavor)
 shutil.copytree(ROOT/"installer/app_data",data,dirs_exist_ok=True)
 source=WORK/"before-config.toml" if flavor=="before" else ROOT/"installer/default_config/config.default.toml"
 if flavor=="before" and not source.exists():shutil.copy2(ROOT/"installer/default_config/config.default.toml",source)
 config=source.read_text(encoding="utf-8").replace('tsf_preedit_style = "raw"','tsf_preedit_style = "pinyin"')
 config=config.replace('# tsf_preedit_style = "pinyin"','tsf_preedit_style = "pinyin"')
 if "tsf_preedit_style =" not in config: config=config.replace("[appearance]", "[appearance]\ntsf_preedit_style = \"pinyin\"")
 (data/"config.toml").write_text(config,encoding="utf-8")
 shutil.copy2(ROOT/"localization/english.db",data/"english.db")
 env=dict(os.environ,METASEQUOIA_IME_DATA_DIR=str(data),METASEQUOIA_IME_CONFIG_DIR=str(data))
 output=(WORK/(flavor+"-metrics.jsonl")).open("w",encoding="utf-8");log=(WORK/(flavor+"-runtime.log")).open("wb")
 start=time.perf_counter();proc=subprocess.Popen([str(executable),"--watchdog-managed"],cwd=folder,env=env,stdout=log,stderr=log,creationflags=subprocess.CREATE_NO_WINDOW)
 try:
  idle=user.WaitForInputIdle(w.HANDLE(int(proc._handle)),30000)
  if idle or proc.poll() is not None:raise RuntimeError((idle,proc.poll()))
  emit(output,stage="ready",startup_ms=(time.perf_counter()-start)*1000,**sample(proc))
  subprocess.run(["powershell","-NoProfile","-Command",f"(Get-Process -Id {proc.pid}).Modules | Select-Object ModuleName,ModuleMemorySize | ConvertTo-Json"],stdout=(WORK/(flavor+"-modules.json")).open("w"),check=True)
  time.sleep(10);emit(output,stage="idle_start",**sample(proc));time.sleep(30);emit(output,stage="idle_end",**sample(proc))
  probe=folder/("probe-"+flavor+".exe");isolated(WORK/"latency-reference.exe",probe,flavor)
  for args in [[],["--latency","300"]]:
   result=subprocess.run([str(probe)]+args,capture_output=True,text=True,timeout=120)
   emit(output,stage="contract" if not args else "input",code=result.returncode,stdout=result.stdout,stderr=result.stderr,**sample(proc))
   if result.returncode:raise RuntimeError(result.stdout+result.stderr)
  time.sleep(60);emit(output,stage="post_input_60s",**sample(proc))
 finally:
  proc.terminate();proc.wait(timeout=15);log.close();output.close()
if __name__=="__main__":main()
