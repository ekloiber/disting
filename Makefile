# Command-line build for the disting mk4 firmware: no MPLAB X needed.
#
#   make            build build/disting4.bin (and check it)
#   make dfp        download the PIC32MX device pack into .dfp/ (once)
#   make plib       build the legacy peripheral library (once per XC32 version)
#   make clean      remove build/
#
# Needs: XC32 (any recent version), Python 3, make.
# Override paths if they aren't found:  make XC32=/path/to/xc32/v6.00 DFP=/path/to/PIC32MX_DFP/1.7.380
#
# Equivalent to the MPLAB X configuration MX170F256D_for_bootloader.

DEVICE   := 32MX170F256D
SRC_DIR  := hello_disting_mk4
OUT      := build
NAME     := sub_voice
LDSCRIPT := $(SRC_DIR)/pic32mx170f256b_1-31_for_bootloader.ld
# plib: a prebuilt copy vendored by tools/vendor_plib.py if there is one,
# otherwise built locally by tools/build_plib.py
VENDOR_LIB := third_party/microchip_plib/lib
ifneq ($(wildcard $(VENDOR_LIB)/libmchp_peripheral_$(DEVICE).a),)
PLIB_DIR := $(VENDOR_LIB)
else
PLIB_DIR := $(SRC_DIR)/plib
endif
PLIB     := $(PLIB_DIR)/libmchp_peripheral_$(DEVICE).a

SOURCES  := i2c.c calibrate.c display.c presets.c favourites.c algorithms.c \
            main.c subBass.c subBassDSP.c

# newest XC32 install, unless XC32=... is given
XC32 ?= $(lastword $(sort $(wildcard /Applications/microchip/xc32/v*) $(wildcard /opt/microchip/xc32/v*)))
# device pack: the local copy from 'make dfp' first, then MPLAB X's packs
DFP  ?= $(firstword $(lastword $(sort $(wildcard .dfp/PIC32MX_DFP/*))) \
                    $(lastword $(sort $(wildcard /Applications/microchip/mplabx/v*/packs/Microchip/PIC32MX_DFP/*))) \
                    $(lastword $(sort $(wildcard /opt/microchip/mplabx/v*/packs/Microchip/PIC32MX_DFP/*))) \
                    $(lastword $(sort $(wildcard $(HOME)/.mchp_packs/Microchip/PIC32MX_DFP/*))))

DFP_ABS  := $(abspath $(DFP))

# legacy plib headers: the copy vendored in third_party/microchip_plib (made by
# tools/vendor_plib.py) if present; otherwise look inside XC32, which keeps them
# in different places across versions and installs. Searched after the normal paths.
VENDOR_INC    := third_party/microchip_plib/include
PLIB_HDR_DIRS := $(abspath $(VENDOR_INC))
PLIB_HDR_DIRS += $(XC32)/pic32m/include $(XC32)/pic32mx/include $(XC32)/pic32-libs/include
find_hdr       = $(or $(patsubst %/$(1),%,$(firstword $(wildcard $(addsuffix /$(1),$(PLIB_HDR_DIRS))))),$(patsubst %/$(1),%,$(firstword $(shell find "$(XC32)" -name $(1) -not -path "*/lega-c/*" 2>/dev/null))))
PLIB_H_DIR    := $(call find_hdr,plib.h)
GTD_H_DIR     := $(call find_hdr,GenericTypeDefs.h)
PLIB_INCS     := $(addprefix -idirafter ,$(sort $(PLIB_H_DIR) $(GTD_H_DIR)))
CC       := $(XC32)/bin/xc32-gcc
BIN2HEX  := $(XC32)/bin/xc32-bin2hex
PYTHON   ?= python3

CFLAGS   := -g -x c -mprocessor=$(DEVICE) -mdfp="$(DFP_ABS)" -O1 -fno-common \
            -fgnu89-inline -Wno-multichar \
            -D_SUPPRESS_PLIB_WARNING -D_DISABLE_OPENADC10_CONFIGPORT_WARNING \
            -I$(SRC_DIR) $(PLIB_INCS) -MMD -MP
LDFLAGS  := -mprocessor=$(DEVICE) -mdfp="$(DFP_ABS)" \
            -Wl,--defsym=__MPLAB_BUILD=1,--defsym=_min_heap_size=0,--defsym=_min_stack_size=984 \
            -Wl,--script="$(LDSCRIPT)",-Map="$(OUT)/$(NAME).map" -L$(PLIB_DIR)
LIBS     := -lmchp_peripheral_$(DEVICE)

OBJS     := $(addprefix $(OUT)/,$(SOURCES:.c=.o))

.PHONY: all clean dfp plib check-tools
all: $(OUT)/disting4.bin

check-tools:
	@test -x "$(CC)" || { echo "XC32 not found. Install it, or run: make XC32=/path/to/xc32/vX.YY"; exit 1; }
	@test -d "$(DFP)" || { echo "PIC32MX device pack not found. Run: make dfp"; exit 1; }
	@test -n "$(PLIB_H_DIR)" || { echo "plib.h not found under $(XC32) (pic32m/include, pic32mx/include or pic32-libs/include)."; echo "Install Microchip's PIC32 Legacy Peripheral Libraries into this XC32, or copy plib.h and the peripheral/ folder into $(XC32)/pic32m/include."; exit 1; }
	@test -n "$(GTD_H_DIR)" || { echo "GenericTypeDefs.h not found anywhere under $(XC32)."; echo "Copy it from another XC32 install or the Legacy Peripheral Libraries into $(XC32)/pic32m/include."; exit 1; }
	@echo "XC32: $(XC32)   device pack: $(DFP_ABS)   plib.h: $(PLIB_H_DIR)   GenericTypeDefs.h: $(GTD_H_DIR)"

$(OUT)/%.o: $(SRC_DIR)/%.c | check-tools $(OUT)
	"$(CC)" $(CFLAGS) -c $< -o $@

$(OUT)/$(NAME).elf: $(OBJS) $(PLIB) $(LDSCRIPT)
	"$(CC)" $(LDFLAGS) -o $@ $(OBJS) $(LIBS)

$(OUT)/$(NAME).hex: $(OUT)/$(NAME).elf
	"$(BIN2HEX)" $<

$(OUT)/disting4.bin: $(OUT)/$(NAME).hex
	$(PYTHON) tools/hex2disting4bin.py convert $< -o $@
	@echo "Ready: $@  (copy to the SD card as disting4.bin)"

$(PLIB): | check-tools
	$(PYTHON) tools/build_plib.py --xc32 "$(XC32)" --dfp "$(DFP)"

plib: check-tools
	$(PYTHON) tools/build_plib.py --xc32 "$(XC32)" --dfp "$(DFP)"

dfp:
	$(PYTHON) tools/fetch_dfp.py

$(OUT):
	mkdir -p $@

clean:
	rm -rf $(OUT)

-include $(OBJS:.o=.d)
