#!/usr/bin/env python3
"""
Copy the parts of Microchip's legacy PIC32 peripheral library (plib) that this
firmware uses out of an XC32 install and into the repo:

    third_party/microchip_plib/include/   plib.h, peripheral/, GenericTypeDefs.h
    third_party/microchip_plib/src/       only the plib sources the firmware links
or, if XC32 no longer has the plib sources (pic32-libs/peripheral):
    third_party/microchip_plib/lib/       the library already built by build_plib.py

Run it once on a machine where the build already works, then commit the folder:

    python3 tools/vendor_plib.py
    git add third_party/microchip_plib && git commit -m "Vendor legacy plib"

After that the Makefile, tools/build_plib.py and the MPLAB X project use these
copies, so a machine only needs XC32's compiler and the PIC32MX device pack;
the hand-copied headers and pic32-libs folder inside XC32 aren't needed.

Options: --xc32 and --dfp as for build_plib.py; --force to replace an existing
third_party/microchip_plib.
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import build_plib  # noqa: E402

DEST = build_plib.VENDOR


def find_file(xc32, name, prefer):
    for d in prefer:
        p = os.path.join(xc32, d, name)
        if os.path.exists(p):
            return p
    for root, dirs, files in os.walk(xc32):
        if "lega-c" in root:
            continue
        if name in files or name in dirs:
            return os.path.join(root, name)
    return None


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--xc32")
    ap.add_argument("--dfp")
    ap.add_argument("--force", action="store_true")
    a = ap.parse_args()

    xc32 = a.xc32 or build_plib.find_xc32()
    if not xc32:
        sys.exit("XC32 not found; pass --xc32 <install folder>")
    if os.path.exists(DEST) and not a.force:
        sys.exit("%s already exists; pass --force to replace it" % DEST)

    hdr_dirs = ["pic32m/include", "pic32mx/include", "pic32mx", "pic32-libs/include"]
    plib_h = find_file(xc32, "plib.h", hdr_dirs)
    gtd_h = find_file(xc32, "GenericTypeDefs.h", hdr_dirs)
    if not plib_h or not gtd_h:
        sys.exit("plib.h or GenericTypeDefs.h not found under %s" % xc32)
    periph_h = os.path.join(os.path.dirname(plib_h), "peripheral")
    if not os.path.isdir(periph_h):
        sys.exit("no peripheral/ header folder next to %s" % plib_h)
    src_root = os.path.join(xc32, "pic32-libs", "peripheral")
    if not os.path.isdir(src_root):
        # look for a moved copy: a "peripheral" folder holding .c files
        for root, dirs, files in os.walk(xc32):
            if os.path.basename(root) == "peripheral" and any(
                    f.endswith(".c") for _, _, fs in os.walk(root) for f in fs):
                src_root = root
                break
    have_src = os.path.isdir(src_root)
    print("plib.h:      %s\nsources:     %s" % (plib_h, src_root if have_src else "(none)"))
    built_lib = os.path.join(build_plib.OUT_DIR, build_plib.LIBNAME)
    if not have_src:
        if not os.path.isfile(built_lib):
            sys.exit("XC32 has no plib sources (%s) and there is no built library at %s.\n"
                     "Reinstall XC32 (it includes pic32-libs), or copy a built %s there."
                     % (src_root, built_lib, build_plib.LIBNAME))
        print("XC32 has no plib sources; vendoring the library already built at %s" % built_lib)
        nm = build_plib.tool(xc32, "xc32-nm")
        r = subprocess.run([nm, "--defined-only", built_lib], stdout=subprocess.PIPE,
                           universal_newlines=True, check=True)
        syms = {l.split()[2] for l in r.stdout.splitlines() if len(l.split()) == 3}
        missing = [f for f in build_plib.REQUIRED if f not in syms]
        if missing:
            sys.exit("the built library is missing: %s" % ", ".join(missing))
        needed, dep_hdrs = [], []
    else:
        # find which source files the firmware needs by building from XC32's copy
        with tempfile.TemporaryDirectory() as tmp:
            listing = os.path.join(tmp, "needed.txt")
            cmd = [sys.executable, os.path.join(HERE, "build_plib.py"), "--xc32", xc32,
                   "--from-xc32", "--list-needed", listing, "--src", src_root,
                   "--include", os.pathsep.join(sorted({os.path.dirname(plib_h), os.path.dirname(gtd_h)}))]
            if a.dfp:
                cmd += ["--dfp", a.dfp]
            subprocess.run(cmd, check=True)
            rows = [l.rstrip("\n").split("\t", 1) for l in open(listing) if l.strip()]
        needed = [v for k, v in rows if k == "src"]
        dep_hdrs = [v for k, v in rows if k == "hdr"]
        inc_dirs = sorted({os.path.dirname(plib_h), os.path.dirname(gtd_h)})

    if os.path.exists(DEST):
        shutil.rmtree(DEST)
    inc = os.path.join(DEST, "include")
    src = os.path.join(DEST, "src")
    os.makedirs(inc)
    shutil.copy2(plib_h, inc)
    shutil.copy2(gtd_h, inc)
    shutil.copytree(periph_h, os.path.join(inc, "peripheral"))
    if have_src:
        # headers the needed sources were compiled with: those from the source
        # tree go next to the sources; those from XC32's include folders go into
        # src_include/, kept apart from include/ (which the firmware uses)
        # because XC32's private copies can differ from the public headers
        sinc = os.path.join(DEST, "src_include")
        for h in dep_hdrs:
            for base, dest in [(src_root, src)] + [(d, sinc) for d in inc_dirs]:
                rel = os.path.relpath(h, base)
                if not rel.startswith(".."):
                    os.makedirs(os.path.dirname(os.path.join(dest, rel)), exist_ok=True)
                    shutil.copy2(h, os.path.join(dest, rel))
                    break
        with open(os.path.join(DEST, "sources.txt"), "w") as f:
            f.write("".join(r + "\n" for r in needed))
    if not have_src:
        os.makedirs(os.path.join(DEST, "lib"))
        shutil.copy2(built_lib, os.path.join(DEST, "lib"))

    # each source plus every header in its folder (sources include local
    # headers, compiled with -I <their folder>)
    dirs = set()
    for rel in needed:
        os.makedirs(os.path.join(src, os.path.dirname(rel)), exist_ok=True)
        shutil.copy2(os.path.join(src_root, rel), os.path.join(src, rel))
        dirs.add(os.path.dirname(rel))
    for d in dirs:
        for name in os.listdir(os.path.join(src_root, d)):
            if name.lower().endswith((".h", ".inc")):
                shutil.copy2(os.path.join(src_root, d, name), os.path.join(src, d, name))

    if have_src:
        what = ("- `src/`: the %d plib source files this firmware links\n"
                "- `src_include/`: the XC32 headers those sources were compiled with\n" % len(needed))
    else:
        what = "- `lib/`: `%s`, built from XC32's plib sources by `tools/build_plib.py`\n" % build_plib.LIBNAME
    with open(os.path.join(DEST, "README.md"), "w") as f:
        f.write("# Microchip legacy PIC32 peripheral library (plib), vendored\n\n"
                "Copied from XC32 `%s` by `tools/vendor_plib.py`.\n\n"
                "- `include/`: `plib.h`, `peripheral/`, `GenericTypeDefs.h` (used by the firmware)\n%s\n"
                "These files are Microchip's and keep the license terms in their headers.\n"
                % (os.path.basename(xc32.rstrip("/")), what))

    n = sum(len(fs) for _, _, fs in os.walk(DEST))
    print("\nvendored %d files into %s" % (n, os.path.relpath(DEST, build_plib.REPO)))
    if have_src:
        print("checking the library builds from the vendored copy...")
        cmd = [sys.executable, os.path.join(HERE, "build_plib.py"), "--xc32", xc32]
        if a.dfp:
            cmd += ["--dfp", a.dfp]
        subprocess.run(cmd, check=True)
    print("\nnext: make clean && make, then\n"
          "  git add third_party/microchip_plib && git commit -m \"Vendor legacy plib\" && git push")


if __name__ == "__main__":
    main()
