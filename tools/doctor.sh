#!/usr/bin/env bash
# ============================================================================
# Mirage 2000 — is everything this project needs here? (tools/doctor.sh)
# ============================================================================
# Run by `make doctor` (after make has loaded tools/env.sh, so the toolchains
# next to the repository count). Lists each need, found or missing, and how to
# get what's missing. Exit code 1 if something REQUIRED is missing.
# ============================================================================
cd "$(dirname "${BASH_SOURCE[0]}")/.."

missing=0
ok()   { printf '  \033[32mok\033[0m       %-28s %s\n' "$1" "$2"; }
miss() { printf '  \033[31mMISSING\033[0m  %-28s %s\n' "$1" "$2"; missing=1; }
opt()  { printf '  \033[33moptional\033[0m %-28s %s\n' "$1" "$2"; }
ver()  { "$@" 2>/dev/null | head -1; }

APT="sudo apt-get install -y build-essential pkg-config libsdl2-dev python3 git"

echo "System packages (Ubuntu / Debian / WSL 2: $APT)"
command -v g++ >/dev/null        && ok "g++ (C++17)" "$(ver g++ --version)"          || miss "g++ (C++17)" "build-essential"
command -v make >/dev/null       && ok "make" "$(ver make --version)"                 || miss "make" "build-essential"
command -v sdl2-config >/dev/null && ok "SDL2 (development)" "$(sdl2-config --version)" || miss "SDL2 (development)" "libsdl2-dev"
command -v python3 >/dev/null    && ok "python3" "$(ver python3 --version)"           || miss "python3" "python3"
command -v git >/dev/null        && ok "git" "$(ver git --version)"                   || miss "git" "git"

echo "Toolchains (tools/setup-toolchains.sh installs them next to the repository)"
command -v verilator >/dev/null && ok "Verilator 5" "$(ver verilator --version)" \
    || miss "Verilator 5" "the OSS CAD Suite: tools/setup-toolchains.sh oss-cad-suite"
command -v riscv-none-elf-gcc >/dev/null && ok "RISC-V GCC" "$(ver riscv-none-elf-gcc --version)" \
    || miss "RISC-V GCC" "the xPack riscv-none-elf-gcc: tools/setup-toolchains.sh riscv-gcc"

echo "Git submodules (git submodule update --init)"
[ -f third_party/imgui/imgui.h ]       && ok "Dear ImGui" "third_party/imgui"         || miss "Dear ImGui" "git submodule update --init"
[ -d third_party/riscv-tests/isa ]     && ok "riscv-tests" "third_party/riscv-tests"  || miss "riscv-tests" "git submodule update --init"

echo "Optional"
[ -n "${DISPLAY-}${WAYLAND_DISPLAY-}" ] && ok "a display (make run)" "${WAYLAND_DISPLAY:-$DISPLAY}" \
    || opt "a display (make run)" "make run opens a window (WSL 2: WSLg); make test and make bench need none"
command -v convert >/dev/null && ok "ImageMagick (make screenshots)" "$(ver convert --version | cut -c1-40)" \
    || opt "ImageMagick (make screenshots)" "sudo apt-get install -y imagemagick"
{ /usr/bin/python3 -c "import markdown" 2>/dev/null || python3 -c "import markdown" 2>/dev/null; } \
    && ok "Python markdown (make site)" "installed" || opt "Python markdown (make site)" "sudo apt-get install -y python3-markdown"
[ -f ../aros-build/mirage2000-riscv/bin/mirage2000-riscv/gen/rom/boot/core.elf ] \
    && ok "AROS build (make test-aros)" "../aros-build/mirage2000-riscv" \
    || opt "AROS build (make test-aros)" "build AROS for the Mirage 2000: docs/os/aros-study.md"
command -v mcopy >/dev/null 2>&1 \
    && ok "mtools (AROS's SD card)" "$(mcopy --version 2>&1 | head -1)" \
    || opt "mtools (AROS's SD card)" "sudo apt-get install -y mtools"

if [ $missing = 0 ]; then
    echo; echo "Everything required is here: make run (the lab bench), make test (every test)."
else
    echo; echo "Something required is missing (above). Then: make doctor again."
fi
exit $missing
