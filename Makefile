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

.PHONY: all sim run bench screenshots test test-video lint clean check-env check-imgui

all: sim

# ---------------------------------------------------------------- the lab bench ----
sim: check-env check-imgui
	@mkdir -p $(NATIVE)
	verilator --cc --exe --build -j 0 $(VERILATOR_OPTS) $(VERILATOR_MAKE) --Mdir $(NATIVE) -o $(EXE) \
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
test: test-video

$(TEST)/video/video_test: $(RTL) $(VLT) sim/test/video_test.cpp $(COMMON)/machine.cpp $(COMMON)/machine.h \
                          $(COMMON)/monitor.cpp $(COMMON)/monitor.h | check-env
	@mkdir -p $(TEST)/video
	verilator --cc --exe --build -j 0 $(VERILATOR_OPTS) $(VERILATOR_MAKE) --Mdir $(TEST)/video -o video_test \
	  -CFLAGS "$(CXX_OPT) -I$(COMMON)" $(VLT) $(RTL) \
	  $(abspath sim/test/video_test.cpp $(COMMON)/machine.cpp $(COMMON)/monitor.cpp) > $(TEST)/video/build.log \
	  || { tail -30 $(TEST)/video/build.log; exit 1; }

test-video: $(TEST)/video/video_test
	./$(TEST)/video/video_test

# ------------------------------------------------------------------ checks ----
lint: check-env
	verilator --lint-only -Wall --top-module $(TOP) $(VLT) $(RTL)
	@echo "Lint clean."

clean:
	rm -rf $(BUILD)

check-env:
	@command -v verilator >/dev/null || { \
	  echo "verilator not found: run  source ~/projects/electronics/env.sh  first"; exit 1; }
check-imgui:
	@test -f $(IMGUI)/imgui.h || { echo "Dear ImGui missing: run  git submodule update --init"; exit 1; }
