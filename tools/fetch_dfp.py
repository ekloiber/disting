#!/usr/bin/env python3
"""
Download the PIC32MX device pack (DFP) and keep only what the disting mk4's
chip (PIC32MX170F256D) needs, so the project builds without MPLAB X.

    python3 tools/fetch_dfp.py            # into .dfp/PIC32MX_DFP/<version>/

The pack is an .atpack (a zip) from Microchip's pack server. Headers and
other shared files are kept; the per-device folders under xc32/ for every
other PIC32MX chip are removed, which is most of the pack's size.
"""
import argparse
import io
import os
import shutil
import subprocess
import sys
import urllib.request
import zipfile

DEVICE = "32MX170F256D"
DEFAULT_VERSION = "1.7.380"
URL = "https://packs.download.microchip.com/Microchip.PIC32MX_DFP.{v}.atpack"
REPO = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))


def download(url):
    try:
        with urllib.request.urlopen(url, timeout=120) as r:
            return r.read()
    except Exception as e:
        # python.org builds on macOS often lack CA certificates; curl has them
        print("urllib failed (%s); trying curl" % e)
        r = subprocess.run(["curl", "-fsSL", url], stdout=subprocess.PIPE)
        if r.returncode != 0:
            sys.exit("download failed: %s" % url)
        return r.stdout


def du(path):
    total = 0
    for root, _, files in os.walk(path):
        for f in files:
            total += os.path.getsize(os.path.join(root, f))
    return total


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--version", default=DEFAULT_VERSION)
    ap.add_argument("--atpack", help="use an .atpack file you already downloaded instead of downloading")
    a = ap.parse_args()

    dest = os.path.join(REPO, ".dfp", "PIC32MX_DFP", a.version)
    if a.atpack:
        data = open(a.atpack, "rb").read()
    else:
        url = URL.format(v=a.version)
        print("downloading %s" % url)
        data = download(url)

    if os.path.isdir(dest):
        shutil.rmtree(dest)
    os.makedirs(dest)
    with zipfile.ZipFile(io.BytesIO(data)) as z:
        for name in z.namelist():
            parts = name.split("/")
            # skip other chips' device folders: xc32/32MXxxx/...
            if len(parts) > 2 and parts[0] == "xc32" and parts[1].upper().startswith("32MX") and parts[1].upper() != DEVICE:
                continue
            target = os.path.normpath(os.path.join(dest, name))
            if not target.startswith(dest + os.sep):
                continue                                # ignore unsafe paths
            if name.endswith("/"):
                os.makedirs(target, exist_ok=True)
                continue
            os.makedirs(os.path.dirname(target), exist_ok=True)
            with open(target, "wb") as f:
                f.write(z.read(name))

    dev = os.path.join(dest, "xc32", DEVICE)
    if not os.path.isfile(os.path.join(dev, "p%s.ld" % DEVICE)):
        sys.exit("unexpected pack layout: %s has no p%s.ld" % (dev, DEVICE))
    print("device pack: %s (%.0f MB)" % (dest, du(dest) / 1e6))


if __name__ == "__main__":
    main()
