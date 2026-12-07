# The Cobble — hardware reference

Version 1 of the Cobble specification. This document is the source of truth: the emulator in this
repository implements exactly what is written here, and where the two disagree the emulator has a bug.

The Cobble is a small 8-bit console:

| Part        | Summary                                                                 |
|-------------|-------------------------------------------------------------------------|
| Processor   | Cobble CPU: 8-bit, eight 8-bit registers, 16-bit addresses, 3.84 MHz     |
| Memory      | 40 KiB cartridge ROM, 8 KiB work RAM, 8 KiB tile RAM, 1 KiB tile map      |
| Video       | 192×128 pixels, 8×8 tiles, 64 sprites, 16 colours from a 4096-colour space |
| Frame rate  | 60 frames per second, 64,000 CPU cycles per frame                         |
| Controller  | One pad: d-pad plus A, B, Select, Start                                   |
| Cartridge   | One `.cob` file: 64-byte header followed by the ROM image                 |
| Sound       | One square-wave channel, mono, 48 kHz (section 4.6)                       |

Numbers written `$1234` are hexadecimal. All 16-bit values are stored little-endian (low byte at the
lower address) everywhere: in memory, on the stack, in instructions and in the cartridge header.

---

## 1. Processor

### 1.1 Registers

| Name        | Size   | Purpose                                                       |
|-------------|--------|---------------------------------------------------------------|
| `r0`–`r7`   | 8 bit  | General-purpose registers                                     |
| `w0`–`w3`   | 16 bit | Register pairs: `w0`=`r1:r0`, `w1`=`r3:r2`, `w2`=`r5:r4`, `w3`=`r7:r6` |
| `SP`        | 16 bit | Stack pointer                                                 |
| `PC`        | 16 bit | Program counter                                               |
| `F`         | 8 bit  | Flags                                                         |

A pair is not a separate register: `wN` is made of `r(2N+1)` (high byte) and `r(2N)` (low byte), so
writing `w1` changes `r2` and `r3` and vice versa. Pairs are what the CPU uses as memory pointers.

Flags register `F`:

| Bit | Name | Meaning                                                              |
|-----|------|----------------------------------------------------------------------|
| 0   | `C`  | Carry: carry out of an addition, *borrow* out of a subtraction, bit shifted out |
| 1   | `Z`  | Zero: the result was zero                                            |
| 2   | `N`  | Negative: bit 7 of the result                                        |
| 3   | `V`  | Overflow: the result does not fit as a signed (two's complement) value |
| 4–6 |      | Always 0                                                              |
| 7   | `I`  | Interrupt enable                                                      |

### 1.2 Reset

At power-on and reset: `r0`–`r7` = 0, `F` = 0 (interrupts disabled), `SP` = `$C000`, and `PC` is
loaded from the 16-bit **reset vector** at `$0000`. Work RAM, tile RAM, the tile map and the sprite
table are cleared to zero; the palette is set to the default palette (section 3.5); I/O registers
take the reset values listed in section 4.

### 1.3 The stack

The stack grows downward. A push decrements `SP` and then writes to `[SP]`; a pop reads `[SP]` and
then increments `SP`. With the reset value `SP = $C000` the first push writes `$BFFF`, the last byte
of work RAM.

`CALL` pushes the return address high byte first, then low byte, so the address sits little-endian in
memory. `RET` pops low then high.

### 1.4 Interrupts

The Cobble has one interrupt source: **vertical blank** (start of line 128, see section 3.2).

At the start of vertical blank the video chip sets the *vblank pending* bit (`IRQ` register, `$FF06`
bit 0). Between two instructions, if vblank pending is set and `I` = 1, the CPU takes the interrupt:

1. clears vblank pending;
2. pushes `PC` (high byte, then low byte), then pushes `F`;
3. clears `I`;
4. loads `PC` from the 16-bit **vblank vector** at `$0002`.

This takes 6 cycles. `RETI` pops `F` (restoring `I`) and then `PC`. If vblank pending is set while
`I` = 0, the request waits; it is taken as soon as `I` becomes 1, unless the program clears it by
writing 1 to `IRQ` bit 0 first.

`HALT` stops the CPU until the start of the next vertical blank, whether or not interrupts are enabled.
If `I` = 1 the interrupt is then taken first, and when the handler returns execution continues after
`HALT`. A game loop can therefore simply `HALT` once per frame.

### 1.5 Faults

Executing an opcode marked *reserved* in the table below **faults**: the CPU stops for good and only a
reset starts it again. (The emulator stops and reports the address and opcode.) Because unmapped memory
and unused ROM read as `$FF`, which is reserved, a program that runs off into nowhere faults quickly.

### 1.6 Timing

The CPU runs at 3,840,000 cycles per second. Every instruction costs

* **one cycle per byte the CPU reads or writes on the bus** — the instruction bytes themselves, data
  reads and writes, and stack pushes and pops — **plus**
* **one extra cycle when the instruction transfers control**: a taken branch, `JMP`, `CALL`, `RET`, `RETI`.

The cycle counts in the opcode table follow from this rule. Taking an interrupt costs 6 cycles.
A DMA transfer (section 4.4) stalls the CPU for 2 cycles per byte copied or 1 cycle per byte filled.

### 1.7 Instruction encoding

The first byte of every instruction is the opcode. Some opcodes carry a register number in their
low bits (`$40+r` means `$40` for `r0` up to `$47` for `r7`; `$48+p` means `$48` for `w0` up to `$4B`
for `w3`). Other instructions are followed by one of these operand bytes:

| Operand   | Layout                                                                        |
|-----------|-------------------------------------------------------------------------------|
| `regs`    | bits 7–4: first register number, bits 3–0: second register number             |
| `ptr`     | bits 7–4: data register `r`, bits 3–2: addressing mode, bits 1–0: pair `p`     |
| `imm8`    | one byte                                                                      |
| `imm16` / `a16` | two bytes, low byte first                                              |
| `rel8`    | signed byte (−128…127), added to the address of the *next* instruction        |

Pointer addressing modes (the `ptr` byte), used by `LD` and `ST`:

| Mode | Syntax          | Address used     | Afterwards              | Extra byte |
|------|-----------------|------------------|-------------------------|------------|
| 0    | `[wP]`          | `wP`             | —                       | no         |
| 1    | `[wP+]`         | `wP`             | `wP` = `wP` + 1          | no         |
| 2    | `[wP-]`         | `wP`             | `wP` = `wP` − 1          | no         |
| 3    | `[wP+off]`      | `wP` + `off`     | —                       | `off` (unsigned imm8) |

The address is taken from `wP` before the access, and in modes 1 and 2 `wP` is then set to that
address ± 1. So `LD r0, [w0+]` ends with `w0` pointing at the next byte and the loaded value is
overwritten; loading into a half of the pair being used as the pointer is only useful in modes 0 and 3.

In a `regs` byte, register fields must hold 0–7 for `r` registers and 0–3 for `w` pairs; in a
`ptr` byte, the `r` field must hold 0–7. Fields an instruction does not use (the low nibble of
`regs` in the immediate ALU forms, the upper six bits of a lone `p` byte) must be 0. Breaking either
rule faults (section 1.5), like a reserved opcode.

### 1.8 Flag effects

* Data movement (`LD`, `ST`, `MOV`, `LDW`, `MOVW`, `PUSH`, `POP`) **never changes flags**.
* `ADD`, `ADC`: `C` = carry out of bit 7; `V` = signed overflow; `Z`, `N` from the result.
* `SUB`, `SBC`, `CMP`, `NEG`: `C` = 1 if a borrow was needed (the unsigned first operand was smaller
  than the second, counting the incoming borrow for `SBC`); `V` = signed overflow; `Z`, `N` from the result.
  `NEG r` behaves as `0 − r`.
* `AND`, `OR`, `XOR`, `NOT`, `SWAP`: `Z`, `N` from the result; `C` and `V` unchanged.
* `TST`: `Z`, `N` from `rd` & the second operand, exactly as `AND` sets them; `C` and `V` unchanged, and
  the register is not written. `TST r0, #$04` followed by `BNZ` branches when bit 2 of `r0` is set.
* `INC`, `DEC`: `Z`, `N` from the result; `V` = 1 when the result is `$80` (INC) or `$7F` (DEC), else 0; `C` unchanged.
* `SHL`, `SHR`, `ASR`, `ROL`, `ROR`: `C` = the bit shifted out; `Z`, `N` from the result; `V` unchanged.
* `INCW`, `DECW`: `Z` = 1 if the 16-bit result is zero, else 0; other flags unchanged.
* `ADDW`: `C` = carry out of bit 15; `Z` = 1 if the 16-bit result is zero; `N`, `V` unchanged.
* `SEC`, `CLC`, `EI`, `DI`, `POPF`, `RETI` set flags as described in the table.

### 1.9 Opcode table

`r`, `rd`, `rs` are 8-bit registers `r0`–`r7`; `wP`, `wD`, `wS` are pairs `w0`–`w3`. "Len" is the
instruction length in bytes and "Cyc" the cost in cycles. Where an instruction has two lengths or
costs they are written `a / b`: branches not taken / taken, `LD` and `ST` without / with an offset.

<!--
These tables are checked by tests/test_spec_tables.cpp, which reads this file each time it runs and
compares every row with the emulator. To keep them checkable:
  - every table that lists opcodes has the columns Opcode, Syntax, Len and Cyc;
  - Opcode is `$XX`, `$XX+r` (8 opcodes), `$XX+p` (4 opcodes) or a range `$XX`–`$YY`;
  - Syntax starts with the mnemonic, or says *reserved* (and then Len and Cyc stay empty);
  - Len and Cyc are a number, or `a / b` when the instruction has two (see above).
Every opcode that is not listed must be reserved: the CPU has to fault on it.
-->

#### Control

| Opcode | Bytes after opcode | Syntax        | Len | Cyc | Operation |
|--------|--------------------|---------------|-----|-----|-----------|
| `$00`  |                    | `NOP`         | 1   | 1   | Nothing |
| `$01`  |                    | `HALT`        | 1   | 1   | Wait for the start of the next vertical blank (section 1.4) |
| `$02`  |                    | `RET`         | 1   | 4   | Pop `PC` |
| `$03`  |                    | `RETI`        | 1   | 5   | Pop `F`, pop `PC` |
| `$04`  |                    | `EI`          | 1   | 1   | `I` = 1 |
| `$05`  |                    | `DI`          | 1   | 1   | `I` = 0 |
| `$06`  |                    | `SEC`         | 1   | 1   | `C` = 1 |
| `$07`  |                    | `CLC`         | 1   | 1   | `C` = 0 |
| `$08`  | `a16`              | `JMP a16`     | 3   | 4   | `PC` = `a16` |
| `$09`  | `a16`              | `CALL a16`    | 3   | 6   | Push `PC`, `PC` = `a16` |
| `$0A`  | `p` (0–3)          | `JMP wP`      | 2   | 3   | `PC` = `wP` |
| `$0B`  | `p` (0–3)          | `CALL wP`     | 2   | 5   | Push `PC`, `PC` = `wP` |
| `$0C`  |                    | `PUSHF`       | 1   | 2   | Push `F` |
| `$0D`  |                    | `POPF`        | 1   | 2   | Pop `F` (bits 4–6 forced to 0) |
| `$0E`–`$0F` |               | *reserved*    |     |     | |

In `CALL`, the pushed `PC` is the address of the instruction after the `CALL`.

#### Branches

All are 2 bytes (`opcode rel8`) and take 2 cycles when not taken and 3 when taken (`BRA` is always
taken). The "after `CMP a, b`" column says what the condition means after comparing `a` with `b`.

| Opcode | Syntax     | Len | Cyc   | Taken when             | After `CMP a, b`          |
|--------|------------|-----|-------|------------------------|---------------------------|
| `$10`  | `BRA rel`  | 2   | 3     | always                 |                           |
| `$11`  | `BZ rel`   | 2   | 2 / 3 | `Z` = 1                | `a` = `b`                 |
| `$12`  | `BNZ rel`  | 2   | 2 / 3 | `Z` = 0                | `a` ≠ `b`                 |
| `$13`  | `BC rel`   | 2   | 2 / 3 | `C` = 1                | `a` < `b` (unsigned)      |
| `$14`  | `BNC rel`  | 2   | 2 / 3 | `C` = 0                | `a` ≥ `b` (unsigned)      |
| `$15`  | `BN rel`   | 2   | 2 / 3 | `N` = 1                |                           |
| `$16`  | `BNN rel`  | 2   | 2 / 3 | `N` = 0                |                           |
| `$17`  | `BV rel`   | 2   | 2 / 3 | `V` = 1                |                           |
| `$18`  | `BNV rel`  | 2   | 2 / 3 | `V` = 0                |                           |
| `$19`  | `BLT rel`  | 2   | 2 / 3 | `N` ≠ `V`              | `a` < `b` (signed)        |
| `$1A`  | `BGE rel`  | 2   | 2 / 3 | `N` = `V`              | `a` ≥ `b` (signed)        |
| `$1B`  | `BGT rel`  | 2   | 2 / 3 | `Z` = 0 and `N` = `V`  | `a` > `b` (signed)        |
| `$1C`  | `BLE rel`  | 2   | 2 / 3 | `Z` = 1 or `N` ≠ `V`   | `a` ≤ `b` (signed)        |
| `$1D`  | `BHI rel`  | 2   | 2 / 3 | `C` = 0 and `Z` = 0    | `a` > `b` (unsigned)      |
| `$1E`  | `BLS rel`  | 2   | 2 / 3 | `C` = 1 or `Z` = 1     | `a` ≤ `b` (unsigned)      |
| `$1F`  |            |     |       | *reserved*             |                           |

The assembler also accepts `BEQ` (= `BZ`), `BNE` (= `BNZ`), `BLO` (= `BC`) and `BHS` (= `BNC`).

#### Arithmetic and logic

| Opcode | Bytes after opcode | Syntax            | Len | Cyc | Operation |
|--------|--------------------|-------------------|-----|-----|-----------|
| `$20`  | `regs` (rd, rs)    | `ADD rd, rs`      | 2   | 2   | `rd` = `rd` + `rs` |
| `$21`  | `regs` (rd, rs)    | `ADC rd, rs`      | 2   | 2   | `rd` = `rd` + `rs` + `C` |
| `$22`  | `regs` (rd, rs)    | `SUB rd, rs`      | 2   | 2   | `rd` = `rd` − `rs` |
| `$23`  | `regs` (rd, rs)    | `SBC rd, rs`      | 2   | 2   | `rd` = `rd` − `rs` − `C` |
| `$24`  | `regs` (rd, rs)    | `AND rd, rs`      | 2   | 2   | `rd` = `rd` & `rs` |
| `$25`  | `regs` (rd, rs)    | `OR rd, rs`       | 2   | 2   | `rd` = `rd` \| `rs` |
| `$26`  | `regs` (rd, rs)    | `XOR rd, rs`      | 2   | 2   | `rd` = `rd` ^ `rs` |
| `$27`  | `regs` (rd, rs)    | `CMP rd, rs`      | 2   | 2   | Flags of `rd` − `rs`; `rd` unchanged |
| `$28`  | `regs` (rd, 0), `imm8` | `ADD rd, #imm8`   | 3   | 3   | `rd` = `rd` + `imm8` |
| `$29`  | `regs` (rd, 0), `imm8` | `ADC rd, #imm8`   | 3   | 3   | `rd` = `rd` + `imm8` + `C` |
| `$2A`  | `regs` (rd, 0), `imm8` | `SUB rd, #imm8`   | 3   | 3   | `rd` = `rd` − `imm8` |
| `$2B`  | `regs` (rd, 0), `imm8` | `SBC rd, #imm8`   | 3   | 3   | `rd` = `rd` − `imm8` − `C` |
| `$2C`  | `regs` (rd, 0), `imm8` | `AND rd, #imm8`   | 3   | 3   | `rd` = `rd` & `imm8` |
| `$2D`  | `regs` (rd, 0), `imm8` | `OR rd, #imm8`    | 3   | 3   | `rd` = `rd` \| `imm8` |
| `$2E`  | `regs` (rd, 0), `imm8` | `XOR rd, #imm8`   | 3   | 3   | `rd` = `rd` ^ `imm8` |
| `$2F`  | `regs` (rd, 0), `imm8` | `CMP rd, #imm8`   | 3   | 3   | Flags of `rd` − `imm8`; `rd` unchanged |
| `$68+r` |                   | `INC r`           | 1   | 1   | `r` = `r` + 1 |
| `$70+r` |                   | `DEC r`           | 1   | 1   | `r` = `r` − 1 |
| `$88+r` |                   | `SHL r`           | 1   | 1   | Shift left; bit 0 = 0 |
| `$90+r` |                   | `SHR r`           | 1   | 1   | Shift right; bit 7 = 0 |
| `$98+r` |                   | `ASR r`           | 1   | 1   | Shift right; bit 7 keeps its value |
| `$A0+r` |                   | `ROL r`           | 1   | 1   | Rotate left through carry: bit 0 = old `C` |
| `$A8+r` |                   | `ROR r`           | 1   | 1   | Rotate right through carry: bit 7 = old `C` |
| `$B0+r` |                   | `NOT r`           | 1   | 1   | `r` = ~`r` |
| `$B8+r` |                   | `NEG r`           | 1   | 1   | `r` = 0 − `r` |
| `$C0+r` |                   | `SWAP r`          | 1   | 1   | Exchange the high and low nibbles of `r` |
| `$C8`  | `regs` (rd, rs)    | `TST rd, rs`      | 2   | 2   | Flags of `rd` & `rs` as `AND` sets them; `rd` unchanged |
| `$C9`  | `regs` (rd, 0), `imm8` | `TST rd, #imm8`   | 3   | 3   | Flags of `rd` & `imm8` as `AND` sets them; `rd` unchanged |

#### Data movement

| Opcode | Bytes after opcode | Syntax              | Len | Cyc | Operation |
|--------|--------------------|---------------------|-----|-----|-----------|
| `$30`  | `regs` (rd, rs)    | `MOV rd, rs`        | 2   | 2   | `rd` = `rs` |
| `$31`  | `ptr` [, `off`]    | `LD r, [wP]` `[wP+]` `[wP-]` `[wP+off]` | 2 / 3 | 3 / 4 | `r` = memory (section 1.7) |
| `$32`  | `ptr` [, `off`]    | `ST [wP]` `[wP+]` `[wP-]` `[wP+off]`, r | 2 / 3 | 3 / 4 | memory = `r` |
| `$33`  | `regs` (rs, p)     | `ADDW wP, rs`       | 2   | 2   | `wP` = `wP` + `rs` (`rs` unsigned) |
| `$34`  | `p`, `imm16`       | `ADDW wP, #imm16`   | 4   | 4   | `wP` = `wP` + `imm16` |
| `$35`  | `regs` (d, s)      | `MOVW wD, wS`       | 2   | 2   | `wD` = `wS` |
| `$36`  | `p`                | `MOVW SP, wP`       | 2   | 2   | `SP` = `wP` |
| `$37`  | `p`                | `MOVW wP, SP`       | 2   | 2   | `wP` = `SP` |
| `$38`  | `imm16`            | `LDW SP, #imm16`    | 3   | 3   | `SP` = `imm16` |
| `$39`–`$3F` |               | *reserved*          |     |     | |
| `$40+r` | `imm8`            | `LD r, #imm8`       | 2   | 2   | `r` = `imm8` |
| `$48+p` | `imm16`           | `LDW wP, #imm16`    | 3   | 3   | `wP` = `imm16` |
| `$4C+p` |                   | `INCW wP`           | 1   | 1   | `wP` = `wP` + 1 |
| `$50+p` |                   | `DECW wP`           | 1   | 1   | `wP` = `wP` − 1 |
| `$54`–`$57` |               | *reserved*          |     |     | |
| `$58+r` | `a16`             | `LD r, [a16]`       | 3   | 4   | `r` = memory[`a16`] |
| `$60+r` | `a16`             | `ST [a16], r`       | 3   | 4   | memory[`a16`] = `r` |
| `$78+r` |                   | `PUSH r`            | 1   | 2   | Push `r` |
| `$80+r` |                   | `POP r`             | 1   | 2   | Pop into `r` |
| `$CA`–`$FF` |              | *reserved*          |     |     | |

Opcodes not listed above (`$CA`–`$FF`) are reserved.

#### Opcode map at a glance

```
      x0    x1    x2    x3    x4    x5    x6    x7    x8    x9    xA    xB    xC    xD    xE    xF
0x   NOP   HALT  RET   RETI  EI    DI    SEC   CLC   JMP   CALL  JMP w CALLw PUSHF POPF  -     -
1x   BRA   BZ    BNZ   BC    BNC   BN    BNN   BV    BNV   BLT   BGE   BGT   BLE   BHI   BLS   -
2x   ADD   ADC   SUB   SBC   AND   OR    XOR   CMP   ADD#  ADC#  SUB#  SBC#  AND#  OR#   XOR#  CMP#
3x   MOV   LD()  ST()  ADDW  ADDW# MOVW  SP=w  w=SP  LDW SP -    -     -     -     -     -     -
4x   LD r0…r7,#imm8                          LDW w0…w3,#imm16       INCW w0…w3
5x   DECW w0…w3              -     -     -     -     LD r0…r7,[a16]
6x   ST [a16],r0…r7                          INC r0…r7
7x   DEC r0…r7                               PUSH r0…r7
8x   POP r0…r7                               SHL r0…r7
9x   SHR r0…r7                               ASR r0…r7
Ax   ROL r0…r7                               ROR r0…r7
Bx   NOT r0…r7                               NEG r0…r7
Cx   SWAP r0…r7                              TST   TST#  -
Dx-Fx  reserved
```

---

## 2. Memory map

| Address         | Size     | Contents                                                     |
|-----------------|----------|--------------------------------------------------------------|
| `$0000`–`$9FFF` | 40 KiB   | Cartridge ROM. `$0000` reset vector, `$0002` vblank vector   |
| `$A000`–`$BFFF` | 8 KiB    | Work RAM (the stack starts at the top)                       |
| `$C000`–`$DFFF` | 8 KiB    | Tile RAM: 256 tiles × 32 bytes (section 3.3)                 |
| `$E000`–`$E3FF` | 1 KiB    | Tile map: 32 × 32 tile numbers (section 3.4)                 |
| `$E400`–`$E4FF` | 256 B    | Sprite table: 64 sprites × 4 bytes (section 3.6)             |
| `$E500`–`$E51F` | 32 B     | Palette: 16 colours × 2 bytes (section 3.5)                  |
| `$E520`–`$FEFF` |          | Unmapped                                                     |
| `$FF00`–`$FFFF` | 256 B    | I/O registers (section 4)                                    |

* ROM bytes beyond the end of the cartridge's ROM image read as `$FF`. Writes to ROM are ignored.
* Unmapped addresses and unused I/O registers read as `$FF`; writes to them are ignored.
* Video memory (`$C000`–`$E51F`) can be read and written at any time, at full speed.

---

## 3. Video

### 3.1 Overview

The screen is 192 pixels wide and 128 high. Each pixel is one of 16 palette entries. A picture is
made of two layers: a scrolling **background** built from a 32×32 map of 8×8 tiles (256×256 pixels,
of which the screen shows a 24×16-tile window), and up to 64 **sprites**, each a single 8×8 tile that
can be placed anywhere.

### 3.2 Timing

A frame is 160 lines of 400 CPU cycles each: 64,000 cycles, 60 frames per second.

* Lines 0–127 are visible. At the **start** of each visible line the video chip composes that whole
  line from the current video memory and registers. Changing scroll registers, palette or tiles
  between lines therefore affects only the lines below (raster effects are allowed).
* Lines 128–159 are **vertical blank**. At the start of line 128 the frame is complete; the chip
  sets vblank pending (section 1.4), wakes a halted CPU and increments `FRAME`.

The current line number can be read from `LINE` (`$FF04`).

### 3.3 Tiles

Tile RAM holds 256 tiles, numbered 0–255; tile `n` is at `$C000 + 32·n`. A tile is 8 rows of 4
bytes, top row first. Each byte holds two pixels: the **high nibble is the left pixel**, the low
nibble the right one. Each pixel value is a palette index 0–15.

```
byte 0: pixels (0,0) (1,0)    byte 1: (2,0) (3,0)    byte 2: (4,0) (5,0)    byte 3: (6,0) (7,0)
byte 4: pixels (0,1) (1,1)    ...
```

Background tiles and sprites use the same tile RAM.

### 3.4 Background

The tile map at `$E000` is 32 columns × 32 rows of tile numbers, one byte each, row by row:
the tile at column `cx`, row `cy` is at `$E000 + 32·cy + cx`.

Screen pixel (`x`, `y`) shows background map pixel ((`x` + `SCX`) mod 256, (`y` + `SCY`) mod 256),
so the map wraps around in both directions. Background pixels are opaque: colour index 0 is drawn as
palette entry 0 like any other colour (it does, however, let sprites marked *behind* show through).

If the background is disabled (`VCTRL` bit 0 = 0), every background pixel is colour index 0.

### 3.5 Palette

The palette at `$E500` holds 16 colours of 2 bytes each, colour `i` at `$E500 + 2·i`, as a 16-bit
little-endian value `$0RGB` with 4 bits per channel:

```
byte 0 (low):  GGGG BBBB
byte 1 (high): 0000 RRRR      (upper 4 bits ignored, read back as 0)
```

A 4-bit channel value `v` is displayed at intensity `v·17` out of 255. Reset sets this default palette:

| # | `$0RGB` | Colour      | # | `$0RGB` | Colour      |
|---|---------|-------------|---|---------|-------------|
| 0 | `$000`  | black       | 8 | `$274`  | dark green  |
| 1 | `$FFF`  | white       | 9 | `$3BE`  | sky blue    |
| 2 | `$888`  | grey        | 10 | `$25A` | blue        |
| 3 | `$444`  | dark grey   | 11 | `$124` | navy        |
| 4 | `$C33`  | red         | 12 | `$A5C` | violet      |
| 5 | `$F94`  | orange      | 13 | `$F9B` | pink        |
| 6 | `$FE5`  | yellow      | 14 | `$A63` | brown       |
| 7 | `$7C3`  | light green | 15 | `$FCA` | peach       |

### 3.6 Sprites

The sprite table at `$E400` holds 64 entries of 4 bytes; sprite `n` is at `$E400 + 4·n`:

| Byte | Name   | Meaning                                                             |
|------|--------|---------------------------------------------------------------------|
| 0    | `Y`    | Vertical position + 8: the sprite's top row is on screen line `Y` − 8 |
| 1    | `X`    | Horizontal position + 8: its left column is screen column `X` − 8   |
| 2    | `TILE` | Tile number 0–255                                                   |
| 3    | `ATTR` | bit 0: flip horizontally; bit 1: flip vertically; bit 2: behind background; bits 3–7: reserved, write 0 |

The +8 offset lets sprites slide in partly from the left and top edges. A sprite with `Y` = 0 or
`X` = 0 is completely off-screen, so zeroing the table hides every sprite. Positions do not wrap:
a sprite with `X` = 196 shows its left four columns at screen columns 188–191, and one with
`X` ≥ 200 (or `Y` ≥ 136) is entirely past the right (or bottom) edge.

Sprite pixels with colour index 0 are transparent. A sprite with the *behind* bit set is drawn only
where the background pixel has colour index 0. Where sprites overlap, the one with the lower number
is drawn on top. There is no limit on sprites per line.

If sprites are disabled (`VCTRL` bit 1 = 0), none are drawn.

---

## 4. I/O registers

| Address | Name     | Access | Reset   | Function                                             |
|---------|----------|--------|---------|------------------------------------------------------|
| `$FF00` | `PAD`    | R      | —       | Controller state (section 5)                         |
| `$FF02` | `SCX`    | R/W    | `$00`   | Background scroll X                                  |
| `$FF03` | `SCY`    | R/W    | `$00`   | Background scroll Y                                  |
| `$FF04` | `LINE`   | R      | `$00`   | Current video line, 0–159                            |
| `$FF05` | `VCTRL`  | R/W    | `$03`   | bit 0: background on; bit 1: sprites on              |
| `$FF06` | `IRQ`    | R/W    | `$00`   | bit 0: vblank pending. Write 1 to bit 0 to clear it  |
| `$FF08` | `RAND`   | R/W    | —       | Random numbers (section 4.2)                         |
| `$FF09` | `FRAME`  | R      | `$00`   | Frame counter, +1 at every vblank start, wraps       |
| `$FF10` | `DMASRC` | R/W    | `$0000` | DMA source address, low byte (`$FF11`: high byte)    |
| `$FF12` | `DMADST` | R/W    | `$0000` | DMA destination address, low (`$FF13`: high)         |
| `$FF14` | `DMALEN` | R/W    | `$0000` | DMA length in bytes, low (`$FF15`: high)             |
| `$FF16` | `DMACTL` | W      | —       | Start a DMA transfer (section 4.4); reads `$00`      |
| `$FF20` | `DEBUG`  | W      | —       | Development output (section 4.5); reads `$00`        |
| `$FF40` | `SNDFREQ`| R/W    | `$0000` | Sound pitch in Hz, low byte (`$FF41`: high byte)     |
| `$FF42` | `SNDVOL` | R/W    | `$00`   | Sound volume, bits 0–3 (0 = silent, 15 = loudest)    |
| `$FF43` | `SNDLEN` | R/W    | `$00`   | Sound length: frames left to play (section 4.6)      |
| `$FF44` | `SNDDECAY`| R/W   | `$00`   | Sound fade-out: frames per volume step (0 = none)    |
| `$FF45`–`$FF7F` | |        |         | Reserved for more sound                              |

All other addresses in `$FF00`–`$FFFF` are unused (read `$FF`, writes ignored). Writes to read-only
registers are ignored. `VCTRL` bits 2–7 and `IRQ` bits 1–7 read as 0.

### 4.1 Video registers

`SCX`, `SCY` and `VCTRL` are described in section 3. `LINE` returns the line currently being
produced (0–127 visible, 128–159 vertical blank).

### 4.2 Random numbers

`RAND` is backed by a 16-bit Galois shift register `s`, set to `$ACE1` at reset. Reading `RAND`
first advances it — `s` = (`s` >> 1) XOR (`$B400` if the old bit 0 was 1, else 0) — and then returns
the low byte of `s`. Writing a value `v` sets `s` = `s` XOR (`v` · 257); if that leaves `s` = 0 it
becomes `$ACE1`. Games can stir in player timing by writing `FRAME` or `PAD` values to it.

### 4.3 Frame counter

`FRAME` increments at the start of every vertical blank, wrapping from 255 to 0.

### 4.4 DMA

The DMA unit moves blocks of memory faster than a CPU loop. Set `DMASRC`, `DMADST` and `DMALEN`,
then write to `DMACTL`:

| Value written | Operation |
|---------------|-----------|
| `$01`         | **Copy**: for `i` = 0 … `DMALEN`−1, memory[`DMADST`+`i`] = memory[`DMASRC`+`i`] (ascending; addresses wrap at `$FFFF`). 2 cycles per byte. |
| `$02`         | **Fill**: for `i` = 0 … `DMALEN`−1, memory[`DMADST`+`i`] = low byte of `DMASRC`. 1 cycle per byte. |
| others        | Nothing |

The transfer happens completely during the write to `DMACTL`; the CPU is stalled for its duration
and the video timing advances accordingly. It goes through the normal memory map, so writes to ROM
are ignored and I/O registers can be read and written (avoid that). The DMA registers keep their
values afterwards. A length of 0 does nothing.

### 4.5 Development output

Each byte written to `DEBUG` is sent to the developer: the emulator shows it in its debug console as
a character (byte `$0A` starts a new line). Real hardware would ignore it, so release builds of
games should not depend on it.

### 4.6 Sound

The console has one sound channel that plays a square wave. Four registers control it:

| Register   | Meaning |
|------------|---------|
| `SNDFREQ`  | The pitch in Hz, as a 16-bit number (440 is `$01B8`, concert A). Useful values are 20–20000; a pitch of 0 is silent. |
| `SNDVOL`   | The volume in bits 0–3, from 0 (silent) to 15. Bits 4–7 are ignored and read as 0. |
| `SNDLEN`   | How many frames the tone still has to play. |
| `SNDDECAY` | How quickly the volume falls while the tone plays: the number of frames between steps of 1 down in `SNDVOL`. 0 (the reset value) keeps the volume constant. |

The channel sounds while `SNDLEN` is not 0, and `SNDLEN` goes down by 1 at the start of every vertical
blank until it reaches 0 (so the longest tone is 255 frames, a little over 4 seconds). To play a note,
set `SNDFREQ` and `SNDVOL`, then write the number of frames to `SNDLEN`; writing 0 to `SNDLEN` stops the
sound at once. Writing `SNDLEN` while a tone is still playing makes it last for the new number of
frames, without a break in the wave. `SNDFREQ` and `SNDVOL` take effect immediately, so changing them
from frame to frame makes slides and tunes.

The fade-out works on `SNDVOL` itself. At each vertical blank while `SNDLEN` is not 0 and `SNDDECAY`
is *d* > 0, a counter goes up by 1, and when it reaches *d* it is cleared and `SNDVOL` goes down by 1
(it stops at 0, which is silent, whatever `SNDLEN` still says). So `SNDVOL` reads as the current
volume, not the one that was set. Writing `SNDVOL` or `SNDDECAY` clears the counter, so each starts
a fresh first step. For a plucked note set the pitch, `SNDVOL` to 12, `SNDDECAY` to 2 and `SNDLEN` to
24: the volume then falls by one step every two frames and the note has died away when the length ends.
With `SNDDECAY` 1 and `SNDLEN` equal to `SNDVOL` *v*, the tone plays at volume *v*, *v*−1, … 1 in
successive frames.

The output has one sample for every 80 CPU cycles (48,000 a second, 800 a frame), mono, signed 16
bit. The wave is `+1024·SNDVOL` while high and `−1024·SNDVOL` while low, and 0 when the channel is
silent. It starts low at the beginning of a tone that begins from silence. Pitches above 24,000 Hz
cannot be reproduced at this sample rate and sound lower than written. The emulator plays the output
through the computer's speakers.

Reset sets all four registers to 0.

---

## 5. Controller

One controller with a d-pad and four buttons: **A**, **B**, **Select** and **Start**.
`PAD` (`$FF00`) returns its state, 1 = pressed:

| Bit | 0  | 1    | 2    | 3     | 4 | 5 | 6      | 7     |
|-----|----|------|------|-------|---|---|--------|-------|
|     | Up | Down | Left | Right | A | B | Select | Start |

The value is live: reading it twice may give different results if a button changes in between.
Opposite directions can be pressed at the same time; games should cope.

Emulator keyboard mapping: arrow keys = d-pad, **Z** = A, **X** = B, **Right Shift** = Select,
**Enter** = Start. A connected game controller also works (south/east face buttons = A/B,
Back = Select, Start = Start).

---

## 6. Cartridge file format (`.cob`)

A cartridge is a single file: a 64-byte header followed by the ROM image.

| Offset | Size | Field       | Contents                                                       |
|--------|------|-------------|----------------------------------------------------------------|
| 0      | 4    | magic       | ASCII `COBL` (`$43 $4F $42 $4C`)                               |
| 4      | 1    | version     | Format version, `1`                                            |
| 5      | 1    | flags       | Reserved, must be `0`                                          |
| 6      | 2    | rom_size    | Size of the ROM image in bytes, 4–40960                        |
| 8      | 2    | checksum    | Sum of all ROM image bytes, modulo 65536                       |
| 10     | 6    | reserved    | Must be `0`                                                    |
| 16     | 32   | title       | Game title, ASCII, padded with `$00` bytes                     |
| 48     | 16   | reserved    | Must be `0`                                                    |
| 64     | rom_size | rom     | ROM image                                                      |

The ROM image is mapped at `$0000`: byte `k` of the image appears at address `k`. It must be at
least 4 bytes long, since it begins with the reset vector (`$0000`) and the vblank vector (`$0002`).
A game that never enables interrupts may point the vblank vector anywhere.

A loader **rejects** a file whose magic or version is wrong, whose `rom_size` is out of range, or that
is shorter than 64 + `rom_size` bytes. It **warns** (but still runs the game) when the checksum does
not match, when flags or reserved bytes are not zero, or when there are extra bytes after the ROM image.

File names should end in `.cob`.
