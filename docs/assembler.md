# cobble-asm — the Cobble assembler

`cobble-asm` turns a Cobble assembly source file into a `.cob` cartridge. The instruction set itself
is described in [cobble.md](cobble.md), section 1; this page covers the assembler's syntax.

```
cobble-asm game.asm -o game.cob [--title "My Game"] [--symbols game.sym]
```

| Option            | Meaning                                                              |
|-------------------|----------------------------------------------------------------------|
| `-o FILE`         | Cartridge to write (required)                                        |
| `--title TEXT`    | Cartridge title; overrides `.title`. Default: the input file's name  |
| `--symbols FILE`  | Also write every label and constant as `$VALUE name`, one per line   |

Errors are printed as `file:line: message`, and no cartridge is written if there are any.

The emulator can also open a `.asm` file directly (`cobble game.asm`): it assembles the file itself,
rebuilds when the file or anything it includes changes, and lists the same errors in a panel. See the
[README](../README.md#running).

The smallest complete program:

```
        .org 0
        .dw main            ; reset vector
        .dw main            ; vblank vector (unused: interrupts stay off)
main:   HALT
        BRA main
```

[carts/testpic/testpic.asm](../carts/testpic/testpic.asm) is a bigger example that uses tiles,
sprites, DMA, the controller and the vblank interrupt.

## Lines

Each line holds at most one statement, optionally preceded by a label:

```
label:  MNEMONIC operand, operand   ; comment
label:  .directive arguments
NAME = expression
```

* Comments start with `;` and run to the end of the line.
* Mnemonics, directives and register names are case-insensitive (`ld`, `LD`, `R0`, `sp`).
  Labels and constants are case-sensitive.
* Register names `r0`–`r7`, `w0`–`w3` and `SP` cannot be used as label names.

## Labels and constants

* `name:` defines a label with the current address. A label may stand alone on its line.
* `@name:` is a **local label**: it belongs to the closest normal label above it, so every routine
  can have its own `@loop` and `@done`. `@name` used in an operand means the local label of the
  current routine.
* `NAME = expression` (or `.equ NAME, expression`) defines a constant. Constants and labels can be
  used before they are defined; the assembler makes as many passes as needed.

Names start with a letter or `_` and may contain letters, digits, `_` and `.`.

## Numbers and expressions

| Form          | Example                  |
|---------------|--------------------------|
| Decimal       | `42`                     |
| Hexadecimal   | `$2A`, `0x2A`            |
| Binary        | `%00101010`              |
| Character     | `'A'`, `'\n'`            |

`_` may be used inside numbers as a separator: `%1010_0101`, `$FF_00`.

Operators, from highest to lowest precedence (all integer arithmetic):

| Operators              | Meaning                              |
|------------------------|--------------------------------------|
| `-x` `+x` `~x`         | negate, plus, bitwise not            |
| `*` `/` `%`            | multiply, divide, remainder          |
| `+` `-`                | add, subtract                        |
| `<<` `>>`              | shift                                |
| `&`                    | bitwise and                          |
| `^`                    | bitwise xor                          |
| `\|`                    | bitwise or                           |

Parentheses group as usual. `lo(x)` and `hi(x)` give the low and high byte of a 16-bit value.

Value ranges are checked: 8-bit operands accept −128…255 (negative values are stored as two's
complement), 16-bit operands −32768…65535, addresses 0…65535, pointer offsets 0…255.

## Instructions

Operands are written like this:

| Operand        | Syntax                         | Example            |
|----------------|--------------------------------|--------------------|
| Register       | `r0`–`r7`                      | `MOV r1, r2`       |
| Pair           | `w0`–`w3`                      | `INCW w1`          |
| Stack pointer  | `SP`                           | `MOVW SP, w3`      |
| Immediate      | `#expression`                  | `LD r0, #$10`      |
| Memory         | `[expression]`                 | `ST [$FF02], r0`   |
| Pointer        | `[wP]`, `[wP+]`, `[wP-]`, `[wP+expression]` | `LD r0, [w1+]`, `ST [w2+3], r4` |
| Branch/jump target | `expression` (usually a label) | `BNZ @loop`, `JMP main` |

The assembler picks the encoding from the operand types, so `LD` covers `LD r, #imm`,
`LD r, [address]` and `LD r, [pointer]`, and `ADD r0, r1` and `ADD r0, #1` are both `ADD`.
If no form fits, the error message lists the accepted ones.

Branches reach −128…127 bytes from the end of the branch instruction. For anything further, use
`JMP` (or the opposite branch over a `JMP`). The assembler also accepts the branch aliases `BEQ`
(`BZ`), `BNE` (`BNZ`), `BLO` (`BC`) and `BHS` (`BNC`).

## Directives

| Directive                    | Effect |
|------------------------------|--------|
| `.org address`               | Continue at `address` in the current section. Gaps in ROM are filled with `$FF` |
| `.rom` / `.ram`              | Switch section (see below). Each section keeps its own address |
| `.db value, ...` (`.byte`)   | Bytes; a string in double quotes adds its characters |
| `.dw value, ...` (`.word`)   | 16-bit little-endian words |
| `.ds count [, fill]`         | `count` bytes of `fill` (default 0). In `.ram`: reserve space, no fill allowed |
| `.align n`                   | Advance to a multiple of `n` (padding with 0 in ROM) |
| `.pix "pixels", ...`         | Tile pixels: one hex digit per pixel, `.` for 0, packed two per byte, left pixel in the high nibble. Each string must have an even length; 8 characters make one tile row |
| `.equ NAME, value`           | Same as `NAME = value` |
| `.title "text"`              | Cartridge title (up to 32 characters) |
| `.include "file"`            | Assemble another source file here (path relative to the current file) |
| `.incbin "file"`             | Insert a binary file's bytes (path relative to the current file) |

Strings understand the escapes `\n`, `\t`, `\r`, `\0`, `\\`, `\"` and `\'`.

### Sections

The ROM section (`.rom`, the default) starts at `$0000` and holds everything that is emitted:
code, data and graphics. It must fit in `$0000`–`$9FFF`; overlapping output (for example after an
`.org` that goes backwards) is an error.

The RAM section (`.ram`) starts at `$A000` and only reserves space, so it is the place to give
variables names:

```
        .ram
player_x:   .ds 1
score:      .ds 2
        .rom
```

Nothing can be emitted into `.ram`; the console clears work RAM at reset, so variables start at 0.

### Drawing tiles with `.pix`

```
heart:  .pix "........"
        .pix ".44..44."
        .pix "44444444"
        .pix "44444444"
        .pix ".444444."
        .pix "..4444.."
        .pix "...44..."
        .pix "........"
```

The digits are palette indexes (see the default palette in [cobble.md](cobble.md), section 3.5).
