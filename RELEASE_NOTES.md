# VZ200 VZ300

Dick Smith VZ200/VZ300 (Laser 210/310) emulator with BennVenn SD
Loader emulation. Opens .vz and .zip packs from /VZ200, or starts
standalone: with a user-supplied BASIC ROM in /BIOS and no file
selected it boots to BASIC.

No ROMs or games are included. v0.9.2: PLUMMET fix -- VZDOS HLE now only intercepts a real CALL $5F00/$5F03, not fall-through execution through those addresses (PLUMMET's own SD routine at $5EFC crashed to BASIC after LOADING); stick/USB arrows also send M/comma (PLUMMET Q/A/M/comma). Simulator --strict zip as given: indexes, title, Course 1-1 gameplay with stick, sound, video in screenshots/plummet-v092. Real-cart test pending. v0.9.1: controller fix -- Coleco stick (and USB arrows) now send Q/A/O/P + W/S/D; v0.9.0 sent W/A/S/D only, so in VZTYPE (Q/A/O/P) Up/Down/Right did nothing and Left moved the ship down. 'A' can only be Down, so a W/A/S/D-only game loses stick-Left. Verified in simulator --strict: each direction/fire diffed against no-input, matching Q/A/O/P exactly; labelled video + direction sheet in screenshots/vztype-controller-v091. Real-cart test pending. v0.9.0: YARG v0.24 audio fix -- kernel sample stream 180 samples/list at 10,749 Hz gapless (was 100 at 5,783 Hz with boundary hold), 256 DAC levels, 2x sub-average + FIR fc 4.6 kHz, faded gate kept. Simulator --strict OCTO/VZTYPE/VZANITY/BASIC/HALCYON clean, videos in screenshots/audio-v090. Real-cart test pending. v0.8.0: audio static fixed -- DAC triple/write-order chosen per sample from 16 candidates (partial-sum clicks -8.7 -> -17.6 dB modelled), 4x sub-average + FIR anti-alias instead of one box average, symmetric fractional DC block (was asymmetric, +31 mean on a sine), exact 616 T sample timing with boundary hold 1215 -> 933 T, faded idle gate instead of whole-list silence switching. Simulator --strict OCTO/VZANITY/BASIC/HALCYON clean, level-matched before/after WAVs in screenshots/audio-v080. Real-cart test pending. v0.7.0: F18A support -- custom kernel (gbkernel + probe) detects F18A/Pico9918 at start-up (unlock, SR1 ID, GPU fallback), loads true MC6847 palette, 32 sprites a line, relocks, menu title shows F18A; stock TMS9918A unchanged. Register-model test test/f18a_model.py + simulator --strict clean; real F18A untested. v0.6.0: USB keyboard held-key state fixed (held keys no longer cleared by the pad code; "=" and uppercase type correctly in BASIC) and constant-level DAC lists now send silence instead of a 111.9 kHz idle carrier. All supplied files retested in the simulator --strict with sound videos. Real-cart test pending.
v0.5.0: HALCYON zip stalls fixed —
bulk/table inflate with SRAM window, PSRAM sector cache, and a
checkpoint index for big deflated .DAT entries built once and
cached on the card as /VZ200/<zip>.ZXnn parts, so seeks discard
at most 2 MB instead of tens of MB. First HALCYON launch shows
INDEXING ZIP % for tens of seconds once. Simulator --strict
180 s clean with cached index. Real-cart test pending.
v0.4.0: real speaker waveform via PSG-as-DAC sample lists (was an
edge-count tone; toggling 0x01<->0x20 counted no edges), dirty-skip
direct picture encoding and inline Z80 memory for speed. Real-cart
test pending, so this is not yet a public release.
