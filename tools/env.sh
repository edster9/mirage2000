# ============================================================================
# Mirage 2000 — the toolchains this project needs, in one shell (tools/env.sh)
# ============================================================================
#   source tools/env.sh            (bash or zsh; or just use make: it loads this itself)
#
# Looks for the toolchains in $TOOLCHAINS, by default the folder this repository
# sits in (put the toolchains next to the project: tools/setup-toolchains.sh
# installs them there):
#
#   $TOOLCHAINS/oss-cad-suite/   the OSS CAD Suite: Verilator (and Yosys, nextpnr ...)
#   $TOOLCHAINS/riscv-gcc/       the xPack RISC-V GCC: riscv-none-elf-gcc
#
# A tool already on your PATH wins: nothing is added for it. Missing folders are
# skipped quietly; `make doctor` says what's missing and how to get it.
# ============================================================================

if [ -n "${ZSH_VERSION-}" ]; then
    _M2K_REPO="$(cd "$(dirname "${(%):-%x}")/.." && pwd)"
else
    _M2K_REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
fi
_M2K_TC="${TOOLCHAINS:-$(dirname "$_M2K_REPO")}"

# The OSS CAD Suite: its own script sets PATH, VERILATOR_ROOT and friends.
if ! command -v verilator >/dev/null 2>&1 && [ -f "$_M2K_TC/oss-cad-suite/environment" ]; then
    . "$_M2K_TC/oss-cad-suite/environment"
fi

# The RISC-V GCC (prebuilt): just its bin/ on the PATH.
if ! command -v riscv-none-elf-gcc >/dev/null 2>&1 && [ -d "$_M2K_TC/riscv-gcc/bin" ]; then
    export PATH="$_M2K_TC/riscv-gcc/bin:$PATH"
fi

unset _M2K_REPO _M2K_TC
