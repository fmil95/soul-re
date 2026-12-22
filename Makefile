### Build Options ###

BASEEXE          := SLUS_007.08
OVERLAYS         := cinemax mcardx hunter skinner wallcr aluka skinbos kain walboss walbosb alukabss roninbss
TARGET           := KAIN2
# RETAIL: July 27 retail release (default), JLY14: July 14 prototype (has debug symbols)
VERSION          ?= RETAIL
COMPARE          ?= 1
NON_MATCHING     ?= 0
SKIP_ASM         ?= 0
VERBOSE          ?= 0
ifeq ($(VERSION),RETAIL)
BUILD_DIR        ?= build_retail
else
BUILD_DIR        ?= build
endif
CONFIG_DIR       := config
GAME_DIR         := game
LD_DIR           := $(GAME_DIR)/ld
TOOLS_DIR        := tools
BIGFILE_DIR      := $(GAME_DIR)/bigfile
OBJDIFF_DIR      := $(TOOLS_DIR)/objdiff
EXPECTED_DIR     ?= expected
CHECK            ?= 1

ifeq ($(VERSION),RETAIL)
BASEEXE_PATH     := retail/$(BASEEXE)
ASM_ROOT         := retail/asm
LD_SCRIPT_NAME   := $(TARGET).retail.ld
UNDEFINED_SYMS   := $(CONFIG_DIR)/retail/undefined_syms.txt
EXE_PAD_TO       := 0x0C0800
RETAIL_OVERLAYS  ?= cinemax hunter skinner wallcr aluka skinbos kain walboss walbosb alukabss roninbss mcardx
OVERLAYS         := $(foreach ov,$(RETAIL_OVERLAYS),$(if $(wildcard retail/$(ov).bin),$(ov)))
OV_BASE_DIR      := retail
OV_SYMS_DIR      := $(CONFIG_DIR)/retail
OV_LD_SUFFIX     := .retail
else ifeq ($(VERSION),JLY14)
BASEEXE_PATH     := $(GAME_DIR)/$(BASEEXE)
ASM_ROOT         := asm
LD_SCRIPT_NAME   := $(TARGET).ld
UNDEFINED_SYMS   := $(CONFIG_DIR)/syms/undefined_syms.txt
EXE_PAD_TO       := 0x0C3000
OV_BASE_DIR      := $(GAME_DIR)
OV_SYMS_DIR      := $(CONFIG_DIR)/syms
else
$(error Unknown VERSION `$(VERSION)' (expected JLY14 or RETAIL))
endif

# Fail early if baserom does not exist 
ifeq ($(filter-out setup-proto proto,$(MAKECMDGOALS)),)
ifneq ($(MAKECMDGOALS),)
BASEROM_CHECK := 0
endif
endif
ifneq ($(BASEROM_CHECK),0)
ifeq ($(wildcard $(BASEEXE_PATH)),)
$(error Baserom `$(BASEEXE_PATH)' not found.)
endif
endif

# NON_MATCHING=1 implies COMPARE=0
ifeq ($(NON_MATCHING),1)
override COMPARE=0
endif

ifeq ($(VERBOSE),0)
V := @
endif

ifeq ($(OS),Windows_NT)
  DETECTED_OS=windows
else
  UNAME_S := $(shell uname -s)
  ifeq ($(UNAME_S),Linux)
    DETECTED_OS=linux
  endif
  ifeq ($(UNAME_S),Darwin)
    DETECTED_OS=macos
    MAKE=gmake
    CPPFLAGS += -xc++
  endif
endif

### Output ###

EXE          := $(BUILD_DIR)/$(TARGET).EXE
ELF          := $(BUILD_DIR)/$(TARGET).elf
LD_SCRIPT    := $(LD_SCRIPT_NAME)
LD_MAP       := $(BUILD_DIR)/$(TARGET).map

### Tools ###

PYTHON         := python3
SPLAT          := splat split $(EXE_YAML)
DIFF           := diff
MARK_STALE     := touch -t 200001010000
MASPSX         := $(PYTHON) tools/maspsx/maspsx.py --use-comm-section --max-comm-alignment 4 --aspsx-version=2.81 -G4096
COMM_TO_SBSS   := $(PYTHON) tools/scripts/comm_to_sbss.py
CROSS          := mips-linux-gnu-
AS             := $(CROSS)as -EL
LD             := $(CROSS)ld -EL
OBJCOPY        := $(CROSS)objcopy
STRIP          := $(CROSS)strip
CPP            := $(CROSS)cpp
CC             := tools/gcc-2.8.1-psx/cc1
CC_HOST        := gcc
OBJDIFF        := $(OBJDIFF_DIR)/objdiff

PRINT := printf '
 ENDCOLOR := \033[0m
 WHITE     := \033[0m
 ENDWHITE  := $(ENDCOLOR)
 GREEN     := \033[0;32m
 ENDGREEN  := $(ENDCOLOR)
 BLUE      := \033[0;34m
 ENDBLUE   := $(ENDCOLOR)
 YELLOW    := \033[0;33m
 ENDYELLOW := $(ENDCOLOR)
 PURPLE    := \033[0;35m
 ENDPURPLE := $(ENDCOLOR)
ENDLINE := \n'

### Compiler Options ###

ASFLAGS        := -Iinclude -march=r3000 -mtune=r3000 -no-pad-sections
CFLAGS         := -O2 -G4096 -gcoff -quiet -fsigned-char
CPPFLAGS       := -Iinclude -Isrc -DTARGET_PSX -DVERSION_$(VERSION)

PSYQ_DIR       ?= include/Libs/psyq_4.3

ifneq ($(wildcard $(PSYQ_DIR)/include/libgte.h),)
	CPPFLAGS += -DUSE_PSYQ

	PSYQ_INC_PSX  := -I$(PSYQ_DIR)/include
	PSYQ_INC_HOST := -idirafter $(PSYQ_DIR)/include -D_LANGUAGE_C
	PSYQ_INC_HOST += -Wno-parentheses -Wno-overflow
endif

LDFLAGS        := -T $(UNDEFINED_SYMS) -T $(CONFIG_DIR)/syms/undefined_funcs.txt -T $(BUILD_DIR)/$(LD_SCRIPT) -Map $(LD_MAP) \
                  --no-check-sections -nostdlib
CFLAGS_CHECK   := -fsyntax-only -fno-builtin -std=gnu90
CHECK_WARNINGS := -Wall -Wextra

ifeq ($(NON_MATCHING),1)
	CPPFLAGS += -DNON_MATCHING
endif

ifeq ($(SKIP_ASM),1)
	CPPFLAGS := $(CPPFLAGS) -DSKIP_ASM
endif

### Sources ###

ASM_SRCS := $(shell find $(ASM_ROOT)/Game -type f -name '*.s' 2>/dev/null)
ASM_OBJS := $(ASM_SRCS:.s=.s.o)
ASM_OBJS := $(ASM_OBJS:%=$(BUILD_DIR)/%)

# Object files
OBJECTS := $(shell grep -E 'BUILD_PATH.+\.o' $(LD_DIR)/$(LD_SCRIPT) -o)
OBJECTS := $(OBJECTS:BUILD_PATH/%=$(BUILD_DIR)/%)

ifeq ($(SKIP_ASM),1)
OBJECTS += $(ASM_OBJS)
endif

DEPENDS := $(shell find $(BUILD_DIR) -name "*.o.d" 2>/dev/null)

OVERLAY_BINS := $(patsubst %,$(BUILD_DIR)/%.bin,$(OVERLAYS))

ifeq ($(VERSION),RETAIL)
overlay_srcs = $(filter-out %-JLY14.c,$(wildcard src/Overlays/$(1)/*.c))
else
overlay_srcs = $(filter-out $(patsubst %-JLY14.c,%.c,$(wildcard src/Overlays/$(1)/*-JLY14.c)),$(wildcard src/Overlays/$(1)/*.c))
endif

define get_overlay_objs
    $(patsubst %,$(BUILD_DIR)/%.o,$(call overlay_srcs,$(1))) \
    $(patsubst %,$(BUILD_DIR)/%.o,$(wildcard $(ASM_ROOT)/Overlays/$(1)/*.s)) \
    $(patsubst %,$(BUILD_DIR)/%.o,$(wildcard $(ASM_ROOT)/data/Overlays/$(1)/*.s))
endef

$(foreach ov,$(OVERLAYS), \
    $(eval SPLAT_$(ov) := splat split $(CONFIG_DIR)/splat/$(ov).yaml) \
    $(eval $(ov)_OBJS  := $(call get_overlay_objs,$(ov))) \
    $(eval $(BUILD_DIR)/$(ov).elf: O_FILES := $($(ov)_OBJS)) \
)

### Targets ###

$(BUILD_DIR)/src/Game/CINEMA/CINEPSX.c.o: CFLAGS += -G0

$(BUILD_DIR)/src/Game/MCARD/MEMCARD.c.o: CFLAGS += -G0
$(BUILD_DIR)/src/Game/MCARD/MCASSERT.c.o: CFLAGS += -G0

$(BUILD_DIR)/src/Game/MENU/MENUUTIL.c.o: CFLAGS += -G0

$(BUILD_DIR)/src/Game/G2/QUATG2.c.o: CFLAGS += -funsigned-char

$(BUILD_DIR)/src/Game/PLAN/ENMYPLAN.c.o: CFLAGS += -funsigned-char
$(BUILD_DIR)/src/Game/PLAN/PLANPOOL.c.o: CFLAGS += -funsigned-char
$(BUILD_DIR)/src/Game/PLAN/PLANAPI.c.o $(BUILD_DIR)/src/Game/PLAN/PLANAPI-JLY14.c.o: CFLAGS += -funsigned-char

$(BUILD_DIR)/src/Game/PSX/AADLIB.c.o $(BUILD_DIR)/src/Game/PSX/AADLIB-JLY14.c.o: CFLAGS += -funsigned-char
$(BUILD_DIR)/src/Game/PSX/AADSEQEV.c.o: CFLAGS += -funsigned-char
$(BUILD_DIR)/src/Game/PSX/AADSFX.c.o: CFLAGS += -funsigned-char
$(BUILD_DIR)/src/Game/PSX/AADSQCMD.c.o $(BUILD_DIR)/src/Game/PSX/AADSQCMD-JLY14.c.o: CFLAGS += -funsigned-char
$(BUILD_DIR)/src/Game/PSX/AADVOICE.c.o: CFLAGS += -funsigned-char
$(BUILD_DIR)/src/Game/PSX/MAIN.c.o $(BUILD_DIR)/src/Game/PSX/MAIN-JLY14.c.o: CFLAGS += -funsigned-char
$(BUILD_DIR)/src/Game/PSX/SUPPORT.c.o: CFLAGS += -funsigned-char

$(BUILD_DIR)/src/Game/GLYPH.c.o $(BUILD_DIR)/src/Game/GLYPH-JLY14.c.o: CFLAGS += -funsigned-char
$(BUILD_DIR)/src/Game/DRAW.c.o: CFLAGS += -funsigned-char
$(BUILD_DIR)/src/Game/STRMLOAD.c.o $(BUILD_DIR)/src/Game/STRMLOAD-JLY14.c.o: CFLAGS += -funsigned-char
$(BUILD_DIR)/src/Game/INSTANCE.c.o $(BUILD_DIR)/src/Game/INSTANCE-JLY14.c.o: CFLAGS += -funsigned-char
$(BUILD_DIR)/src/Game/DEBUG.c.o $(BUILD_DIR)/src/Game/DEBUG-JLY14.c.o: CFLAGS += -funsigned-char
$(BUILD_DIR)/src/Game/SOUND.c.o: CFLAGS += -funsigned-char
$(BUILD_DIR)/src/Game/MEMPACK.c.o $(BUILD_DIR)/src/Game/MEMPACK-JLY14.c.o: CFLAGS += -funsigned-char
$(BUILD_DIR)/src/Game/LOAD3D.c.o $(BUILD_DIR)/src/Game/LOAD3D-JLY14.c.o: CFLAGS += -funsigned-char
$(BUILD_DIR)/src/Game/FONT.c.o: CFLAGS += -funsigned-char
$(BUILD_DIR)/src/Game/EVENT.c.o $(BUILD_DIR)/src/Game/EVENT-JLY14.c.o: CFLAGS += -funsigned-char
$(BUILD_DIR)/src/Game/MONSTER/MONMSG.c.o: CFLAGS += -funsigned-char
$(BUILD_DIR)/src/Game/MENU/MENUFACE.c.o: CFLAGS += -funsigned-char
$(BUILD_DIR)/src/Game/RAZIEL/RAZIEL.c.o $(BUILD_DIR)/src/Game/RAZIEL/RAZIEL-JLY14.c.o: CFLAGS += -funsigned-char
$(BUILD_DIR)/src/Overlays/walbosb/walbosb.c.o $(BUILD_DIR)/src/Overlays/walbosb/walbosb-JLY14.c.o: CFLAGS += -funsigned-char


$(BUILD_DIR)/src/Overlays/cinemax/cinemax.c.o: CFLAGS += -G0
$(BUILD_DIR)/src/Overlays/mcardx/mcardx.c.o $(BUILD_DIR)/src/Overlays/mcardx/mcardx-JLY14.c.o: CFLAGS += -G0
$(BUILD_DIR)/src/Overlays/mcardx/mcardx_table.c.o: CFLAGS += -G0
$(BUILD_DIR)/src/Overlays/hunter/hunter.c.o: CFLAGS += -G0
$(BUILD_DIR)/src/Overlays/skinner/skinner.c.o $(BUILD_DIR)/src/Overlays/skinner/skinner-JLY14.c.o: CFLAGS += -G0
$(BUILD_DIR)/src/Overlays/wallcr/wallcr.c.o $(BUILD_DIR)/src/Overlays/wallcr/wallcr-JLY14.c.o: CFLAGS += -G0
$(BUILD_DIR)/src/Overlays/aluka/aluka.c.o: CFLAGS += -G0
$(BUILD_DIR)/src/Overlays/skinbos/skinbos.c.o $(BUILD_DIR)/src/Overlays/skinbos/skinbos-JLY14.c.o: CFLAGS += -G0
$(BUILD_DIR)/src/Overlays/kain/kain.c.o: CFLAGS += -G0
$(BUILD_DIR)/src/Overlays/walboss/walboss.c.o $(BUILD_DIR)/src/Overlays/walboss/walboss-JLY14.c.o: CFLAGS += -G0
$(BUILD_DIR)/src/Overlays/walbosb/walbosb.c.o $(BUILD_DIR)/src/Overlays/walbosb/walbosb-JLY14.c.o: CFLAGS += -G0
$(BUILD_DIR)/src/Overlays/alukabss/alukabss.c.o: CFLAGS += -G0
$(BUILD_DIR)/src/Overlays/roninbss/roninbss.c.o: CFLAGS += -G0

$(BUILD_DIR)/src/Game/DEBUG-JLY14.c.o: COMM_SBSS := debugSoundMenu:0x18 debugOrgFogNear debugOrgFogRed debugOrgFogGrn debugOrgFogBlu debugOrgFogFar statsMenu debugRazielFlags1 debugRazielFlags2 debugRazielFlags3
$(BUILD_DIR)/src/Game/DEBUG.c.o: COMM_SBSS := debugSoundMenu:0x14 debugRazielFlags1 debugRazielFlags2 debugRazielFlags3
$(BUILD_DIR)/src/Game/CAMERA.c.o $(BUILD_DIR)/src/Game/CAMERA-JLY14.c.o: COMM_SBSS := theCamera campoint_hw campoint_hh CameraCenterDelay
$(BUILD_DIR)/src/Game/DRAW.c.o: COMM_SBSS := draw_stack modelDQP shadow_vertices
$(BUILD_DIR)/src/Game/FONT.c.o: COMM_SBSS := FONT_vramBlock SpecialFogClut fontTracker
$(BUILD_DIR)/src/Game/GAMELOOP.c.o $(BUILD_DIR)/src/Game/GAMELOOP-JLY14.c.o: COMM_SBSS := gFXT InStreamUnit RENDER_currentStreamUnitID hackOT StackSave fxTracker primBase
$(BUILD_DIR)/src/Game/GAMEPAD.c.o $(BUILD_DIR)/src/Game/GAMEPAD-JLY14.c.o: COMM_SBSS := controllerType psxData gpbuffer1 readGPBuffer1 gpbuffer2 readGPBuffer2 gDummyCommand gamePadControllerOut
$(BUILD_DIR)/src/Game/PSX/MAIN.c.o $(BUILD_DIR)/src/Game/PSX/MAIN-JLY14.c.o: COMM_SBSS := BexitLine disp devstation draw BmenuLines __timerEvent clearRect mainMenuTimeOut gameTrackerX mainTrackerX PauseButtons sbsp_lightInfo
$(BUILD_DIR)/src/Game/SOUND.c.o: COMM_SBSS := gSramLargestFree soundEffectChannelTbl gSramFreeBlocks gSramUsedBlocks gSramTotalUsed gSramTotalFree musicInfo soundBuffer
$(BUILD_DIR)/src/Game/STREAM.c.o $(BUILD_DIR)/src/Game/STREAM-JLY14.c.o: COMM_SBSS := WarpGateLoadInfo MORPH_SavedLevel MORPH_Component MORPH_Track StreamTracker MORPH_SavedFace
$(BUILD_DIR)/src/Game/EVENT.c.o $(BUILD_DIR)/src/Game/EVENT-JLY14.c.o: COMM_SBSS := WaitingToLoadSound eventListNumInstances MoviePlayed MovieToPlay ResetSignalArray WaitingToLoadSFX WaitingForVoiceNumber gHintSystem eventListArray
$(BUILD_DIR)/src/Game/VRAM.c.o $(BUILD_DIR)/src/Game/VRAM-JLY14.c.o: COMM_SBSS := vramBlockList M_TrackClutUpdate numOfBlocksUsed TerrainVramBlock usedVramBlocks openVramBlocks
$(BUILD_DIR)/src/Overlays/cinemax/cinemax.c.o: COMM_SBSS := D_880125B8 D_880125F8 D_880125FC D_88012600 D_88012604 D_88012608 D_8801260C

$(BUILD_DIR)/src/Overlays/mcardx/mcardx.c.o $(BUILD_DIR)/src/Overlays/mcardx/mcardx-JLY14.c.o: RODATA_ALIGN := 4

$(BUILD_DIR)/src/Overlays/aluka/aluka.c.o: CFLAGS += -fsigned-char
$(BUILD_DIR)/src/Overlays/alukabss/alukabss.c.o: CFLAGS += -fsigned-char
$(BUILD_DIR)/src/Overlays/kain/kain.c.o: CFLAGS += -fsigned-char
$(BUILD_DIR)/src/Overlays/skinbos/skinbos.c.o $(BUILD_DIR)/src/Overlays/skinbos/skinbos-JLY14.c.o: CFLAGS += -funsigned-char

ifeq ($(SKIP_ASM),1)
all: $(OBJECTS) overlays
	@echo "SKIP_ASM=1: Skipping linking, only built objects."
else
all: $(EXE) overlays
endif

exe: $(EXE)

-include $(DEPENDS)

clean:
	$(V)rm -rf $(BUILD_DIR)
	$(V)rm -rf $(EXPECTED_DIR)

ifeq ($(VERSION),RETAIL)
distclean: clean
	$(V)rm -rf retail/asm $(BUILD_DIR)/splat
	$(V)rm -f $(LD_DIR)/*.retail.ld
else
distclean: clean
	$(V)rm -rf asm
	$(V)rm -rf $(BIGFILE_DIR)
	$(V)rm -rf *_auto.txt
	$(V)find $(LD_DIR) -name '*.ld' ! -name '*.retail.ld' -delete 2>/dev/null || true
endif

setup: distclean split

setup-proto:
	$(V)$(MAKE) VERSION=JLY14 setup

proto:
	$(V)$(MAKE) VERSION=JLY14 all

setupexe: distclean split-exe

unpack:
	$(V)cd-dat-utils unpack $(CONFIG_DIR)/cd-dat-utils/config.yaml

setup-overlays: unpack
	$(V)cd-dat-utils undrm $(CONFIG_DIR)/cd-dat-utils/config.yaml
	
split-overlays:
	$(V)$(foreach ov,$(OVERLAYS),splat split $(CONFIG_DIR)/splat/$(ov).yaml;)

split-exe:
	$(V)splat split ${CONFIG_DIR}/splat/${BASEEXE}.yaml

split-retail:
	$(V)rm -rf retail/asm $(LD_DIR)/$(TARGET).retail.ld
	$(V)splat split ${CONFIG_DIR}/splat/${BASEEXE}.retail.yaml
	$(V)$(PYTHON) tools/retail/jtbl_syms.py
	$(V)$(foreach ov,$(OVERLAYS),splat split $(CONFIG_DIR)/splat/$(ov).retail.yaml;)

retail-config:
	$(V)$(PYTHON) tools/retail/map_retail.py
	$(V)$(PYTHON) tools/retail/gen_yaml.py --c-files @$(CONFIG_DIR)/retail/c_units.txt
	$(V)$(MAKE) split-retail

unpack-retail:
	$(V)cd-dat-utils unpack $(CONFIG_DIR)/cd-dat-utils/config.retail.yaml

setup-retail-overlays: unpack-retail
	$(V)cd-dat-utils undrm $(CONFIG_DIR)/cd-dat-utils/config.retail.yaml

ifeq ($(VERSION),RETAIL)
split: split-retail
else
split: split-exe split-overlays
endif

reset: clean
	$(V)rm -rf $(EXPECTED_DIR)

regenerate: reset

objdiff-config: regenerate
	@$(MAKE) NON_MATCHING=1 SKIP_ASM=1 expected -j12
	@$(PYTHON) $(OBJDIFF_DIR)/objdiff_generate.py $(CONFIG_DIR)/objdiff.yaml

report: objdiff-config
	@$(OBJDIFF) report generate > $(BUILD_DIR)/progress.json

progress:
	$(MAKE) build NON_MATCHING=1 SKIP_ASM=1

expected: all
	@mkdir -p $(EXPECTED_DIR)
	$(V)mv $(BUILD_DIR)/$(ASM_ROOT) $(EXPECTED_DIR)/asm
	$(V)mv $(BUILD_DIR)/src $(EXPECTED_DIR)/src
	$(V)find $(EXPECTED_DIR)/src -name '*.s.o' -delete

overlays: $(OVERLAY_BINS)

# Compile .c files
$(BUILD_DIR)/%.c.o: %.c
	@$(PRINT)$(GREEN)Compiling C file: $(ENDGREEN)$(BLUE)$<$(ENDBLUE)$(ENDLINE)
	@mkdir -p $(shell dirname $@)
ifeq ($(CHECK),1)
	@$(CC_HOST) $(CFLAGS_CHECK) $(CHECK_WARNINGS) $(CPPFLAGS) $(PSYQ_INC_HOST) -UTARGET_PSX $<
endif
	$(V)$(CPP) $(CPPFLAGS) $(PSYQ_INC_PSX) -ffreestanding -MMD -MP -MT $@ -MF $@.d $< -o $@.i
	$(V)$(CC) $(CFLAGS) -o $@.cc1.s < $@.i
	$(V)$(MASPSX) --force-stdin $(if $(findstring Overlays,$@),--expand-div -G0,) < $@.cc1.s > $@.s
	$(if $(COMM_SBSS),$(V)$(COMM_TO_SBSS) $(COMM_SBSS) < $@.s > $@.sbss.s && mv $@.sbss.s $@.s,)
	$(V)$(AS) $(ASFLAGS) -o $@ $@.s
	$(if $(RODATA_ALIGN),$(V)$(OBJCOPY) --set-section-alignment .rodata=$(RODATA_ALIGN) $@,)
	@rm -f $@.i $@.cc1.s $@.s

# Compile .s files
$(BUILD_DIR)/%.s.o: %.s
	@$(PRINT)$(GREEN)Assembling asm file: $(ENDGREEN)$(BLUE)$<$(ENDBLUE)$(ENDLINE)
	@mkdir -p $(shell dirname $@)
	$(V)$(AS) $(ASFLAGS) -o $@ $<

# Create .o files from .bin files.
$(BUILD_DIR)/%.bin.o: %.bin
	@$(PRINT)$(GREEN)objcopying binary file: $(ENDGREEN)$(BLUE)$<$(ENDBLUE)$(ENDLINE)
	@mkdir -p $(shell dirname $@)
	$(V)$(LD) -r -b binary -o $@ $<

$(BUILD_DIR)/$(LD_SCRIPT): $(LD_DIR)/$(LD_SCRIPT)
	@$(PRINT)$(GREEN)Preprocessing linker script: $(ENDGREEN)$(BLUE)$<$(ENDBLUE)$(ENDLINE)
	$(V)$(CPP) -P -DBUILD_PATH=$(BUILD_DIR) $< -o $@
#Temporary hack for noload segment wrong alignment
	@sed -r -i 's/\.main_bss \(NOLOAD\) : SUBALIGN\(4\)/.main_bss main_SDATA_END (NOLOAD) : SUBALIGN(4)/g' $@

ifeq ($(SKIP_ASM),1)
# Prevent building ELF if SKIP_ASM != 1
$(BUILD_DIR)/$(TARGET).elf:
	@echo "Skipping linking (SKIP_ASM != 1)"
else
# Link the .o files into the .elf
$(BUILD_DIR)/$(TARGET).elf: $(OBJECTS) $(BUILD_DIR)/$(LD_SCRIPT)
	@$(PRINT)$(GREEN)Linking elf file: $(ENDGREEN)$(BLUE)$@$(ENDBLUE)$(ENDLINE)
	$(V)$(LD) $(LDFLAGS) -o $@
endif

ifeq ($(SKIP_ASM),1)
$(EXE):
	@echo "Skipping EXE creation (SKIP_ASM=1)"
else
# Convert the .elf to the final exe
$(EXE): $(BUILD_DIR)/$(TARGET).elf
	@$(PRINT)$(GREEN)Creating EXE: $(ENDGREEN)$(BLUE)$@$(ENDBLUE)$(ENDLINE)
	$(V)$(OBJCOPY) $< $@ -O binary
	$(V)$(OBJCOPY) -O binary --gap-fill 0x00 --pad-to $(EXE_PAD_TO) $< $@
ifeq ($(COMPARE),1)
	@$(DIFF) $(BASEEXE_PATH) $(EXE) && printf "EXE: OK\n" || (echo 'The build succeeded, but did not match the base EXE. This is expected if you are making changes to the game. To skip this check, use "make COMPARE=0".' && $(MARK_STALE) $@ && false)
endif
endif

$(BUILD_DIR)/%.ld: $(LD_DIR)/%$(OV_LD_SUFFIX).ld
	@$(PRINT)$(GREEN)Preprocessing overlay ld: $(ENDGREEN)$(BLUE)$<$(ENDBLUE)$(ENDLINE)
	@mkdir -p $(BUILD_DIR)
	$(V)$(CPP) -P -DBUILD_PATH=$(BUILD_DIR) $< -o $@

.SECONDEXPANSION:
$(BUILD_DIR)/%.elf: $$(O_FILES) $(BUILD_DIR)/%.ld
	@$(PRINT)$(GREEN)Linking Overlay ELF: $(ENDGREEN)$(BLUE)$@$(ENDBLUE)$(ENDLINE)
	$(V)$(LD) --no-check-sections -nostdlib \
		-T $(OV_SYMS_DIR)/undefined_syms_auto.$*.txt \
		-T $(OV_SYMS_DIR)/undefined_funcs_auto.$*.txt \
		-T $(BUILD_DIR)/$*.ld -Map $(BUILD_DIR)/$*.map -o $@

$(BUILD_DIR)/%.bin: $(BUILD_DIR)/%.elf
	@$(PRINT)$(GREEN)Creating BIN: $(ENDGREEN)$(BLUE)$@$(ENDBLUE)$(ENDLINE)
	$(V)$(OBJCOPY) -O binary $< $@
ifeq ($(COMPARE),1)
	@$(DIFF) $(OV_BASE_DIR)/$*.bin $@ && printf "$*.bin: OK\n" || (echo 'Match failed for $*.bin' && $(MARK_STALE) $@ && false)
endif

.SECONDARY:

# Don't leave broken files behind when a command fails, or make would consider them up to date.
# The final binaries are kept, see MARK_STALE.
.DELETE_ON_ERROR:
.PRECIOUS: $(EXE) $(BUILD_DIR)/%.bin

### Make Settings ###
.PHONY: all clean distclean overlays setup setup-proto proto split split-exe split-overlays retail-config split-retail unpack-retail setup-retail-overlays expected report objdiff-config

# Remove built-in implicit rules to improve performance
MAKEFLAGS += --no-builtin-rules
