// ============================================================================
// Mirage 2000 — RISC-V disassembler (sim/common/rv32_disasm.h)
// ============================================================================
// Machine code -> readable assembly, for the debugger: "addi a0, a0, 4",
// "beqz a5, 0x8000007a". With the usual pseudo-instructions (li, mv, j, ret,
// beqz ...) where they apply, like objdump. A compressed instruction is shown as
// the 32-bit instruction it stands for (with a "c." in front of it).
// ============================================================================
#pragma once

#include <cstdint>
#include <string>

// `bits` holds the instruction (its low 16 bits only, for a compressed one);
// `pc` is its address (for branch and jump targets). Sets `len` to 2 or 4.
std::string DisassembleRv32(uint32_t bits, uint32_t pc, int* len);
