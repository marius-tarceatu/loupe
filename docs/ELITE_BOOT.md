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

## Later the same day: it is Loupe's start-up

- **M-VAVE's official Elite V016 package**: its head is byte for byte the unit's (so the boot stage is V016's own), and
  its app area has Loupe's layout (the same entries, region table and CRC convention: plain-text CRCs).
- **The update records are not it.** Loupe's app area written with jl-uboot-tool over the backup's VM (all three
  records back): still a dark screen and boot mode. (The records' names: `ota-SMK-37+VA_101` is **Baud Girl**'s
  (SMK-37+VA), `ota-SMK-37 Pro_016` at 0xBFF00 with 0xBB000 is a Felucca-family Pro build's (SLOOP / Snoop37): both
  were installed on this unit before, and ran.)
- **Skiff 2.7.2's Elite build starts** when its app area (from `skiff-2.7.2-smk37-elite.fwsc`) is written the same
  way: same packaging (fm1pkg_make), same structure (block 0x9769F, app.bin 0x97400), even the first 48 bytes of the
  image the same (crt0). So the boot stage, the package and the way it is written are fine.
- **Loupe goes to boot mode within a second** of a power-on (the UBOOT disk at once, the screen dark, no MIDI port).
  Too fast for the boot guard's usual way (each crash report stays 4 s). The likely way: an early crash, before the
  screen is set up, whose report crashed in turn (it drew with Loupe's renderer, not set up yet): fm1_fault_c resets at
  once on a fault while reporting, the boot guard counts each of those boots, and after six or so (well under a
  second) it enters UBOOT. Entering UBOOT through P33 seems to lose the RAM, which would explain why the RAM read in
  boot mode held only power-on noise (no boot guard, no crash record, no crt0 STATUS).
- **Note for the guide:** with the USB cable in, the power switch does not restart the chip in boot mode (the screen
  goes dark, the chip stays as it was): switch off **and** unplug.
- Skiff, when it ran, erased the `usrdata` marker at 0xEAFF8 (its USRFLASH release); the restore wrote that block back
  from the backup too.

## Next

The crash report now draws with plain 5 x 7 letters and lcd_fill only (setting the screen up itself if the crash came
first), so it can no longer crash in turn; the diagnostic build (`--diag`) also shows each start-up step before it
runs. HARDWARE.md section 9 says how to write it and what to send back.

## Found (2026-12-01, the boot trail)

The marker build's trail (loupe_trail, LTR1, in the RAM the boot ROM's mode keeps) read back: boots 1, steps 1 to 6,
then nothing. So the boot stage **does** start Loupe, and Loupe stopped right after arming the watchdog, in the boot
guard. The guard's own words showed failed 0, safe 0, the pending byte 0 and the magic never written: exactly what the
"safe mode died twice" branch leaves just before fm1_enter_uboot. The guard was a `static` object in .noinit, and the
compiler took its initial value as zero (fm1_irq.h warns of this for fm1_crash): it folded the magic check, so the
power-on's random RAM was read as two failed boots and two failed safe modes, and the first start went into the boot
ROM at once. Skiff's guard is not static, which is why Skiff started. (The earlier conclusion "Loupe never ran" came
from looking for the magic, which this bug never wrote.)

Fix: `loupe_bootguard`, not static and volatile, as loupe_trail. Everything earlier on this page (the package, the
records, the zero words) was not the cause.
