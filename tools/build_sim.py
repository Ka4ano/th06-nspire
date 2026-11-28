#!/usr/bin/env python3
"""Build the host simulator (`sim`) for this port.

The simulator links the *same* game/renderer sources as the device build but
swaps the platform layer for host/host_platform.cpp: chrono timing instead of
the Nspire timer, PPM frame dumps instead of the LCD blit, and scripted input
instead of the keypad. Everything above NspPlatform -- including
graphics/NspireGfx.cpp, the software rasteriser the device runs -- is compiled
verbatim, so a frame captured here is the frame the calculator would show.

Usage
-----
    python tools/build_sim.py                       # -> ./sim
    python tools/build_sim.py --out sim_parity.exe \
        --define NSP_GBA_NO_DEPTH=0 --define NSP_GBA_ALPHA=0

    ./sim                       # see docs/building.md for the environment

`--cxx` defaults to $CXX, then g++/clang++ on PATH. Windows needs -static;
pass --static/--no-static to override the default (on for MinGW, off elsewhere).
"""
import argparse
import glob
import os
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, ".."))
SRC = os.path.join(ROOT, "src")
HOST = os.path.join(ROOT, "host")
INCLUDE = os.path.join(ROOT, "include")

CFLAGS = [
    "-std=c++20", "-O2", "-w",
    "-I", INCLUDE, "-I", SRC,
    "-DGAME_WINDOW_WIDTH_REAL=320", "-DGAME_WINDOW_HEIGHT_REAL=240",
    "-DTH_LANG_JP=1",
    "-DNSP_TRACE_DRAW",
]


def find_cxx(explicit):
    for cand in (explicit, os.environ.get("CXX"), "g++", "clang++"):
        if not cand:
            continue
        if os.path.sep in cand or (os.path.altsep and os.path.altsep in cand):
            if os.path.exists(cand):
                return cand
            continue
        from shutil import which
        p = which(cand)
        if p:
            return p
    raise SystemExit("no C++ compiler found; pass --cxx or set CXX")


def sources():
    """Everything the device build compiles, minus the two files the host
    platform layer replaces (main.cpp gains a -Dmain=th06_main rename)."""
    out = []
    for f in sorted(os.listdir(SRC)):
        if f.endswith(".cpp") and f != "main.cpp":
            out.append(os.path.join(SRC, f))
    for f in sorted(os.listdir(os.path.join(SRC, "platform"))):
        if f.endswith(".cpp") and f != "nsp_platform.cpp":
            out.append(os.path.join(SRC, "platform", f))
    out.append(os.path.join(SRC, "graphics", "NspireGfx.cpp"))
    out += sorted(glob.glob(os.path.join(SRC, "pbg3", "*.cpp")))
    out += sorted(glob.glob(os.path.join(SRC, "thirdparty", "*.cpp")))
    out += [os.path.join(HOST, "host_platform.cpp"), os.path.join(HOST, "host_main.cpp")]
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default="sim", help="output binary")
    ap.add_argument("--cxx", default=None, help="compiler to use")
    ap.add_argument("--define", nargs="*", default=[], help="extra -D defines")
    ap.add_argument("--cflag", nargs="*", default=[], help="extra compiler flags")
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 4)
    ap.add_argument("--static", dest="static", action="store_true", default=None)
    ap.add_argument("--no-static", dest="static", action="store_false")
    args = ap.parse_args()

    cxx = find_cxx(args.cxx)
    link_static = os.name == "nt" if args.static is None else args.static
    flags = CFLAGS + (["-static"] if link_static else [])
    flags += ["-D" + d for d in args.define] + list(args.cflag)

    build_dir = os.path.join(ROOT, ".build", "sim")
    os.makedirs(build_dir, exist_ok=True)

    files = sources()
    jobs = [(f, os.path.join(build_dir, os.path.relpath(f, ROOT).replace("\\", "_").replace("/", "_") + ".o"))
            for f in files]
    # main.cpp is renamed so it can coexist with host_main.cpp's th06_main().
    jobs.append((os.path.join(SRC, "main.cpp"), os.path.join(build_dir, "main_host.o"), ["-Dmain=th06_main"]))

    print("compiler   %s" % cxx)
    print("compiling  %d translation units" % len(jobs))

    def one(job):
        f, obj, extra = job[0], job[1], (job[2] if len(job) > 2 else [])
        r = subprocess.run([cxx] + flags + extra + ["-c", f, "-o", obj],
                           capture_output=True, text=True, errors="replace")
        return f, r

    errors = []
    t0 = time.time()
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        for f, r in pool.map(one, jobs):
            if r.returncode:
                errors.append((f, r))
    if errors:
        for f, r in errors[:3]:
            sys.stderr.write("\n--- %s ---\n%s\n" % (f, (r.stderr or r.stdout)[-4000:]))
        raise SystemExit("%d/%d units failed" % (len(errors), len(jobs)))
    print("compiled   %.1fs" % (time.time() - t0))

    out = os.path.abspath(args.out)
    r = subprocess.run([cxx] + flags + [j[1] for j in jobs] + ["-o", out],
                       capture_output=True, text=True, errors="replace")
    if r.returncode != 0:
        sys.stderr.write((r.stderr or r.stdout)[-6000:])
        raise SystemExit("link failed")
    print("sim        %s (%d bytes)" % (out, os.path.getsize(out)))


if __name__ == "__main__":
    main()
