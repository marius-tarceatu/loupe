# Loupe on the keyboard: back up, install, test, go back

> **The simple way:** the Install page, https://marius-tarceatu.github.io/loupe/install.html (Chrome or Edge): the
> same update protocol as this guide's installer, from the browser, for installing, updating and going back. This guide
> is the careful way, with a complete flash backup first.
>
> **SMK-37 Elite:** Loupe runs on it since the boot-guard fix (2026-12-01, docs/ELITE_BOOT.md). Updating an
> Elite that already runs Loupe: section 10 (written in the boot mode, the way that has been tried on it).

This is for **hardware build 1**, the first Loupe that runs on an SMK-37. It has never run on a keyboard yet. The
parts that talk to the hardware (screen, keys, pads, sound, USB, the flash, the update path) are Skiff's, which runs
on an SMK-37 Pro; the Elite is the same keyboard under another name, but nobody has run these on an Elite before. So
go slowly, and **do the backup first**.

Written for Windows. Allow about an hour the first time.

## What protects the keyboard

- **The backup** (step 2): a copy of the whole flash, including the keyboard's own key and pad calibration and its
  Bluetooth pairings, which no download can replace. Loupe never writes them (its flash driver refuses those
  addresses), but the backup is the way back if anything else goes wrong.
- **Loupe keeps the update path**: while Loupe runs, the installer can put a new Loupe or M-VAVE's firmware on it.
- **Safe mode**: if Loupe dies twice in a row in its first 30 seconds, the next start skips the music and shows
  **SAFE MODE**; the installer still works from there.
- **The chip's boot mode** (from the backup's step, or OCTAVE- and OCTAVE+ held 5 seconds while Loupe runs): the way
  to read or write the flash directly, even if no firmware starts.

## 1. What you need

- The keyboard on **M-VAVE's firmware V016** (yours is).
- A **USB-C data cable** (some cables only charge) and a USB port on the computer itself, not a hub.
- **Python 3.12** from [python.org](https://www.python.org/downloads/) (python-rtmidi has ready-made Windows
  packages only up to 3.12). If python.org gives you the **Python install manager**, decline the latest version it
  offers and run `py install 3.12` instead; with the classic installer, tick **Add python.exe to PATH**. Then in a
  terminal (Start, type `cmd`, Enter):
  ```
  py -m pip install mido python-rtmidi
  ```
  If you have more than one Python, type `py -V:3.12` everywhere this guide says `py`. A pip warning about scripts
  not on PATH, or about a newer pip, doesn't matter.
- **Loupe**: on [github.com/marius-tarceatu/loupe](https://github.com/marius-tarceatu/loupe), **Code > Download ZIP**,
  and unpack it, for example to `C:\loupe`. The installer is `C:\loupe\firmware\skiff\tools\fm1_install.py`.
- **The package**: on the repository's **Actions** tab, open the newest **build** run on `main` with a green tick;
  at the bottom, under **Artifacts**, download **packages** (you need to be signed in to GitHub). Unzip it and put
  **`loupe-smk37-elite.fwsc`** in `C:\loupe`. (The `-pro` and `-mke` files are for those models: not yours.)
- **jl-uboot-tool** for the backup: [github.com/kagaimiq/jl-uboot-tool](https://github.com/kagaimiq/jl-uboot-tool),
  **Code > Download ZIP**, unpack it (for example to `C:\jl-uboot-tool`), then in a terminal there:
  ```
  cd C:\jl-uboot-tool
  py -m pip install -r requirements.txt
  ```
- **M-VAVE's V016 file for the SMK-37 Elite** (the `.fwsc` their updater uses), from
  [m-vave.com/download](https://www.m-vave.com/download). Keep it: it is how you go back to M-VAVE's firmware.

The commands below are typed in a terminal opened in `C:\loupe` (`cd C:\loupe`).

## 2. Check the connection

With the keyboard on and plugged in:

```
py firmware\skiff\tools\fm1_install.py --info
```

It should print the keyboard's identity, something like `1. SMK-37 Elite_016  [running]`. If Python says
"can't open file", the terminal isn't in the Loupe folder: `cd` there first (or, in Explorer, open the folder, type
`cmd` in the address bar and press Enter). If it says it found nothing: another cable, another port, and close any
program that uses the keyboard's MIDI (a DAW, M-VAVE's editor).

## 3. Back up the flash

1. Put the keyboard in the chip's boot mode (nothing is written):
   ```
   py firmware\skiff\tools\fm1_install.py --uboot loupe-smk37-elite.fwsc
   ```
   The keyboard starts the update loader without writing anything, then switches to the boot mode: Windows sees a new
   USB drive with no name (it has no file system; its hardware name, **WL82 UBOOT1.00**, shows only in its
   Properties). **If Windows offers to format it, click Cancel.** (Never format it.)
2. Find its drive letter: right-click the Start button, **Disk Management**. At the bottom, the keyboard is the new
   disk that says **Removable (X:)** and **No Media**: note the letter **X**. (Right-click the grey "Disk" box,
   **Properties**: the name has UBOOT in it.)
3. Open a terminal **as administrator** (Start, type `cmd`, right-click **Command Prompt**, **Run as administrator**)
   and read the flash twice (put your letter in place of `X`):
   ```
   cd C:\jl-uboot-tool
   py jluboottool.py --device \\.\X: "read 0 0x100000 smk37-backup-1.bin"
   py jluboottool.py --device \\.\X: "read 0 0x100000 smk37-backup-2.bin"
   ```
   Each one prints `ok (WL82 UBOOT1.00 ...)`, the chip (WL82, AC791N series) and a Reading bar up to 1.00M. (The
   tool puts its loader in the chip's memory to read; nothing is written to the flash.) If it only prints dots after
   "Waiting for", Windows won't let it open the drive: Ctrl+C, and check the letter and that the window's title
   starts with **Administrator:**. If it stops with "not a JieLi chip", the letter is another drive's.
4. Check them:
   ```
   fc /b smk37-backup-1.bin smk37-backup-2.bin
   py -c "d=open('smk37-backup-1.bin','rb').read(); print(len(d), hex(d.find(b'trimdat')))"
   ```
   `fc` must say **no differences encountered**, and the second line must print **`1048576 0xc1224`** (the size, and
   where the calibration sits). If anything differs, stop and tell me.
5. Keep two copies somewhere safe and **private** (the file holds data unique to your keyboard; don't upload it
   anywhere, including GitHub).
6. Switch the keyboard off and on: M-VAVE's firmware starts again. If the computer then sees nothing at all on that
   port, restart the computer (Windows can leave the port stuck after the boot-mode disk goes away).

## 4. Install Loupe

```
py firmware\skiff\tools\fm1_install.py loupe-smk37-elite.fwsc
```

It asks to confirm, then takes about two minutes; the screen says UPDATE MODE while it writes. Keep the cable in and
the keyboard on. If the cable or power is cut anyway: plug it back in or switch it on within two minutes and the
installer carries on; later than that, run the same command again. At the end the keyboard restarts, shows **LOUPE**
and **DEV**, and the installer checks it answers as `SMK-37 Elite_800`.

## 5. First tests

In this order; stop at the first one that fails and tell me what you saw. Headphones or speakers on the keyboard's
audio out. The controls are the emulator's (the buttons have the same names as on your keyboard).

1. **The screen:** after the start screen (LOUPE, by Marius Tarceatu, the version), the main screen: 8 tracks, a yellow header with 120 BPM.
2. **The update path from Loupe:** `py firmware\skiff\tools\fm1_install.py --info` prints `SMK-37 Elite_800`.
3. **Keys and sound:** select track 1 (top-left pad) and play the keys: drum sounds. Select track 3 (BASS) and play:
   a bass, louder when you hit harder.
4. **Pads:** the top pads select tracks (their colours: the track colours, at half brightness). PAD BANK switches the
   pads to playing sounds.
5. **Knobs:** PARA opens the sound page; turning each of the 8 knobs **clockwise** should raise its value; the right
   knob should move the right column.
6. **Faders:** the four faders change the levels of tracks 1 to 4 (FADER BANK: 5 to 8).
7. **Wheels:** pitch bend and modulation on a synth track.
8. **Buttons:** each one does what its name says in the emulator (ARP, NOTE REPEAT, SCALE = undo, CHORD = metronome,
   GLOBE, BT = shift, PATCH, PARA, FX, SEQ, PLAY, REC, OCTAVE, < >). Their lights follow.
9. **A loop:** record drums (press the top-left pad twice, play after the count-in), then a bass on track 3. It should
   keep time and sound clean. Then GLOBE: the header's right side shows **CPU nn%**. Note the number with a few
   tracks playing.
10. **USB MIDI:** in a DAW or a MIDI monitor, the keyboard shows as **Loupe SMK-37**. An EXT track's notes come out
    there; with GLOBE > CLOCK on LOUPE LEADS, the clock does too.
11. **USB audio:** Windows lists an audio input from the keyboard; record it in a DAW (or Windows' Sound Recorder).
12. **Saving:** SHIFT + GLOBE opens the sessions page; press the first top pad: SAVED TO SLOT 1. The sound stops for
    a moment while it writes: that's expected. Switch the keyboard off and on, SHIFT + GLOBE, knob 1 to LOAD, press
    the first top pad: your loops come back.
13. **The theme:** GLOBE, knob 7 to TEAL; switch off and on: still teal.
14. **Installing again from Loupe:** run the step 4 command again. It should install the same way. If this works,
    going back to M-VAVE's firmware works too.

## 6. Back to M-VAVE's firmware

While Loupe runs:

```
py firmware\skiff\tools\fm1_install.py "SMK-37 Elite_016.fwsc"
```

(the name of M-VAVE's file as you downloaded it). Loupe writes M-VAVE's firmware with its own update loader, which
never touches the calibration. Your Loupe sessions are lost (they live where M-VAVE's settings go), and M-VAVE's
firmware may start with its factory settings.

## 7. If something goes wrong

- **SAFE MODE on the screen:** Loupe crashed twice while starting. Install again (step 4, or M-VAVE's file, step 6):
  it works from safe mode. Tell me what you did before it happened.
- **LOUPE CRASHED** with two numbers: a crash; it restarts by itself after 4 seconds. Please photograph the numbers.
- **UPDATE MODE on the screen, or a MIDI device called "Felucca Update":** an install was cut off. Run the install
  command again: it finishes the write.
- **A nameless USB drive (WL82 UBOOT1.00 in its Properties):** the chip's boot mode. Switch the keyboard off and
  on. If it comes back to boot mode every time, put the flash back as it was in your backup (administrator terminal,
  in `C:\jl-uboot-tool`, with the drive's letter from Disk Management, as in step 3). This writes the firmware area
  and M-VAVE's settings area, 0x4000 up to just before the calibration (0xC0000), then reads everything back:
  ```
  py -c "d=open('smk37-backup-1.bin','rb').read(); open('restore.bin','wb').write(d[0x4000:0xC0000])"
  py jluboottool.py --device \\.\X: "write 0x4000 restore.bin"
  py jluboottool.py --device \\.\X: "read 0 0x100000 smk37-restored.bin"
  fc /b smk37-backup-1.bin smk37-restored.bin
  ```
  `fc` must say **no differences encountered**; then switch off, **unplug the cable**, plug it in again and switch
  on: M-VAVE's firmware starts as before (done on an Elite on 2026-12-01). If `fc` lists differences at 0xEAFF8..
  0xEAFFF (`usrdata`, the end marker of M-VAVE's user data, which Skiff or Loupe erase before they first use that
  area), write that last block back too, then read and compare again:
  ```
  py -c "d=open('smk37-backup-1.bin','rb').read(); open('usrflash-end.bin','wb').write(d[0xEA000:0xEB000])"
  py jluboottool.py --device \\.\X: "write 0xEA000 usrflash-end.bin"
  ```
  Never write anything else to the flash, and never write the backup's first 16 KB (0x0..0x3FFF) or the calibration
  (0xC0000..0xC1FFF), unless we have talked about it first.
- **Switching off with the cable in:** in boot mode, and in some states of a firmware, the computer keeps the chip
  powered through USB: the screen goes dark but the chip goes on as it was. To restart it, switch off **and** unplug.
- **Nothing at all on the computer:** another USB data cable, another port, a restart of the computer.

## 8. What to send me

For each test in step 5: worked, or what happened instead. The CPU number from test 9. Anything that looked or sounded
wrong (a photo of the screen helps). And keep the backup files safe; don't send them.

## 9. The diagnostic build (SMK-37 Elite)

`loupe-smk37-elite-diag-app-area.bin`, in the same **packages** download as the packages: Loupe with the screen on
first thing (LOUPE, DIAGNOSTIC BUILD) and each start-up step shown before it runs (STEP 01 GUARDS, STEP 02 FLASH ID,
... STEP 17 FIRST DRAW, then Loupe's own screen). If it crashes, a red screen says LOUPE CRASHED with the step and the
addresses, for 20 seconds; after a few crashes the chip goes to its boot mode by itself (a minute or two).

It is written straight into the firmware area in the boot mode, as the restore is (no installer, no update loader):

1. Put the keyboard in boot mode (step 3.1 of section 3, the `--uboot` command), and find the drive's letter (step 3.2).
2. Administrator terminal, in `C:\jl-uboot-tool`, with the file saved there:
   ```
   py jluboottool.py --device \\.\X: "write 0x4000 loupe-smk37-elite-diag-app-area.bin"
   ```
3. Switch off, unplug the cable, plug it in again, switch on, and **film the screen** until Loupe's screen shows or the
   red screen has been up a few seconds.
4. Send me the video or a photo of the last step shown (and of the red screen, if one came), plus the file
   `loupe-smk37-elite-diag-symbols.txt` from the same download (it turns the addresses into names).
5. Put M-VAVE's firmware back as in section 7 (the boot mode comes by itself after a few crashes; if Loupe runs,
   OCTAVE- and OCTAVE+ held 5 seconds).

## 10. Updating Loupe on an Elite that runs it

The file: `loupe-smk37-elite-app-area.bin` from the newest **packages** download (the normal build; the `-diag-` one
is section 9's). Your backup stays the way back, as before.

1. On Loupe, hold **OCTAVE-** and **OCTAVE+** for 5 seconds: the keyboard goes to its boot mode (the screen goes dark
   and the drive appears; find its letter as in step 3.2).
2. Administrator terminal, in `C:\jl-uboot-tool`, with the file saved there:
   ```
   py jluboottool.py --device \\.\X: "write 0x4000 loupe-smk37-elite-app-area.bin"
   ```
3. Switch off, unplug the cable, plug it in again, switch on: the start screen, then Loupe's screen.

What is kept: the saved sessions and the settings (they are outside the firmware area), and the calibration (never
written).

