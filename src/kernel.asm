;=========================================================================
; vzkernel - gbkernel + sample stream (VZ200 plugin, from YARG v0.24).
; AY writes via ports $50/$51, only if the start-up probe found an
; AY (SGM); else skipped. Costs ~90+45/pair. WARNING, command
; number differs by list part: 4 n (reg val)*n in the vertical-
; blank part, but 3 n (reg val)*n in the active part (active has
; no VDP-register command, so AY takes its slot). Any other byte
; falls through to `jp frame` and truncates the list -- emitting
; 4 in the active part froze YARG v0.9-v0.18 at countdown "1".
;
; The cart emulates the Game Boy and turns each picture into Graphics II
; tiles and the sound into PSG bytes. This kernel, served as the fixed bank
; at $8000, does one thing each TV frame: at the start of vertical blank it
; reports the controller to the cart, takes that frame's command list at
; $9000, and runs it.
;
; The list is in the kernel's own 8K ($8000-$9FFF): the cart serves $9000-
; $9FFF from the list's bank (A12 picks it), so through a frame A13-A15
; stay as they are and the console's /8000 select stays the one active,
; but for the frame start's selects at $FF80+. A list is 4K at most (a
; frame's time holds about 2,600 bytes).
;
; Frame start (NMI, then the kernel leaves its wait loop):
;   read $FFC0+dirs     joystick bits 0-3 as read (low = pressed)
;   read $FFE0+key      keypad nibble as read ($F = none)
;   read $FFD0+fires    bit 0 left fire, bit 1 right fire (low = pressed)
;   read $FFF0+seq      seq counts frames mod 16; the cart answers this read
;                       by putting the next list at $9000 (an empty one if
;                       it has none ready). Each list runs once.
;
; Assembled with -DCONTROLLER2 (parrotcart_frames(... CONTROLLER2), which is
; cvframes_controller2()), it reads controller 2 too ($FF, as $FC) and
; reports it 64 lower, between the fire buttons and seq:
;   read $FF80+dirs     controller 2's joystick
;   read $FFA0+key      its keypad
;   read $FF90+fires    its fire buttons
; That puts the list 179 T later (count 660 for the frame's start, not 480)
; and so 179 T more between lists that run back to back. Without it the
; image is byte for byte the one from before controller 2.
;
; A list, at $9000:
;   vertical blank part, VRAM writes as fast as the Z80 goes
;     1 lo hi n d*n     VRAM run: address lo, hi|$40, n bytes (1-255)
;     2 n d*n           PSG bytes
;     3 v r             VDP register r ($80|r) = v
;     0                 end of the vertical blank part
;   active display part, VRAM writes 31 T apart (the console's floor is 28)
;     1 lo hi n d*n     VRAM run
;     2 n d*n           PSG bytes
;     3 n (r v)*n       AY register writes (SGM)
;     4 n slots...      the sample stream (a_pcm): it ends the list
;     0                 end of the list: wait for the next frame
;
; Costs in T, counting the ColecoVision's wait state on every M1 fetch, and
; ~29 T of PSG READY on each PSG write (gbcv/src/list.rs has them as
; constants, and the cart keeps every list inside its frame by them):
;   vertical blank:  run 106 + 23n, PSG 75 + 52n, register 114, end 54
;   active display:  run 106 + 31n, PSG 75 + 52n, end 52
; and the frame's start, from the NMI to the first command: about 480 (660
; with CONTROLLER2)
;
; VRAM: patterns $0000, colours $2000, names $1800, sprites off ($1B00 =
; $D0). The cart never writes slot 0 of a third, which stays all zero:
; colour 0 shows the backdrop (R7), the border.
;
;   sjasmplus --nologo --sym=gbkernel.sym gbkernel.asm -> gbkernel.bin (16K)
;=========================================================================
                DEVICE  NOSLOT64K

PSG             EQU     0xFF
VDP_DATA        EQU     0xBE
VDP_CTRL        EQU     0xBF
KEY_MODE        EQU     0x80            ; out: the controllers read the keypad
JOY_MODE        EQU     0xC0            ; out: the controllers read the joystick
CTRL1           EQU     0xFC
CTRL2           EQU     0xFF            ; in: controller 2 (out: the PSG)
STACK_TOP       EQU     0x7400
SGM_FLAG        EQU     0x7003          ; 1 if AY probe passed
AY_SEL          EQU     0x50
AY_WR           EQU     0x51
AY_RD           EQU     0x52
FRAMES          EQU     0x7000          ; NMIs so far
SEEN            EQU     0x7001          ; FRAMES when the last frame started
SEQ             EQU     0x7002          ; frames started
F18A_FLAG       EQU     0x7004          ; 4 if F18A found (fire bit 2)
ADAM_ON         EQU     0x7005          ; 3 if an ADAM keyboard is being polled, else 0
ADAM_GOT        EQU     0x7006          ; $80 when a key was harvested, cleared by tail 5
ADAM_KEYBUF     EQU     0x7007          ; master 6801 DMA target (lower RAM)
ADAM_REP_SS     EQU     0x7008          ; report byte: $A0|(status<<2)|(seq&3)
ADAM_STUB       EQU     0x7100          ; RAM stub (stack is $7400)
LIST            EQU     0x9000          ; (cvframes.h: CVF_LIST_AT)

                ORG     0x8000
                DB      0x55,0xAA               ; skip the BIOS title screen
                DW      0,0,0,0
                DW      start
                DUP     7
                ret
                nop
                nop
                EDUP
                jp      nmi                     ; $8021
                DB      "GAME BOY/SD CART/2026",0

; vertical blank: count it. No port reads here: a status read between the
; two halves of a VRAM address would wreck the address.
nmi:            push    af
                ld      a,(FRAMES)
                inc     a
                ld      (FRAMES),a
                pop     af
                retn

start:          di
                ld      sp,STACK_TOP
                im      1
                call    psg_init
                call    sgm_probe
                call    f18a_probe
                call    vdp_init
                call    adam_init       ; before NMI on: it swaps the cartridge out
                xor     a
                ld      (FRAMES),a
                ld      (SEEN),a
                ld      (SEQ),a
                in      a,(VDP_CTRL)            ; clear F
                ld      a,0xE0                  ; 16K, display on, vertical blank NMI on
                out     (VDP_CTRL),a
                ld      a,0x81
                out     (VDP_CTRL),a

frame:          ld      hl,FRAMES
                ld      a,(SEEN)
.wait:          cp      (hl)
                jr      z,.wait
                ld      a,(hl)
                ld      (SEEN),a
                in      a,(VDP_CTRL)            ; F off, so the next vertical blank raises NMI
                out     (JOY_MODE),a
                ld      h,0xFF
        IFDEF CONTROLLER2
                in      a,(CTRL2)               ; controller 2's joystick, the same bits
                ld      c,a
        ENDIF
                in      a,(CTRL1)               ; joystick: bits 0-3, left fire bit 6
                ld      e,a
                out     (KEY_MODE),a
                and     0x0F
                or      0xC0
                ld      l,a
                ld      a,(hl)                  ; report the joystick
                in      a,(CTRL1)               ; keypad: bits 0-3, right fire bit 6
                ld      d,a
                and     0x0F
                or      0xE0
                ld      l,a
                ld      a,(hl)                  ; report the keypad
                ld      a,e
                rlca
                rlca                            ; left fire to bit 0
                and     1
                ld      e,a
                ld      a,d
                rlca
                rlca
                rlca                            ; right fire to bit 1
                and     2
                or      e
                ld      b,a
                ld      a,(F18A_FLAG)
                or      b
                or      0xD0
                ld      l,a
                ld      a,(hl)                  ; report the fire buttons
                ld      a,(ADAM_KEYBUF)         ; ADAM keyboard: key hi nibble
                rrca
                rrca
                rrca
                rrca
                and     0x0F
                or      0x80
                ld      l,a
                ld      a,(hl)                  ; report at $FF80+hi
                ld      a,(ADAM_KEYBUF)
                and     0x0F
                or      0x90
                ld      l,a
                ld      a,(hl)                  ; report at $FF90+lo
                ld      a,(ADAM_REP_SS)
                ld      l,a
                ld      a,(hl)                  ; report at $FFA0+(status<<2|seq)
        IFDEF CONTROLLER2
                ld      a,c                     ; controller 2, the same way, 64 lower
                and     0x0F
                or      0x80
                ld      l,a
                ld      a,(hl)                  ; its joystick ($FF80+)
                in      a,(CTRL2)               ; its keypad (KEY_MODE is both controllers')
                ld      b,a
                and     0x0F
                or      0xA0
                ld      l,a
                ld      a,(hl)                  ; its keypad ($FFA0+)
                ld      a,c
                rlca
                rlca
                and     1
                ld      c,a
                ld      a,b
                rlca
                rlca
                rlca
                and     2
                or      c
                or      0x90
                ld      l,a
                ld      a,(hl)                  ; its fire buttons ($FF90+)
        ENDIF
                ld      a,(SEQ)
                inc     a
                ld      (SEQ),a
                and     0x0F
                or      0xF0
                ld      l,a
                ld      a,(hl)                  ; the cart puts this frame's list at $9000
                ld      hl,LIST

; ---- vertical blank part -------------------------------------------------
vop:            ld      a,(hl)                  ; 8
                inc     hl                      ; 7
                dec     a                       ; 5
                jr      z,v_run                 ; 13 / 8
                dec     a
                jr      z,v_psg
                dec     a
                jr      z,v_reg
                dec     a
                jr      z,v_ay
                ; 0: on to the active display part

; ---- active display part -------------------------------------------------
aop:            ld      a,(hl)
                inc     hl
                dec     a
                jr      z,a_run
                dec     a
                jr      z,a_psg
                dec     a
                jr      z,a_ay
                dec     a
                jp      z,a_pcm
                jp      frame                   ; 0: the list is done

v_run:          ld      c,VDP_CTRL
                outi                            ; address low
                outi                            ; address high | $40
                ld      b,(hl)
                inc     hl
                ld      c,VDP_DATA
                otir                            ; 23 T a byte
                jp      vop

v_psg:          ld      b,(hl)
                inc     hl
                ld      c,PSG
                otir
                jp      vop

v_reg:          ld      c,VDP_CTRL
                outi
                outi
                jp      vop

a_run:          ld      c,VDP_CTRL
                outi
                outi
                ld      b,(hl)
                inc     hl
                ld      c,VDP_DATA
.byte:          outi                            ; 18
                jr      nz,.byte                ; 13: 31 T a byte
                jp      aop

a_psg:          ld      b,(hl)
                inc     hl
                ld      c,PSG
                otir
                jp      aop

; AY writes: n pairs (reg,val). Skipped (bytes consumed) without SGM,
; so the same list is safe on a stock console.
v_ay:           ld      b,(hl)
                inc     hl
                ld      a,(SGM_FLAG)
                or      a
                jr      z,.skip
.pair:          ld      a,(hl)
                inc     hl
                out     (AY_SEL),a
                ld      a,(hl)
                inc     hl
                out     (AY_WR),a
                djnz    .pair
                jp      vop
.skip:          inc     hl
                inc     hl
                djnz    .skip
                jp      vop

a_ay:           ld      b,(hl)
                inc     hl
                ld      a,(SGM_FLAG)
                or      a
                jr      z,.skip
.pair:          ld      a,(hl)
                inc     hl
                out     (AY_SEL),a
                ld      a,(hl)
                inc     hl
                out     (AY_WR),a
                djnz    .pair
                jp      aop
.skip:          inc     hl
                inc     hl
                djnz    .skip
                jp      aop

; ---- the sample stream ----------------------------------------------------
; 4 n, then n slots of 9 bytes:
;     v2 v1 v0          the three volume writes, tone 2 first: one sample
;     lo hi d d d d     four bytes of VRAM at lo, hi|$40
; and seven tail slots with a frame start's chores in place of the VRAM:
;     v2 v1 v0          the joystick and the keypad reported
;     v2 v1 v0 p p      the fire buttons reported; two PSG bytes that park
;                       a tone again (a byte misread then doesn't last)
;     v2 v1 v0 (r v)*3  three AY writes, skipped without an SGM
;     v2 v1 v0          ADAM keyboard poll (RAM stub, cartridge swapped out)
;     v2 v1 v0          ADAM key hi nibble reported at $FF80+hi
;     v2 v1 v0          ADAM key lo nibble + status/seq at $FF90/$FFA0
;     v2 v1 v0          $FFF0+seq: the next list
; The ADAM reports use controller 2's report slots (the plugin is built
; CONTROLLER2 so cvfserve.S takes $FF80-$FFBF selects; cvf_input2()
; returns hi, lo, status/seq). No controller 2 is read.
; Every slot is 333 T, the tail's too (a PSG write counted as 47: 18 and
; the chip's 29 T of READY), and a list that starts with 0 4 goes straight
; on in the same time. So the samples come at 3579545 / 333 = 10,749 a
; second with no gap or jitter, between lists or in them.
;
; The first list in may see one NMI. The VDP's status isn't read here, so
; its interrupt line stays low after that and no more NMIs come (they are
; edges) until pcm_out reads the status. FRAMES stands still meanwhile.
; The VDP's writes are 31 T apart or more, as in a_run.
SLOT_T          EQU     333

a_pcm:          ld      d,(hl)
                inc     hl
.slot:          ld      c,PSG                   ; 8
                outi                            ; 47 x 3
                outi
                outi
                ld      c,VDP_CTRL              ; 8
                outi                            ; 18
                outi                            ; 18
                ld      c,VDP_DATA              ; 8
                nop                             ; 5
                outi                            ; 18
                jr      $+2                     ; 13
                outi
                jr      $+2
                outi
                jr      $+2
                outi
                dec     d                       ; 5
                jp      nz,.slot                ; 11: 333

; tail 1: the joystick, then the keypad
                ld      c,PSG
                outi
                outi
                outi                            ; 149
                out     (JOY_MODE),a            ; 12
                ld      b,0xFF                  ; 8
                in      a,(CTRL1)               ; 12
                ld      e,a                     ; 5
                out     (KEY_MODE),a            ; 12
                and     0x0F                    ; 8
                or      0xC0                    ; 8
                ld      c,a                     ; 5
                ld      a,(bc)                  ; 8     report the joystick
                in      a,(CTRL1)               ; 12
                ld      d,a                     ; 5
                and     0x0F                    ; 8
                or      0xE0                    ; 8
                ld      c,a                     ; 5
                ld      a,(bc)                  ; 8     report the keypad
                ld      a,e                     ; 5
                rlca                            ; 5
                rlca                            ; 5
                and     1                       ; 8     left fire to bit 0
                ld      e,a                     ; 5
                ld      a,d                     ; 5
                rlca                            ; 5
                rlca                            ; 5
                rlca                            ; 5     right fire to bit 1 (tail 2 goes on with A)
                ld      c,0                     ; 8     (filler)
                nop                             ; 5: 334

; tail 2: the fire buttons, a tone parked again
                ld      c,PSG
                outi
                outi
                outi                            ; 149
                and     2                       ; 8
                or      e                       ; 5
                ld      e,a                     ; 5
                ld      a,(F18A_FLAG)           ; 14
                or      e                       ; 5
                or      0xD0                    ; 8
                ld      c,a                     ; 5
                ld      b,0xFF                  ; 8
                ld      a,(bc)                  ; 8     report the fire buttons
                ld      c,PSG                   ; 8
                outi                            ; 47
                outi                            ; 47
                nop                             ; 5
                nop                             ; 5
                nop                             ; 5: 332

; tail 3: three AY writes
                ld      c,PSG
                outi
                outi
                outi                            ; 149
                ld      a,(SGM_FLAG)            ; 14
                or      a                       ; 5
                jr      z,.noay                 ; 8 / 13
                ld      c,AY_SEL                ; 8
                outi                            ; 18
                inc     c                       ; 5
                outi                            ; 18
                dec     c                       ; 5
                outi
                inc     c
                outi
                dec     c
                outi
                inc     c
                outi                            ; 141 with the ld c
                nop                             ; 5
                jr      .aydone                 ; 13: 335
.noay:          ld      a,l                     ; 5     (a list is 4K at $9000: its low byte may carry)
                add     a,6                     ; 8
                ld      l,a                     ; 5
                ld      a,h                     ; 5
                adc     a,0                     ; 8
                ld      h,a                     ; 5: 36
                ld      b,7                     ; 8
.pad:           djnz    .pad                    ; 14 x 6 + 9
                nop
                nop
                nop                             ; 15: 333
.aydone:

; tail 4: ADAM keyboard poll. The stub lives in RAM at $7100 because it
; maps the ADAM's upper internal RAM in place of the cartridge
; (OUT ($7F),3), checks/arms the keyboard DCB at $FEC4, then maps the
; cartridge back (OUT ($7F),$0F). On a stock ColecoVision ADAM_ON is 0
; and the stub just pads: no port writes, no $FEC4 access. Every path
; is padded to the usual tail length (331-335 T, as tails 1-3).
                ld      c,PSG
                outi
                outi
                outi                            ; 149
                jp      adam_stub_poll          ; 11, in RAM
adam_tail4_done:
                nop                             ; 5: harvest path 331

; tail 5: ADAM key hi nibble; a harvested key bumps the seq in
; ADAM_REP_SS first, so the cart can tell a repeat of the same key
; from no key. Status bits: 0 no ADAM, 1 keyboard ready, 2 ADAM
; found but keyboard init failed.
                ld      c,PSG
                outi
                outi
                outi                            ; 149
                ld      a,(ADAM_GOT)            ; 14
                or      a                       ; 5
                jr      z,.norep                ; 13 / 8
                xor     a                       ; 5
                ld      (ADAM_GOT),a            ; 14
                ld      a,(ADAM_REP_SS)         ; 14
                and     3                       ; 8
                inc     a                       ; 5
                and     3                       ; 8
                or      0xA4                    ; 8     status 1, seq+1
                ld      (ADAM_REP_SS),a         ; 14
                ld      b,0xFF                  ; 8
                ld      a,(ADAM_KEYBUF)         ; 14
                rrca                            ; 5 x4
                rrca
                rrca
                rrca
                and     0x0F                    ; 8
                or      0x80                    ; 8
                ld      c,a                     ; 5
                ld      a,(bc)                  ; 8     report key hi
                nop                             ; 5
                nop                             ; 5: 333
                jr      .rep5done
.norep:         ld      b,0xFF                  ; 8
                ld      a,(ADAM_KEYBUF)         ; 14
                rrca
                rrca
                rrca
                rrca
                and     0x0F
                or      0x80
                ld      c,a
                ld      a,(bc)                  ; 71 with the ld b
                ld      b,5                     ; 8
.pad5:          djnz    .pad5                   ; 14 x4 + 9
                nop
                nop                             ; 335
.rep5done:

; tail 6: ADAM key lo nibble and status/seq
                ld      c,PSG
                outi
                outi
                outi                            ; 149
                ld      b,0xFF                  ; 8
                ld      a,(ADAM_KEYBUF)         ; 14
                and     0x0F                    ; 8
                or      0x90                    ; 8
                ld      c,a                     ; 5
                ld      a,(bc)                  ; 8     report key lo
                ld      a,(ADAM_REP_SS)         ; 14
                ld      c,a                     ; 5
                ld      a,(bc)                  ; 8     report status/seq
                ld      b,7                     ; 8
.pad6:          djnz    .pad6                   ; 14 x6 + 9
                nop                             ; 5: 333

; tail 7: the next list
                ld      c,PSG
                outi
                outi
                outi                            ; 149
                ld      a,(SEQ)                 ; 14
                inc     a                       ; 5
                ld      (SEQ),a                 ; 14
                and     0x0F                    ; 8
                or      0xF0                    ; 8
                ld      c,a                     ; 5
                ld      b,0xFF                  ; 8
                ld      a,(bc)                  ; 8     the cart puts the next list at $9000
                ld      hl,LIST                 ; 11
                ld      a,(hl)                  ; 8
                or      a                       ; 5
                jp      nz,pcm_out              ; 11
                inc     hl                      ; 7
                ld      a,(hl)                  ; 8
                cp      4                       ; 8
                jp      nz,pcm_out              ; 11
                inc     hl                      ; 7
                nop                             ; 5
                nop                             ; 5
                ld      d,(hl)                  ; 8
                inc     hl                      ; 7
                jp      a_pcm.slot              ; 11: 331

; an ordinary list after the stream: the status read lets NMIs come again,
; so the wait for the frame after this list ends at the next vertical blank
pcm_out:        ld      a,(FRAMES)
                ld      (SEEN),a
                in      a,(VDP_CTRL)
                ld      hl,LIST
                jp      vop

; ---- setup ----------------------------------------------------------------
psg_init:       ld      a,0x9F
                out     (PSG),a
                ld      a,0xBF
                out     (PSG),a
                ld      a,0xDF
                out     (PSG),a
                ld      a,0xFF
                out     (PSG),a
                ret

vdp_init:       ld      hl,vdp_regs
                ld      b,16
                ld      c,VDP_CTRL
                otir
                xor     a                       ; clear all 16K
                out     (VDP_CTRL),a
                ld      a,0x40
                out     (VDP_CTRL),a
                ld      de,0x4000
.clr:           xor     a
                out     (VDP_DATA),a
                dec     de
                ld      a,d
                or      e
                jr      nz,.clr
                xor     a                       ; $1B00: no sprites
                out     (VDP_CTRL),a
                ld      a,0x1B | 0x40
                out     (VDP_CTRL),a
                ld      a,0xD0
                out     (VDP_DATA),a
                ret

; SGM detect: AY register readback. Write a pattern to reg 0 (tone
; period low), select it, read port $52; then a second pattern.
; Stock console: ports $50-$52 undecoded, readback won't match.
; Leaves AY muted (mixer off, volumes 0) when present. SGM RAM is
; deliberately NOT enabled (port $53): the cart does the work, and
; enabling it would move the kernel's stack/RAM (ADAM conflict too).
sgm_probe:      xor     a
                ld      (SGM_FLAG),a
                xor     a
                out     (AY_SEL),a      ; reg 0
                ld      a,0x5A
                out     (AY_WR),a
                xor     a
                out     (AY_SEL),a
                in      a,(AY_RD)
                cp      0x5A
                ret     nz
                xor     a
                out     (AY_SEL),a
                ld      a,0xA5
                out     (AY_WR),a
                xor     a
                out     (AY_SEL),a
                in      a,(AY_RD)
                cp      0xA5
                ret     nz
                ld      a,1
                ld      (SGM_FLAG),a
                ld      a,7             ; mixer: all off
                out     (AY_SEL),a
                ld      a,0x3F
                out     (AY_WR),a
                ld      b,3             ; volumes 8,9,10 = 0
                ld      c,8
.vol:           ld      a,c
                out     (AY_SEL),a
                xor     a
                out     (AY_WR),a
                inc     c
                djnz    .vol
                ret


; F18A detect + palette (v0.12/v0.7): unlock VR57=$1C twice (relock
; first, in case a previous plugin left it unlocked), SR1 ID via VR15
; (mask $E0), GPU self-modify probe as fallback (one MK1 firmware
; broke SR1). Stock chip: writes alias VR1/VR6/VR7, all rewritten by
; vdp_init right after; VR1 restored at once. If found: load palette
; 0 (VR47 data-port mode), 32 sprites/line, then RELOCK so the menu
; and next plugin inherit a stock-looking VDP (palette itself stays,
; it is in effect locked too). Flag reported to the cart in the spare
; bit 2 of the fire-buttons report ($FFD0+4), which cvin ignores.
f18a_probe:     ld      a,(SGM_FLAG)            ; bit 3 of the same report: an SGM
                rlca
                rlca
                rlca
                ld      (F18A_FLAG),a
                ld      hl,f18a_unlock
                ld      b,8
                ld      c,VDP_CTRL
                otir
                ld      a,0x01          ; VR15 = 1 (SR1); stock: VR7=1
                out     (VDP_CTRL),a
                ld      a,0x8F
                out     (VDP_CTRL),a
                in      a,(VDP_CTRL)    ; SR0 on stock, clears F
                in      a,(VDP_CTRL)    ; SR1 on F18A
                ld      d,a
                xor     a               ; VR15 = 0 again, mandatory
                out     (VDP_CTRL),a
                ld      a,0x8F
                out     (VDP_CTRL),a
                ld      a,d
                and     0xE0
                cp      0xE0
                jr      z,.found
                ld      a,0x10          ; GPU probe at VRAM $1C10
                out     (VDP_CTRL),a
                ld      a,0x1C | 0x40
                out     (VDP_CTRL),a
                ld      hl,f18a_gpu
                ld      b,10
                ld      c,VDP_DATA
                otir
                ld      a,0x1C          ; VR54 GPU PC high; stock VR6
                out     (VDP_CTRL),a
                ld      a,0xB6
                out     (VDP_CTRL),a
                ld      a,0x10          ; VR55 low = start; stock VR7
                out     (VDP_CTRL),a
                ld      a,0xB7
                out     (VDP_CTRL),a
                ld      b,0
.wait:          djnz    .wait
                ld      a,0x10
                out     (VDP_CTRL),a
                ld      a,0x1C
                out     (VDP_CTRL),a
                in      a,(VDP_DATA)
                cp      0x12            ; GPU overwrote its first word
                ret     nz              ; stock: vdp_init repairs regs
.found:         ld      a,(F18A_FLAG)
                or      4               ; fire-report bit 2
                ld      (F18A_FLAG),a
                ld      a,0xC0          ; VR47: palette mode, auto, idx 0
                out     (VDP_CTRL),a
                ld      a,0xAF
                out     (VDP_CTRL),a
                ld      hl,f18a_pal
                ld      b,32
                ld      c,VDP_DATA
                otir
                xor     a               ; VR47: data port back to VRAM
                out     (VDP_CTRL),a
                ld      a,0xAF
                out     (VDP_CTRL),a
                ld      a,32            ; VR30: all 32 sprites a line
                out     (VDP_CTRL),a
                ld      a,0x9E
                out     (VDP_CTRL),a
                xor     a               ; relock (any VR57 write)
                out     (VDP_CTRL),a
                ld      a,0xB9
                out     (VDP_CTRL),a
                ret
f18a_unlock:    DB      0x00,0xB9, 0x1C,0xB9, 0x1C,0xB9, 0x80,0x81
f18a_gpu:       DB      0x02,0x00,0x12,0x34,0xC8,0x00,0x1C,0x10,0x03,0x40
f18a_pal:       DB      0x00,0x00,0x00,0x00,0x02,0xD4,0x05,0xD6,0x04,0x5F,0x07,0x6F,0x0D,0x54,0x04,0xDE,0x0F,0x54,0x0E,0x43,0x0F,0x83,0x0F,0xD4,0x00,0x62,0x0E,0x4D,0x0A,0xAA,0x0F,0xEC

; Graphics II, display off until the VRAM is clear; names $1800, colours
; $2000, patterns $0000, sprite attributes $1B00, sprite patterns $3800,
; backdrop black
vdp_regs:       DB      0x02,0x80, 0x80,0x81, 0x06,0x82, 0xFF,0x83
                DB      0x03,0x84, 0x36,0x85, 0x07,0x86, 0x01,0x87

; ---- ADAM keyboard ---------------------------------------------------------
; On a real ADAM in ColecoVision mode EOS never ran, so the master 6801
; / AdamNet is initialised here the way EOS HARD INIT does: PCB at
; $FEC0, hard reset, clock sync ($81/$82), one keyboard DCB at $FEC4,
; status request, then a 1-byte character read left armed. The key byte
; is DMA'd by the master into ADAM_KEYBUF (lower RAM), so tail 4's poll
; only checks the DCB status and re-arms. No EOS code is called.
; Detection: MIOC (port $7F) readback must track two config writes.
; A floating bus reads back the IN's high address byte ($55 here), not
; the config, so a stock console (SGM included: its ports are $50-$53)
; fails the probe before anything is written to $FEC4. The probe runs
; from ROM with no stack use while the lower half is swapped, NMI still
; off (vdp_init left VR1=$80; start enables NMI after this returns).
adam_init:      xor     a
                ld      (ADAM_ON),a
                ld      (ADAM_GOT),a
                ld      (ADAM_KEYBUF),a
                ld      a,0xA0                  ; status 0: no ADAM
                ld      (ADAM_REP_SS),a
                ld      hl,adam_stub_src
                ld      de,ADAM_STUB
                ld      bc,adam_stub_len
                ldir
                ld      a,0x0E                  ; lower expansion RAM, cart upper
                out     (0x7F),a
                ld      a,0x55
                in      a,(0x7F)
                and     0x0F
                cp      0x0E
                jr      nz,.noadam
                ld      a,0x0F                  ; ColecoVision mode
                out     (0x7F),a
                ld      a,0x55
                in      a,(0x7F)
                and     0x0F
                cp      0x0F
                jr      nz,.noadam
                jp      adam_stub_init          ; RAM stub, jumps back
.noadam:        ld      a,0x0F                  ; restore, in case it is an ADAM
                out     (0x7F),a
adam_init_done: ret

; The RAM stub: poll (tail 4) and init. Assembled for $7100, copied by
; adam_init. It must run from lower RAM: config 3 maps upper internal
; RAM over the cartridge, lower half (stub, stack, OS-7) unchanged.
adam_stub_src:
                PHASE   ADAM_STUB
adam_stub_poll: ld      a,(ADAM_ON)             ; 14: 3 if polling, else 0
                or      a                       ; 5
                jr      z,.noadam               ; 13 / 8
                out     (0x7F),a                ; 12: A=3, upper internal RAM
                ld      a,(0xFEC4)              ; 14: keyboard DCB status
                cp      0x80                    ; 8
                jr      c,.pending              ; 13 / 8: read still armed
                jr      nz,.err                 ; 13 / 8: no-key/error, re-arm
                ld      (ADAM_GOT),a            ; 14: A=$80, key in ADAM_KEYBUF
.rearm:         ld      a,1                     ; 8
                ld      (0xFEC7),a              ; 14: DCB+3 length = 1
                ld      a,4                     ; 8
                ld      (0xFEC4),a              ; 14: DCB+0 = read
.pending:       ld      b,4                     ; pad to harvest length
.ppad:          djnz    .ppad
                nop
                ld      a,0x0F                  ; 8
                out     (0x7F),a                ; 12: cartridge back
                jp      adam_tail4_done         ; 11
.err:           jr      $+2                     ; 13: pad to harvest length
                jr      .rearm
.noadam:        ld      b,8                     ; pad only: stock console
.pad:           djnz    .pad
                nop
                nop
                jp      adam_tail4_done
adam_stub_init: ld      a,3
                out     (0x7F),a                ; upper internal RAM
                ld      hl,0xFEC0               ; zero PCB + DCB area
                ld      de,0xFEC1
                ld      bc,127
                ld      (hl),0
                ldir
                ld      a,0xC0                  ; PCB+1/+2: PCB at $FEC0
                ld      (0xFEC1),a
                ld      a,0xFE
                ld      (0xFEC2),a
                ld      a,1
                ld      (0xFEC3),a              ; PCB+3: one active DCB
                ld      a,0x0F                  ; AdamNet hard reset
                out     (0x3F),a
                ld      bc,1000                 ; ~8 ms
                call    adam_delay
                xor     a
                out     (0x3F),a
                ld      bc,23800                ; ~200 ms: roll call
                call    adam_delay
                ld      a,1                     ; sync Z80 clock
                ld      (0xFEC0),a
                call    adam_wait_pcb
                cp      0x81
                jr      nz,adam_stub_fail
                ld      a,2                     ; sync master clock
                ld      (0xFEC0),a
                call    adam_wait_pcb
                cp      0x82
                jr      nz,adam_stub_fail
                ld      a,1                     ; keyboard DCB at $FEC4
                ld      (0xFEC4+16),a           ; +16 device 1 (keyboard)
                ld      (0xFEC4+17),a           ; +17 max length 1
                ld      (0xFEC7),a              ; +3 length 1
                ld      a,ADAM_KEYBUF & 0xFF
                ld      (0xFEC5),a              ; +1/+2 buffer: lower RAM
                ld      a,ADAM_KEYBUF >> 8
                ld      (0xFEC6),a
                ld      a,1                     ; status request
                ld      (0xFEC4),a
                call    adam_wait_dcb
                cp      0x80
                jr      nz,adam_stub_fail
                ld      a,1                     ; arm the first character read
                ld      (0xFEC7),a
                ld      a,4
                ld      (0xFEC4),a
                ld      a,3
                ld      (ADAM_ON),a
                ld      a,0xA4                  ; status 1, seq 0
                ld      (ADAM_REP_SS),a
                ld      a,0x0F
                out     (0x7F),a
                jp      adam_init_done
adam_stub_fail: ld      a,0xA8                  ; status 2: ADAM, no keyboard
                ld      (ADAM_REP_SS),a
                xor     a
                ld      (ADAM_ON),a
                ld      a,0x0F
                out     (0x7F),a
                jp      adam_init_done
; poll PCB+0 / DCB+0 until >= $80, ~100 ms timeout; A = status (0 on
; timeout, which matches no expected value). Runs in RAM, config 3.
adam_wait_pcb:  ld      hl,0xFEC0
                jr      adam_wait
adam_wait_dcb:  ld      hl,0xFEC4
adam_wait:      ld      bc,6000
.loop:          ld      a,(hl)
                cp      0x80
                ret     nc
                dec     bc
                ld      a,b
                or      c
                jr      nz,.loop
                xor     a
                ret
adam_delay:     dec     bc                      ; ~30 T a turn
                ld      a,b
                or      c
                jr      nz,adam_delay
                ret
                DEPHASE
adam_stub_len   EQU     $ - adam_stub_src
                ASSERT  adam_stub_len < 0x300   ; stub below the $7400 stack

                ASSERT  $ <= LIST                ; (the kernel below its list)
                SAVEBIN "vzkernel.bin",0x8000,0x4000
