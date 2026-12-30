#!/usr/bin/env bash
# ============================================================================
# Mirage 2000 — the bring-up designs' build (boards/tang_console/bringup/build.sh)
# ============================================================================
#   build.sh bringup   -> build/board/bringup.fs   the picture, the LED, the serial port
#   build.sh memtest   -> build/board/memtest.fs   the SDRAM module
#     SHIFT=N: the chip's clock N steps of 104 ps after ours (else pll_misc.mod's)
#     SDRAM_MHZ=133 build.sh memtest  -> build/board/memtest-133.fs (100: the computer's)
# As ../gowin/build.sh (Gowin's tools on Windows, called from WSL), with only the pins
# the design has (picked from ../tang_console.cst) and its PLLs. The flash's pins stay
# the flash's: these designs can't touch it.
# ============================================================================
set -euo pipefail
DESIGN=${1:-bringup}; OUT=$DESIGN; SDRAM_MHZ=${SDRAM_MHZ:-100}
case $DESIGN in
    bringup) FILES="bringup/bringup.v dvi_out.v ../../third_party/usb_hid_host/usb_hid_host.v ../../third_party/usb_hid_host/usb_hid_host_rom.v"; PLLS="pll_video pll_misc"
             PINS='clk50|btn_reset_n|sd_cd_n|uart_tx|usb[12]_d[pm]|tmds_[a-z]+_[pn](\[[0-9]\])?|led_heartbeat|led_ddr3'; CLOCKS='clk50|clk|clk_5x|clk_usb' ;;
    memtest) FILES="bringup/memtest.v sdram32.v async_fifo.v"; PLLS="pll_video pll_misc"
             PINS='clk50|btn_reset_n|uart_tx|sdram_[a-z_]+(\[[0-9]+\])?|led_heartbeat|led_ddr3'; CLOCKS='clk50|clk|clk2|clk2_sd'
             if [ $SDRAM_MHZ != 100 ]; then OUT=$OUT-$SDRAM_MHZ; fi
             if [ -n "${SHIFT:-}" ]; then OUT=$OUT-s$SHIFT; fi ;;
    *) echo "build.sh bringup|memtest"; exit 1 ;;
esac
# (the test's own SDRAM clock: 1200 MHz / 12 = 100, / 9 = 133.3)
case $SDRAM_MHZ in 100) ODIV=12 ;; 120) ODIV=10 ;; 133) ODIV=9 ;; *) echo "SDRAM_MHZ: 100, 120 or 133"; exit 1 ;; esac
GOWIN=${GOWIN:-/mnt/c/Gowin/Gowin_V1.9.12.04_x64}
GW_SH=$GOWIN/IDE/bin/gw_sh.exe
MODGEN=$GOWIN/IDE/bin/GowinModGen.exe
WIN_DIR=${WIN_DIR:-/mnt/c/temp/mirage2000-$OUT}
WIN_DIR_W=${WIN_DIR_W:-C:/temp/mirage2000-$OUT}
ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
BOARD=$ROOT/boards/tang_console
test -x "$GW_SH" || { echo "gw_sh not found at $GW_SH (install Gowin EDA, or set GOWIN=...)"; exit 1; }
rm -rf "$WIN_DIR/src" "$WIN_DIR/impl" "$WIN_DIR/pll"
mkdir -p "$WIN_DIR/src" "$WIN_DIR/pll"

for f in $FILES; do sed -e '/default_nettype/d' "$BOARD/$f" > "$WIN_DIR/src/$(basename $f)"; done
for n in $PLLS; do
    sed "s|@OUT@|$WIN_DIR_W/pll/|" "$BOARD/pll/$n.mod" > "$WIN_DIR/pll/$n.mod"
    if [ $n = pll_misc ]; then sed -i "s/^-odiv\([02]\)_sel 12\$/-odiv\1_sel $ODIV/" "$WIN_DIR/pll/$n.mod"; fi
    if [ $n = pll_misc ] && [ -n "${SHIFT:-}" ]; then
        sed -i "s/^-clkout2_pe_coarse .*/-clkout2_pe_coarse $((SHIFT / 8))/; s/^-clkout2_pe_fine .*/-clkout2_pe_fine $((SHIFT % 8))/" "$WIN_DIR/pll/$n.mod"
    fi
    (cd "$WIN_DIR/pll" && "$MODGEN" -do "$(echo "$WIN_DIR_W/pll/$n.mod" | tr / '\\')" > "$n.log" 2>&1) || true
    test -f "$WIN_DIR/pll/$n.v" || { echo "GowinModGen didn't make $n.v:"; cat "$WIN_DIR/pll/$n.log"; exit 1; }
    cp "$WIN_DIR/pll/$n.v" "$WIN_DIR/src/"
done
cp "$ROOT"/third_party/usb_hid_host/usb_hid_host_rom.hex "$WIN_DIR/"      # (the USB host's microcode)
grep -E "\"($PINS)\"" "$BOARD/tang_console.cst" > "$WIN_DIR/src/pins.cst"
GROUPS_SDC='-group [get_clocks {clk clk_5x}] -group [get_clocks {clk50}] -group [get_clocks {clk_usb}]'
if [ "$DESIGN" = memtest ]; then
    GROUPS_SDC='-group [get_clocks {clk}] -group [get_clocks {clk2 clk2_sd}] -group [get_clocks {clk50}]'
    sed -i -E "s/(parameter integer SDRAM_MHZ = )100/\1$SDRAM_MHZ/" "$WIN_DIR/src/memtest.v"
fi
{ grep -E "^create_(generated_)?clock -name ($CLOCKS) " "$BOARD/tang_console.sdc" | sed "/-name clk2/s/-multiply_by 2 /-multiply_by 24 -divide_by ${ODIV:-12} /"
  echo "set_clock_groups -asynchronous $GROUPS_SDC"
} > "$WIN_DIR/src/clocks.sdc"
SOURCES=$(for f in $FILES; do echo "add_file -type verilog src/$(basename $f)"; done; for n in $PLLS; do echo "add_file -type verilog src/$n.v"; done)

cat > "$WIN_DIR/build.tcl" <<TCL
set_device -name GW5AST-138B GW5AST-LV138PG484AC1/I0
$SOURCES
add_file -type cst src/pins.cst
add_file -type sdc src/clocks.sdc
set_option -top_module mirage2000_$DESIGN
set_option -verilog_std sysv2017
set_option -use_done_as_gpio 1
set_option -use_ready_as_gpio 1
set_option -use_cpu_as_gpio 1
set_option -output_base_name $OUT
set_option -timing_driven 1
set_option -ireg_in_iob 1
set_option -oreg_in_iob 1
set_option -ioreg_in_iob 1
run all
TCL
echo "Gowin: $OUT ..."
cd "$WIN_DIR"
"$GW_SH" build.tcl > gw_sh.log 2>&1 || true
mkdir -p "$ROOT/build/board"
cp gw_sh.log "$ROOT/build/board/${OUT}_gw_sh.log"
cp impl/pnr/$OUT.rpt.txt impl/pnr/$OUT.tr.html impl/pnr/$OUT.timing_paths "$ROOT/build/board/" 2>/dev/null || true
if grep -q "PA1019" "gw_sh.log"; then      # (a PLL's oscillator out of its range: timing passes, the clock may not work)
    echo "A PLL is out of range:"; grep PA1019 "gw_sh.log"; exit 1
fi
if [ -f impl/pnr/$OUT.fs ]; then
    rm -f "$ROOT/build/board/$OUT.fs"; cp impl/pnr/$OUT.fs "$ROOT/build/board/"
    echo "Built: build/board/$OUT.fs"
else
    echo "No bitstream: see build/board/${OUT}_gw_sh.log"; grep -E "ERROR|Error" gw_sh.log | head -20; exit 1
fi
