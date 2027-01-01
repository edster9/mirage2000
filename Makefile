# ============================================================================
# Mirage 2000 — top-level Makefile
# ============================================================================
# First time (see the README's "Getting started"):
#   tools/setup-toolchains.sh   install the toolchains (Verilator, the RISC-V GCC) next to the repository
#   make doctor                 check that everything the project needs is here, and say how to get the rest
#
# The toolchains load themselves: if verilator or the RISC-V GCC isn't on your PATH, make
# takes them from tools/env.sh, which finds them in $(TOOLCHAINS) (default: the folder this
# repository sits in), for make's own commands only. Tools already on your PATH win.
#
#   make shell        a terminal with the toolchains loaded (exit to leave it)
#
#   make              build the lab bench (same as: make sim)
#   make run          build + open it (the window appears through WSLg); Kickstart from the flash
#   make run-card     the same with an SD card holding a KICK file (build/sd.img): Kickstart from the card
#   make test         every PASS/FAIL test (for now: make test-video)
#   make test-video   the video output through the pins: timing, every pixel of every pattern
#   make test-boot    the boot: Kickstart from the flash, from an SD card, and when things are wrong
#   make test-iris    Iris, the display chip: registers, and every pixel of six screens
#   make test-sdhost  the SD card's controller with the virtual card: every speed, both ways, and what goes wrong
#   make bench        simulation speed (no window)
#   make screenshots  a PNG of every test pattern -> build/shots/
#   make lint         strict Verilog check (Verilator -Wall)
#   make site         the website (blog, lessons) -> build/site; make site-serve to look at it
#   make clean        delete everything generated (the build/ folder)
#
# The pipeline (the same as the Mirage 64's):
#   rtl/**/*.v ──verilator──▶ C++ class Vsystem_top ─┐
#   sim/common/*.cpp  (machine, monitor, panels)     ├─ g++ ──▶ build/native/mirage2000
#   sim/native/main.cpp + Dear ImGui + SDL2 ─────────┘
# ============================================================================

# ---- Toolchains: loaded automatically -----------------------------------------
# If verilator or riscv-none-elf-gcc isn't on the PATH, take PATH and the tools'
# variables from tools/env.sh (sourced in bash, for make's own commands only: your
# terminal is unchanged). It looks in $(TOOLCHAINS); any other script that sets the
# same things works too: make ENV_SH=/path/to/env.sh.
TOOLCHAINS ?= $(abspath $(CURDIR)/..)
ENV_SH ?= $(abspath $(CURDIR)/tools/env.sh)
NEED_ENV := $(if $(shell command -v verilator 2>/dev/null),$(if $(shell command -v riscv-none-elf-gcc 2>/dev/null),,yes),yes)
ifneq ($(NEED_ENV),)
ifneq ($(wildcard $(ENV_SH)),)
env_var = $(shell TOOLCHAINS="$(TOOLCHAINS)" bash -c 'source "$(ENV_SH)" >/dev/null 2>&1; printf "%s" "$$$(1)"')
export PATH           := $(call env_var,PATH)
export VERILATOR_ROOT := $(call env_var,VERILATOR_ROOT)
export GHDL_PREFIX    := $(call env_var,GHDL_PREFIX)
endif
endif

TOP     := system_top
RTL     := $(abspath rtl/system_top.v $(wildcard rtl/*/*.v))
VLT     := $(abspath rtl/mirage2000.vlt)    # Verilator config: lint waivers + debug probes
BUILD   := build
NATIVE  := $(BUILD)/native
TEST    := $(BUILD)/test
EXE     := mirage2000

COMMON     := $(abspath sim/common)
COMMON_SRC := $(abspath $(wildcard sim/common/*.cpp))
NATIVE_SRC := $(abspath sim/native/main.cpp) $(COMMON_SRC)

# Dear ImGui (git submodule in third_party/imgui, the docking branch) + its SDL2 backends
IMGUI     := $(abspath third_party/imgui)
IMGUI_SRC := $(IMGUI)/imgui.cpp $(IMGUI)/imgui_draw.cpp $(IMGUI)/imgui_tables.cpp $(IMGUI)/imgui_widgets.cpp \
             $(IMGUI)/backends/imgui_impl_sdl2.cpp $(IMGUI)/backends/imgui_impl_sdlrenderer2.cpp

SDL_CFLAGS := $(shell sdl2-config --cflags)
SDL_LIBS   := $(shell sdl2-config --libs)

# Verilator options (explained in the Mirage 64's Makefile and lessons):
#   -O3, --x-assign/--x-initial fast : a fast model, no effort spent on unknown 'X' values
#   -Wall       : every warning on: keep the hardware clean
#   -fno-split  : keep each always block in one piece (measured on the Mirage 64: +13-17%)
VERILATOR_OPTS := -O3 -fno-split --x-assign fast --x-initial fast -Wall --top-module $(TOP)
# -frounding-math -ffp-contract=off: the CPU model's floating point runs on the PC's FPU
# with the rounding mode set per instruction (rv32_fp.cpp): the compiler must keep each
# operation where it's written, and never fuse a multiply and an add on its own.
CXX_OPT        := -O3 -march=native -std=c++17 -frounding-math -ffp-contract=off

# Verilator appends its own optimization level after ours on our .cpp files (and
# with g++ the LAST -O wins), so its OPT_* variables get -O3 too.
VERILATOR_MAKE := -MAKEFLAGS "OPT_FAST=-O3 OPT_SLOW=-O3 OPT_GLOBAL=-O3"

# ---- The RISC-V software (sw/) ----
# The boot ROM, built into the hardware:
#   sw/boot/start.S + boot.c + sw/lib --riscv-none-elf-gcc--> build/sw/boot.elf (+ boot.lst, a listing)
#   --objcopy--> boot.bin --bin2hex.py--> boot.hex (one 32-bit word a line, for $readmemh)
# Kickstart, loaded by the boot ROM from the flash (or a KICK file on the SD card):
#   sw/kickstart/*.S *.c + sw/lib --> build/sw/kickstart.elf --objcopy--> kickstart.bin
#   --mkkick.py (the checksum)--> kickstart.kick --mkflash.py--> build/flash.bin (Kickstart 8 MB in)
# The A25's whole instruction set (rv32imafdc) and the calling convention that passes
# floating-point values in FP registers (ilp32d). -fno-math-errno: sqrt() can be the
# fsqrt instruction (no C library here to set errno).
RV_GCC    := riscv-none-elf-gcc
SW_BUILD  := $(BUILD)/sw
BOOT_ELF  := $(SW_BUILD)/boot.elf
BOOT_HEX  := $(abspath $(SW_BUILD)/boot.hex)
RV_MARCH  := -march=rv32imafdc_zicsr_zifencei -mabi=ilp32d
RV_CFLAGS := $(RV_MARCH) -O2 -g -ffreestanding -nostdlib -nostartfiles -fno-math-errno -Wall -Wextra -Isw/include \
             -Isw/lib
BOOT_SRC  := sw/boot/start.S sw/boot/boot.c sw/lib/console.c
FONT_C    := $(SW_BUILD)/font8x16.c
FONT_BIN  := $(SW_BUILD)/font8x16.bin
FONT_PSF  := third_party/fonts/u_vga16/FullGreek-VGA16.psf.gz
KICK_SRC  := sw/kickstart/start.S sw/kickstart/kickstart.c sw/kickstart/screen.c sw/kickstart/irq.c \
             sw/lib/console.c $(FONT_C)
SW_HDR    := sw/include/mirage2000.h sw/lib/console.h
KICK_ELF  := $(SW_BUILD)/kickstart.elf
KICK_IMG  := $(SW_BUILD)/kickstart.kick
FLASH_IMG := $(BUILD)/flash.bin
KICK_DEFS := -DKICK_VERSION=0x00000003 -DKICK_VERSION_STRING='"0.3"'
# Kickstart's place in the flash: must equal M2K_KICK_FLASH in sw/include/mirage2000.h
KICK_FLASH_OFFSET := 0x800000
# The boot ROM's contents reach the hardware as a parameter (read when the model
# starts: a new boot program needs no new Verilog build).
HW_PARAMS := '-GBOOT_FILE="$(BOOT_HEX)"'

# The lab bench code every machine build needs
MACHINE_SRC := $(addprefix $(COMMON)/,machine.cpp monitor.cpp a25.cpp rv32.cpp rv32_fp.cpp elf.cpp sd_card.cpp fat32.cpp sdram.cpp)

.PHONY: sim-kick test-bella test-fifo test-sdhost all sw sim run run-card run-aros run-aros-shell aros aros-card aros-workbench-card run-workbench test-workbench test-sdram32 test-usbfs test-fatcache test-l2 board board-bringup board-memtest board-monitor board-load board-serial test-aros site site-serve doctor bench screenshots test test-video test-iris test-isa test-bus test-serial test-monitor test-cpuprobe test-boot lint clean shell check-env \
        check-imgui check-rvgcc

all: sim

# ---------------------------------------------------------------- the software ----
sw: $(BOOT_HEX) $(KICK_IMG) $(FLASH_IMG)

$(BOOT_ELF): $(BOOT_SRC) sw/boot/boot.ld $(SW_HDR) | check-rvgcc
	@mkdir -p $(SW_BUILD)
	$(RV_GCC) $(RV_CFLAGS) -T sw/boot/boot.ld -o $@ $(BOOT_SRC)
	riscv-none-elf-objdump -d -S $@ > $(SW_BUILD)/boot.lst

$(FONT_C) $(FONT_BIN) &: sw/tools/make_font.py $(FONT_PSF)
	@mkdir -p $(SW_BUILD)
	python3 sw/tools/make_font.py $(FONT_PSF) $(FONT_C) $(FONT_BIN)

$(KICK_ELF): $(KICK_SRC) sw/kickstart/kick.ld sw/kickstart/screen.h sw/kickstart/irq.h $(SW_HDR) Makefile | check-rvgcc
	@mkdir -p $(SW_BUILD)
	$(RV_GCC) $(RV_CFLAGS) $(KICK_DEFS) -T sw/kickstart/kick.ld -Wl,--no-warn-rwx-segments -o $@ $(KICK_SRC)
	riscv-none-elf-objdump -d -S $@ > $(SW_BUILD)/kickstart.lst

# cpuprobe: asks the CPU what it does with unaligned addresses, rounding modes, atomics (sw/cpuprobe)
$(SW_BUILD)/cpuprobe.kick: sw/kickstart/start.S sw/cpuprobe/cpuprobe.c sw/kickstart/kick.ld $(SW_HDR) Makefile sw/tools/mkkick.py | check-rvgcc
	@mkdir -p $(SW_BUILD)
	$(RV_GCC) $(RV_CFLAGS) -DKICK_VERSION=0x00010000 -T sw/kickstart/kick.ld -Wl,--no-warn-rwx-segments \
	  -o $(SW_BUILD)/cpuprobe.elf sw/kickstart/start.S sw/cpuprobe/cpuprobe.c
	riscv-none-elf-objcopy -O binary $(SW_BUILD)/cpuprobe.elf $(SW_BUILD)/cpuprobe.bin
	python3 sw/tools/mkkick.py $(SW_BUILD)/cpuprobe.bin $@
# drawbench: what a pixel costs the CPU, in chip RAM and in the DDR3 (sw/drawbench; for the board)
$(SW_BUILD)/drawbench.kick: sw/kickstart/start.S sw/drawbench/drawbench.c sw/kickstart/kick.ld $(SW_HDR) Makefile sw/tools/mkkick.py | check-rvgcc
	@mkdir -p $(SW_BUILD)
	$(RV_GCC) $(RV_CFLAGS) -DKICK_VERSION=0x00010000 -T sw/kickstart/kick.ld -Wl,--no-warn-rwx-segments \
	  -o $(SW_BUILD)/drawbench.elf sw/kickstart/start.S sw/drawbench/drawbench.c -lgcc
	riscv-none-elf-objcopy -O binary $(SW_BUILD)/drawbench.elf $(SW_BUILD)/drawbench.bin
	python3 sw/tools/mkkick.py $(SW_BUILD)/drawbench.bin $@
# bellabench: Bella with the CPU's cache in between, right and how fast (sw/bellabench; board and lab)
$(SW_BUILD)/bellabench.kick: sw/kickstart/start.S sw/bellabench/bellabench.c sw/kickstart/kick.ld $(SW_HDR) Makefile sw/tools/mkkick.py | check-rvgcc
	@mkdir -p $(SW_BUILD)
	$(RV_GCC) $(RV_CFLAGS) -DKICK_VERSION=0x00010000 -T sw/kickstart/kick.ld -Wl,--no-warn-rwx-segments \
	  -o $(SW_BUILD)/bellabench.elf sw/kickstart/start.S sw/bellabench/bellabench.c -lgcc
	riscv-none-elf-objcopy -O binary $(SW_BUILD)/bellabench.elf $(SW_BUILD)/bellabench.bin
	python3 sw/tools/mkkick.py $(SW_BUILD)/bellabench.bin $@

$(KICK_IMG): $(KICK_ELF) sw/tools/mkkick.py
	riscv-none-elf-objcopy -O binary $< $(SW_BUILD)/kickstart.bin
	python3 sw/tools/mkkick.py $(SW_BUILD)/kickstart.bin $@

$(FLASH_IMG): $(KICK_IMG) sw/tools/mkflash.py
	python3 sw/tools/mkflash.py $@ $(KICK_FLASH_OFFSET) $<

$(BOOT_HEX): $(BOOT_ELF) sw/tools/bin2hex.py
	riscv-none-elf-objcopy -O binary $< $(SW_BUILD)/boot.bin
	python3 sw/tools/bin2hex.py $(SW_BUILD)/boot.bin $@ 4096
	@riscv-none-elf-size $< | tail -1 | awk '{print "Boot ROM: " $$1+$$2 " of 16384 bytes used"}'

# ---------------------------------------------------------------- the lab bench ----
sim: check-env check-imgui sw
	@mkdir -p $(NATIVE)
	verilator --cc --exe --build -j 0 $(VERILATOR_OPTS) $(VERILATOR_MAKE) $(HW_PARAMS) --Mdir $(NATIVE) -o $(EXE) \
	  -CFLAGS "$(CXX_OPT) -I$(COMMON) -I$(IMGUI) -I$(IMGUI)/backends $(SDL_CFLAGS)" \
	  -LDFLAGS "$(SDL_LIBS) -pthread" \
	  $(VLT) $(RTL) $(NATIVE_SRC) $(IMGUI_SRC)
	@echo "Built: $(NATIVE)/$(EXE)"

run: sim
	./$(NATIVE)/$(EXE) $(RUN_ARGS)

# An SD card image with Kickstart on it as KICK (sim/tools/mkcard.cpp: FAT32 from the PC side).
MKCARD   := $(BUILD)/tools/mkcard
CARD_IMG := $(BUILD)/sd.img
$(MKCARD): sim/tools/mkcard.cpp $(COMMON)/fat32.cpp $(COMMON)/fat32.h $(COMMON)/sd_card.cpp $(COMMON)/sd_card.h
	@mkdir -p $(dir $@)
	g++ -O2 -std=c++17 -Wall -Wextra -I$(COMMON) -o $@ sim/tools/mkcard.cpp $(COMMON)/fat32.cpp $(COMMON)/sd_card.cpp
$(CARD_IMG): $(MKCARD) $(KICK_IMG)
	./$(MKCARD) $@ 64 KICK=$(KICK_IMG)
run-card: sim $(CARD_IMG)
	./$(NATIVE)/$(EXE) --sd $(CARD_IMG) $(RUN_ARGS)

bench: sim
	./$(NATIVE)/$(EXE) --bench

# One PNG per test pattern, with no CPU (so nothing switches Iris on), then Kickstart's
# console screen (ImageMagick's convert turns the PPM into a PNG).
screenshots: sim
	@mkdir -p $(BUILD)/shots
	@./$(NATIVE)/$(EXE) --screenshot $(BUILD)/shots/console.ppm --frames 12 > /dev/null && \
	  convert $(BUILD)/shots/console.ppm $(BUILD)/shots/console.png && rm $(BUILD)/shots/console.ppm && \
	  echo "  $(BUILD)/shots/console.png"
	@for p in 0 1 2 3 4 5 6 7; do \
	  ./$(NATIVE)/$(EXE) --no-cpu --screenshot $(BUILD)/shots/pattern$$p.ppm --frames 3 --pattern $$p > /dev/null && \
	  convert $(BUILD)/shots/pattern$$p.ppm $(BUILD)/shots/pattern$$p.png && \
	  rm $(BUILD)/shots/pattern$$p.ppm && echo "  $(BUILD)/shots/pattern$$p.png"; \
	done

# ------------------------------------------------------------------- the tests ----
# Each test: the machine (Verilated) + the lab bench's machine code + the test's own .cpp.
test: test-isa test-bus test-video test-iris test-serial test-boot test-cpuprobe test-sdhost

# ---- make test-isa: the official RISC-V tests (riscv-tests) on our CPU model ----
# Each test program (.S) is built with our RISC-V GCC, linked at 0x8000_0000 as the
# suite's "p" environment wants, and run on the model alone (sim/test/isa_test.cpp).
RVT        := third_party/riscv-tests
ISA_SUITES := rv32ui rv32um rv32ua rv32uc rv32uf rv32ud rv32mi
# (rv32ud/move.S needs 64-bit integer moves: not in the suite's own RV32 list)
ISA_SRC    := $(filter-out $(RVT)/isa/rv32ud/move.S,$(foreach s,$(ISA_SUITES),$(wildcard $(RVT)/isa/$(s)/*.S)))
ISA_ELF    := $(patsubst $(RVT)/isa/%.S,$(TEST)/isa/%.elf,$(ISA_SRC))
RV_GCC     := riscv-none-elf-gcc

$(TEST)/isa/%.elf: $(RVT)/isa/%.S Makefile | check-rvgcc     # (Makefile: a flag change rebuilds them)
	@mkdir -p $(dir $@)
	@$(RV_GCC) -march=rv32imafdc_zicsr_zifencei -mabi=ilp32 -static -mcmodel=medany -fvisibility=hidden \
	  -nostdlib -nostartfiles -I$(RVT)/env/p -I$(RVT)/isa/macros/scalar -T$(RVT)/env/p/link.ld $< -o $@

$(TEST)/isa_test: sim/test/isa_test.cpp $(COMMON)/rv32.cpp $(COMMON)/rv32_fp.cpp $(COMMON)/rv32.h $(COMMON)/elf.cpp \
                  $(COMMON)/elf.h
	@mkdir -p $(TEST)
	g++ $(CXX_OPT) -Wall -Wextra -I$(COMMON) -o $@ sim/test/isa_test.cpp $(COMMON)/rv32.cpp $(COMMON)/rv32_fp.cpp \
	  $(COMMON)/elf.cpp

test-isa: $(TEST)/isa_test $(ISA_ELF)
	./$(TEST)/isa_test $(ISA_ELF)

# The tests that run the whole machine: one Verilated build each (build/test/NAME/NAME_test).
$(TEST)/%/test: sim/test/%_test.cpp $(RTL) $(VLT) $(MACHINE_SRC) $(wildcard $(COMMON)/*.h) | check-env
	@mkdir -p $(TEST)/$*
	@echo "Building the $* test (the machine + sim/test/$*_test.cpp)"
	@verilator --cc --exe --build -j 0 $(VERILATOR_OPTS) $(VERILATOR_MAKE) $(HW_PARAMS) --Mdir $(TEST)/$* -o test \
	  -CFLAGS "$(CXX_OPT) -I$(COMMON)" $(VLT) $(RTL) $(abspath sim/test/$*_test.cpp) $(MACHINE_SRC) \
	  > $(TEST)/$*/build.log 2>&1 || { tail -30 $(TEST)/$*/build.log; exit 1; }

test-video: $(TEST)/video/test sw
	./$(TEST)/video/test
test-bus: $(TEST)/bus/test sw
	./$(TEST)/bus/test
# (the board monitor: the machine with that boot ROM)
$(TEST)/monitor/test: HW_PARAMS := '-GBOOT_FILE="$(abspath $(SW_BUILD)/monitor.hex)"'
test-monitor: $(TEST)/monitor/test $(SW_BUILD)/monitor.hex
	./$(TEST)/monitor/test
# Is our CPU model as strict as the real one? (the board's own answers: sim/test/cpuprobe_board.txt)
$(SW_BUILD)/cpuprobe-flash.bin: $(SW_BUILD)/cpuprobe.kick sw/tools/mkflash.py
	python3 sw/tools/mkflash.py $@ $(KICK_FLASH_OFFSET) $<
test-cpuprobe: $(TEST)/cpuprobe/test sw $(SW_BUILD)/cpuprobe-flash.bin
	./$(TEST)/cpuprobe/test
# A Kickstart program of ours on the simulated machine: what it prints until UNTIL (at most MS milliseconds)
sim-kick: $(TEST)/kick/test sw
	python3 sw/tools/mkflash.py $(BUILD)/kick-flash.bin $(KICK_FLASH_OFFSET) $(KICK)
	./$(TEST)/kick/test $(BUILD)/kick-flash.bin "$(or $(UNTIL),done)" $(or $(MS),3000)
test-serial: $(TEST)/serial/test sw
	./$(TEST)/serial/test
test-iris: $(TEST)/iris/test sw
	@for p in 2 3; do IRIS_PART=$$p ./$(TEST)/iris/test > $(TEST)/iris/part$$p.log 2>&1; echo $$? > $(TEST)/iris/part$$p.exit & done; \
	 IRIS_PART=1 ./$(TEST)/iris/test; one=$$?; wait; cat $(TEST)/iris/part2.log $(TEST)/iris/part3.log; \
	 [ $$one = 0 ] && [ `cat $(TEST)/iris/part2.exit` = 0 ] && [ `cat $(TEST)/iris/part3.exit` = 0 ]
# AROS on the Mirage 2000 (OS track): AROS's kernel for our board, built in the AROS
# fork next door (arch/riscv-mirage2000), wrapped into a KICK image and a flash image.
AROS_BUILD ?= $(abspath ../aros-build/mirage2000-riscv)
AROS_TOOLS ?= $(abspath ../aros-toolchain)
# Three images: core.elf (the Kickstart: the kernel, DOS, the display (graphics, intuition,
# irisgfx.hidd for Iris); with no disk, AROS's own "no boot media" screen), core-shell.elf
# (the same with the shell on our serial port: econsole) and core-tests.elf (the kernel
# alone: AROS's kernel self-tests).
AROS_SRC  ?= $(abspath ../AROS)
AROS_BOOTDIR := $(AROS_BUILD)/bin/mirage2000-riscv/gen/rom/boot
AROS_CORE  := $(AROS_BOOTDIR)/core.elf
AROS_FLASH := $(BUILD)/aros/flash.bin
AROS_TESTS_FLASH := $(BUILD)/aros/flash-tests.bin
AROS_SHELL_FLASH := $(BUILD)/aros/flash-shell.bin
$(BUILD)/aros/%.kick: $(AROS_BOOTDIR)/%.elf sw/tools/elf2kick.py
	@mkdir -p $(dir $@)
	python3 sw/tools/elf2kick.py $< $@ 51.0 $(AROS_TOOLS)/riscv-aros-objcopy
$(AROS_FLASH): $(BUILD)/aros/core.kick sw/tools/mkflash.py
	python3 sw/tools/mkflash.py $@ $(KICK_FLASH_OFFSET) $<
$(AROS_TESTS_FLASH): $(BUILD)/aros/core-tests.kick sw/tools/mkflash.py
	python3 sw/tools/mkflash.py $@ $(KICK_FLASH_OFFSET) $<
$(AROS_SHELL_FLASH): $(BUILD)/aros/core-shell.kick sw/tools/mkflash.py
	python3 sw/tools/mkflash.py $@ $(KICK_FLASH_OFFSET) $<
# AROS's first disk: an SD card image (FAT32, made like a PC's) with AROS's commands (C:), handlers
# (L:), libraries and devices from the AROS build, our own S:Startup-Sequence (sw/aros/S), and
# AROS.boot (it names the CPU: what makes a volume bootable). mtools writes the long file names.
AROS_SYS  := $(AROS_BUILD)/bin/mirage2000-riscv/AROS
AROS_CARD := $(BUILD)/aros/card.img

# Small AROS programs for the real board (sw/boardtests/README.md)
BOARDTESTS := $(patsubst sw/boardtests/%.c,$(BUILD)/boardtests/%,$(wildcard sw/boardtests/*.c))
.PHONY: boardtests
boardtests: $(BOARDTESTS)
$(BUILD)/boardtests/%: sw/boardtests/%.c
	@mkdir -p $(@D)
	$(AROS_TOOLS)/riscv-aros-gcc --sysroot=$(AROS_SYS)/Developer -O2 -Wall -o $@ $<
$(AROS_CARD): $(MKCARD) $(wildcard sw/aros/S/*) $(AROS_SYS)/C/Dir $(AROS_SYS)/Libs/locale.library $(AROS_SYS)/Libs/iffparse.library
	@mkdir -p $(dir $@)
	./$(MKCARD) $@ 64
	MTOOLS_SKIP_CHECK=1 mmd -i $@@@1M ::C ::L ::Libs ::Devs ::S
	MTOOLS_SKIP_CHECK=1 mcopy -s -i $@@@1M $(AROS_SYS)/C/* ::C/
	MTOOLS_SKIP_CHECK=1 mcopy -s -i $@@@1M $(AROS_SYS)/L/* ::L/
	MTOOLS_SKIP_CHECK=1 mcopy -s -i $@@@1M $(AROS_SYS)/Libs/* ::Libs/
	MTOOLS_SKIP_CHECK=1 mcopy -s -i $@@@1M sw/aros/S/* ::S/
	MTOOLS_SKIP_CHECK=1 mlabel -i $@@@1M ::MIRAGE2000
	printf 'riscv\n' > $(BUILD)/aros/AROS.boot
	MTOOLS_SKIP_CHECK=1 mcopy -o -i $@@@1M $(BUILD)/aros/AROS.boot ::AROS.boot
	cd $(AROS_SYS) && sha256sum Libs/locale.library Libs/iffparse.library C/Info > $(abspath $(BUILD))/aros/card.sha256
	@echo "AROS card: $@"
aros-card: $(AROS_CARD)
# The Workbench card (Day 4): AROS's whole system as its build installs it (make workbench-complete
# in the AROS build), all but the developer kit (Developer/: headers and link libraries), with
# AROS's own S:Startup-Sequence: it sets up the assigns, the preferences and the fonts, and ends by
# starting the Workbench (SYS:System/Wanderer/Wanderer). 512 MB: room for the system (~210 MB) and more.
AROS_WB_CARD := $(BUILD)/aros/workbench.img
AROS_WB_SKIP := Developer Developer.info boot
$(AROS_WB_CARD): $(MKCARD) sw/tools/wbprefs.py $(AROS_SYS)/Tools/Commodities/ClickToFront $(AROS_SYS)/System/Wanderer/Wanderer $(AROS_SYS)/Libs/muimaster.library $(AROS_SYS)/Libs/posixc.library $(AROS_SYS)/Libs/stdc.library $(AROS_SYS)/S/Startup-Sequence
	@mkdir -p $(dir $@)
	./$(MKCARD) $@ 512
	rm -rf $(BUILD)/aros/wbroot && mkdir -p $(BUILD)/aros/wbroot
	cd $(AROS_SYS) && for f in *; do \
	  case " $(AROS_WB_SKIP) " in *" $$f "*) continue;; esac; \
	  cp -al "$$f" $(abspath $(BUILD))/aros/wbroot/ || exit 1; \
	done
	@# MS-DOS's reserved device names can't be files on a FAT card (mtools refuses them, silently):
	@# AUX, CON, PRN, NUL, COM1-9, LPT1-9. AROS has one: Devs/DOSDrivers/AUX (a shell on the serial port).
	@find $(BUILD)/aros/wbroot -regextype posix-extended \
	  -iregex '.*/(aux|con|prn|nul|com[1-9]|lpt[1-9])(\.[^/]*)?' -printf "  left out (a DOS device name): %P\n" -delete
	@# (Day 4 left the theme out: AROS's themed decorations are true-colour only, and on the 8-bit
	@#  Workbench of then Intuition failed to open the screen. Since Day 5 the Workbench is 16-bit.)
	python3 sw/tools/wbprefs.py $(BUILD)/aros/wbroot/Prefs/Env-Archive/SYS/Wanderer/global.prefs $(BUILD)/aros/wbroot/Prefs/Env-Archive/Zune/global.prefs
	@# A click in a window brings it to the front: AROS's own tool for it, started with the Workbench
	@# (its icon says after how many clicks: one).
	cp $(BUILD)/aros/wbroot/Tools/Commodities/ClickToFront $(BUILD)/aros/wbroot/Tools/Commodities/ClickToFront.info $(BUILD)/aros/wbroot/WBStartup/
	@# ... and Opaque: a window is dragged whole, not as an outline.
	cp $(BUILD)/aros/wbroot/Tools/Commodities/Opaque $(BUILD)/aros/wbroot/Tools/Commodities/Opaque.info $(BUILD)/aros/wbroot/WBStartup/
	MTOOLS_SKIP_CHECK=1 mcopy -s -i $@@@1M $(BUILD)/aros/wbroot/* ::/
	MTOOLS_SKIP_CHECK=1 mlabel -i $@@@1M ::MIRAGE2000
	printf 'riscv\n' > $(BUILD)/aros/AROS.boot
	MTOOLS_SKIP_CHECK=1 mcopy -o -i $@@@1M $(BUILD)/aros/AROS.boot ::AROS.boot
	@echo "Workbench card: $@"
aros-workbench-card: $(AROS_WB_CARD)
# The Tang Console: a bitstream from Gowin's tools (boards/tang_console/README.md; needs Gowin EDA on Windows)
board: sw
	boards/tang_console/gowin/build.sh
# ... the small designs that check the board first (boards/tang_console/bringup): the picture, the SDRAM;
# into the FPGA's SRAM only (gone at power-off), and what the board says on its serial port.
board-bringup board-memtest:
	boards/tang_console/bringup/build.sh $(@:board-%=%)
	boards/tang_console/load.sh build/board/$(@:board-%=%).fs
	boards/tang_console/serial.sh 10
# The board monitor: a boot ROM that needs no RAM; peek, poke and run over the serial port
# (sw/monitor/monitor.S, boards/tang_console/monitor.py).
$(SW_BUILD)/monitor.hex: sw/monitor/monitor.S sw/boot/boot.ld sw/tools/bin2hex.py | check-rvgcc
	@mkdir -p $(SW_BUILD)
	riscv-none-elf-gcc -march=rv32ima_zicsr_zifencei -mabi=ilp32 -nostdlib -Wl,-T,sw/boot/boot.ld -o $(SW_BUILD)/monitor.elf $<
	riscv-none-elf-objcopy -O binary $(SW_BUILD)/monitor.elf $(SW_BUILD)/monitor.bin
	python3 sw/tools/bin2hex.py $(SW_BUILD)/monitor.bin $@ 4096
board-monitor: $(SW_BUILD)/monitor.hex
	BOOT=$< OUT=monitor WIN_DIR=/mnt/c/temp/mirage2000-monitor WIN_DIR_W=C:/temp/mirage2000-monitor boards/tang_console/gowin/build.sh
board-load:
	boards/tang_console/load.sh build/board/mirage2000.fs
board-serial:
	boards/tang_console/serial.sh 30
# The board's SDRAM controller (boards/tang_console/sdram32.v), with a model of the chip at its pins.
SDRAM32_V := $(abspath boards/tang_console/sdram32.v boards/tang_console/async_fifo.v)
$(TEST)/sdram32/test: sim/test/sdram32_test.cpp $(SDRAM32_V) | check-env
	@mkdir -p $(dir $@)
	@verilator --cc --exe --build -j 0 $(VERILATOR_OPTS:--top-module $(TOP)=) --top-module sdram32 $(VERILATOR_MAKE) \
	  --Mdir $(TEST)/sdram32 -o test -CFLAGS "$(CXX_OPT)" $(SDRAM32_V) $(abspath sim/test/sdram32_test.cpp) > /dev/null
test-sdram32: $(TEST)/sdram32/test
	./$(TEST)/sdram32/test
# The board's full-speed USB host (boards/tang_console/usb_fs_host.v), with a mouse and a receiver at its pins.
USBFS_V := $(abspath boards/tang_console/usb_fs_host.v)
$(TEST)/usbfs/test: sim/test/usbfs_test.cpp $(USBFS_V) Makefile | check-env
	@mkdir -p $(TEST)/usbfs
	@verilator --cc --exe --build -j 0 $(VERILATOR_OPTS:--top-module $(TOP)=) --top-module usb_fs_host $(VERILATOR_MAKE) \
	  --Mdir $(TEST)/usbfs -o test -CFLAGS "$(CXX_OPT)" $(USBFS_V) $(abspath sim/test/usbfs_test.cpp) > $(TEST)/usbfs/build.log 2>&1 \
	  || { grep -E 'rror|arning' -A4 $(TEST)/usbfs/build.log | head -60; exit 1; }
test-usbfs: $(TEST)/usbfs/test
	./$(TEST)/usbfs/test
# The disk cache of AROS's FAT file system (our fork's rom/filesys/fat/cache.c), alone on the PC.
FATCACHE := $(AROS_SRC)/rom/filesys/fat
$(TEST)/fatcache/test: sim/test/fatcache_test.c $(wildcard sim/test/fatcache/*/*.h) $(FATCACHE)/cache.c $(FATCACHE)/cache.h
	@mkdir -p $(dir $@)
	gcc -O2 -g -std=gnu11 -w -fsanitize=address,undefined -Isim/test/fatcache -I$(FATCACHE) sim/test/fatcache_test.c $(FATCACHE)/cache.c -o $@
test-fatcache: $(TEST)/fatcache/test
	./$(TEST)/fatcache/test
# The SD card's controller (rtl/io/sdhost.v) and the lab bench's virtual card, on their own.
$(TEST)/sdhost/test: sim/test/sdhost_test.cpp rtl/io/sdhost.v $(COMMON)/sd_card.cpp $(COMMON)/sd_card.h Makefile | check-env
	@mkdir -p $(TEST)/sdhost
	@verilator --cc --exe --build -j 0 $(VERILATOR_OPTS:--top-module $(TOP)=) --top-module sdhost $(VERILATOR_MAKE) \
	  --Mdir $(TEST)/sdhost -o test -CFLAGS "$(CXX_OPT) -I$(abspath $(COMMON))" $(abspath rtl/io/sdhost.v) \
	  $(abspath sim/test/sdhost_test.cpp $(COMMON)/sd_card.cpp) > $(TEST)/sdhost/build.log 2>&1 \
	  || { grep -E 'rror|arning' -A4 $(TEST)/sdhost/build.log | head -60; exit 1; }
test-sdhost: $(TEST)/sdhost/test
	./$(TEST)/sdhost/test

# Bella, the blitter (rtl/bella/bella.v), against a plain program that does the same jobs.
BELLA_V := $(abspath rtl/bella/bella.v)
$(TEST)/bella/test: sim/test/bella_test.cpp $(BELLA_V) Makefile | check-env
	@mkdir -p $(TEST)/bella
	@verilator --cc --exe --build -j 0 $(VERILATOR_OPTS:--top-module $(TOP)=) --top-module bella $(VERILATOR_MAKE) \
	  --Mdir $(TEST)/bella -o test -CFLAGS "$(CXX_OPT)" $(BELLA_V) \
	  $(abspath sim/test/bella_test.cpp) > $(TEST)/bella/build.log 2>&1 \
	  || { grep -E 'rror|arning' -A4 $(TEST)/bella/build.log | head -60; exit 1; }
test-bella: $(TEST)/bella/test
	./$(TEST)/bella/test

# The queue between two clocks that carries her pixels on the board (boards/tang_console/async_ram_fifo.v).
FIFO_V := $(abspath boards/tang_console/async_ram_fifo.v)
$(TEST)/fifo/test: sim/test/fifo_test.cpp $(FIFO_V) Makefile | check-env
	@mkdir -p $(TEST)/fifo
	@verilator --cc --exe --build -j 0 $(VERILATOR_OPTS:--top-module $(TOP)=) --top-module async_ram_fifo $(VERILATOR_MAKE) \
	  --Mdir $(TEST)/fifo -o test -CFLAGS "$(CXX_OPT)" $(FIFO_V) $(abspath sim/test/fifo_test.cpp) > $(TEST)/fifo/build.log 2>&1 \
	  || { grep -E 'rror|arning' -A4 $(TEST)/fifo/build.log | head -60; exit 1; }
test-fifo: $(TEST)/fifo/test
	./$(TEST)/fifo/test

# The board's second-level cache (boards/tang_console/l2cache.v), between a CPU and a DDR3 that try everything.
L2_V := $(abspath boards/tang_console/l2cache.v)
$(TEST)/l2/test: sim/test/l2cache_test.cpp $(L2_V) Makefile | check-env
	@mkdir -p $(TEST)/l2
	@verilator --cc --exe --build -j 0 $(VERILATOR_OPTS:--top-module $(TOP)=) --top-module l2cache $(VERILATOR_MAKE) \
	  --Mdir $(TEST)/l2 -o test -CFLAGS "$(CXX_OPT)" $(L2_V) $(abspath sim/test/l2cache_test.cpp) > $(TEST)/l2/build.log 2>&1 \
	  || { grep -E 'rror|arning' -A4 $(TEST)/l2/build.log | head -60; exit 1; }
test-l2: $(TEST)/l2/test
	@# (four parts, side by side)
	@for p in 1 2 3 4; do L2_PART=$$p $(abspath $(TEST))/l2/test > $(TEST)/l2/part$$p.log 2>&1 & pids="$$pids $$!"; done; \
	 bad=0; for q in $$pids; do wait $$q || bad=1; done; cat $(TEST)/l2/part[1234].log; exit $$bad
# The Workbench, tested (part 6 of the AROS test, on its own: the boot alone takes minutes):
# the desktop comes up, a double-click opens the card's drawer, its window is dragged by its title bar.
test-workbench: $(TEST)/aros/test sw $(AROS_FLASH) $(AROS_WB_CARD)
	@# (three parts, side by side: the windows and the screen; the wheel and the windows' order; a window dragged whole)
	@AROS_PART=6 ./$(TEST)/aros/test > $(TEST)/aros/part6.log 2>&1 & a=$$!; \
	 AROS_PART=7 ./$(TEST)/aros/test > $(TEST)/aros/part7.log 2>&1 & b=$$!; \
	 AROS_PART=8 ./$(TEST)/aros/test > $(TEST)/aros/part8.log 2>&1 & c=$$!; \
	 wait $$a; x=$$?; wait $$b; y=$$?; wait $$c; z=$$?; \
	 grep -hE '^  (ok|FAIL) |^aros test' $(TEST)/aros/part[678].log; exit $$((x + y + z))
run-workbench: sim $(AROS_FLASH) $(AROS_WB_CARD)
	./$(NATIVE)/$(EXE) --flash $(AROS_FLASH) --sd $(AROS_WB_CARD) --kickstart $(AROS_CORE) $(RUN_ARGS)
aros: $(AROS_FLASH) $(AROS_TESTS_FLASH) $(AROS_SHELL_FLASH) $(AROS_CARD)
run-aros: sim $(AROS_FLASH) $(AROS_CARD)
	./$(NATIVE)/$(EXE) --flash $(AROS_FLASH) --sd $(AROS_CARD) --kickstart $(AROS_CORE) $(RUN_ARGS)
run-aros-shell: sim $(AROS_SHELL_FLASH) $(AROS_CARD)
	./$(NATIVE)/$(EXE) --flash $(AROS_SHELL_FLASH) --sd $(AROS_CARD) --kickstart $(AROS_BOOTDIR)/core-shell.elf $(RUN_ARGS)
test-aros: $(TEST)/aros/test sw $(AROS_FLASH) $(AROS_TESTS_FLASH) $(AROS_SHELL_FLASH) $(AROS_CARD)
	./$(TEST)/aros/test

test-boot: $(TEST)/boot/test sw
	./$(TEST)/boot/test

# ------------------------------------------------------------------ the website ----
# The blog, the lessons and the project pages as a static site (site/build.py), the same
# one GitHub Pages publishes on every push to main (.github/workflows/pages.yml).
# (The first Python that has the markdown library: the toolchains' PATH may put another one first.)
SITE_PY = $(firstword $(foreach p,/usr/bin/python3 python3,$(shell $(p) -c "import markdown" 2>/dev/null && echo $(p))))
site:
	@test -n "$(SITE_PY)" || { \
	  echo "site/build.py needs Python's markdown library: sudo apt-get install -y python3-markdown"; exit 1; }
	$(SITE_PY) site/build.py $(BUILD)/site
site-serve: site
	@echo "The site: http://localhost:8000/ (Ctrl-C to stop)"
	cd $(BUILD)/site && $(SITE_PY) -m http.server 8000

# ------------------------------------------------------------------ checks ----
lint: check-env
	verilator --lint-only -Wall --top-module $(TOP) $(VLT) $(RTL)
	@echo "Lint clean."

clean:
	rm -rf $(BUILD)

# A terminal with the toolchains loaded (the PATH above), in your own shell. exit to leave.
shell: check-env check-rvgcc
	@echo "Toolchains loaded (verilator, riscv-none-elf-gcc). Type exit to leave this shell."
	@MIRAGE_ENV=1 exec $${SHELL:-bash} -i

# Everything the project needs: found, or how to get it (tools/doctor.sh).
doctor:
	@bash tools/doctor.sh

check-env:
	@command -v verilator >/dev/null || { \
	  echo "verilator not found (looked in $(TOOLCHAINS)/oss-cad-suite). Install it: tools/setup-toolchains.sh"; \
	  echo "(then make doctor). Or put Verilator 5 on your PATH yourself."; exit 1; }
check-rvgcc:
	@command -v $(RV_GCC) >/dev/null || { \
	  echo "$(RV_GCC) not found (looked in $(TOOLCHAINS)/riscv-gcc). Install it: tools/setup-toolchains.sh"; \
	  echo "(then make doctor). Or put the xPack RISC-V GCC on your PATH yourself."; exit 1; }
check-imgui:
	@test -f $(IMGUI)/imgui.h || { echo "Dear ImGui missing: run  git submodule update --init"; exit 1; }
