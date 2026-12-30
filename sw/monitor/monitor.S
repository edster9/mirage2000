/* ============================================================================
 * Mirage 2000 — the board monitor (sw/monitor/monitor.S)
 * ============================================================================
 * A boot ROM for a board that doesn't work yet: it needs the CPU, the ROM port and the
 * serial port, nothing else. Every variable lives in a register: no RAM, no stack.
 * Hexadecimal, 8 digits each, no spaces needed (they're skipped); one answer line each:
 *   r ADDR              read a word                 -> DATA
 *   w ADDR DATA         write a word                -> ok
 *   b ADDR DATA         write a byte                -> ok
 *   d ADDR COUNT        read COUNT words            -> DATA DATA ...
 *   m ADDR COUNT SEED   write COUNT random words, read them back
 *                                                   -> BAD-COUNT FIRST-BAD-ADDR GOT EXPECTED
 *   v ADDR COUNT SEED   only read them back (what an earlier m wrote)
 *   s                   -> misa mstatus mhartid
 *   g ADDR              call it (it returns with ret; a0 is printed)
 * A trap (a bad address, a bad instruction) prints ! CAUSE PC VALUE and goes on.
 * ============================================================================ */
    .option norelax
    .section .text.start
    .globl _start
#define UART s0
_start:
    li      UART, 0xEF010000
    la      t0, trap
    csrw    mtvec, t0
    la      s1, hello
1:  lbu     a0, 0(s1)
    beqz    a0, prompt
    jal     t6, putc
    addi    s1, s1, 1
    j       1b

prompt:
    li      a0, 13
    jal     t6, putc
    li      a0, 10
    jal     t6, putc
    li      a0, '>'
    jal     t6, putc
next:
    jal     t6, getc
    li      t0, 'r'
    beq     a0, t0, c_read
    li      t0, 'w'
    beq     a0, t0, c_write
    li      t0, 'b'
    beq     a0, t0, c_byte
    li      t0, 'd'
    beq     a0, t0, c_dump
    li      t0, 'm'
    beq     a0, t0, c_mem
    li      t0, 'v'
    beq     a0, t0, c_verify
    li      t0, 's'
    beq     a0, t0, c_status
    li      t0, 'g'
    beq     a0, t0, c_go
    j       next

c_read:
    jal     t5, gethex
    lw      a2, 0(a1)
    jal     t5, puthex
    j       prompt
c_write:
    jal     t5, gethex
    mv      s2, a1
    jal     t5, gethex
    sw      a1, 0(s2)
    fence
    j       okay
c_byte:
    jal     t5, gethex
    mv      s2, a1
    jal     t5, gethex
    sb      a1, 0(s2)
    fence
okay:
    li      a0, 'o'
    jal     t6, putc
    li      a0, 'k'
    jal     t6, putc
    j       prompt
c_dump:
    jal     t5, gethex
    mv      s2, a1
    jal     t5, gethex
    mv      s3, a1
1:  beqz    s3, prompt
    lw      a2, 0(s2)
    jal     t5, puthex
    addi    s2, s2, 4
    addi    s3, s3, -1
    j       1b
c_status:
    csrr    a2, misa
    jal     t5, puthex
    csrr    a2, mstatus
    jal     t5, puthex
    csrr    a2, mhartid
    jal     t5, puthex
    j       prompt
c_go:
    jal     t5, gethex
    fence.i
    jalr    ra, 0(a1)
    li      UART, 0xEF010000
    mv      a2, a0
    jal     t5, puthex
    j       prompt

/* s2 address, s3 count, s4 seed; s5..s8 the walk; s9 bad, s10 first bad address, s11 got, a5 expected */
c_mem:
    li      s8, 1
    j       1f
c_verify:
    li      s8, 0
1:  jal     t5, gethex
    mv      s2, a1
    jal     t5, gethex
    mv      s3, a1
    jal     t5, gethex
    mv      s4, a1
    beqz    s8, 3f
    mv      s5, s2
    mv      s6, s3
    mv      a4, s4
2:  beqz    s6, 3f
    sw      a4, 0(s5)
    jal     t6, xorshift
    addi    s5, s5, 4
    addi    s6, s6, -1
    j       2b
3:  fence
    mv      s5, s2
    mv      s6, s3
    mv      a4, s4
    li      s9, 0
    li      s10, 0
    li      s11, 0
    li      a5, 0
4:  beqz    s6, 6f
    lw      a3, 0(s5)
    beq     a3, a4, 5f
    bnez    s9, 7f
    mv      s10, s5
    mv      s11, a3
    mv      a5, a4
7:  addi    s9, s9, 1
5:  jal     t6, xorshift
    addi    s5, s5, 4
    addi    s6, s6, -1
    j       4b
6:  mv      a2, s9
    jal     t5, puthex
    mv      a2, s10
    jal     t5, puthex
    mv      a2, s11
    jal     t5, puthex
    mv      a2, a5
    jal     t5, puthex
    j       prompt

/* a4 = the next random word (t0) */
xorshift:
    slli    t0, a4, 13
    xor     a4, a4, t0
    srli    t0, a4, 17
    xor     a4, a4, t0
    slli    t0, a4, 5
    xor     a4, a4, t0
    jr      t6

/* a0 = a byte from the serial port */
getc:
    lw      a0, 0(UART)
    bltz    a0, getc                /* bit 31: nothing there */
    andi    a0, a0, 0xFF
    jr      t6

/* send a0 (t0) */
putc:
    lw      t0, 4(UART)
    andi    t0, t0, 2
    beqz    t0, putc
    sw      a0, 0(UART)
    jr      t6

/* a1 = 8 hexadecimal digits; anything else is skipped (a0, t0, t1, t6) */
gethex:
    li      a1, 0
    li      t1, 8
1:  jal     t6, getc
    li      t0, '0'
    blt     a0, t0, 1b
    addi    a0, a0, -'0'
    li      t0, 10
    blt     a0, t0, 2f
    ori     a0, a0, 0x20            /* A..F and a..f: 0x31..0x36 after - '0' */
    addi    a0, a0, -0x31
    bltz    a0, 1b
    li      t0, 6
    bge     a0, t0, 1b
    addi    a0, a0, 10
2:  slli    a1, a1, 4
    or      a1, a1, a0
    addi    t1, t1, -1
    bnez    t1, 1b
    jr      t5

/* print a2, 8 hexadecimal digits and a space (a0, t0, t1, t6) */
puthex:
    li      t1, 28
1:  srl     a0, a2, t1
    andi    a0, a0, 15
    addi    a0, a0, '0'
    li      t0, '9'
    ble     a0, t0, 2f
    addi    a0, a0, 7
2:  jal     t6, putc
    addi    t1, t1, -4
    bgez    t1, 1b
    li      a0, ' '
    jal     t6, putc
    jr      t5

    .align  2
trap:
    li      UART, 0xEF010000
    li      a0, '!'
    jal     t6, putc
    csrr    a2, mcause
    jal     t5, puthex
    csrr    a2, mepc
    jal     t5, puthex
    csrr    a2, mtval
    jal     t5, puthex
    la      t0, prompt              /* go on from the prompt, in machine mode */
    csrw    mepc, t0
    li      t0, 0x1800
    csrs    mstatus, t0
    mret

hello:
    .asciz  "\r\nMirage 2000 board monitor"
