#!/usr/bin/env python3
import subprocess, time, os, glob, shutil, re

ROOT = "/data/data/com.termux/files/home/processor-capability-check"
SRC = ROOT + "/bench/llama.cpp-src"
BASE = "/data/data/com.termux/files/usr/tmp/opencode/other-audit"

def max_temp():
    vals = []
    for p in glob.glob("/sys/class/thermal/thermal_zone*/temp"):
        try: vals.append(int(open(p).read()))
        except Exception: pass
    return max(vals)/1000 if vals else -1

def freq_ok():
    try:
        c4 = int(open("/sys/devices/system/cpu/cpu4/cpufreq/scaling_max_freq").read())
        c7 = int(open("/sys/devices/system/cpu/cpu7/cpufreq/scaling_max_freq").read())
        return c4 >= 2419200 and c7 >= 2841600, c4, c7
    except Exception:
        return False, -1, -1

def cooldown(label, maxwait=600):
    t0 = time.time()
    while time.time() - t0 < maxwait:
        ok, c4, c7 = freq_ok()
        t = max_temp()
        if ok and t <= 52:
            print(f"[{label}] ready temp={t:.1f}C cpu4max={c4} cpu7max={c7} after {time.time()-t0:.0f}s", flush=True)
            return True
        time.sleep(15)
    print(f"[{label}] WARNING timeout temp={max_temp():.1f} freq={freq_ok()}", flush=True)
    return False

def stats():
    out = subprocess.run(["ccache","-s"],capture_output=True,text=True).stdout
    d = {}
    for line in out.splitlines():
        m = re.match(r"\s*(Hits|Misses|Cacheable calls):\s+(\d+)", line)
        if m: d[m.group(1)] = int(m.group(2))
    return d

def build(name, native, disable):
    bdir = os.path.join(BASE, name)
    if os.path.exists(bdir): shutil.rmtree(bdir)
    args = ["cmake","-S",SRC,"-B",bdir,"-G","Ninja",
            "-DCMAKE_BUILD_TYPE=Release","-DBUILD_SHARED_LIBS=ON",
            "-DLLAMA_BUILD_TESTS=OFF","-DLLAMA_BUILD_EXAMPLES=OFF",
            "-DLLAMA_BUILD_SERVER=OFF","-DLLAMA_BUILD_APP=OFF",
            "-DLLAMA_BUILD_TOOLS=ON","-DGGML_VULKAN=OFF","-DGGML_OPENMP=OFF"]
    args += ["-DGGML_NATIVE=ON"] if native else ["-DGGML_NATIVE=OFF","-DGGML_CPU_ARM_ARCH=armv8-a"]
    r = subprocess.run(args, capture_output=True, text=True)
    if r.returncode != 0:
        print(name, "CONFIG FAIL", r.stdout[-1000:], r.stderr[-1000:], flush=True); return None
    env = dict(os.environ)
    if disable: env["CCACHE_DISABLE"] = "1"
    s0 = stats()
    t = time.time()
    r = subprocess.run(["cmake","--build",bdir,"--target","llama-common","-j","4"],
                       capture_output=True, text=True, env=env)
    dt = time.time() - t
    s1 = stats()
    print(f"{name}: native={native} ccache_disabled={disable} build={dt:.1f}s rc={r.returncode} "
          f"temp_after={max_temp():.1f}C hitsΔ={s1.get('Hits',0)-s0.get('Hits',0)} missesΔ={s1.get('Misses',0)-s0.get('Misses',0)}", flush=True)
    if r.returncode != 0: print(r.stdout[-1500:], r.stderr[-1500:], flush=True)
    shutil.rmtree(bdir, ignore_errors=True)
    return dt

cooldown("Z-nocache-generic")
z = build("expZ_generic_nocache", native=False, disable=True)
cooldown("Y-warm-native")
y = build("expY_native_warm", native=True, disable=False)
print(f"\nSUMMARY generic-nocache={z and round(z,1)}s  native-warmcache={y and round(y,1)}s")
