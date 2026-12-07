; Cobble test picture
;
; Draws a small landscape - sky, sun, the word COBBLE, hills, a tree, grass and a cobbled road -
; with sprite clouds that drift (moved by the vblank interrupt) and a little person you can walk
; left and right with the d-pad.
;
; Build: cobble-asm testpic.asm -o testpic.cob   (the CMake build does this into build/carts/)

        .title "Cobble Test Picture"

; --- hardware -------------------------------------------------------------------------------

TILE_RAM    = $C000
MAP         = $E000
SPRITES     = $E400

PAD         = $FF00
VCTRL       = $FF05
IRQ         = $FF06
DMASRC      = $FF10
DMADST      = $FF12
DMALEN      = $FF14
DMACTL      = $FF16
DEBUG       = $FF20

PAD_LEFT    = $04
PAD_RIGHT   = $08
VCTRL_ON    = $03           ; background and sprites
DMA_COPY    = 1
ATTR_FLIPX  = $01

; --- tile numbers ---------------------------------------------------------------------------

BLANK       = 0
SKY         = 1
SKY_HIGH    = 2
SKY_DITHER  = 3
SUN_TL      = 4
SUN_TR      = 5
SUN_BL      = 6
SUN_BR      = 7
LET_C       = 8
LET_O       = 9
LET_B       = 10
LET_L       = 11
LET_E       = 12
HILL_L      = 13
HILL_TOP    = 14
HILL_R      = 15
HILL        = 16
TREE_TOP    = 17
TREE_MID    = 18
TRUNK       = 19
GRASS_TOP   = 20
GRASS       = 21
FLOWER      = 22
KERB        = 23
COBBLE      = 24
PERSON_TOP  = 25
PERSON_BOT  = 26
CLOUD_L     = 27
CLOUD_M     = 28
CLOUD_R     = 29

; --- variables in work RAM -------------------------------------------------------------------

        .ram
player_x:       .ds 1       ; sprite X of the person (screen column + 8)
player_attr:    .ds 1       ; sprite attributes of the person (flip when facing left)
cloud_timer:    .ds 1       ; counts frames; clouds move every 4th
        .rom

; --- vectors ---------------------------------------------------------------------------------

        .org $0000
        .dw start
        .dw vblank

; --- program ---------------------------------------------------------------------------------

start:
        LDW SP, #$C000
        LD r0, #0
        ST [VCTRL], r0              ; screen off while we set up

        LDW w0, #tiles              ; tile graphics -> tile RAM
        LDW w1, #TILE_RAM
        LDW w2, #tiles_end - tiles
        CALL dma_copy

        LDW w0, #screen_map         ; 16 rows of 24 tiles -> tile map (32 wide)
        LDW w1, #MAP
        LDW w2, #24
        LD r6, #16
@row:   CALL dma_copy
        ADDW w0, #24
        ADDW w1, #32
        DEC r6
        BNZ @row

        LDW w0, #sprite_init        ; initial sprite table
        LDW w1, #SPRITES
        LDW w2, #sprite_init_end - sprite_init
        CALL dma_copy

        LD r0, #48
        ST [player_x], r0
        LD r0, #0
        ST [player_attr], r0
        ST [cloud_timer], r0

        LDW w0, #hello
        CALL print

        LD r0, #VCTRL_ON
        ST [VCTRL], r0
        LD r0, #1
        ST [IRQ], r0                ; forget any vblank that happened during setup
        EI

main_loop:
        HALT                        ; wait for the next frame (the vblank handler runs first)
        CALL update_player
        BRA main_loop

; Moves the person with the d-pad and turns them to face the way they walk.
update_player:
        LD r0, [PAD]
        LD r1, [player_x]
        LD r3, [player_attr]

        MOV r2, r0
        AND r2, #PAD_LEFT
        BZ @right
        LD r3, #ATTR_FLIPX
        CMP r1, #9                  ; X 8 = screen column 0: stop at the left edge
        BLO @right
        DEC r1
@right:
        MOV r2, r0
        AND r2, #PAD_RIGHT
        BZ @store
        LD r3, #0
        CMP r1, #192                ; X 192 = screen column 184: stop at the right edge
        BHS @store
        INC r1
@store:
        ST [player_x], r1
        ST [player_attr], r3
        ST [SPRITES + 0*4 + 1], r1  ; sprite 0 (head) X
        ST [SPRITES + 1*4 + 1], r1  ; sprite 1 (legs) X
        ST [SPRITES + 0*4 + 3], r3
        ST [SPRITES + 1*4 + 3], r3
        RET

; Vertical blank interrupt: every 4th frame, slide the six cloud sprites one pixel left.
; X wraps from 0 to 255, so clouds leave on the left and come back on the right.
vblank:
        PUSH r0
        PUSH r2
        PUSH r3
        PUSH r4
        LD r0, [cloud_timer]
        INC r0
        ST [cloud_timer], r0
        AND r0, #3
        BNZ @done
        LDW w1, #SPRITES + 2*4 + 1  ; X of sprite 2, the first cloud piece
        LD r4, #6
@cloud: LD r0, [w1]
        DEC r0
        ST [w1], r0
        ADDW w1, #4
        DEC r4
        BNZ @cloud
@done:  POP r4
        POP r3
        POP r2
        POP r0
        RETI

; Copies w2 bytes from address w0 to address w1 with the DMA unit. Keeps all registers.
dma_copy:
        ST [DMASRC], r0
        ST [DMASRC + 1], r1
        ST [DMADST], r2
        ST [DMADST + 1], r3
        ST [DMALEN], r4
        ST [DMALEN + 1], r5
        PUSH r0
        LD r0, #DMA_COPY
        ST [DMACTL], r0
        POP r0
        RET

; Writes the zero-terminated string at w0 to the debug output. Leaves w0 after the terminator.
print:
        PUSH r2
@next:  LD r2, [w0+]
        CMP r2, #0
        BZ @end
        ST [DEBUG], r2
        BRA @next
@end:   POP r2
        RET

hello:  .db "Cobble test picture: ready\n", 0

; --- the picture: 16 rows of 24 tiles --------------------------------------------------------

S  = SKY
SH = SKY_HIGH
SD = SKY_DITHER
HL = HILL_L
HT = HILL_TOP
HR = HILL_R
H  = HILL
G  = GRASS
F  = FLOWER
C  = COBBLE

screen_map:
        .db SH,SH,SH,SH,SH,SH,SH,SH,SH,SH,SH,SH,SH,SH,SH,SH,SH,SH,SH,SH,SH,SH,SH,SH
        .db SH,SH,SH,SH,SH,SH,SH,SH,SH,LET_C,LET_O,LET_B,LET_B,LET_L,LET_E,SH,SH,SH,SH,SH,SH,SH,SH,SH
        .db SD,SD,SD,SD,SD,SD,SD,SD,SD,SD,SD,SD,SD,SD,SD,SD,SD,SD,SD,SD,SD,SD,SD,SD
        .db S,S,S,S,S,S,S,S,S,S,S,S,S,S,S,S,S,S,S,SUN_TL,SUN_TR,S,S,S
        .db S,S,S,S,S,S,S,S,S,S,S,S,S,S,S,S,S,S,S,SUN_BL,SUN_BR,S,S,S
        .db S,S,S,S,S,S,S,S,S,S,S,S,S,S,S,S,S,S,S,S,S,S,S,S
        .db S,S,S,S,S,S,S,S,S,S,S,S,S,S,S,S,S,S,S,S,S,S,S,S
        .db S,S,S,TREE_TOP,S,S,S,S,S,S,S,S,S,S,S,S,S,S,S,S,S,S,S,S
        .db HT,HT,HT,TREE_MID,HT,HR,HL,HT,HT,HT,HR,HL,HT,HT,HT,HT,HT,HR,HL,HT,HT,HT,HT,HT
        .db H,H,H,TRUNK,H,H,H,H,H,H,H,H,H,H,H,H,H,H,H,H,H,H,H,H
        .db GRASS_TOP,GRASS_TOP,GRASS_TOP,GRASS_TOP,GRASS_TOP,GRASS_TOP,GRASS_TOP,GRASS_TOP
        .db GRASS_TOP,GRASS_TOP,GRASS_TOP,GRASS_TOP,GRASS_TOP,GRASS_TOP,GRASS_TOP,GRASS_TOP
        .db GRASS_TOP,GRASS_TOP,GRASS_TOP,GRASS_TOP,GRASS_TOP,GRASS_TOP,GRASS_TOP,GRASS_TOP
        .db G,G,F,G,G,G,G,F,G,G,G,G,G,F,G,G,G,G,G,G,F,G,G,G
        .db KERB,KERB,KERB,KERB,KERB,KERB,KERB,KERB,KERB,KERB,KERB,KERB
        .db KERB,KERB,KERB,KERB,KERB,KERB,KERB,KERB,KERB,KERB,KERB,KERB
        .db C,C,C,C,C,C,C,C,C,C,C,C,C,C,C,C,C,C,C,C,C,C,C,C
        .db C,C,C,C,C,C,C,C,C,C,C,C,C,C,C,C,C,C,C,C,C,C,C,C
        .db C,C,C,C,C,C,C,C,C,C,C,C,C,C,C,C,C,C,C,C,C,C,C,C

; --- sprites: Y+8, X+8, tile, attributes ------------------------------------------------------

sprite_init:
        .db 100, 48, PERSON_TOP, 0
        .db 108, 48, PERSON_BOT, 0
        .db 28, 40, CLOUD_L, 0
        .db 28, 48, CLOUD_M, 0
        .db 28, 56, CLOUD_R, 0
        .db 52, 130, CLOUD_L, 0
        .db 52, 138, CLOUD_M, 0
        .db 52, 146, CLOUD_R, 0
sprite_init_end:

; --- tile graphics: one hex digit per pixel (palette index), "." = 0 --------------------------
; Default palette: 0 black, 1 white, 2 grey, 3 dark grey, 4 red, 5 orange, 6 yellow, 7 light green,
; 8 dark green, 9 sky blue, a blue, b navy, c violet, d pink, e brown, f peach.

tiles:
; BLANK
        .pix "........", "........", "........", "........"
        .pix "........", "........", "........", "........"
; SKY
        .pix "99999999", "99999999", "99999999", "99999999"
        .pix "99999999", "99999999", "99999999", "99999999"
; SKY_HIGH
        .pix "aaaaaaaa", "aaaaaaaa", "aaaaaaaa", "aaaaaaaa"
        .pix "aaaaaaaa", "aaaaaaaa", "aaaaaaaa", "aaaaaaaa"
; SKY_DITHER
        .pix "aaaaaaaa", "a9a9a9a9", "aaaaaaaa", "9a9a9a9a"
        .pix "a9a9a9a9", "99999999", "9a999a99", "99999999"
; SUN_TL, SUN_TR, SUN_BL, SUN_BR
        .pix "99999999", "99999995", "99995555", "99955666"
        .pix "99556116", "99561111", "99561111", "95566116"
        .pix "99999999", "59999999", "55559999", "66655999"
        .pix "66665599", "66666599", "66666599", "66666559"
        .pix "95566666", "99566666", "99566666", "99556666"
        .pix "99955666", "99995555", "99999995", "99999999"
        .pix "66666559", "66666599", "66666599", "66665599"
        .pix "66655999", "55559999", "59999999", "99999999"
; LET_C, LET_O, LET_B, LET_L, LET_E: white letters with a navy shadow on blue
        .pix "aa1111aa", "a11bb11a", "a11baabb", "a11baaaa"
        .pix "a11baaaa", "a11ba11a", "aa1111bb", "aaabbbba"
        .pix "aa1111aa", "a11bb11a", "a11ba11b", "a11ba11b"
        .pix "a11ba11b", "a11ba11b", "aa1111bb", "aaabbbba"
        .pix "a11111aa", "a11bb11a", "a11ba11b", "a11111bb"
        .pix "a11bb11a", "a11ba11b", "a11111bb", "aabbbbba"
        .pix "a11aaaaa", "a11baaaa", "a11baaaa", "a11baaaa"
        .pix "a11baaaa", "a11baaaa", "a111111a", "aabbbbbb"
        .pix "a111111a", "a11bbbbb", "a11baaaa", "a11111aa"
        .pix "a11bbbba", "a11baaaa", "a111111a", "aabbbbbb"
; HILL_L, HILL_TOP, HILL_R, HILL
        .pix "99999999", "99999999", "99999977", "99997777"
        .pix "99977777", "99777777", "97777777", "77777777"
        .pix "99999999", "99999999", "77777777", "77777777"
        .pix "77777777", "77777777", "77777777", "77777777"
        .pix "99999999", "99999999", "77999999", "77779999"
        .pix "77777999", "77777799", "77777779", "77777777"
        .pix "77777777", "77777777", "77777777", "77777777"
        .pix "77777777", "77777777", "77777777", "77777777"
; TREE_TOP (on sky), TREE_MID (on a hill top), TRUNK (on hill)
        .pix "99999999", "99988999", "99888899", "98888889"
        .pix "98878889", "88888888", "88888788", "88888888"
        .pix "88888888", "88788888", "78888887", "78888887"
        .pix "77888877", "777ee777", "777ee777", "777ee777"
        .pix "777ee777", "777ee777", "777ee777", "777ee777"
        .pix "77eeee77", "77777777", "77777777", "77777777"
; GRASS_TOP, GRASS, FLOWER
        .pix "77877787", "78887888", "88888888", "88888888"
        .pix "88878888", "88888888", "87888878", "88888888"
        .pix "88888888", "88878888", "88888888", "88888888"
        .pix "87888888", "88888878", "88888888", "88878888"
        .pix "88888888", "888d8888", "88d6d888", "888d8888"
        .pix "88878888", "88888888", "87888878", "88888888"
; KERB, COBBLE
        .pix "33333333", "22222222", "11111111", "22222222"
        .pix "33333333", "12223122", "22223222", "33333333"
        .pix "12223122", "22223222", "22223222", "33333333"
        .pix "23122222", "23222222", "23222222", "33333333"
; PERSON_TOP, PERSON_BOT (sprites, facing right; 0 is transparent)
        .pix "..eeee..", ".eeeeee.", ".eeffff.", ".efffbf."
        .pix "..fffff.", "...ff...", "..4444..", ".444444."
        .pix ".444444.", "f444444f", ".444444.", ".aaaaaa."
        .pix ".aa..aa.", ".aa..aa.", ".33..33.", ".333.333"
; CLOUD_L, CLOUD_M, CLOUD_R (sprites)
        .pix "........", "......11", "...11111", "..111111"
        .pix ".1111111", "11111111", ".2222222", "...2222."
        .pix "111.....", "11111...", "11111111", "11111111"
        .pix "11111111", "11111111", "22222222", ".....222"
        .pix "........", ".111....", "11111...", "111111.."
        .pix "1111111.", "11111111", "222222..", "222....."
tiles_end:
