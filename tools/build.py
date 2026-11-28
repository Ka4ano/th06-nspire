#!/usr/bin/env python3
"""Build ntouhou.tns (the TI-Nspire / Ndless executable) from this repository.

The port is plain arm-none-eabi-gcc with the Ndless SDK's link script and
libraries; the only unusual step is the final container, which is

    zehn_loader.tns (492 bytes) + <genzehn output>

The Ndless SDK's own `genzehn` is a Mach-O binary on macOS and a shell script
wrapper elsewhere, so this script uses tools/zehn.py (a Python reimplementation
that produces byte-identical output for the same ELF) instead.

Usage
-----
    python tools/build.py --out release/ntouhou.tns
    python tools/build.py --out /tmp/ntouhou_low.tns \
        --define GAME_WINDOW_WIDTH_REAL=160 --define GAME_WINDOW_HEIGHT_REAL=120

Where things come from
----------------------
    sources      <repo>/src           (see sources() below for the exact list)
    headers      <repo>/include       (minimal SDL2 shims used by the port)
    Ndless SDK   --sdk, $NDLESS_SDK, ../ndless-sdk, ./ndless-sdk
    toolchain    --toolchain, ./toolchain/*win32*/bin, or arm-none-eabi-gcc on PATH

The SDK only has to exist somewhere; nothing in this repository is generated
from it at build time beyond linking against its prebuilt lib/ and system/.
"""
import argparse
import glob
import os
import shutil
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, ".."))
SRC = os.path.join(ROOT, "src")
INCLUDE = os.path.join(ROOT, "include")

# Same flag set as port/Makefile + the nspire-gcc wrapper that Ndless ships,
# i.e. exactly what the on-device builds were made with.
BASE_CFLAGS = [
    "-mcpu=arm926ej-s", "-marm", "-Os",
    "-ffunction-sections", "-fdata-sections",
    "-std=c++20", "-fno-exceptions", "-fno-rtti",
    "-Wall", "-Wno-unused-variable", "-Wno-unused-but-set-variable",
    "-Wno-multichar", "-Wno-conversion-null", "-Wno-pointer-arith", "-Wno-overflow",
    "-Wno-sign-compare", "-Wno-write-strings", "-Wno-switch", "-Wno-format",
    "-Wno-unused-function",
    "-D_TINSPIRE",
    "-DGAME_WINDOW_WIDTH_REAL=320", "-DGAME_WINDOW_HEIGHT_REAL=240",
    "-DTH_LANG_JP=1",
]


def find_sdk(explicit):
    for cand in (explicit, os.environ.get("NDLESS_SDK"),
                 os.path.join(ROOT, "..", "ndless-sdk"),
                 os.path.join(ROOT, "ndless-sdk")):
        if cand and os.path.isdir(os.path.join(cand, "system")):
            return os.path.abspath(cand)
    raise SystemExit(
        "Ndless SDK not found. Pass --sdk PATH or set NDLESS_SDK.\n"
        "Build it from https://github.com/ndless-nspire/Ndless (r2023 or newer).")


def find_toolchain(explicit):
    cands = []
    if explicit:
        cands.append(explicit)
    for d in sorted(glob.glob(os.path.join(ROOT, "toolchain", "*"))):
        if "win32" in d or "mingw" in d or "linux" in d or "darwin" in d:
            cands.append(os.path.join(d, "bin"))
    cands.append("")  # finally: whatever is on PATH
    for c in cands:
        gcc = os.path.join(c, "arm-none-eabi-gcc.exe" if os.name == "nt" else "arm-none-eabi-gcc")
        if os.path.exists(gcc):
            return os.path.dirname(gcc)
        if not c and shutil.which("arm-none-eabi-gcc"):
            return os.path.dirname(shutil.which("arm-none-eabi-gcc"))
    raise SystemExit("arm-none-eabi-gcc not found. Pass --toolchain or put it on PATH.")


def sources():
    """The device build compiles these files and nothing else.

    The other backends that upstream th06-sdl2 carries (OpenGL, WebGL, the
    software rasteriser) and the PC MIDI backends are not part of this port;
    they are not shipped here.
    """
    out = []
    for sub in ("", "platform", "pbg3", "thirdparty"):
        base = os.path.join(SRC, sub) if sub else SRC
        if os.path.isdir(base):
            out += [os.path.join(base, f) for f in sorted(os.listdir(base)) if f.endswith(".cpp")]
    out.append(os.path.join(SRC, "graphics", "NspireGfx.cpp"))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", required=True, help="output .tns path")
    ap.add_argument("--sdk", default=None, help="Ndless SDK root (holds system/ and lib/)")
    ap.add_argument("--toolchain", default=None, help="directory with arm-none-eabi-*")
    ap.add_argument("--exclude", nargs="*", default=[], help="source basenames to skip")
    ap.add_argument("--define", nargs="*", default=[], help="extra -D defines")
    ap.add_argument("--cflag", nargs="*", default=[], help="extra compiler flags")
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 4)
    ap.add_argument("--clean", action="store_true", help="wipe the object cache first")
    ap.add_argument("--keep-elf", default=None, help="also copy the linked ELF here")
    args = ap.parse_args()

    sdk = find_sdk(args.sdk)
    tc = find_toolchain(args.toolchain)
    exe = ".exe" if os.name == "nt" else ""
    gcc = os.path.join(tc, "arm-none-eabi-gcc" + exe)
    ld = os.path.join(tc, "arm-none-eabi-ld" + exe)

    build_dir = os.path.join(ROOT, ".build")
    if args.clean and os.path.isdir(build_dir):
        shutil.rmtree(build_dir)
    os.makedirs(build_dir, exist_ok=True)

    incdirs = ["-I" + INCLUDE, "-I" + SRC,
               "-I" + os.path.join(sdk, "include"),
               "-I" + os.path.join(sdk, "include", "freetype2")]
    # later -D wins, so --define can override the 320x240 defaults
    cflags = BASE_CFLAGS + ["-D" + d for d in args.define] + list(args.cflag)

    files = [f for f in sources() if os.path.basename(f) not in args.exclude]
    print("sdk        %s" % sdk)
    print("toolchain  %s" % tc)
    print("compiling  %d sources" % len(files))

    def compile_one(f):
        obj = os.path.join(build_dir, os.path.relpath(f, ROOT).replace("\\", "_").replace("/", "_") + ".o")
        cmd = [gcc] + cflags + incdirs + ["-c", f, "-o", obj]
        r = subprocess.run(cmd, capture_output=True, text=True, errors="replace")
        return f, obj, r

    objs, errors = [], []
    t0 = time.time()
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        for f, obj, r in pool.map(compile_one, files):
            if r.returncode:
                errors.append((f, r))
            else:
                objs.append(obj)
    if errors:
        for f, r in errors[:3]:
            sys.stderr.write("\n--- %s ---\n%s\n" % (f, (r.stderr or r.stdout)[-4000:]))
        raise SystemExit("%d/%d sources failed" % (len(errors), len(files)))
    print("compiled   %.1fs" % (time.time() - t0))

    # Replicates Ndless' bin/arm-none-eabi-ld.gold wrapper.
    elf = os.path.join(build_dir, "ntouhou.elf")
    gcc_lib = sorted(glob.glob(os.path.join(tc, "..", "lib", "gcc", "arm-none-eabi", "*")))
    link = [ld, "--pic-veneer", "--emit-relocs",
            "-T", os.path.join(sdk, "system", "ldscript"), "-static",
            os.path.join(sdk, "system", "crt0.o"),
            os.path.join(sdk, "system", "crti.o")]
    link += sorted(objs)
    link += ["-L" + os.path.join(sdk, "lib"),
             "-L" + os.path.join(tc, "..", "arm-none-eabi", "lib")]
    link += ["-L" + p for p in gcc_lib]
    link += ["-lndls", "-lsyscalls",
             "--start-group", "-lnspireio", "-lstdc++", "-lndls", "-lsyscalls",
             "-lm", "-lc", "--end-group", "-lgcc",
             os.path.join(sdk, "system", "crtn.o"),
             "-o", elf]
    print("linking")
    r = subprocess.run(link, capture_output=True, text=True, errors="replace")
    if r.returncode != 0:
        sys.stderr.write((r.stderr or r.stdout)[-6000:])
        raise SystemExit("link failed")
    print("elf        %d bytes" % os.path.getsize(elf))
    if args.keep_elf:
        shutil.copyfile(elf, args.keep_elf)

    zehn = os.path.join(build_dir, "ntouhou.zehn")
    out_path = os.path.abspath(args.out)
    name = os.path.splitext(os.path.basename(out_path))[0]
    r = subprocess.run([sys.executable, os.path.join(HERE, "zehn.py"), "build",
                        "--input", elf, "--output", zehn, "--name", name,
                        "--240x320-support", "1", "--ndless-rev-min", "2004"],
                       capture_output=True, text=True, errors="replace")
    if r.returncode != 0:
        sys.stderr.write(r.stdout + r.stderr)
        raise SystemExit("zehn conversion failed")

    loader_path = os.path.join(sdk, "tools", "zehn_loader", "zehn_loader.tns")
    with open(loader_path, "rb") as f:
        loader = f.read()
    with open(zehn, "rb") as f:
        body = f.read()
    os.makedirs(os.path.dirname(out_path) or ".", exist_ok=True)
    with open(out_path, "wb") as f:
        f.write(loader)
        f.write(body)
    print("tns        %s (%d bytes = %d loader + %d zehn)"
          % (out_path, os.path.getsize(out_path), len(loader), len(body)))


if __name__ == "__main__":
    main()
