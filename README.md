disting mk4 sub voice
=====================

Custom firmware for the Expert Sleepers disting mk4: a sub-bass voice
(X V/oct, Y envelope CV, Z velocity; A audio, B envelope), built on Expert Sleepers'
open-source mk4 framework. (The `sub-bass` branch has the stereo sub-bass
enhancer instead.)

| Path | Contents |
|---|---|
| `hello_disting_mk4/` | MPLAB X project: the framework plus the Sub voice algorithm. Its README covers parameters, Z calibration, building and installing. |
| `Makefile` | Command-line build: `make dfp` once, then `make` gives `build/disting4.bin`. No MPLAB X needed. |
| `tools/fetch_dfp.py` | Downloads the PIC32MX device pack (used by `make dfp`). |
| `tools/build_plib.py` | Builds the legacy peripheral library from XC32's sources (run by `make`). |
| `tools/vendor_plib.py` | Copies the legacy plib headers and the plib sources this firmware needs from XC32 into `third_party/microchip_plib/`. Run once on a working machine and commit; after that a build needs only XC32's compiler and the device pack. |
| `third_party/microchip_plib/` | Vendored Microchip plib (made by `tools/vendor_plib.py`). Used in preference to XC32's copy by `make`, `build_plib.py` and the MPLAB X project. |
| `tools/hex2disting4bin.py` | Converts the built `.hex` to a `disting4.bin` for bootloader b2 (SD card install), or validates an existing one. |
| `tools/gen_subbass_tables.py` | Regenerates the DSP lookup tables (`subBassTables.h`). |
| `tools/subbass_host_test.c` | Runs and checks the DSP on a PC. |

The framework is (c) Expert Sleepers Ltd, released under the MIT License (see `LICENSE`).
