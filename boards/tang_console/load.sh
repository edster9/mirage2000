#!/usr/bin/env bash
# Mirage 2000 — a bitstream into the FPGA's SRAM (gone at power-off; the flash is never
# written), with Gowin's programmer on Windows, called from WSL. The board's MCU port must
# be connected to the PC before the board is powered (else its BL616 runs TangCore).
#   boards/tang_console/load.sh build/board/bringup.fs
set -euo pipefail
GOWIN=${GOWIN:-/mnt/c/Gowin/Gowin_V1.9.12.04_x64}
TMP=/mnt/c/temp/mirage2000-load
mkdir -p "$TMP"; rm -f "$TMP/load.fs"; cp "$1" "$TMP/load.fs"
cd "$GOWIN/Programmer/bin"
out=$(timeout 110 ./programmer_cli.exe --device GW5AST-138B --run 2 --cable-index 1 --frequency 15MHz \
      --fsFile 'C:\temp\mirage2000-load\load.fs' 2>&1 | tr '\r' '\n' | grep -vE '^\s*$|%' || true)
echo "$out"
grep -q Finished <<< "$out" && ! grep -qi error <<< "$out"
