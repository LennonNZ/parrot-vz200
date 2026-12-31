# VZ200 / VZ300 + BennVenn SD for Parrot Cart

Dick Smith VZ200/VZ300 (VTech Laser 210/310) emulator plugin for the
Parrot Cart ColecoVision SD cartridge, with emulation of the BennVenn
VZ300 SD Loader so programs written for that hardware can stream files
from the Parrot Cart's own SD card. VZ200 and VZ300 are trademarks of their owners. This plugin isn't
made or approved by them.

![Menu](screenshots/menu.svg) ![VZANITY](screenshots/vzanity.svg) ![BASIC](screenshots/basic.svg)

## Controls

- ADAM keyboard (real ADAM only, v0.9.3): full VZ keyboard in BASIC
  and games; arrows = Q/A/O/P, SmartKeys I-VI = 1-6, Backspace/Delete
  = VZ rubout (CTRL+M then CTRL+;; CTRL+H types CLS), CTRL+letter =
  CTRL+letter. Menu: arrows + Return. Lowercase types uppercase, as
  with USB. The kernel initialises AdamNet itself at start-up (EOS
  never runs in ColecoVision mode); on a stock ColecoVision nothing
  changes. ADAM takes precedence over the Pencil scan below.
- Pencil II keyboard (v0.9.5, experimental): the built-in keyboard
  types into VZ BASIC and games — letters/digits/symbols as
  labelled, CR = Return, SHIFT+cursor-left = Backspace, cursors =
  Q/A/O/P, CODE+key = CTRL+key, FUNC+L/K/J = / ? @ (other FUNC
  keyword codes are not typed). **Off by default**: on a stock
  ColecoVision the matrix ports alias the controllers and would
  phantom-type, so hold Coleco keypad `#` about a second to toggle
  it (menu and status lines show `PENCIL KB ON/OFF`); if the kernel
  finds the Pencil BIOS string at start-up it turns on by itself.
  Menu: cursor up/down + CR. **This kernel has a Coleco header a
  Pencil BIOS would reject direct** — the realistic path is a
  PEN-621 Coleco adaptor in the Pencil (I/O pass-through unproven)
  or a future Pencil-header kernel. No direct-boot claim. One key
  at a time, no auto-repeat; SHIFT+CODE reads as FUNC.
- USB keyboard (powered hub): full VZ keyboard; arrows follow the
  stick scheme below
- Coleco stick / USB arrows: keypad `*` toggles scheme (v0.9.4) —
  default Q/A/O/P + W/S/D (VZTYPE), or Q/A/M/comma alone
  (FOX FORCE FIVE / PLUMMET; in that scheme right fire = W).
  Sending all schemes at once paused Fox Force Five on stick-Right
  (P = pause) and called a wingmate on Up (W). 'A' can only be
  Down, so a W/A/S/D-only game loses stick-Left; USB 'A' still works
- Left fire: space
- Right fire: return
- Coleco keypad: digits, `*` shift (tap also toggles stick scheme),
  `#` ctrl (hold ~1 s toggles Pencil keyboard, above)
- RESET, or both fire + `*` held 2 seconds: back to menu

## Install

1. Copy `VZ200.CVP` to `/PLUGINS` on the Parrot Cart SD card.
2. Make a `/VZ200` folder. All three ways work, mix them freely:
   - **Single `.VZ`**: drop `OCTO.VZ` / `VZTYPE.VZ` straight in
     `/VZ200` (or open it from anywhere on the card).
   - **Unzipped**: `/VZ200/HALCYON/HALCYON.VZ` + `HALCYON.DAT`
     together in a subfolder (two levels deep scanned). Opening a
     `.VZ` from a folder outside `/VZ200` also scans that folder, so
     its sibling `.DAT` is found.
   - **Zip as given**: `HALCYON-sd.zip` / `VZANITY-sd.zip` in
     `/VZ200`, no unzipping — `.VZ`/`.DAT` stream from the zip
     (stored/deflate, 171 MB `.DAT` inflates through a 32K window,
     never extracted whole). Menu shows these as `NAME.VZ [ZIP]`.
     A big deflated `.DAT` (over 4 MB) gets a checkpoint index the
     first time it boots — the screen shows `INDEXING ZIP ... %`,
     then `SAVING INDEX ... %` — cached in `/VZ200` as
     `<zip-name>.ZX00` parts (HALCYON: four parts, about 2.7 MB
     total). Later launches just load it. Without it, HALCYON's
     jumps around its `.DAT` each re-inflated tens of MB and froze
     the picture for seconds; with it, any seek discards at most
     2 MB. Delete the `.ZXnn` parts to force a rebuild.
   The same game can be on the card both unzipped and zipped: the
   virtual BennVenn card puts the booted copy's own `.DAT` first, so
   duplicate names don't cross-wire.
3. Open a `.VZ` or `.zip` from the menu, or start the plugin on its
   own and pick from the list with stick + fire. **If a BASIC ROM is
   present (below) and no file is selected, starting the plugin on
   its own boots straight to the BASIC prompt** — USB keyboard for
   typing, Coleco stick/keypad mapped as in Controls. To run a file
   instead, open the `.VZ`/`.zip` from the cart menu.

Optional: a 16K BASIC ROM you own, as `/BIOS/VZ200.ROM` (or
`/BIOS/VZ300.ROM`, `/BIOS/vz300.rom`, `/VZ200/VZ.ROM`). No ROM is bundled. Machine-code
`.VZ` files (type F1, most games/demos) run without one; BASIC `.VZ`
files (type F0) and anything calling ROM routines need it.

## BennVenn SD emulation

Programs see the BennVenn interface: port 55 RAM map (bit 0: VZ200
$9000 / VZ300 $B800 expansion), port 56 SPI config (bit 0 chip-select,
bit 1 fast clock — worked out from the HALCYON loader), port 57 SPI
data, port 58 bank/EPROM control. Behind it is a virtual FAT32 card
(MBR + partition, 8 sectors/cluster, 2 FATs) whose files are the
`.VZ`/`.DAT`/`.ROM`/`.BIN` files found in `/VZ200`. Metadata sectors
are generated on the fly and file data sectors are read from the real
card as asked, so a 171 MB `.DAT` streams — it is never loaded whole.
Writes to the virtual card are dropped, not saved.

The BennVenn DOS entry points $5F00 (open file named at HL) and $5F03
are emulated (HLE): $5F00 looks the name up in the virtual card
(trying `.DAT`/`.VZ` extensions), returns its starting LBA at
$FB06–$FB08, size at $FB09–$FB0C, ($FB03)=1 found, ($FB05)=0, and
copies the file's first sector to the buffer at ($FB80) — all as the
HALCYON loader expects. A real `VZDOS.VZ` is not run.

## Tested (host build of the same core, screenshots in `screenshots/`)

- OCTOCHROME (`OCTO.VZ`): runs, title/scroll/colour bars.
  `screenshots/octochrome.mp4` is 25 s of host output at 50 fps.
- VZANITY: menu renders correctly ("VZANITY / THE STREAM THAT ATE MY
  VZ"). Its per-scanline latch effects and 31 kHz speaker audio will
  not reproduce faithfully here (see limits).
- VZ-TYPE (`VZTYPE.VZ`, VZ300+BennVenn shoot-'em-up, not a typing
  program): title sequence, music, SPACE starts, STAGE 1 gameplay
  with Q/A/O/P movement and fire. `screenshots/vztype-*.png`.
- ZIP packs as given: `HALCYON-sd.zip` and `VZANITY-sd.zip` opened
  directly, every entry inflated and CRC-checked against the zip
  (including the full 171 MB `HALCYON.DAT`), random seeks verified,
  VZANITY booted and played from inside its zip.
  `screenshots/zip-vzanity.png`.
- HALCYON: loader opens `HALCYON.DAT` via the DOS HLE, walks the
  virtual FAT chain, streams and passes its checksum verification,
  reaches the game stage — then crashes later in streamed code
  (same from loose files or zip; zip data itself is CRC-proven).
  Partial, not yet playable. Honest status, not a claim it works.

## Limits

- No BASIC ROM bundled; F0 BASIC programs need your own ROM (above).
- Video is frame-based: MC6847 MODE 0 text/semigraphics and MODE 1
  128x64, both colour sets, scaled to Coleco 256x176 with two
  colours per 8-pixel segment. Mid-frame latch changes are
  reproduced per row from the completed frame's latch timeline
  (v0.9.6; split position approximate), but VRAM is read at frame end,
  so mid-frame VRAM rewrites are not.
- Sound is the real speaker waveform sampled at 10,749 Hz
  through the PSG-as-DAC kernel sample stream (v0.9.0, from
  YARG v0.24.0): 180 samples a list, every sample exactly 333 T,
  lists running into each other with no boundary hold. The signed
  differential level (latch bit0 - bit5) is area-averaged 2x a
  sample and FIR anti-alias filtered (fc 4.6 kHz). 31 kHz sample
  tricks (VZANITY) still will not sound exact. In silence a faded
  gate removes the parked carrier. Picture is 704 bytes a list
  (was 870), so heavy frames converge a little slower.
- Keyboard matrix positions for a few keys are inferred from manual
  tables; letters/digits/space/return/shift/ctrl are the tested set.
- Virtual-card writes are dropped. DOS HLE covers $5F00/$5F03 only;
  other VZDOS calls and the DOS CLI are not emulated.
- Cassette loading/saving is not emulated; `.VZ` files load directly.
- v0.3.0 is rewritten on the frame kernel (cvframes), as the
  developer docs recommend for emulators: the plugin owns VRAM
  pattern/colour tables and sends one diff list per TV frame
  (about 1.8 KB max, inside the blank/list budgets), menu included.
  Real-cart feedback on the old screen-kernel builds was random
  blocks / garbling (v0.2.0-v0.2.2); v0.3.0 itself is host,
  simulator and MAME-replay tested only - real-cart test pending.

## Credits

- Parrot Cart plugin template and SDK, by the Parrot Cart
  contributors, MIT: <https://github.com/plasticbugs/parrot-plugin-template>
- Raspberry Pi Pico SDK, BSD 3-Clause:
  <https://github.com/raspberrypi/pico-sdk>
- TinyUSB, by Ha Thach and contributors, MIT:
  <https://github.com/hathach/tinyusb>
- The Z80, VZ200/VZ300, virtual FAT and ZIP/inflate code in `src/`
  was written for this plugin. Hardware facts came from the sources
  listed below; no emulator core was copied.

## License

MIT. See `LICENSE`. `THIRD-PARTY.md` lists the parts that came from
other projects.

Source: https://github.com/LennonNZ/parrot-vz200

## Sources

- VZ200/VZ300 Technical Reference Manuals (memory map, latch,
  keyboard): archive.org VZ200/VZ300 manual collections.
- MAME `vtech1` driver (hardware layout cross-check).
- BennVenn VZ300 SD Loader product page (ports 55–58, RAM map,
  VZDOS behaviour): bennvenn.myshopify.com/products/vz300-sd-loader
- `.VZ` file format: vz200.org software page; header layout verified
  against OCTO.VZ / HALCYON.VZ / VZANITY.VZ.
- MC6847 modes: Motorola MC6847 datasheet summaries (devster
  mc6847.html, CoCo VDG mode guides).
- SPI config bit meanings and DOS HLE contract: reverse-engineered
  from the HALCYON loader code, as noted above.

## v0.2.3 (real-cart random-blocks debug)
Craig's cart: random character blocks before/after start screen, all
programs (host/sim fine). Suspects: core0 solid hammer (Z80 frame +
canvas encode) starving core1's SRAM bus serving, 4K list bursts, and
PSRAM/USB init before first HELLO (examples init PSRAM in-loop, SD
after first screen). v0.2.3: 1K list cap, VZ frame in 4 paced slices
with cvk_task between, PSRAM/USB deferred until first screen acked,
idle sleep_us(1000). Also VZDIAG-v0.2.3.CVP: staged diagnostic, fire
advances 0 static -> 1 USB -> 2 PSRAM -> 3 SD -> 4 SRAM hammer 4K
lists -> 5 hammer 1K paced. First garbled stage isolates the fault.
Not yet proven on real cart.

## v0.2.4 (all file paths + BASIC boot)
Audit/fixes: launched `.VZ` outside `/VZ200` now scans its folder for
sibling `.DAT`; scan depth two subfolders; duplicate loose+zip names
group-preferred in virtual FAT (menu labels zip copies `[ZIP]`);
virtual root directory now spans all 8 sectors (was 16 files max);
512-byte sector cache so re-reads don't re-hit SD or restart zip
inflate while screen lists go out. BIOS present + no file selected =
boot to BASIC prompt (cold boot PC=$0000, RAM cleared, keyboard live).
Host path tests (`test/paths_test.c`, screenshots `path-*.png`):
single OCTO/VZTYPE, unzipped VZANITY, zip VZANITY, both-at-once
VZANITY all reach identical state; HALCYON loose and zip both stream
then hit the known later crash (pc=$0002, unchanged). BASIC tested
with a synthetic stub ROM only (`test/basic_test.c`,
`path-basic-stub.png`: prompt printed, key matrix echo works) — no
real ROM was available in the workspace and none is bundled, so real
BASIC prompt needs Craig's ROM + cart test.

## v0.2.5 (real VZ300 ROM tested)
Craig supplied his 16K `vz300.rom` (not bundled). Host test
`test/vz300_basic_test.c`: boots no-file to VIDEO TECHNOLOGY /
BASIC+V2.1 / READY, `PRINT 2+3` -> 5, FOR/NEXT program -> 1 4 9
(`screenshots/vz300-basic-prompt.png`, `vz300-basic-program.png`).
Keyboard matrix was wrong in the manual-derived table (R/E, 3/4 etc
swapped, PRINT typed as PEINT, E/3 dropped): remapped empirically
against the real ROM (`test/keyprobe*.c`), SHIFT=row2col2,
CTRL=row1col2, RETURN=row6col2, space row4col4, and shifted symbols
(+ * = ? / etc) now type via USB keyboard. `/BIOS/vz300.rom`
(lowercase) accepted explicitly. Real-cart test still Craig's.

## v0.2.6 (developer-docs audit)
Audited against the Parrot Cart developer portal and kit docs
(plugin-rules, readme-spec, release-checklist, icons, screenshots,
features, examples). Fixed: launched file opened through
`cvsd_open_launched()` not by path; status line inside the 8-pixel
TV margin; no-files screen shows files wanted + controls;
screenshot-1 is the plugin's own screen (was the HELLO template);
filled 2-pixel icons with separate file icon + LINK_DEPENDS;
README controls first, Credits, License, trademark line, source
note; RELEASE_NOTES.md added. Still open: this is an emulator on
the screen kernel where the docs recommend the frame kernel;
long SD/zip steps can block the loop past 100 ms; idle
`sleep_us(1000)`; plugin tests are not in `test/run.sh`; built
`.CVP` files sit in this folder for Craig to copy, which
check-release flags for a public repository.

## v0.2.6 (HALCYON crash fixed)
Root cause: port 55 bit2 is the expanded-RAM bank (same bank as
port 58 bit2) and was ignored. HALCYON loads 16K to $C000 with
port55=7; in the wrong bank that overwrote its FAT extent table at
$F800, so the next extent lookup produced LBA 69/768 (zeros) loaded
to $A800 and execution slid through zeros to $0000 (pc=$0002).
Fix in `vz_out`: port 55 bit2 syncs the exp bank, port 58 bit2
syncs back. Host-tested loose and zip (identical final state,
pc=$8140, title + attract gameplay, `screenshots/halcyon-title.png`,
`halcyon-gameplay.png`, `halcyon.mp4` 25s with sound via
`test/halcyon_capture.c`); VZANITY zip, VZTYPE, OCTO regression
pass. Real-cart test still Craig's.

## v0.3.0 (frame kernel rewrite)

Rewritten from the screen kernel to cvframes per the developer
docs/examples/frames: want/shown pattern+colour tables, diff list
per frame, PSG bytes every frame, menu/file picker in the same
kernel, VZ run at 3.58 MHz/60 per TV frame with the 50 Hz IRQ on
5 of 6 frames, sound from speaker edges. RAM free below the limit
rose from about 18 KB to about 88 KB.

Testing (docs/testing.md + docs/simulator.md): added to
test/run.sh (vz200-empty, vz200-octo, vz200-vzanity-zip,
vz200-basic; Craig's files in gitignored test/user/, skipped if
absent). Host models pass, lists inside blank/frame budgets
(longest blank about 14,014T of 15,960, list about 55,788T of
59,736), and MAME replay of the real kernel shows the same
picture (all lists run). Simulator --headless --strict --card
passes menu, OCTO, VZANITY zip, HALCYON zip and BASIC typing,
with screenshots/sim-*.png and .wav (sound present, peak 2786).
Host frame test also covers VZTYPE. Real-cart test still pending:
copy VZ200-v0.3.0.CVP (or VZ200.CVP) to /PLUGINS, try menu,
OCTO, VZANITY zip, HALCYON zip, BASIC.

VZANITY vs the reference video (youtube 4HApUSpcRSw): known gaps
are mid-frame/per-scanline latch changes not reproduced (frame
snapshot only), Coleco two-colours-per-8-pixels quantising of the
MC6847 colours, and tone-estimated sound instead of sample-exact
speaker output. Colours, tunnel geometry and music timing follow
the program; exact per-scanline palette tricks will differ.

## v0.4.0 (real-cart slow + sound wrong)

Craig on hardware: slow, sound quite wrong. Two root causes found.
Sound: the speaker test was XOR of latch bits 0/5, which stays true
while toggling 0x01<->0x20 (BASIC SOUND, most music), counting no
edges; and one estimated pitch a frame cannot carry PWM/sample
music. Now the signed differential level is area-averaged in 100
slices a list and played as samples through the PSG-as-DAC in
back-to-back lists (5945 Hz, DC-blocked), as examples/samples does.
Speed: the picture was re-rendered and re-encoded from scratch
every list (176 rows through a per-pixel colour counter) even when
nothing changed, and every Z80 memory access was a function call.
Now VRAM/latch writes mark the picture dirty and unchanged lists
skip encoding entirely, encoding writes Coleco pattern/colour
bytes directly, the menu/status render only on change, and Z80
memory access is inline. Still 150 MHz (no CLOCK 200: bus safety). armcount (tools/armcount,
test/bench.c): OCTO lists 20.81 ms average before the encode/inline
work, 14.56 ms (87% of a list, 0 late) after; VZTYPE 12.16 ms.
Host-verified: direct encode decodes pixel-identical to the old
encoder (OCTO/VZTYPE), BASIC PRINT/FOR-NEXT with Craig's ROM.
Simulator --headless --strict: menu/BASIC/OCTO/VZTYPE/VZANITY zip
steady after the boot scan (~32 repeated lists while scanning),
HALCYON zip still repeats many lists while streaming sectors from
the zip (inflate on demand). test/run.sh could not run here
(mkfs.fat missing), no MAME replay this round. Real-cart test is
Craig's: speed, sound pitch/timbre, any garbling.

## v0.5.0 (HALCYON zip streaming stalls)

Craig: "try and fix halcyon". Traced HALCYON's sector reads from
its zip: it jumps 0.5 MB -> 29.5 MB in the 171 MB .DAT at about
9 s and similar jumps every attract loop, re-reads earlier sectors
while verifying (about 80 inflate restarts in the first 10 s), and
streams about 175 sectors/s in between. The old inflate discarded
about 1.2 MB/s on the cart (armcount, SRAM window; the real window
was in PSRAM, slower), so one jump was a ~25 s frozen list.

Fixes: bulk/table-driven inflate (about 4.9 MB/s armcount) with
the 32K window in SRAM; a 1024-sector PSRAM sector cache so
re-reads never restart inflate; and a checkpoint index for big
deflated entries (inflate state + window every 2 MB in PSRAM),
built once with an on-screen progress percentage and cached on
the card in /VZ200 as <zip-stem>.ZXnn parts, validated by header
fields and a checksum on load. Any seek now discards at most
2 MB (about 0.4 s). Also FRAME_LIST_T +60: a HALCYON sample list
could land 7T short of a frame (simulator --strict).

Tested: host CRC of every entry in both packs matches the zips;
200 random checkpoint seeks match no-index reads on both packs;
stored/dynamic/fixed synthetic zips CRC-check. Simulator
--headless --strict, HALCYON zip as given: first run indexes,
saves four .ZX parts and boots; second run loads the index,
180 s strict-clean, repeated lists down from 3348 to 329, title/
attract on screen. OCTO, VZTYPE, VZANITY zip (indexes, one part)
and BASIC strict-clean. RAM free below the limit 2,688 bytes.
Real-cart test is Craig's: first HALCYON launch indexes (expect
tens of seconds once), later launches load the index; attract
jumps should be brief pauses, not freezes. If the index cannot
be saved the status line says INDEX NOT SAVED - CHECK SD and it
rebuilds next launch; unzipping the .DAT loose also avoids it.

## v0.6.0 (USB keyboard + idle carrier, found testing all files)

Testing every supplied file on v0.5.0 (simulator --headless
--strict, realistic card, audio analysed per file) found two
faults. (1) USB keyboard: a VZ key was set only on the USB event
and the pad code then cleared W/A/S/D, space, RETURN and digits
every frame, so held USB keys died a frame later (USB space would
not start VZ-TYPE); and the US shift modifier was copied to VZ
SHIFT, so '=' typed '-' and uppercase letters typed VZ graphics
characters in BASIC. Now held ASCII characters are re-applied
after the pad each frame and VZ SHIFT is whatever the held
characters need on the VZ matrix (standalone shift still gives
VZ SHIFT; shift+letter graphics characters are the trade-off).
(2) Idle audio: a constant DAC level left the parked period-1
PSG tones at mid amplitude -- a 111.9 kHz carrier through menus,
zip indexing and BASIC idle, aliasing to an audible 15.86 kHz
whine in 48 kHz captures. A list whose samples are constant
(range <= 2) now sends silence attenuations instead.

Tested v0.6.0, simulator --strict, videos with sound in
screenshots/test-all-2026-12-31/ (host capture, lists.bin decoded
at 59.94 fps, sim WAV high/low-passed and peak-normalised):
OCTO 25 s, VZTYPE 28 s (USB space starts, Stage 1 gameplay),
HALCYON zip 28 s cached index (first launch re-indexed from no
.ZX parts, four parts saved, music from ~70 s of sim time;
attract gaps max 0.65 s), VZANITY zip 28 s cached (first launch
indexes one part, ~9.5 s of repeated lists) and unzipped folder
28 s, BASIC 30 s (PRINT 2+3, FOR/NEXT squares, SOUND I*5,5
rising 140/188/248/332/444 Hz). Audio: no clipping, DC ~0,
silence now true silence, pitch/tempo motifs match the prior
host captures. RAM free below the limit 2,276 bytes. Real-cart
test still Craig's.

## F18A

If the console has an F18A (or Pico9918) VDP, the kernel detects it at
start-up (unlock + status-register ID, GPU probe as fallback), loads
the true MC6847 palette onto the colour indices the VZ screen uses
(buff, dark-green/orange text backgrounds, proper yellow/cyan), sets
32 sprites a line, relocks, and the menu title shows F18A. Stock
TMS9918A: probe writes alias registers 1/6/7 and are repaired by the
normal VDP init; picture unchanged. Palette stays loaded after exit
until power-off, so the cart menu keeps VZ-tinted colours.

## v0.8.0 (audio static/hiss/crackle)

Craig on the real cart: a lot of static, VZANITY included.
Measured on the v0.7.0 chain, four faults stacked:

1. DAC partial sums. A sample's three volume writes land 52 T
   apart; with one fixed triple per level the two partial sums
   held between writes can be most of full scale from the level
   on a big jump -- a click at every sample change. Modelled
   error/signal on random levels (sample/PWM music): -8.7 dB
   fixed triple/order, -14.2 dB best write order, -17.6 dB
   choosing among 16 candidate triples per level
   (candidate triples generated per sample; a table does
   not fit RAM) plus best order,
   -18.0 dB for all 4096 triples. Now candidate + order.
2. Aliasing. One box average a sample (sinc, -13 dB sidelobes)
   folded square harmonics and VZANITY's 31 kHz PWM into band.
   Now 4x sub-averages through a 25-tap Blackman windowed-sinc
   FIR (fc 2.6 kHz: -0.3 dB at 1 kHz, -2.5 dB at 2 kHz,
   -16 dB at 3.5 kHz, -59 dB at 5 kHz). In-band spectral
   flatness in sim captures fell 25-30% (OCTO 0.259 -> 0.195,
   VZANITY 0.154 -> 0.109); BASIC tone non-harmonic in-band
   energy -11.6 -> -13.8 dB. Level-matched before/after WAVs
   (7.5 kHz low-pass, RMS matched) in `screenshots/audio-v080/`:
   VZANITY crest factor drops (peak 0.265 -> 0.150 at equal RMS).
3. Asymmetric DC block: `dc += (avg-dc)>>6` never rises for a
   difference under 64 but always falls -- a +-200 sine came out
   mean +31, peaks +234/-171; idle +256 settled 63 high, idle
   -256 at 0. Now fractional and symmetric.
4. Sample timing: fills landed 0-31 T early (jitter -30 dB at
   1 kHz, -24 dB at 2 kHz) and the last sample of each list was
   held 1215 T (2.04 periods). Intervals are now exact
   (616 T, park pairs as exact filler, period 61899 T,
   5783 samples/s, boundary hold 933 T near the 796 T overhead
   floor; sim lists measure a constant 61592 T by MAME costs,
   zero variance). Picture bytes a list rise (~800 -> 870) and
   the longer period is CPU headroom. Slices also run to
   absolute cycle targets: the old per-slice overshoot ran the
   VZ ~0.7% fast (BASIC SOUND 20 measured 331.8 Hz, now
   330.0 Hz). Idle silence is a faded gate with hysteresis
   (30 quiet lists, 128-sample ramps) instead of the v0.6.0
   whole-list switch, which clicked on quiet material; BASIC
   idle is true silence in the sim capture. The 111.9 kHz DAC
   carrier while sound plays is inherent to the PSG-as-DAC.

Tested v0.8.0, simulator --headless --strict, realistic card:
OCTO 20 s, VZANITY zip 30 s (fire starts), BASIC 20 s (SOUND
20,5, then silence), HALCYON zip first launch indexes (four
.ZX parts) and boots, cached 30 s strict-clean. Repeated lists
at boot unchanged (OCTO 26, VZANITY 36, BASIC 25, all boot
scan). F18A and keyboard paths untouched. Host/simulator
tested only; real-cart static verdict is Craig's.

## v0.9.0 (kernel sample stream, YARG audio fix)

The YARG v0.24.0 audio fix applied here: custom kernel command 4
sample stream (176 picture slots + 4 tail slots, 333 T a sample,
10,749 samples/s, gapless between lists; v0.8.0 was 100 samples
at 5,783/s with a 933 T boundary hold once a list), the movie
player's 256 DAC levels (src/pcm_table.h, tone 2 first), speaker
level area-averaged 2x and FIR anti-aliased at fc 4.6 kHz
(-0.2 dB at 3 kHz, -72 dB at 7 kHz), symmetric DC block and the
v0.8.0 faded idle gate kept. F18A palette/probe kept; SGM AY is
probed by the kernel and muted in the tail (no AY sound used).
Simulator model updated to match (test/host/host.c stream model,
sim/psg.c anti-alias low-pass, both from YARG).

Tested v0.9.0, simulator --headless --strict, Craig's files as
given on a realistic card: OCTO 20 s, VZTYPE 28 s (fire starts),
VZANITY zip 60 s (cached index, fire starts demo), BASIC 20 s
(PRINT 2+3), HALCYON zip first launch indexes + 180 s, cached
100 s. All strict-clean, lists a constant 59,940 T, repeated
lists only at boot scan / HALCYON streaming. Audio peak 0.309,
no clipping; active seconds OCTO 19/19, VZTYPE 11/27, VZANITY
53/59, HALCYON 88/99, BASIC 3/19. Videos + WAVs + screenshots
in screenshots/audio-v090/. RAM 3,128 bytes free. Host/simulator
tested only; real-cart verdict is Craig's.

## v0.9.2 (PLUMMET)

PLUMMET-sd.zip as given crashed to BASIC after LOADING: its own SD
routine, copied into the DOS SRAM, starts at $5EFC, so executing
through $5F00/$5F03 (its LD B,5 / CALL $5F2A bytes) tripped the
VZDOS HLE, which popped a data word as the return address. The HLE
now only intercepts a real CALL $5F00/$5F03 (CD 00 5F / CD 03 5F
before the stacked return address), never fall-through. Stick and
USB arrows also send M/comma (PLUMMET's Q/A/M/comma roll keys;
O/P alone left Left/Right dead there).

Tested v0.9.2, simulator --headless --strict, zip as given in
/VZ200: first launch indexes the 195 MB .DAT (four .ZX parts),
cached launch loads, title, fire starts Course 1-1, stick
down+right/right/down/left/up rolls the marble (over the edge,
respawn), fire brakes. Audio peak 0.247, no clipping, title and
rolling sound present. Video + screenshots in
screenshots/plummet-v092/. OCTO/VZTYPE 20 s and HALCYON host
regression clean. Host/simulator tested only; real-cart verdict
is Craig's. Note PLUMMET saves progress to the SD card on real
hardware; virtual-card writes are still dropped here.

## v0.9.3 (ADAM keyboard)

The real ADAM keyboard now types into VZ BASIC (and games generally).
There is no Parrot SDK ADAM-keyboard support and EOS is not resident
in ColecoVision mode, so the kernel does EOS HARD INIT itself at
start-up: MIOC readback probe (stock console/SGM fails it before
anything is written), RAM stub at $7100 maps upper internal RAM over
the cartridge (OUT ($7F),3), PCB at $FEC0, AdamNet hard reset, clock
sync, one keyboard DCB at $FEC4, status request, 1-byte character
read left armed (key DMA'd into lower RAM). Each sample-stream list
polls/re-arms in a new tail slot and reports key hi/lo + status/seq
in controller 2's report slots (plugin built CONTROLLER2; no second
pad is read). Picture slots 176 -> 173 to keep 180 samples/list.
Plugin queues character events and holds each on the VZ matrix 6
lists, releases 6 (BASIC debounce). No-PSRAM program fallback buffer
8192 -> 4096 for RAM room (PSRAM path still 64K).

Tested v0.9.3, simulator --headless --strict with scripted ADAM key
bytes (adamkey=): BASIC PRINT 2+3 -> 5, 10 PRINT "ADAM OK", RUN ->
ADAM OK, status line "VZ BASIC - ADAM/USB KEYBOARD"; OCTO regression
clean; lists back to back 59940 T. Video + screenshot in
screenshots/adam-v093/. Simulator cannot prove AdamNet timing:
real ADAM keyboard test is Craig's. Unproven points: fabricated
single DCB vs EOS full scan, no-key completion code, keyboard
queue/repeat behaviour.

## v0.9.4 (Fox Force Five stick scheme; ADAM + Fox reconciled)

Keypad `*` toggles stick/USB-arrow scheme QAOP+WASD (default,
VZTYPE) <-> Q/A/M/comma alone (FOX FORCE FIVE/PLUMMET), fire2=W in
Q/A/M/comma. This build includes the v0.9.3 ADAM keyboard unchanged.

Tested v0.9.4, simulator --headless --strict, both features in the
one build: scripted ADAM bytes in BASIC (PRINT 2+3 -> 5, RUN ->
ADAM OK, status "VZ BASIC - ADAM/USB KEYBOARD") and FOXFORCE-sd.zip
as given (indexes once, Stage 1 steer/fire/wingmate in Q/A/M/comma,
no pause on Right, no wingmate call on Up; deliberate fire2 calls
one). Videos + screenshots in screenshots/reconcile-v094/.
Real ADAM / real-cart test is Craig's.

## v0.9.5 (Pencil II keyboard, experimental)

The kernel now also scans the Hanimex Pencil II built-in keyboard
(BIOS mt.u4 scan $1999: key mode OUT ($80), matrix ports $F2 $EA
$E6 $E3 $F0 $E8 $E4 $E1 bits 6..0 active low, OUT ($C0) then $E0
cursor row, modifiers $E3 bit4 SHIFT / bit1 CODE / bit0 FUNC, 63
positions) in the sample-stream tails when no ADAM keyboard is
polling — ADAM takes precedence. Two rows a list over five lists,
decoded through per-row tables at $8700 (row 3's table ORs the
modifier bits), one event per press reported as pos|mod<<6 in the
same controller-2 slots as ADAM, status 3 when the Pencil BIOS
string "COPYRIGHT SOUNDIC" is found at $01E8 at start-up (which
also skips the ADAM port $7F probe entirely; $7F is Pencil FDC
territory). The plugin decodes with the BIOS tables ($19FD/$1A7B/
$1AF9) into the same held-6/released-6 queue as ADAM. Pencil
reports are gated off by default (stock Coleco: the ports alias
the controllers and phantom-type): hold keypad `#` ~1 s to toggle,
menu/status lines show the state, status 3 auto-enables once.
Backspace is VZ cursor-left + rubout (CTRL+M, CTRL+;) — the ADAM
Backspace mapping was corrected the same way (CTRL+H types CLS in
VZ BASIC; both verified in the simulator).

Honest limits: **direct boot in a Pencil will not work** — this
kernel's Coleco $55AA header is rejected by the Pencil BIOS, which
wants COPYRIGHT SOUNDIC at $8000 / JP $8011. The intended path is
a PEN-621 Coleco adaptor in the Pencil, whose I/O pass-through for
the matrix ports is inferred, unproven; or a future Pencil-header
kernel variant. If the adaptor hides the BIOS, auto-enable won't
fire and the `#` hold is the way in. The start-up SGM probe
(ports $50-$52) and, when no Pencil BIOS is visible, the ADAM
probe (port $7F writes) still run before any Pencil enable —
their effect through a PEN-621 is unknown. No-key sample tails
stay 330-333 T and lists back to back 59940 T; a list that
finalises/reports a Pencil key runs longer in that tail (as the
ADAM harvest already did). Two keys in different matrix rows OR
to a wrong position; SHIFT+CODE reads as FUNC (BIOS caps toggle
not done); function keys and FUNC keyword codes are ignored.

Tested v0.9.5, simulator --headless --strict with scripted Pencil
bytes (pencilkey=, status 0 = adaptor/no BIOS): hold `#` enables
(status "PENCIL KB ON"), BASIC PRINT 2+4, SHIFT+cursor-left
rubout, 3 -> PRINT 2+3 = 5; PRINT 6, FUNC+L (/), 2 -> 3;
10 PRINT "PENCIL OK", RUN -> PENCIL OK. Gate test: same bytes
without enabling type nothing. Auto test: pencilstatus=3 enables
without `#`, PRINT 2+3 = 5. Menu test (no ROM card): hold `#`,
cursor-down + CR boots the second entry. Regression, all
--strict, lists 59940 T constant: scripted ADAM BASIC (PRINT 2+3
= 5, RUN -> ADAM OK), OCTO, VZTYPE with keypad `*` Fox toggle
(KEYS Q/A/M/COMMA). Video + screenshots + scripts + logs in
screenshots/pencil-v095/. The simulator does not execute the
kernel, so the matrix scan itself is verified only by assembly
plus a host check of the decode tables/encoding for every
position and modifier; real Pencil / PEN-621 test is Craig's.
