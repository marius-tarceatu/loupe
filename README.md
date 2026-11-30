# Loupe

An 8-track MIDI looper firmware for the M-VAVE SMK-37 Elite (and Pro): play loops on the keys and pads,
quantize only the tracks you choose, and build a full jam with built-in drums, synths and keys.

**Status: early development.** Steps 1 (the looper core) and 2 (drums) run in the browser emulator. Nothing here is ready to
install on a keyboard yet: builds named `loupe-pipeline-test-*` only check that the firmware toolchain works.

## Try it in the browser

The emulator runs the same C code that will run on the keyboard, compiled to WebAssembly:
**https://marius-tarceatu.github.io/loupe/** (Chrome or Edge; connect a MIDI keyboard with the button at the top).

## What works (step 1)

- 8 MIDI loop tracks against one tempo; each track its own length (1 beat to 8 bars), all in sync
- record from stop with a 1-bar count-in; loops start and close on the next bar (or beat / half bar)
- overdub or replace, undo and redo per track, mute, clear
- per-track quantize (grid, strength), applied without losing the played timing
- everything played is recorded: notes, velocity, knob moves, pitch bend, mod wheel, pressure
- sounds: a two-oscillator VA (Felucca's ANALOG engine) and drums (step 2)
- the screen: main view, sound pages (8 knobs in a row), loop, global and preset pages, pop-ups, count-in

## Drums (step 2)

- Felucca's drum voices (kick, snare, clap, six-square hats, toms, congas, rims, claves, bells, cymbals), in
  9 kits of 16 sounds: BASIC (Felucca's own), PERC (hand percussion), and the model kits 80, 77, 66, 55, 10, DEEP, TIGHT
- each sound its own voice and 8 parameters (SOUND page): tune, decay, tone, its extra (snap, spread, sizzle, bend,
  crack, strike), drive, level, pan, reverb send
- the kit (KIT page): kit, tune, decay, crush, compressor, swing (the track's off-beats), level, delay send
- play a sound to edit it; on the keys the drums follow a General MIDI-like layout (C kick, D snare, F# closed hat...);
  PAD BANK turns the pads into the kit's 16 sounds (sound 1, the kick, bottom left)
- reverb and delay sends are kept and act once the FX arrive (step 7)

## Layout

| Path | What |
| --- | --- |
| `src/` | the portable core: `looper.c` (the looper), `synth.c` (the sound), `app.c` (controls), `ui.c` + `gfx.c` (screen) |
| `web/` | the browser emulator (WebAssembly wrapper, AudioWorklet, the panel) |
| `tests/host.c` | scripted tests of the core with screenshots and audio (`tools/test.sh`) |
| `third_party/` | Felucca-Engines (MIT), Felucca's drum voices (GPL-3.0), Barlow Condensed (OFL) |
| `build.sh` | the firmware build (stage 0: a pipeline test of the SMK-37 base) |

## Building

- Tests: `./tools/test.sh` (gcc)
- Emulator: `./tools/build_web.sh` (clang with the wasm32 target and wasm-ld), then serve `build/web/`
- Firmware: GitHub Actions builds every push with the community [fm1-build](https://github.com/zvenson/fm1-build)
  workflow (JieLi's Linux toolchain and AC79 SDK); packages appear under each run's **Artifacts**

## Credits

Loupe stands on open-source work: [Felucca](https://github.com/hugelton/Felucca) and Felucca-Engines by Leo Kuroshita
(Hügelton Instruments), genkigenki's SMK-37 port, and [Skiff](https://github.com/illuminus5/skiff), whose SMK-37 hardware
layer and update loader the firmware will build on. Font: Barlow Condensed (SIL Open Font License).

## License

GPL-3.0-only. See [LICENSE](LICENSE). Third-party parts keep their own licenses (`third_party/*`).
