#!/usr/bin/env bash
# ============================================================================
# Mirage 2000 — the Tang Console build (boards/tang_console/gowin/build.sh)
# ============================================================================
#   make board      -> build/board/mirage2000.fs, and the reports (logic, timing)
#
# Gowin's own tools, headless (gw_sh: Gowin EDA's Tcl console), called from WSL,
# as the Mirage 64 builds its board. Needs Gowin EDA on Windows with a licence
# (the free Education edition). The simulator and the tests need none of this.
#
# The sources are copied to C:\temp\mirage2000-gowin (Windows tools read WSL files
# slowly), the `default_nettype lines removed from the copies (Gowin's synthesis
# trips on them between files). Gowin's own parts come from your install, never
# from this repository (they're Gowin's, some encrypted):
#   - the RiscV_AE350_SOC IP's files (IDE/ipcore/RiscV_AE350_SOC/data), with our
#     riscv_ae350_config.v next to them
#   - the PLLs: generated from our pll/*.mod by GowinModGen
# ============================================================================
set -euo pipefail
# PLACE=0..4, ROUTE=0..2: Gowin's placement and routing recipes (timing differs a little with each).
# SPY=1: with the USB recorder on port 2 (usb_spy.v; sw/tools/usbspy.py reads what it prints).
# BOOT=file.hex: another boot ROM (build/sw/monitor.hex: the board monitor), OUT=name: another .fs
BOOT=${BOOT:-build/sw/boot.hex}; OUT=${OUT:-mirage2000}
GOWIN=${GOWIN:-/mnt/c/Gowin/Gowin_V1.9.12.04_x64}
GW_SH=$GOWIN/IDE/bin/gw_sh.exe
MODGEN=$GOWIN/IDE/bin/GowinModGen.exe
AE350=$GOWIN/IDE/ipcore/RiscV_AE350_SOC/data
WIN_DIR=${WIN_DIR:-/mnt/c/temp/mirage2000-gowin}
WIN_DIR_W=${WIN_DIR_W:-C:/temp/mirage2000-gowin}
ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
BOARD=$ROOT/boards/tang_console
cd "$ROOT"

test -x "$GW_SH" || { echo "gw_sh not found at $GW_SH (install Gowin EDA, or set GOWIN=...)"; exit 1; }
test -d "$AE350" || { echo "Gowin's RiscV_AE350_SOC IP not found at $AE350"; exit 1; }
rm -rf "$WIN_DIR/src" "$WIN_DIR/impl" "$WIN_DIR/pll"
mkdir -p "$WIN_DIR/src" "$WIN_DIR/pll" "$WIN_DIR/build/sw"

TCL_FILES=""
add() {   # add FILE [NAME]: a copy without `default_nettype, into the project
    local n=${2:-$(basename "$1")}
    sed -e '/default_nettype/d' "$1" > "$WIN_DIR/src/$n"
    TCL_FILES+="add_file -type verilog src/$n"$'\n'
}
# Ours: the computer, the board around it, the USB host
[ -z "${SPY:-}" ] || { echo '`define USB_SPY' > "$WIN_DIR/src/spy.v"; TCL_FILES+="add_file -type verilog src/spy.v"$'\n'; }
for f in rtl/system_top.v rtl/*/*.v; do add "$f"; done
for f in "$BOARD"/top.v "$BOARD"/probe.v "$BOARD"/sdram32.v "$BOARD"/async_fifo.v "$BOARD"/async_ram_fifo.v "$BOARD"/dvi_out.v "$BOARD"/usb_input.v "$BOARD"/usb_fs_host.v "$BOARD"/usb_spy.v "$BOARD"/l2cache.v; do add "$f"; done
add third_party/usb_hid_host/usb_hid_host.v
add third_party/usb_hid_host/usb_hid_host_rom.v
cp third_party/usb_hid_host/usb_hid_host_rom.hex "$WIN_DIR/"        # (the USB host's microcode)
cp "$BOOT" "$WIN_DIR/build/sw/boot.hex"                           # (the boot ROM)
# Gowin's AE350 (from the install) and our configuration of it
# (the ten files Gowin's IP generator synthesizes, as its project for the IP lists them)
for f in riscv_ae350_top.v riscv_ae350_soc.v riscv_ae350_ddr3.v riscv_ae350_flash.v ddr3_1_4code_hs.v DDR3_TOP.v \
         fifo_top_32to128.v fifo_top_128to32.v gw_dtcm.v gw_itcm.v; do
    cp "$AE350/$f" "$WIN_DIR/src/"; TCL_FILES+="add_file -type verilog src/$f"$'\n'
done
for f in DDR3_define.v ddr3_name.v gwmc_local_param.v; do cp "$AE350/$f" "$WIN_DIR/src/"; done
# The DDR3 controller's settings: Gowin's defaults with the timings of the SOM's chip (4 Gbit, the values of
# Sipeed's own demos for the board). Gowin's default CL 5 is too fast for it at 400 MHz: on the board, whole
# bursts came back wrong and some reads never came back at all (board day). In picoseconds, where they are times.
cp "$AE350/ddr3_default_settings/gwmc_param.v" "$WIN_DIR/src/"
for p in CL=6 tRCD=15000 tRP=15000 tRRD=10000 tRFC=260000 tCKE=10000 'RTT_NOM="60"'; do
    sed -i -E "s/^(parameter ${p%%=*} *= *)[^;]*;/\\1${p#*=};/" "$WIN_DIR/src/gwmc_param.v"
    grep -qE "^parameter ${p%%=*} *= *${p#*=};" "$WIN_DIR/src/gwmc_param.v" || { echo "gwmc_param.v: couldn't set $p"; exit 1; }
done
cp "$BOARD/riscv_ae350_config.v" "$WIN_DIR/src/"
# ... and the two small files the generator writes for the CPU's local memories (the values it uses)
GOWIN_W=$(echo "$GOWIN" | sed 's|^/mnt/\([a-z]\)/|\U\1:/|')
printf '`define DTCM_SIZE 13\n' > "$WIN_DIR/src/gw_dtcm_config.v"
printf '`define ITCM_SIZE 14\n`define ITCM_INIT_PATH "%s/IDE/ipcore/RiscV_AE350_SOC/data/itcm_initial"\n' "$GOWIN_W" \
    > "$WIN_DIR/src/gw_itcm_config.v"
# The PLLs
for m in "$BOARD"/pll/*.mod; do
    n=$(basename "$m" .mod)
    sed "s|@OUT@|$WIN_DIR_W/pll/|" "$m" > "$WIN_DIR/pll/$n.mod"
    (cd "$WIN_DIR/pll" && "$MODGEN" -do "$(echo "$WIN_DIR_W/pll/$n.mod" | tr / '\\')" > "$n.log" 2>&1) || true
    test -f "$WIN_DIR/pll/$n.v" || { echo "GowinModGen didn't make $n.v:"; cat "$WIN_DIR/pll/$n.log"; exit 1; }
    cp "$WIN_DIR/pll/$n.v" "$WIN_DIR/src/"; TCL_FILES+="add_file -type verilog src/$n.v"$'\n'
done
cp "$BOARD/tang_console.cst" "$BOARD/tang_console.sdc" "$WIN_DIR/src/"

cat > "$WIN_DIR/build.tcl" <<TCL
set_device -name GW5AST-138B GW5AST-LV138PG484AC1/I0
${TCL_FILES}add_file -type cst src/tang_console.cst
add_file -type sdc src/tang_console.sdc
set_option -top_module mirage2000_tang_console
set_option -include_path {src}
set_option -verilog_std sysv2017
set_option -use_mspi_as_gpio 1
set_option -use_done_as_gpio 1
set_option -use_ready_as_gpio 1
set_option -use_cpu_as_gpio 1
set_option -output_base_name mirage2000
set_option -timing_driven 1
set_option -ireg_in_iob 1
set_option -oreg_in_iob 1
set_option -ioreg_in_iob 1
set_option -replicate_resources 1
set_option -place_option ${PLACE:-2}
set_option -route_option ${ROUTE:-2}
run all
TCL

echo "Gowin: synthesis, place and route (this takes a while) ..."
cd "$WIN_DIR"
"$GW_SH" build.tcl > gw_sh.log 2>&1 || true
cd "$ROOT"
REP=build/board; [ "$OUT" = mirage2000 ] || REP=build/board/$OUT     # (the reports)
mkdir -p "$REP"
cp "$WIN_DIR/gw_sh.log" "$REP/"
cp "$WIN_DIR"/impl/gwsynthesis/*.log "$REP/" 2>/dev/null || true
cp "$WIN_DIR"/impl/pnr/*.rpt.txt "$WIN_DIR"/impl/pnr/*.tr.html "$WIN_DIR"/impl/pnr/*.timing_paths "$REP/" 2>/dev/null || true
if grep -q "PA1019" "$REP/gw_sh.log"; then      # (a PLL's oscillator out of its range: timing passes, the clock may not work)
    echo "A PLL is out of range:"; grep PA1019 "$REP/gw_sh.log"; exit 1
fi
if grep -qE '^ *clk_5x +\| *PRIMARY' "$REP/mirage2000.rpt.txt" 2>/dev/null; then    # (tang_console.cst, at the end)
    echo "HDMI's bit clock crosses the chip on the global wires: the picture gets dots"; exit 1
fi
if [ -f "$WIN_DIR/impl/pnr/mirage2000.fs" ]; then
    rm -f "build/board/$OUT.fs"; cp "$WIN_DIR/impl/pnr/mirage2000.fs" "build/board/$OUT.fs"
    echo "Built: build/board/$OUT.fs (reports in $REP/)"
else
    echo "No bitstream: see $REP/gw_sh.log"; grep -E "ERROR|Error" $REP/gw_sh.log | head -20; exit 1
fi
