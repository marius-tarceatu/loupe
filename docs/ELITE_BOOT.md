# Hardware build 1 on the SMK-37 Elite: what happened (2026-12-01)

The first install on a keyboard, an SMK-37 Elite on M-VAVE's V016, with the steps of HARDWARE.md. Notes for the next
build; nothing here comes from the unit's private areas (calibration, pairing).

## What was seen

- Connection check: `SMK-37 Elite_016 [running]`. jl-uboot-tool: WL82 (AC791N), chip key 0x980F, flash 0x856014
  (1 MiB). The backup: two reads equal, `trimdat` at 0xC1224 (the SMK layout).
- `--uboot` worked (step 1 by M-VAVE's firmware, then the UBOOT key); the boot-mode disk opens as `\\.\F:` (the
  drive letter; `\\.\PhysicalDrive1` never opened).
- Install: step 1 and the loader's write went through (`restarting`), then nothing answered: `the device did not
  come back`. The panel kept the loader's last picture (UPDATE MODE, WRITING, the bar full). After a power cycle: a
  dark screen, and the chip in its boot mode (the UBOOT disk) within two minutes.

## What the reads showed

- **The app area as written is right.** Read back and decrypted (SFC, key 0x980F): `app_area_head`, `app.bin`,
  `cfg_tool.bin` and the region table, every header CRC and both data CRCs as fm1pkg_make made them.
- **Loupe never ran.** RAM read in boot mode, after the power cycle: NOINIT (0x01C7C000..) holds power-on noise (no
  bootguard `LBG1`, no crash record `CRSH`); crt0's STATUS words (0x01C07F20..) are not there (no zero bytes at all,
  where sp and ssp would put them); 0x01C00000 and 0x01C08000 hold nothing of the image's RAM code or data. The boot
  mailbox 0x01C7FD80 has 16 zero bytes in the noise (the boot stage clears it). So the boot stage went to UBOOT
  without jumping to 0x02000120, and the boot guard's own way to UBOOT was not what happened.
- **Outside the app area the install changed two sectors only**, 0xBE000 and 0xBF000 (the VM): the loader's record
  cleanup. Update records (`AT` at 4K boundary - 256 + 6) before the install: 0xBEF00 `ota-SMK-37 Elite_016`
  (words 0xBE000, 0xAD, ... 0xBC000: the `--uboot` step 1's), 0xBFF00 `ota-SMK-37 Pro_016` (0xBB000), 0xE8F00
  `ota-SMK-37+VA_101` (0xE9000, 0xAD, ... 0xE4000). After: 0xE8F00 only (outside the loader's window 0x9D000..0xC0000).
  With all three present, M-VAVE's V016 started normally (after the backup).
- **The Elite's head** (never written): the same flash header as fm1pkg_make's, `uboot.boot` at 0xA0, 0x3830 B,
  entry CRC 0x71C8, sha256 b5a07159…c861: **not** the SDK `uboot.boot` build_fw.py checks (4e3b4c22…ded4).
  isd_config: chip key 0x980F, `SPI 4_1_0_0`, `UPDATE_JUMP 0`, `RESET PB01_08_0`, SDRAM off.
- **M-VAVE's Elite app area**: the same layout and region table as Skiff's SMK table (VM 0x9D000/0x23000, PRCT
  0x9D000, BTIF, USRTRIM, USRFLASH, USR), but `app.bin` is 0x97B08 B (the Pro's: 0x974B8; Skiff's slot 0x97400),
  the block 0x97DA7, `cfg_tool.bin` the same (CRC 0x2E75, 0x17F B).

## Restored

The backup's 0x4000..0xBFFFF written back with jl-uboot-tool, read back: equal to the backup everywhere; V016 starts
again (`SMK-37 Elite_016 [running]`).

## Open

Why the Elite's boot stage does not start an app area that checks out: its `uboot.boot` differs from the SDK's (and
maybe from the Pro's). To compare: M-VAVE's official Elite V016 package (its head and app area), the Pro's head, and
what the boot stage checks before it jumps.
