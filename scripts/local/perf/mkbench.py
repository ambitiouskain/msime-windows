"""Make an isolated, uiAccess=false measurement copy of the current Release Server.

usage: mkbench.py <out-folder>
Reuses the name isolation of .work/lite/edgefix-benchmark.py ('after' flavor).
"""
import importlib.util, shutil, subprocess, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
spec = importlib.util.spec_from_file_location("eb", Path(__file__).with_name("edgefix-benchmark.py"))
eb = importlib.util.module_from_spec(spec); spec.loader.exec_module(eb)

out = Path(sys.argv[1]); out.mkdir(parents=True, exist_ok=True)
origin = ROOT / "server/build-release/bin/Release"
for p in origin.iterdir():
    if p.is_file() and p.suffix.lower() == ".dll": shutil.copy2(p, out / p.name)
    elif p.is_dir(): shutil.copytree(p, out / p.name, dirs_exist_ok=True)
exe = out / "BenchAfterXImeServer.exe"
print(eb.isolated(origin / "MetasequoiaImeServer.exe", exe, "after"))
mt = r"C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\mt.exe"
manifest = out.parent / "benchmark-only.manifest"
manifest.write_text((ROOT / "server/MetasequoiaImeServer.manifest").read_text().replace('uiAccess="true"', 'uiAccess="false"'))
subprocess.run([mt, "-nologo", "-manifest", str(manifest), "-outputresource:" + str(exe) + ";1"], check=True)
eb.isolated(ROOT / ".work/lite/edgefix-perf/latency-reference.exe", out / "probe-after.exe", "after")
