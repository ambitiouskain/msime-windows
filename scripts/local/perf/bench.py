"""Same-machine Server comparison on isolated, uiAccess=false copies (see edgefix-benchmark.py).

usage: bench.py <label> <bench-folder> <out-dir>
The bench folder holds BenchAfterXImeServer.exe + probe-after.exe made by mkbench.py.
A fresh copy of the fix2 data directory is used for every run.
"""
import importlib.util, json, os, shutil, subprocess, sys, time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
spec = importlib.util.spec_from_file_location("eb", Path(__file__).with_name("edgefix-benchmark.py"))
eb = importlib.util.module_from_spec(spec); spec.loader.exec_module(eb)

label, folder, out = sys.argv[1], Path(sys.argv[2]), Path(sys.argv[3])
out.mkdir(parents=True, exist_ok=True)
data = out / ("data-" + label)
if data.exists(): shutil.rmtree(data)
shutil.copytree(ROOT / ".work/lite/edgefix-perf/data-after", data)
for name in ("msime.db-shm", "msime.db-wal"):
    (data / name).unlink(missing_ok=True)
env = dict(os.environ, METASEQUOIA_IME_DATA_DIR=str(data), METASEQUOIA_IME_CONFIG_DIR=str(data))
metrics = (out / (label + "-metrics.jsonl")).open("w", encoding="utf-8")
start = time.perf_counter()
proc = subprocess.Popen([str(folder / "BenchAfterXImeServer.exe"), "--watchdog-managed"], cwd=folder, env=env,
                        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, creationflags=subprocess.CREATE_NO_WINDOW)
try:
    idle = eb.user.WaitForInputIdle(eb.w.HANDLE(int(proc._handle)), 30000)
    if idle or proc.poll() is not None: raise RuntimeError((idle, proc.poll()))
    eb.emit(metrics, stage="ready", startup_ms=(time.perf_counter() - start) * 1000, **eb.sample(proc))
    time.sleep(15); eb.emit(metrics, stage="idle_15s", **eb.sample(proc))
    for args in [[], ["--latency", "300"]]:
        r = subprocess.run([str(folder / "probe-after.exe")] + args, capture_output=True, text=True, timeout=120)
        eb.emit(metrics, stage="contract" if not args else "input", code=r.returncode, stdout=r.stdout,
                stderr=r.stderr, **eb.sample(proc))
        if r.returncode: raise RuntimeError(r.stdout + r.stderr)
    time.sleep(30); eb.emit(metrics, stage="post_input_30s", **eb.sample(proc))
finally:
    proc.terminate(); proc.wait(timeout=15); metrics.close()
for line in (out / (label + "-metrics.jsonl")).read_text(encoding="utf-8").splitlines():
    d = json.loads(line)
    print(label, d["stage"], "priv=%.2f" % (d["private_bytes"] / 2**20), "pws=%.2f" % (d["private_working_set"] / 2**20),
          "ws=%.2f" % (d["working_set"] / 2**20), "thr=%d" % d["threads"], "cpu=%.0f" % d["cpu_ms"],
          d.get("stdout", "").strip()[:120], ("start=%.0fms" % d["startup_ms"]) if "startup_ms" in d else "")
