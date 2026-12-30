# sdlmsx to-do

## Roadmap (2026-12-30)

- [x] Add MSX-MUSIC (YM2413 / FM-PAC) sound support. (Done 2026-12-30: YM2413 OPLL 9-channel 2-operator FM + 5-channel rhythm synth with all 15 ROM instruments and user patch on ports `$7C`/`$7D` in `esp32msx/psg.c` and `msx.c`.)
- [x] Add second cartridge slot. (Already implemented as `Cartridge 2` / `DRIVE_CART2` in slot 2; updated `README.md` Limitations 2026-12-30.)
- [ ] Add MSX2+ (V9958) support.
- [ ] Add `.cas` cassette loading.
