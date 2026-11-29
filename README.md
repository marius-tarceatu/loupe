# Loupe

An 8-track MIDI looper firmware for the M-VAVE SMK-37 Elite (and Pro): play loops on the keys and pads,
quantize only the tracks you choose, and build a full jam with built-in drums, synths and keys.

**Status: early development. Nothing here is ready to install.** Builds named `loupe-pipeline-test-*` only check
that the toolchain works; do not put them on a keyboard.

## How it is built

GitHub Actions builds every push with the community [fm1-build](https://github.com/zvenson/fm1-build) workflow
(JieLi's Linux toolchain and AC79 SDK). The firmware packages appear under each run's **Artifacts** in the
**Actions** tab.

Loupe stands on open-source work: [Felucca](https://github.com/hugelton/Felucca) by Leo Kuroshita (Hügelton
Instruments), genkigenki's SMK-37 port, and [Skiff](https://github.com/illuminus5/skiff), whose SMK-37 hardware
layer and update loader it builds on.

## License

GPL-3.0-only. See [LICENSE](LICENSE).
