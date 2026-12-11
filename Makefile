# ============================================================================
# Mirage 2000 — top-level Makefile
# ============================================================================
# First, put the toolchains (OSS CAD Suite, RISC-V GCC) on your PATH, once per
# terminal:   source ~/projects/electronics/env.sh
#
#   make              build the lab bench (same as: make sim)
#   make run          build + open it (the window appears through WSLg)
#   make test         every PASS/FAIL test (for now: make test-video)
#   make test-video   the video output through the pins: timing, every pixel of every pattern
#   make bench        simulation speed (no window)
#   make screenshots  a PNG of every test pattern -> build/shots/
#   make lint         strict Verilog check (Verilator -Wall)
#   make clean        delete everything generated (the build/ folder)
#
# The pipeline (the same as the Mirage 64's):
#   rtl/**/*.v ──verilator──▶ C++ class Vsystem_top ─┐
#   sim/common/*.cpp  (machine, monitor, panels)     ├─ g++ ──▶ build/native/mirage2000
#   sim/native/main.cpp + Dear ImGui + SDL2 ─────────┘
# ============================================================================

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
CXX_OPT        := -O3 -march=native -std=c++17

# Verilator appends its own optimization level after ours on our .cpp files (and
# with g++ the LAST -O wins), so its OPT_* variables get -O3 too.
VERILATOR_MAKE := -MAKEFLAGS "OPT_FAST=-O3 OPT_SLOW=-O3 OPT_GLOBAL=-O3"

# ---- The RISC-V software (sw/): the boot program, built into the boot ROM ----
#   sw/boot/start.S + boot.c --riscv-none-elf-gcc--> build/sw/boot.elf (+ boot.lst, a listing)
#   --objcopy--> boot.bin --bin2hex.py--> boot.hex (one 32-bit word a line, for $readmemh)
# Until the model has floating point (Phase 1b): rv32imac, the ilp32 calling convention.
RV_GCC    := riscv-none-elf-gcc
SW_BUILD  := $(BUILD)/sw
BOOT_ELF  := $(SW_BUILD)/boot.elf
BOOT_HEX  := $(abspath $(SW_BUILD)/boot.hex)
RV_MARCH  := -march=rv32imac_zicsr_zifencei -mabi=ilp32
RV_CFLAGS := $(RV_MARCH) -O2 -g -ffreestanding -nostdlib -nostartfiles -Wall -Wextra -Isw/include
# The boot ROM's contents reach the hardware as a parameter (read when the model
# starts: a new boot program needs no new Verilog build).
HW_PARAMS := '-GBOOT_FILE="$(BOOT_HEX)"'

# The lab bench code every machine build needs
MACHINE_SRC := $(addprefix $(COMMON)/,machine.cpp monitor.cpp a25.cpp rv32.cpp elf.cpp)

.PHONY: all sw sim run bench screenshots test test-video test-isa test-bus test-serial lint clean check-env \
        check-imgui check-rvgcc

all: sim

# ---------------------------------------------------------------- the software ----
sw: $(BOOT_HEX)

$(BOOT_ELF): sw/boot/start.S sw/boot/boot.c sw/boot/boot.ld sw/include/mirage2000.h | check-rvgcc
	@mkdir -p $(SW_BUILD)
	$(RV_GCC) $(RV_CFLAGS) -T sw/boot/boot.ld -o $@ sw/boot/start.S sw/boot/boot.c
	riscv-none-elf-objdump -d -S $@ > $(SW_BUILD)/boot.lst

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
	./$(NATIVE)/$(EXE)

bench: sim
	./$(NATIVE)/$(EXE) --bench

# One PNG per test pattern (ImageMagick's convert turns the PPM into a PNG).
screenshots: sim
	@mkdir -p $(BUILD)/shots
	@for p in 0 1 2 3 4 5 6 7; do \
	  ./$(NATIVE)/$(EXE) --screenshot $(BUILD)/shots/pattern$$p.ppm --frames 3 --pattern $$p > /dev/null && \
	  convert $(BUILD)/shots/pattern$$p.ppm $(BUILD)/shots/pattern$$p.png && \
	  rm $(BUILD)/shots/pattern$$p.ppm && echo "  $(BUILD)/shots/pattern$$p.png"; \
	done

# ------------------------------------------------------------------- the tests ----
# Each test: the machine (Verilated) + the lab bench's machine code + the test's own .cpp.
test: test-isa test-bus test-video test-serial

# ---- make test-isa: the official RISC-V tests (riscv-tests) on our CPU model ----
# Each test program (.S) is built with our RISC-V GCC, linked at 0x8000_0000 as the
# suite's "p" environment wants, and run on the model alone (sim/test/isa_test.cpp).
RVT        := third_party/riscv-tests
ISA_SUITES := rv32ui rv32um rv32ua rv32uc rv32mi
ISA_SRC    := $(foreach s,$(ISA_SUITES),$(wildcard $(RVT)/isa/$(s)/*.S))
ISA_ELF    := $(patsubst $(RVT)/isa/%.S,$(TEST)/isa/%.elf,$(ISA_SRC))
RV_GCC     := riscv-none-elf-gcc

$(TEST)/isa/%.elf: $(RVT)/isa/%.S | check-rvgcc
	@mkdir -p $(dir $@)
	@$(RV_GCC) -march=rv32imac_zicsr_zifencei -mabi=ilp32 -static -mcmodel=medany -fvisibility=hidden \
	  -nostdlib -nostartfiles -I$(RVT)/env/p -I$(RVT)/isa/macros/scalar -T$(RVT)/env/p/link.ld $< -o $@

$(TEST)/isa_test: sim/test/isa_test.cpp $(COMMON)/rv32.cpp $(COMMON)/rv32.h $(COMMON)/elf.cpp $(COMMON)/elf.h
	@mkdir -p $(TEST)
	g++ $(CXX_OPT) -Wall -Wextra -I$(COMMON) -o $@ sim/test/isa_test.cpp $(COMMON)/rv32.cpp $(COMMON)/elf.cpp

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
test-serial: $(TEST)/serial/test sw
	./$(TEST)/serial/test

# ------------------------------------------------------------------ checks ----
lint: check-env
	verilator --lint-only -Wall --top-module $(TOP) $(VLT) $(RTL)
	@echo "Lint clean."

clean:
	rm -rf $(BUILD)

check-env:
	@command -v verilator >/dev/null || { \
	  echo "verilator not found: run  source ~/projects/electronics/env.sh  first"; exit 1; }
check-rvgcc:
	@command -v $(RV_GCC) >/dev/null || { \
	  echo "$(RV_GCC) not found: run  source ~/projects/electronics/env.sh  first"; exit 1; }
check-imgui:
	@test -f $(IMGUI)/imgui.h || { echo "Dear ImGui missing: run  git submodule update --init"; exit 1; }
