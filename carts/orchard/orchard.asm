; Orchard
;
; Apples fall from the trees at random places. Move the basket along the bottom with Left and Right
; and catch them: every apple caught scores a point, every apple that reaches the grass is a miss, and
; after three misses it is game over until Start is pressed. The score is at the top left, and the
; three apples at the top right show how many misses you have left. The game gets faster every ten
; apples (up to level 7).
;
; This is a complete game in one file plus the text font (font.inc), written to be read: the file
; goes from the top (hardware names, variables) through set-up and the once-per-frame update to the
; graphics at the end. docs/cobble.md describes the hardware and docs/assembler.md the syntax.
;
; Build: cobble-asm orchard.asm -o orchard.cob   (the CMake build does this into build/carts/)
; Or open orchard.asm in the emulator: it assembles it and rebuilds whenever you save.

        .title "Orchard"

; --- hardware -------------------------------------------------------------------------------

TILE_RAM    = $C000
MAP         = $E000                 ; 32 x 32 tile numbers; the screen shows the top left 24 x 16
SPRITES     = $E400                 ; 64 sprites of 4 bytes: Y + 8, X + 8, tile, attributes

PAD         = $FF00
VCTRL       = $FF05
RAND        = $FF08
FRAME       = $FF09
DMASRC      = $FF10
DMADST      = $FF12
DMALEN      = $FF14
DMACTL      = $FF16
SNDFREQ     = $FF40                 ; pitch in Hz (16 bits)
SNDVOL      = $FF42                 ; volume 0-15
SNDLEN      = $FF43                 ; frames to play; writing it starts the sound
SNDDECAY    = $FF44                 ; frames between steps of 1 down in the volume (0: stays loud)

PAD_LEFT    = $04
PAD_RIGHT   = $08
PAD_START   = $80
VCTRL_ON    = $03                   ; background and sprites on
DMA_COPY    = 1
DMA_FILL    = 2
ATTR_FLIPX  = $01

CATCH_PITCH  = 988                  ; Hz: the catch sound is a short high B
CATCH_VOLUME = 10
CATCH_DECAY  = 1                    ; the volume drops by 1 every frame...
CATCH_FRAMES = 10                   ; ...so it has faded out by the time the sound ends (a sixth of a second)

; --- tile numbers ---------------------------------------------------------------------------
; Tiles 0-10 are the game's own pictures (at the end of this file). Tiles 32-90 are the font in
; font.inc, where a character's tile number is its ASCII code: text is just a row of ASCII bytes.

BLANK        = 0                    ; black
SKY          = 1
LEAVES       = 2
LEAVES_FRUIT = 3
LEAVES_EDGE  = 4
GRASS_TOP    = 5
GRASS        = 6
FLOWER       = 7
APPLE        = 8                    ; the falling apple (a sprite) and a life in the top bar (a tile)
APPLE_LOST   = 9                    ; a life that has been used up
BASKET       = 10                   ; left half; the right half is the same tile flipped

; --- game settings ---------------------------------------------------------------------------
; Sprite coordinates are the screen position + 8, so a sprite with Y = 0 is off the screen: that is
; how an unused apple slot is marked.

BASKET_Y     = 112                  ; basket top is on screen line 104, just above the grass (line 112)
BASKET_MIN   = 8                    ; sprite X of the basket at the far left and far right edges
BASKET_MAX   = 184                  ; (the basket is 16 pixels wide)
BASKET_START = 92
BASKET_SPEED = 3                    ; pixels per frame

FIRST_APPLE  = 2                    ; sprites 0 and 1 are the basket; 2 to 5 are the apples
APPLE_SLOTS  = 4                    ; at most this many apples fall at once
APPLE_START_Y = 24                  ; where an apple appears: under the leaves, at screen line 16
APPLE_X_RANGE = 185                 ; an apple's left edge is a random screen column from 0 to 184
CATCH_Y      = 104                  ; apple Y at which its bottom reaches the rim of the basket
GROUND_Y     = 112                  ; apple Y at which its bottom reaches the grass

MAX_MISSES   = 3
MAX_LEVEL    = 7                    ; one level per 10 apples caught
FIRST_DELAY  = 30                   ; frames from Start to the first apple
SPAWN_BASE   = 64                   ; frames between apples at level 0; every level takes 3 off

BANNER_ROW   = 5                    ; the black band for the title and game over messages: map rows 5-11
BANNER_ROWS  = 7

STATE_TITLE  = 0
STATE_PLAY   = 1
STATE_OVER   = 2

; --- variables in work RAM -------------------------------------------------------------------

        .ram
state:          .ds 1               ; STATE_TITLE, STATE_PLAY or STATE_OVER
basket_x:       .ds 1               ; sprite X of the left half of the basket
misses:         .ds 1
spawn_timer:    .ds 1               ; frames until the next apple
fall_speed:     .ds 1               ; pixels per frame, from the level
score_digits:   .ds 3               ; hundreds, tens, ones, each 0-9, so showing them needs no division
        .rom

; --- vectors ---------------------------------------------------------------------------------

        .org $0000
        .dw start
        .dw start                   ; vblank: unused, interrupts stay off; the game waits with HALT

; --- set-up ----------------------------------------------------------------------------------
; Registers: r0-r7 are eight 8-bit registers and w0-w3 the pairs r1:r0, r3:r2, r5:r4 and r7:r6.
; Subroutines may use r0-r5 (w0-w2) freely; w3 (r6, r7) is left alone, so a loop that calls
; subroutines keeps its counter or pointer there.

start:
        LDW SP, #$C000
        LD r0, #0
        ST [VCTRL], r0              ; screen off while we set up

        LDW w0, #tiles              ; the game's tiles -> tile RAM from tile 0
        LDW w1, #TILE_RAM
        LDW w2, #tiles_end - tiles
        CALL dma_copy
        LDW w0, #font               ; the font -> tile 32 onward
        LDW w1, #TILE_RAM + 32 * 32
        LDW w2, #font_end - font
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

        LD r0, #0                   ; hide all 64 sprites, then set up the basket and the apple slots
        LDW w1, #SPRITES
        LDW w2, #64 * 4
        CALL dma_fill
        LDW w0, #sprite_init
        LDW w1, #SPRITES
        LDW w2, #sprite_init_end - sprite_init
        CALL dma_copy

        LD r0, #BASKET_START
        ST [basket_x], r0
        LD r0, #STATE_TITLE
        ST [state], r0
        CALL show_title
        CALL draw_lives

        LD r0, #VCTRL_ON
        ST [VCTRL], r0

main_loop:
        HALT                        ; wait for the start of vertical blank, when it is safe to change video
        CALL update
        BRA main_loop

; --- one frame -------------------------------------------------------------------------------

update:
        LD r0, [state]
        CMP r0, #STATE_PLAY
        BNZ @waiting
        CALL move_basket
        CALL spawn_apple
        CALL move_apples
        RET
@waiting:                           ; title or game over: wait for Start
        LD r0, [FRAME]
        ST [RAND], r0               ; stir the frame count into the random numbers, so the first
                                    ; apples are not the same every time (it depends on when you press Start)
        LD r0, [PAD]
        TST r0, #PAD_START          ; sets the flags like AND, but keeps the buttons in r0
        BZ @done
        CALL new_game
@done:  RET

new_game:
        LD r0, #0
        ST [misses], r0
        ST [score_digits], r0
        ST [score_digits + 1], r0
        ST [score_digits + 2], r0
        LD r0, #BASKET_START
        ST [basket_x], r0
        ST [SPRITES + 0 * 4 + 1], r0
        LD r0, #BASKET_START + 8
        ST [SPRITES + 1 * 4 + 1], r0
        LD r0, #FIRST_DELAY
        ST [spawn_timer], r0
        LD r0, #STATE_PLAY
        ST [state], r0
        CALL hide_apples
        LD r0, #SKY                 ; take the message band away again
        CALL fill_banner
        CALL draw_score
        CALL draw_lives
        RET

; Moves the basket with Left and Right and keeps it on the screen. Both at once means stay put.
move_basket:
        LD r0, [PAD]
        LD r1, [basket_x]
        TST r0, #PAD_LEFT
        BZ @not_left
        TST r0, #PAD_RIGHT
        BNZ @store                  ; both pressed
        CMP r1, #BASKET_MIN + BASKET_SPEED
        BLO @at_left                ; closer to the edge than one step: stop at the edge
        SUB r1, #BASKET_SPEED
        BRA @store
@at_left:
        LD r1, #BASKET_MIN
        BRA @store
@not_left:
        TST r0, #PAD_RIGHT
        BZ @store
        CMP r1, #BASKET_MAX - BASKET_SPEED + 1
        BHS @at_right
        ADD r1, #BASKET_SPEED
        BRA @store
@at_right:
        LD r1, #BASKET_MAX
@store: ST [basket_x], r1
        ST [SPRITES + 0 * 4 + 1], r1    ; left half
        ADD r1, #8
        ST [SPRITES + 1 * 4 + 1], r1    ; right half
        RET

; Counts down to the next apple and starts one in a free slot at a random place.
spawn_apple:
        LD r0, [spawn_timer]
        DEC r0
        ST [spawn_timer], r0        ; (storing does not change the flags DEC just set)
        BNZ @done
        CALL get_level              ; the next apple comes sooner at higher levels
        MOV r1, r0
        ADD r1, r1
        ADD r1, r0                  ; r1 = 3 * level
        LD r0, #SPAWN_BASE
        SUB r0, r1
        ST [spawn_timer], r0

        LDW w1, #SPRITES + FIRST_APPLE * 4
        LD r4, #APPLE_SLOTS
@find:  LD r0, [w1]                 ; a slot is free when its Y is 0
        CMP r0, #0
        BZ @free
        ADDW w1, #4
        DEC r4
        BNZ @find
        RET                         ; all four are falling: skip this one
@free:
@random:
        LD r0, [RAND]
        CMP r0, #APPLE_X_RANGE
        BHS @random                 ; ask again until the number is in range, so every column is equally likely
        ADD r0, #8
        ST [w1 + 1], r0             ; X
        LD r0, #APPLE_START_Y
        ST [w1], r0                 ; Y: the apple appears
@done:  RET

; Drops every falling apple, and decides what happens to the ones that reach the basket or the grass.
move_apples:
        CALL get_level
        SHR r0
        SHR r0
        INC r0                      ; 1 pixel per frame, 2 from level 4
        ST [fall_speed], r0
        LDW w3, #SPRITES + FIRST_APPLE * 4
@next:  LD r0, [w3]                 ; Y
        CMP r0, #0
        BZ @skip                    ; free slot
        LD r4, [fall_speed]
        ADD r0, r4
        ST [w3], r0
        CMP r0, #CATCH_Y
        BLO @skip                   ; still above the basket
        LD r4, [w3 + 1]             ; the apple's X
        LD r5, [basket_x]
        SUB r4, r5                  ; where the apple is along the basket...
        ADD r4, #4                  ; ...measured at the apple's middle
        CMP r4, #16
        BLO @caught                 ; middle within the 16 pixels of the basket
        CMP r0, #GROUND_Y
        BLO @skip                   ; it passes beside the basket and keeps falling
        LD r0, #0
        ST [w3], r0                 ; it hit the grass
        CALL miss
        BRA @skip
@caught:
        LD r0, #0
        ST [w3], r0
        CALL add_point
        CALL draw_score
        CALL play_catch
@skip:  ADDW w3, #4
        CMP r6, #lo(SPRITES + (FIRST_APPLE + APPLE_SLOTS) * 4)
        BNE @next
        RET

; Plays the catch sound: set the pitch, the volume and how fast it fades, then start it by giving its
; length in frames. Catching another apple while it is still playing starts it again at full volume.
play_catch:
        LDW w0, #CATCH_PITCH
        ST [SNDFREQ], r0
        ST [SNDFREQ + 1], r1
        LD r0, #CATCH_VOLUME
        ST [SNDVOL], r0
        LD r0, #CATCH_DECAY
        ST [SNDDECAY], r0
        LD r0, #CATCH_FRAMES
        ST [SNDLEN], r0
        RET

; Returns the difficulty level in r0: one per 10 apples caught, at most MAX_LEVEL.
get_level:
        LD r1, [score_digits]       ; hundreds
        LD r0, [score_digits + 1]   ; tens
        CMP r1, #0
        BNZ @max
        CMP r0, #MAX_LEVEL
        BLO @done
@max:   LD r0, #MAX_LEVEL
@done:  RET

; Adds one to the score, carrying from the ones to the tens to the hundreds; stops at 999.
add_point:
        LDW w0, #score_digits + 2   ; start at the ones digit
        LD r4, #3
@digit: LD r5, [w0]
        INC r5
        CMP r5, #10
        BLO @store
        LD r5, #0                   ; 9 + 1: this digit becomes 0 and the next one up gets the carry
        ST [w0], r5
        DECW w0
        DEC r4
        BNZ @digit
        LDW w0, #score_digits       ; the carry fell out of the hundreds
        LD r5, #9
        ST [w0+], r5
        ST [w0+], r5
        ST [w0+], r5
        RET
@store: ST [w0], r5
        RET

; An apple reached the grass.
miss:
        LD r0, [misses]
        INC r0
        ST [misses], r0
        CALL draw_lives
        LD r0, [misses]
        CMP r0, #MAX_MISSES
        BLO @done
        CALL game_over
@done:  RET

; --- screens ---------------------------------------------------------------------------------

show_title:
        LD r0, #BLANK
        CALL fill_banner
        LDW w0, #text_title
        LDW w1, #MAP + 6 * 32 + 8
        CALL draw_text
        LDW w0, #text_subtitle
        LDW w1, #MAP + 8 * 32 + 4
        CALL draw_text
        LDW w0, #text_press_start
        LDW w1, #MAP + 10 * 32 + 6
        CALL draw_text
        RET

game_over:
        LD r0, #STATE_OVER
        ST [state], r0
        CALL hide_apples
        LD r0, #BLANK
        CALL fill_banner
        LDW w0, #text_game_over
        LDW w1, #MAP + 7 * 32 + 7
        CALL draw_text
        LDW w0, #text_press_start
        LDW w1, #MAP + 9 * 32 + 6
        CALL draw_text
        RET

; Fills the message band with the tile in r0.
fill_banner:
        LDW w1, #MAP + BANNER_ROW * 32
        LDW w2, #BANNER_ROWS * 32
        CALL dma_fill
        RET

; Marks every apple slot free (Y = 0 takes the sprite off the screen).
hide_apples:
        LDW w1, #SPRITES + FIRST_APPLE * 4
        LD r0, #0
        LD r4, #APPLE_SLOTS
@next:  ST [w1], r0
        ADDW w1, #4
        DEC r4
        BNZ @next
        RET

; Shows the three score digits after "SCORE" in the top bar (map row 0, columns 7 to 9).
draw_score:
        LDW w0, #score_digits
        LDW w1, #MAP + 7
        LD r4, #3
@digit: LD r5, [w0+]
        ADD r5, #'0'                ; digit tile = ASCII code
        ST [w1+], r5
        DEC r4
        BNZ @digit
        RET

; Shows one apple for every miss left, then one grey apple for every miss used (map row 0, columns 19, 21 and 23).
draw_lives:
        LD r0, [misses]
        LD r1, #MAX_MISSES
        SUB r1, r0                  ; r1 = misses left
        LDW w1, #MAP + 19
        LD r4, #MAX_MISSES
@icon:  LD r5, #APPLE_LOST
        CMP r1, #0
        BZ @put
        LD r5, #APPLE
        DEC r1
@put:   ST [w1], r5
        ADDW w1, #2                 ; leave a gap between the apples
        DEC r4
        BNZ @icon
        RET

; --- library ---------------------------------------------------------------------------------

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

; Sets w2 bytes from address w1 on to the value in r0 with the DMA unit. Keeps all registers.
dma_fill:
        ST [DMASRC], r0             ; for a fill, the low byte of the source address is the value
        ST [DMADST], r2
        ST [DMADST + 1], r3
        ST [DMALEN], r4
        ST [DMALEN + 1], r5
        PUSH r0
        LD r0, #DMA_FILL
        ST [DMACTL], r0
        POP r0
        RET

; Writes the zero-terminated text at w0 into the tile map at w1: each character is its own tile.
draw_text:
@next:  LD r4, [w0+]
        CMP r4, #0
        BZ @done
        ST [w1+], r4
        BRA @next
@done:  RET

text_title:         .db "ORCHARD", 0
text_subtitle:      .db "CATCH THE APPLES", 0
text_press_start:   .db "PRESS START", 0
text_game_over:     .db "GAME OVER", 0

; --- the background: 16 rows of 24 tiles -----------------------------------------------------

L  = LEAVES
LF = LEAVES_FRUIT
F  = FLOWER
G  = GRASS

screen_map:
        .db BLANK, "SCORE", BLANK, "000"        ; the top bar; the lives are drawn into the
        .ds 14                                  ; black at columns 19, 21 and 23
        .db L,L,L,LF,L,L,L,L,L,LF,L,L,L,L,L,L,LF,L,L,L,L,LF,L,L
        .ds 24, LEAVES_EDGE
        .ds 11 * 24, SKY                        ; rows 3 to 13
        .ds 24, GRASS_TOP
        .db G,G,F,G,G,G,G,F,G,G,G,G,G,F,G,G,G,G,G,G,F,G,G,G
screen_map_end:

; --- sprites: Y + 8, X + 8, tile, attributes --------------------------------------------------

sprite_init:
        .db BASKET_Y, BASKET_START, BASKET, 0
        .db BASKET_Y, BASKET_START + 8, BASKET, ATTR_FLIPX
        .db 0, 0, APPLE, 0                      ; the four apple slots, all free
        .db 0, 0, APPLE, 0
        .db 0, 0, APPLE, 0
        .db 0, 0, APPLE, 0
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
; LEAVES
        .pix "88788888", "87888878", "88888788", "78888888"
        .pix "88878878", "88888888", "88788887", "88888788"
; LEAVES_FRUIT
        .pix "88788888", "87888878", "88844888", "88d44488"
        .pix "88444488", "88848878", "88888788", "78888888"
; LEAVES_EDGE: the bottom of the trees, ragged against the sky
        .pix "88788888", "88888878", "87888888", "88888788"
        .pix "88788888", "98888899", "99988999", "99999999"
; GRASS_TOP
        .pix "77877787", "78887888", "88888888", "88888888"
        .pix "88878888", "88888888", "87888878", "88888888"
; GRASS
        .pix "88888888", "88878888", "88888888", "88888888"
        .pix "87888888", "88888878", "88888888", "88878888"
; FLOWER
        .pix "88888888", "888d8888", "88d6d888", "888d8888"
        .pix "88878888", "88888888", "87888878", "88888888"
; APPLE (also the lives in the top bar)
        .pix "...e77..", ".44e444.", "4dd44444", "4d444444"
        .pix "44444444", "44444444", ".444444.", "..44.44."
; APPLE_LOST
        .pix "...333..", ".333333.", "32233333", "32333333"
        .pix "33333333", "33333333", ".333333.", "..33.33."
; BASKET: left half, the sprite's other half is this tile flipped
        .pix "55555555", "e6e6e6e6", "6e6e6e6e", "e6e6e6e6"
        .pix "6e6e6e6e", ".e6e6e6e", ".6e6e6e6", "..eeeeee"
tiles_end:

        .include "font.inc"
