# Cobble

The Cobble is our own small 8-bit games console: an 8-bit CPU with 16-bit addresses, a 192×128 screen
of 8×8 tiles and sprites in 16 colours, one controller (d-pad, A, B, Select, Start) and single-file
cartridges. This repository holds its specification, a desktop emulator with a small debugger, an
assembler, and a test cartridge.

* [docs/cobble.md](docs/cobble.md) — the hardware: processor and opcodes, memory map, video,
  I/O registers, controller and the `.cob` cartridge format. The emulator follows this document,
  and the tests read its opcode tables and fail if an opcode, length or cycle count there differs
  from what the emulator does. After editing it, run `ctest --test-dir build` (no rebuild needed).
* [docs/assembler.md](docs/assembler.md) — how to write programs for `cobble-asm`.
* [carts/testpic/testpic.asm](carts/testpic/testpic.asm) — the test cartridge: a little landscape
  with drifting clouds and a person you can walk left and right.
* [carts/orchard](carts/orchard/orchard.asm) — a complete small game to read: catch the falling
  apples in a basket (Left and Right to move, Start to begin; three misses and it is game over). It
  shows a title screen, text (with the ASCII-indexed font in `font.inc`), random numbers, sprites,
  scoring, difficulty and a short fading sound when you catch an apple in about 550 lines, plus the font.

## Building

You need CMake 3.16 or newer, a C++17 compiler, SDL2 (`libsdl2-dev`) and Dear ImGui built with its
SDL2 and SDL_Renderer backends and installed as a CMake package (`find_package(imgui)`, target
`imgui::imgui`). The unit tests use doctest and are skipped if it isn't installed.

```sh
cmake -S . -B build
cmake --build build -j
```

Everything the build produces goes into `build/`; CMake refuses to configure anywhere else.
If ImGui is installed somewhere CMake doesn't look, add `-Dimgui_DIR=<prefix>/lib/cmake/imgui`
(or `-DCMAKE_PREFIX_PATH=<prefix>`). To build only the core, assembler and tests, add
`-DCOBBLE_BUILD_APP=OFF`.

The build produces:

| Path                       | What                                           |
|----------------------------|------------------------------------------------|
| `build/bin/cobble`         | The emulator                                   |
| `build/bin/cobble-asm`     | The assembler                                  |
| `build/bin/cobble_tests`   | Unit tests (also run by `ctest --test-dir build`) |
| `build/carts/testpic.cob`  | The test cartridge (and `testpic.sym`, its symbols) |
| `build/carts/orchard.cob`  | The Orchard game (and `orchard.sym`)           |

## Running

```sh
build/bin/cobble build/carts/testpic.cob
```

Or start `build/bin/cobble` on its own and open a cartridge with **File > Open** (Ctrl+O), or drop a
`.cob` file on the window.

You can open an assembly source file the same way: `build/bin/cobble mygame.asm`, **File > Open**
(the browser lists `.asm` files as well as `.cob`), or drop the `.asm` on the window. The emulator
assembles it and runs the result; no `.cob` file is written. From then on it watches the `.asm` file
and every file it pulls in with `.include`, `.incbin` or `.incpng`, and when you save any of them it assembles
again and starts the new build from reset (the status bar says `Rebuilt <file> at <time>`).

If the assembler finds errors, the **Build errors** panel (View > Build errors) opens and lists each
one with its file and line, the file shown relative to the `.asm` you opened (`sub/player.inc:12`).
The last good build keeps running meanwhile, the status bar turns red, and the next save that
builds cleanly replaces it and closes the panel again (unless you opened it yourself). If the first
build already fails, the panel says nothing is running yet and the game starts as soon as you fix
the errors. The same errors are printed to the terminal the emulator was started from. A file
that is deleted counts as a change, so a missing include shows up as an error too.

**File > Open recent** lists the last 8 cartridges you opened (however you opened them), newest
first, and remembers them between runs in `~/.local/share/Cobble/cobble/recent.txt`. A cartridge
that has been moved or deleted stays in the list greyed out; clicking it removes it.

**F12** (or **File > Save screenshot**) saves the console's screen as a 192×128 PNG in the same
folder as the cartridge, named after it and the time, e.g. `testpic-2026-12-07-130627.png`; the
status bar shows the name. To get a bigger picture for sharing, scale it up with nearest-neighbour
in an image editor so the pixels stay sharp.

**File > Save tiles as PNG** saves the 256 tiles in tile RAM as one 128x128 picture, 16 to a row (tile 0
at the top left), next to the cartridge as `<name>-tiles-<date>-<time>.png`, so earlier files, and any art
you have edited, are never overwritten. The pixels use the default palette's colours whatever palette
the game has set, so the file can be edited and included again with `.incpng` (see below); it holds
the tiles of the moment you saved, so let the game draw its screen first. This is the way to start
from the art an existing game already has.

For a `.cob` file the emulator watches the cartridge file itself. When you rebuild it, the new version is loaded and
started from reset by itself, and the status bar says `Reloaded <file> at <time>`. If the new file
can't be loaded (for example, the build failed half-way), the previous version keeps running, the
status bar says why (hover over it for details), and the next good build is picked up as usual.

| Key                    | Does                                   |
|------------------------|----------------------------------------|
| Arrow keys             | D-pad                                  |
| Z / X                  | A / B                                  |
| Right Shift / Enter    | Select / Start                         |
| Ctrl+O                 | Open a cartridge or .asm file          |
| Ctrl+1 … Ctrl+8        | Open one of the recent cartridges      |
| Ctrl+R                 | Reset                                  |
| F12                    | Save the screen as a PNG               |
| F5                     | Pause / continue (opening a cartridge always starts it running; the game also pauses at a breakpoint) |
| F6 / F7                | Step one frame / one instruction (while paused) |
| Ctrl+Q                 | Quit                                   |

Open panels stack in a column to the right of the picture, and the window grows (never shrinks) so
that the whole picture and the whole column show at once, as far as the screen allows. Drag a panel by
its title bar to take it out of the column; closing and opening it again puts it back.

The console has one sound channel (pitch, volume, length and fade-out registers, section 4.6 of the hardware
reference), played through the computer's speakers while a game runs. **Console > Sound** switches it
off. Nothing is played while paused, and if the computer has no sound device the games run silently.

**File > Record sound as WAV** starts keeping everything the console plays; **Stop recording sound and
save** (the same menu item, which shows the length so far) writes it next to the cartridge as
`<name>-sound-<date>-<time>.wav` (mono, 16 bit, 48,000 Hz). The file is created when you start, so an
unwritable folder is reported at once, and the samples are written to it as they are made (about
96 KB a second on disk, nothing piling up in memory), so a recording can run for a whole playthrough;
the file is a playable WAV at every moment, even if the emulator is killed. If the file runs
out of room (a full disk, or the 4 GiB a WAV file can hold), the recording ends there and the game keeps
running: the status bar says `Saved orchard-sound-….wav (2.08 s), but the recording ended early: <why>`
(the take and its length come first, the full text is in the hover), and that much is in the file, which
opens as a normal WAV with exactly that length. Stopping a normal recording says `Saved <file> (<length>)`. Closing the window with a recording running finishes it, and a recording that caught no
sound leaves no file. It records the console's output, not the speakers', so it works with no sound
device, with **Console > Sound** off and while paused: stepping a frame (F6) or an instruction (F7)
adds exactly the samples that running it would have made, so the same game and the same buttons give
the same file however you ran it, and two versions of a sound can be compared sample by sample. The
same recording from the command line is `cobble --headless --frames 120 --wav out.wav game.asm`, but
nothing presses buttons in a scripted run, so that is for sounds a game makes on its own.

The CPU panel's two **Sound** lines follow the sound registers live as you step: the pitch, the volume
as a number and a bar (`SNDVOL` falls by itself while `SNDDECAY` is set), and below it `playing, 4 frames
left, vol -1 every frame`, or, dimmed, why nothing is heard: `quiet: volume faded to 0, 3 frames left`,
`quiet: length ended, volume faded to 0`, `quiet: pitch 0` or `quiet: length 0 (tone over)`. To stop
the moment a sound starts, put a write watch on `SNDLEN` (using the name your source gives it); the
fade itself is done by the console, not by a write, so a watch does not stop at its steps: use Frame
(F6) for those.

A game controller works too. **View** has window sizes (1× to 6×) and these panels: **CPU**
(registers, flags, video line, the sound channel, disassembly at PC, step buttons), **Debug output** (text the game
writes to the `DEBUG` register) and **Cartridge info** (and Memory and Tile inspector, below). When the game was opened from its `.asm` file, the CPU panel's disassembly uses the names from the
source: `CALL move_basket`, `ST [misses], r0`, `LD r0, [PAD]`, `ST [SPRITES+5], r1` for the operands
that are addresses, and each label (`update:`, `update@waiting:` for a local `@waiting`) on a line of
its own where its code starts. The names come from the build that is running, so they stay right
while a later build has errors. (Numbers written with `#`, such as `LDW w0, #tiles`, are shown as
numbers, and a game opened as a `.cob` shows addresses.) If the CPU hits an undefined opcode it
stops; the status bar shows where, and Ctrl+R resets.

**Breakpoints.** Click a line of the CPU panel's disassembly to stop the game when it gets there
(click it again to clear it), or type a label such as `spawn_apple@free` or an address such as `$02A4`
under the listing and press Enter. The game pauses just before that instruction runs, the status bar
says where, and the CPU panel opens. Continue (F5), Frame (F6) and Step (F7) all start by running
that instruction, so they do not stop on it again. The breakpoints you have set are listed under the
listing, each with a tick box to switch it off and an `x` to remove it. A breakpoint on a label, whether
typed or set by clicking a line that a label points at, stays on that label when you save the source
and it rebuilds, even if the code moved; if the label is gone from the new build the breakpoint stays
in the list, marked "not in this build", and works again when the label comes back. One set on any
other line, or by address, stays at that address. Names need a game opened from its `.asm`. Opening a
different game clears the list, the write watches and the Memory panel's address; opening the same
file again (Ctrl+R, a reload, a rebuild, Open recent, or the same path written another way, such as
relative and absolute) keeps them. A routine that runs every frame, like Orchard's `spawn_apple`, stops
every frame; stop on a label inside it (`spawn_apple@free` is where the apple is made) to catch the
event.

**Write watches.** To find what changes a variable, type its name (`speed`) or an address from `$A000`
up (work RAM, video memory, I/O: `$A003`, `PAD`, `SCX`) into the same box and press Enter. The game
pauses right after the instruction that changes that address, whether the CPU or a DMA transfer it
started wrote it. The CPU panel shows the old and the new value and the instruction that wrote
(`WRITE speed ($A003)  01 -> 09`, `by 0123  ST [speed], r0`), and the status bar repeats it; the CPU
is already past that instruction, so PC is on the next one. A write that leaves the value as it was
does not stop the game. Watches are listed with the other breakpoints (with the current value), and
switch off, remove and follow a renamed or moved variable the same way. Typing a label in the
cartridge (below `$A000`) still stops at that instruction instead. Only the one byte at the address
is watched.

**Memory** (View > Memory) shows what is in RAM at the moment the game stops. It sits under the
picture, left of the column of panels, and the window grows to make room (the picture keeps its
size). The left half lists the game's variables, the labels in `.ram`, by name with their current
values: one byte as hex and decimal, two as a word, an array as its row of bytes (a long one is cut
at 64 bytes; the rest is in the hex view). Click a name to show it in the hex view on the right. To
look anywhere else, type a name, a name with an offset (`hist+4`, `SPRITES-2`) or an address (`$E400`)
and press Enter, use the `<` `>` buttons, or scroll with the mouse wheel. A hex view set by name stays
on the name when the source is rebuilt; if the build no longer has the name (you renamed or removed
the variable), the view says `'hist+4' is gone`, greys the bytes and keeps showing the old address
so nothing passes for the new variable, until you point it somewhere or the name comes back. When a write watch stops the game, the hex view jumps to the
byte that was written. Bytes in orange changed since the game last stopped: the values at one stop
compared with the values at the stop before, so after a watch stops the game you see what
that stretch of running changed, and a single Step shows just what that instruction wrote. While the
game runs nothing is marked. Names and variables need a game opened from its `.asm`; addresses work
for any game.

**Tile inspector** (View > Tile inspector) shows which tile the console draws at a point of the
picture. Move the pointer over the picture: the tile is outlined in yellow, and the panel shows its
artwork as it appears on screen (a flipped sprite is shown flipped; a sprite's transparent colour 0 is
a checkerboard) with the pixel under the pointer framed, whether it is a background tile (its tile
number, map entry and column and row) or a sprite (its number, tile and flips), the pixel's colour
number and `$RGB` value, and the whole palette with the colours the tile uses framed in white. The
console has one palette shared by every tile and sprite, so "its palette" means which of those 16
entries the tile uses, as the game has set them now. "Also here" lists what else is at that pixel and
why it isn't the one you see: a sprite that is transparent there, behind the background or under a
sprite with a lower number, or the background under a sprite. Click to keep a pixel selected while
you read (the outline turns blue); right click, or **Release**, lets go. A kept pixel is a place on the
screen, not a tile, so pause the game (F5) to study something that moves. The panel shows the game's
video memory as it is now, so a game that changes the palette or tiles in the middle of a frame can
show different artwork from what a line of the picture was drawn with.

Once a pixel is kept, its **tile RAM address** in the panel is a link: click it and the Memory panel
opens (if it was closed) with its hex view on that tile's 32 bytes, which are tinted. The byte that
holds the kept pixel has a white frame (a byte holds two pixels, the left one in the high nibble), and
hovering any of the 32 bytes says which row and pixels it is. The pixel stays kept, so you can compare
the bytes with the artwork; the "Pixel (x, y) of the tile" line counts from where the tile is stored in
tile RAM, which for a flipped sprite is the other side of what you see.

The Memory panel then follows the kept pixel, so the tint never describes a tile the inspector no
longer shows. A line at the top of the hex view says `Following the kept pixel (x, y): tile $NN`.
Keep a pixel in another tile and the hex view moves to that tile; another pixel of the same tile only
moves the white frame (so a view you have paged stays where you put it); the pointer hovering over the
picture does not steer it, only the kept pixel does. It stops following, and the tint goes, when you
type an address and confirm it with Enter, click a variable, press
**Unlink**, release the pixel, keep a pixel where nothing is drawn, close the Tile inspector, or open
a different game. The bytes stay where they are; only the tint and the following end. Paging with
`<` `>` or the wheel does not unlink.

While you type in the address box the following is paused and the tint is hidden (so the view does not jump under you). If you
give up with **Escape**, the box is cleared and the hex view goes back to the tile of the kept pixel,
linked again. If you confirm an address with Enter, that address is yours and stays independent of
the inspector (as does a variable you click); Escape afterwards does nothing to it.

**View > Hide sprites in the picture** (also a tick box in the Tile inspector) draws the picture without
the sprites, so you can point at the background tile under an apple or the basket; the inspector
then lists no sprites either. It changes only how the picture is drawn: VCTRL, the sprite table, tile
RAM and the rest of the game's memory are untouched, so the game plays on exactly as before. It stays on
when you reset (Ctrl+R) or the game reloads or rebuilds, and goes off when you open a different
cartridge or source file, which is shown with its full picture. The status bar says "Sprites hidden"
while it is on. A paused picture is redrawn at once; **F12** saves the picture as shown.

Command-line options (`cobble --help`):

```
--debug            open the CPU and debug output windows
--scale N          initial window size as a multiple of 192x128 (1-8, default 4)
--frames N         run N frames as fast as possible, then quit
--screenshot FILE  with --frames, save a BMP of the window (or of the console screen with --headless)
--wav FILE         with --frames, save the sound of the whole run as a WAV file
--headless         no window: run the console only; prints debug output, exit status 3 on a CPU fault
```

For example, `cobble --headless --frames 60 --screenshot shot.bmp game.cob` checks that a game boots
and saves what it shows after one second. The cartridge can be a `.asm` file too; if it has errors
they are printed and the exit status is 1.

## Writing a game

```sh
build/bin/cobble mygame.asm
```

and keep the emulator open while you edit: every save rebuilds and restarts the game. To make a
`.cob` file to share, run the assembler yourself:

```sh
build/bin/cobble-asm mygame.asm -o mygame.cob
```

Start from `carts/orchard/orchard.asm` (a whole game) or `carts/testpic/testpic.asm`: the latter shows the vectors, setting up tiles and the map with DMA,
sprites, reading the pad, a vblank interrupt handler and a `HALT`-per-frame main loop. To add another
cartridge to the build, put it in `carts/<name>/<name>.asm` and add
`cobble_cartridge(<name> ${CMAKE_SOURCE_DIR}/carts/<name>/<name>.asm)` to `CMakeLists.txt`.

Tiles can be typed as hex digits with `.pix`, or drawn in an image editor: save them as a PNG that
uses the console's 16 colours and include it with `.incpng "tiles.png"`. The picture is cut into
8x8 tiles, and a pixel with any other colour is an error that names the pixel. The emulator
rebuilds when you save the PNG, like any other included file. See [docs/assembler.md](docs/assembler.md)
for the colour values and the rules.

## Source layout

| Path         | Contents                                                              |
|--------------|-----------------------------------------------------------------------|
| `src/core`   | The console: CPU, memory map, video, I/O, DMA, cartridge loader, instruction table |
| `src/asm`    | The assembler (library and `cobble-asm` command)                       |
| `src/app`    | The SDL2 + Dear ImGui emulator window                                  |
| `tests`      | doctest unit tests for all of the above, including the test cartridge  |
| `carts`      | Cartridge sources                                                      |
| `docs`       | The specification and the assembler manual                             |
| `third_party/stb` | stb_image_write (PNG screenshots) and stb_image (tests), unmodified |
