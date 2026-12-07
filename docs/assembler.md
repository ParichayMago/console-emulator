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
| `.incpng "file"`             | Insert the tiles of a PNG picture, 32 bytes per 8x8 tile (see below) |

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

### Drawing tiles in an image editor

`.incpng "file.png"` inserts the tile graphics of a PNG picture, so tiles can be drawn in any image
editor instead of typed as digits. The picture is cut into 8x8 tiles, left to right and then top to
bottom, and each tile becomes the same 32 bytes that eight `.pix` rows would give; a picture of
8 x 8 tiles (64 x 64 pixels) is 64 tiles, numbered from 0 in that order. The width and height
must be multiples of 8.

Every pixel has to be exactly one of the console's 16 default colours (the table below is the palette
of [cobble.md](cobble.md) section 3.5 as the 8-bit colours an editor shows), or fully transparent,
which counts as colour 0. In a sprite colour 0 is see-through, so a transparent background is the
natural way to draw one. The colours are matched exactly: anti-aliasing, brush softness, gradients
and half-transparent pixels are errors, so switch them off in the editor (a "pencil" tool and no
smoothing; indexed-colour mode with the table's palette is easiest).

| Colour | Name | In your editor |
|----|------------|----------|
|  0 | black | `#000000` |
|  1 | white | `#FFFFFF` |
|  2 | grey | `#888888` |
|  3 | dark grey | `#444444` |
|  4 | red | `#CC3333` |
|  5 | orange | `#FF9944` |
|  6 | yellow | `#FFEE55` |
|  7 | light green | `#77CC33` |
|  8 | dark green | `#227744` |
|  9 | sky blue | `#33BBEE` |
| 10 | blue | `#2255AA` |
| 11 | navy | `#112244` |
| 12 | violet | `#AA55CC` |
| 13 | pink | `#FF99BB` |
| 14 | brown | `#AA6633` |
| 15 | peach | `#FFCCAA` |

The assembler reports the first pixel that is not in the list, counting from 0 at the top left of the
picture, with its tile number, the colour it found and the closest palette colour, and says how
many other pixels are wrong as well:

```
game.asm:212: art/tiles.png: pixel (13, 7) in tile 1 is #123456, which is not one of the console's
16 colours; the closest is #112244 (colour 11) (and 2 more pixels are wrong too)
```

To start from the art of an existing cartridge, open it in the emulator and use **File > Save tiles as
PNG**: that writes the 256 tiles in tile RAM as a 128x128 picture (16 tiles to a row, tile 0 at the top
left, unused tiles black) in exactly the colours `.incpng` accepts, so after editing it
`.incpng "game-tiles.png"` gives back all 256 tiles, numbered as before.

The tiles still take their place in the program, so the addresses after them do not move while you
fix the picture. The emulator watches the PNG like any `.include` or `.incbin` file: save it and the
game is built again.

```
tiles:  .incpng "art/tiles.png"        ; path relative to this file, like .include
tiles_end:
```
