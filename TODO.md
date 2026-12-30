# sdlmsx to-do

## Roadmap (2026-12-30)

- [x] Add MSX-MUSIC (YM2413 / FM-PAC) sound support. (Done 2026-12-30: YM2413 OPLL 9-channel 2-operator FM + 5-channel rhythm synth with all 15 ROM instruments and user patch on ports `$7C`/`$7D` in `esp32msx/psg.c` and `msx.c`.)
- [x] Add second cartridge slot. (Already implemented as `Cartridge 2` / `DRIVE_CART2` in slot 2; updated `README.md` Limitations 2026-12-30.)
- [x] Add MSX2+ (V9958) support. (Done 2026-12-30: V9958 VDP ID 2 in `S#1`, `R#25` YJK/YAE 19,268-colour SCREEN 10/11/12 + `MSK` left mask, and `R#26`/`R#27` horizontal scrolling in `esp32msx/vdp.c`; `VDP` V9938/V9958 choice in `sdlmsx`.)
- [x] Add `.cas` cassette loading. (Done 2026-12-30: 1200-baud FSK `.CAS` tape player on PSG R14 bit 7 with PPI C4 motor control in `esp32msx/psg.c` and `msx.c`, exposed as `Cassette` drive in `sdlmsx`.)
