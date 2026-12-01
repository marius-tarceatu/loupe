/* SPDX-License-Identifier: GPL-3.0-only */
/* Loupe on the M-VAVE SMK-37 (Elite, Pro, MKE-P37): the platform. The board layer is Skiff's (firmware/skiff/,
 * GPL-3.0-only: Leo Kuroshita / Hügelton Instruments' Felucca, genkigenki's SMK-37 port, illuminus5's Skiff),
 * taken as it is: the input scan, the screen, the pads' LEDs, the audio codec, USB (MIDI, audio, the update
 * protocol), the TRS jack's MIDI OUT, the flash driver with its guarded ranges, the update entry and loader. This
 * file is what Skiff's main.c, audio.c and storage.c are to Skiff, written for Loupe's core (src/, through
 * loupe_api.h only):
 *
 *   boot      as Skiff's fm1_cstart (watchdog first, RAM set up, guards); a boot guard: two boots in a row that die in
 *             their first 30 s start SAFE MODE (no sound, no core: the screen says so, USB takes an update), and
 *             safe mode failing twice too drops into the chip's boot ROM (UBOOT), as Skiff does at once;
 *   audio     the I2S interrupt renders each half buffer (128 frames) in Loupe's 32-frame blocks; before each block
 *             the MIDI real-time bytes that came in go to the looper (the clock followed to the block), after it
 *             the MIDI Loupe sent leaves when that block plays (USB and the TRS jack: Skiff's timed ring), and the
 *             block goes to the codec (Q15 << 7, Skiff's level) and to USB audio;
 *   inputs    the 10 kHz scan (TIMER5) as Skiff's; every key change is caught there and queued with its velocity;
 *             the main loop turns the queues and the readings into Loupe's input calls (keys, pads and their
 *             pressure, buttons, knobs, faders, the wheels self-calibrating as in Skiff's smk_ui.c);
 *   screen    Loupe draws 40-row bands; each is sent only when it differs from what the panel shows (a hash a
 *             band), one band a loop pass, so the inputs are read every millisecond or so while the SPI sends;
 *   storage   Loupe's 9 slots on the flash through Skiff's guarded driver: sessions 0..2 in the stock VM, 3..7 in
 *             USRFLASH (32 KiB each), the settings in the VM's first sector. Never the calibration, never the
 *             stock resources (fm1_flash_map.h refuses them);
 *   updates   Skiff's update entry (the installers' protocol), the UBOOT soft key, and OCTAVE- + OCTAVE+ held 5 s
 *             (the boot ROM: the way to a flash backup once Loupe is installed). */
#define LOUPE_APP 1
#include "fm1_cc.h"
#define FELUCCA_FLASH 1
#define FELUCCA_OTA 1
#define FELUCCA_OTA_DRYRUN 0
#define FELUCCA_CDC 0
#define FELUCCA_UAC 1
#define FELUCCA_UAC_TONE 0
#define FELUCCA_UART 0           /* the SMK's TRS jack is MIDI OUT (smk_uart_tx.h): no MIDI IN */
#define FELUCCA_CPU2 0           /* one core */
#define FM1_CPU1_USED 0
#define FELUCCA_CAST 0
#ifndef FELUCCA_ID
#define FELUCCA_ID SMK_MODEL "_800"   /* the package identity (tools/build_fw.py passes it) */
#endif
#ifndef LOUPE_VERSION
#define LOUPE_VERSION "DEV"
#endif
#define RING_PUBLISH() __asm__ volatile("" ::: "memory")   /* (core.h's) */
#define HALF_FRAMES 128u         /* the I2S half buffer: 2.9 ms */
#define DAC_TICKS 544u           /* TIMER4 ticks a frame (24 MHz / 44.1 kHz) */
#include <stdint.h>
#include "fm1_time.h"
#include "fm1_sys.h"
#include "fm1_irq.h"
#include "fm1_guard.h"
#include "smk_input.h"
#include "smk_compat.h"
#include "smk_uart_tx.h"
#include "fm1_timer.h"
#include "fm1_audio.h"
#include "fm1_lcd_hw.h"
#include "fm1_xip.h"

/* the boot guard (in RAM that survives a reset; a power-on finds the magic gone) */
#define BOOTGUARD_MAGIC 0x4C424731u                    /* "LBG1" */
static struct { uint32_t magic, failed, pending, safe; } bootguard __attribute__((section(".noinit")));
static uint8_t safe_mode;

/* the I2S buffer: two halves of HALF_FRAMES stereo 24-bit words (storage_hw.c silences it before an erase) */
#define HALF_WORDS (HALF_FRAMES * 2u)
static int32_t abuf[2u * HALF_WORDS] __attribute__((aligned(4)));
static volatile uint8_t in_audio;                      /* the audio ISR is running: TIMER5 nests in it */
static volatile uint32_t t5_nested_ticks;

/* what Skiff's update screen calls (ota_hw.c ota_show): drawn as Loupe's full-screen message */
typedef struct { uint8_t big; } loupe_font_t;
static const loupe_font_t AF_M = {1}, AF_S = {0};
#define T_BG 0u
#define T_TEXT 1u
#define T_THEME 2u
static void screen_message(const char *title, const char *line);
static char upd_title[24], upd_line[40];
static void draw_text_box(uint32_t x, uint32_t y, uint32_t w, const loupe_font_t *f, const char *s, uint32_t c,
                          int center)
{
    char *d = f->big ? upd_title : upd_line;
    uint32_t i, n = f->big ? sizeof upd_title : sizeof upd_line;
    (void)x, (void)y, (void)w, (void)c, (void)center;
    for (i = 0; i + 1u < n && s[i]; i++)
        d[i] = s[i];
    d[i] = 0;
    screen_message(upd_title, upd_line);
}

#include "libc.c"
#include "lcd.c"
#include "usb.c"
#include "fm1_flash.h"
#include "storage_hw.c"
#include "ota.c"
#include "ota_hw.c"
#include "loupe_api.h"
#include "loupe.h"

/* storage.c's (Skiff): USRFLASH is the stock firmware's mapping with its end marker "usrdata"; before the first erase
 * in it the marker's sector goes, so a return to stock rebuilds its factory mapping (fm1_flash_map.h FL_STOCKTAG) */
static int st_stock_tagged(void)
{
    static const uint8_t TAG[8] = {'u', 's', 'r', 'd', 'a', 't', 'a', 0};
    uint8_t t[8];
    uint32_t i;
    if (st_read(FL_STOCKTAG_OFF, t, 8))
        return 0;
    for (i = 0; i < 8u; i++)
        if (t[i] != TAG[i])
            return 0;
    return 1;
}
static void st_stock_release(void)
{
    if (st_stock_tagged())
        st_erase(FL_STOCKTAG_LO);
}
static int st_in_usrflash(uint32_t off) { return off >= FL_SMP_LO && off < FL_SMP_HI; }

/* ------------------------------------------------------------------- screen --- */
#define BAND_H 40u
#define NBANDS (240u / BAND_H)
static uint16_t band_buf[2][240u * BAND_H] __attribute__((section(".pool")));
static uint32_t band_hash[NBANDS];                     /* what the panel shows (0: unknown) */
static int8_t band_next = -1;                          /* the band to draw next, -1 none */
static uint8_t band_flip;

static int lcd_idle(void) { return !lcd_busy || fm1_lcd_done(); }

/* band b into the next buffer; sent when it differs from what the panel has (force: sent anyway) */
static void band_draw(uint32_t b, int force)
{
    uint16_t *p = band_buf[band_flip];
    uint32_t i, h = 2166136261u;
    lcd_sync();                                        /* (the buffer's last transfer, two bands ago) */
    loupe_screen_band(p, (int)(b * BAND_H), (int)BAND_H);
    for (i = 0; i < 240u * BAND_H; i++) {              /* the panel takes them high byte first */
        uint16_t c = p[i];
        p[i] = (uint16_t)(c >> 8 | c << 8);
        h = (h ^ c) * 16777619u;
    }
    h |= 1u;
    if (force || h != band_hash[b]) {
        band_hash[b] = h;
        lcd_blit(0, b * BAND_H, 240, BAND_H, p);
        band_flip ^= 1u;
    }
}

/* the whole screen now, waiting for the panel (boot, messages, the crash screen) */
static void screen_now(void)
{
    uint32_t b;
    for (b = 0; b < NBANDS; b++)
        band_draw(b, 1);
    lcd_sync();
    band_next = -1;
}

static void screen_message(const char *title, const char *line)
{
    loupe_screen_message(title, line);
    screen_now();
}

/* a pass of the main loop: one band, if the panel is free */
static void screen_poll(void)
{
    if (band_next < 0) {
        if (!loupe_screen_dirty())
            return;
        band_next = 0;
    }
    if (!lcd_idle())
        return;
    band_draw((uint32_t)band_next, 0);
    if (++band_next >= (int8_t)NBANDS)
        band_next = -1;
}

/* ---------------------------------------------------------------- the crash --- */
static void hex8(char *b, uint32_t v)
{
    uint32_t i;
    for (i = 0; i < 8u; i++)
        b[i] = "0123456789ABCDEF"[(v >> (28u - 4u * i)) & 15u];
    b[8] = 0;
}

static void fm1_fault(const fm1_crash_t *c)
{
    char b[40];
    uint32_t t0;
    fm1_audio_stop();
    lcd_wake_now();
    b[0] = 'P';
    b[1] = 'C';
    b[2] = ' ';
    hex8(b + 3, c->pc);
    b[11] = ' ';
    b[12] = 'V';
    b[13] = ' ';
    hex8(b + 14, c->vec);
    screen_message("LOUPE CRASHED", b);
    t0 = fm1_ticks();
    while ((uint32_t)(fm1_ticks() - t0) < 4000u * 1000u * FM1_TICKS_PER_US)
        ;
    fm1_reboot();
}

/* -------------------------------------------------------------------- MIDI --- */
/* MIDI in: usb.c's ring (USB-MIDI packets, filled by usb_poll) is emptied by the audio interrupt before each block: the
 * real-time bytes to the looper there, the rest through this ring to the main loop (loupe_midi_in) */
#define MAINQ 64u
static uint32_t mainq[MAINQ];
static volatile uint32_t mq_w, mq_r;

static void midi_in_drain(void)                        /* audio context */
{
    while (mi_r != mi_w) {
        uint32_t pkt = midi_in_q[mi_r % MQ], cin = pkt & 15u, b0 = (pkt >> 8) & 255u;
        RING_PUBLISH();
        mi_r++;
        if (cin == 0xFu && b0 >= 0xF8u) {
            loupe_audio_rt(LP_PORT_USB, (int)b0);
        } else if (cin >= 0x8u && cin <= 0xEu && mq_w - mq_r < MAINQ) {
            mainq[mq_w % MAINQ] = pkt;
            RING_PUBLISH();
            mq_w++;
        }
    }
    if (midi_in_overflow) {                            /* (a broken stream: what it held is gone) */
        mi_r = mi_w;
        midi_in_overflow = 0;
    }
}

static void midi_in_main(void)                         /* main loop */
{
    while (mq_r != mq_w) {
        uint32_t pkt = mainq[mq_r % MAINQ], cin = pkt & 15u;
        uint8_t m[3] = {(uint8_t)(pkt >> 8), (uint8_t)(pkt >> 16), (uint8_t)(pkt >> 24)};
        RING_PUBLISH();
        mq_r++;
        loupe_midi_in(m, cin == 0xCu || cin == 0xDu ? 2 : 3);
    }
}

/* MIDI out: what the block just rendered sent, due when the block plays (USB, and the TRS jack: usb.c mo) */
static void midi_out_drain(uint32_t due)               /* audio context */
{
    uint8_t b[48];
    int n = loupe_midi_out(b, (int)sizeof b), i = 0;
    while (i < n) {
        uint32_t st = b[i], len = st >= 0xF8u ? 1u : (st & 0xF0u) == 0xC0u || (st & 0xF0u) == 0xD0u ? 2u : 3u, pkt;
        if ((uint32_t)i + len > (uint32_t)n)
            break;
        pkt = (st >= 0xF0u ? 0xFu : st >> 4) | st << 8;
        if (len > 1u)
            pkt |= (uint32_t)b[i + 1] << 16;
        if (len > 2u)
            pkt |= (uint32_t)b[i + 2] << 24;
        mo_put(pkt, due);
        i += (int)len;
    }
}

/* -------------------------------------------------------------------- audio --- */
static const uint8_t dac_lo0[2u * LP_BLOCK];            /* (uac_tap's 7 bits below Q15: Loupe has none) */
static volatile uint32_t audio_load_q8;                 /* the render's share of a half, x256 (IIR) */

void fm1_alnk0_irq(void)                                /* via isr_alnk0 (hal/fm1_isr.S) */
{
    uint8_t p;
    uint32_t t0;
    in_audio = 1;                                       /* first: TIMER5 nests from here on */
    p = fm1_audio_pending();
    t0 = fm1_ticks();
    t5_nested_ticks = 0;
    fm1_audio_ack_aux(p);
    if (p & FM1_AUDIO_HALF) {
        uint32_t half = fm1_audio_free_half(), b, i, us;
        int32_t *o = &abuf[half * HALF_WORDS];
        uac_render_start();
        for (b = 0; b < HALF_FRAMES; b += LP_BLOCK) {
            int16_t pcm[2u * LP_BLOCK];
            int32_t *w = o + 2u * b;
            uint32_t due = t0 + (HALF_FRAMES + b) * DAC_TICKS;   /* when this block plays */
            mo.tick = due;
            midi_in_drain();
            loupe_audio(pcm, (int)LP_BLOCK);
            midi_out_drain(due);
            for (i = 0; i < 2u * LP_BLOCK; i++)
                w[i] = pcm[i];
            uac_tap(w, dac_lo0, LP_BLOCK);                 /* USB audio: the same output */
            for (i = 0; i < 2u * LP_BLOCK; i++)
                w[i] *= 128;                               /* Q15 -> 24 bit, Skiff's level */
        }
        fm1_audio_ack_half();
        us = (fm1_ticks() - t0 - t5_nested_ticks) / FM1_TICKS_PER_US;
        audio_load_q8 = (audio_load_q8 * 31u + us * 256u / (HALF_FRAMES * 1000000u / 44100u)) / 32u;
    }
    in_audio = 0;
}
extern void isr_alnk0(void);

/* ------------------------------------------------------------------- inputs --- */
/* every key change, caught by the scan as it happens: key << 8 | velocity (0: let go) */
#define KEYQ 64u
static uint16_t keyq[KEYQ];
static volatile uint8_t kq_w, kq_r;
static uint64_t keys_seen;

static void key_watch(void)                            /* TIMER5, after the scan */
{
    uint64_t now = fm1_in.keys, ch = now ^ keys_seen;
    uint32_t k;
    if (!ch)
        return;
    for (k = 0; k < FM1_NKEY; k++)
        if ((ch >> k) & 1u) {
            uint32_t on = (uint32_t)(now >> k) & 1u;
            if ((uint8_t)(kq_w + 1u) % KEYQ != kq_r) {
                keyq[kq_w] = (uint16_t)(k << 8 | (on ? fm1_in.key_vel[k] : 0u));
                kq_w = (uint8_t)((kq_w + 1u) % KEYQ);
            }
        }
    keys_seen = now;
}

void fm1_timer5_irq(void)                               /* 10 kHz: the scan, the clock, USB (Skiff's main.c) */
{
    static uint32_t sub, owed, last, acc;
    uint32_t t0 = fm1_ticks(), usb_due = sub % 5u == 0u;
    fm1_timer5_ack();
    mo.now = t0;
    fm1_input_tick();
    key_watch();
    mo_trs(t0);                                         /* the TRS jack: the MIDI due */
    smk_uart_tx_tick();
    acc += t0 - last;
    last = t0;
    while (acc >= 1000u * FM1_TICKS_PER_US) {
        acc -= 1000u * FM1_TICKS_PER_US;
        fm1_ms++;
    }
    if (usb_due)
        owed |= 1u;                                     /* 2 kHz: all USB traffic */
    if (++sub == 10u)
        sub = 0;
    if (in_audio) {                                     /* nested in a render: what can't wait for it */
        if (usb_due) {
            uac_service();
            if (usb.up && usb.config)
                ep1_tx();
        }
        t5_nested_ticks += fm1_ticks() - t0;
        return;
    }
    if (owed & 1u)
        usb_poll();
    owed = 0;
}
extern void isr_timer5(void);

/* the wheels, self-calibrating (Skiff's smk_ui.c smk_wheels, after genkigenki's layer: the pitch wheel's rest is its
 * centre, taken at power-on and followed while it rests; each range grows to what it reached; up = lower raw) */
static void wheels_poll(void)
{
    enum { DEAD = 12, SPAN0 = 80, MOD_LO = 485, MOD_HI = 615 };
    static int32_t pc, plo, phi, mlo, mhi, rest, sb = 0, sm = 0;
    int32_t p = fm1_in.wheel[0], m = fm1_in.wheel[1], d, b, mw;
    if (!p || !m)
        return;                                         /* (no reading yet) */
    if (!pc) {
        pc = p;
        plo = p - SPAN0;
        phi = p + SPAN0;
        mlo = m < MOD_LO ? m : MOD_LO;
        mhi = m > MOD_HI ? m : MOD_HI;
    }
    plo = p < plo ? p : plo;
    phi = p > phi ? p : phi;
    mlo = m < mlo ? m : mlo;
    mhi = m > mhi ? m : mhi;
    d = p - pc;
    if (d > -DEAD && d < DEAD) {
        b = 0;
        if (++rest > 200) {                             /* resting: the centre follows a slow drift */
            pc += d > 0 ? 1 : d < 0 ? -1 : 0;
            rest = 0;
        }
    } else {
        rest = 0;
        b = d > 0 ? (d - DEAD) * 8191 / (phi - pc - DEAD > 1 ? phi - pc - DEAD : 1)
                  : (d + DEAD) * 8192 / (pc - plo - DEAD > 1 ? pc - plo - DEAD : 1);
        b = lp_clamp(b, -8192, 8191);
    }
    mw = mhi - m <= DEAD ? 0 : lp_clamp((mhi - m - DEAD) * 127 / (mhi - mlo - DEAD > 1 ? mhi - mlo - DEAD : 1), 0, 127);
    if (b != sb) {
        loupe_wheel(0, b + 8192);
        sb = b;
    }
    if (mw != sm) {
        loupe_wheel(1, mw);
        sm = mw;
    }
}

static uint8_t fader_seen[4], press_seen[SMK_NPAD];
static uint32_t press_at;

static void inputs_poll(void)
{
    uint32_t pressed, released, i;
    int32_t v;
    while (kq_r != kq_w) {                              /* keys */
        uint32_t e = keyq[kq_r];
        kq_r = (uint8_t)((kq_r + 1u) % KEYQ);
        if (e & 255u)
            loupe_key((int)(e >> 8), (int)smk_vel(e & 255u), 1);
        else
            loupe_key((int)(e >> 8), 0, 0);
    }
    while ((v = smk_padq_take()) >= 0) {                /* pads (smk_pad_steps: each press comes here) */
        uint32_t pad = (uint32_t)v >> 8, vel = (uint32_t)v & 255u;
        loupe_pad((int)pad, vel ? (int)smk_vel(vel) : 0, vel != 0);
        press_seen[pad & 15u] = 0;
    }
    if (fm1_ms - press_at >= 10u) {                     /* the pads' pressure, 100 a second at most */
        press_at = fm1_ms;
        for (i = 0; i < SMK_NPAD; i++) {
            uint8_t pr = (fm1_in.pad_st[i] & 0x80u) ? fm1_in.pad_press[i] : 0u;
            if (pr != press_seen[i]) {
                press_seen[i] = pr;
                if (pr)
                    loupe_pad_pressure((int)i, pr);
            }
        }
    }
    pressed = fm1_input_edges(&released);              /* buttons */
    for (i = 0; i < FM1_NBTN; i++) {
        if ((pressed >> i) & 1u)
            loupe_button((int)i, 1);
        if ((released >> i) & 1u)
            loupe_button((int)i, 0);
    }
    for (i = 0; i < FM1_NENC; i++) {                   /* knobs */
        int32_t d = fm1_enc_take(i);
        if (d)
            loupe_encoder((int)i, (int)d);
    }
    for (i = 0; i < 4u; i++)                           /* faders */
        if (fm1_in.fader[i] != fader_seen[i]) {
            fader_seen[i] = fm1_in.fader[i];
            loupe_fader((int)i, fader_seen[i]);
        }
    wheels_poll();
}

static void leds_poll(void)
{
    uint32_t i;
    for (i = 0; i < FM1_NBTN; i++)
        fm1_led[i] = (uint8_t)loupe_led((int)i);
    fm1_led[18] = 0;                                   /* (SEQ PLAY's red: unused) */
    for (i = 0; i < SMK_NPAD; i++) {
        uint32_t c = loupe_pad_rgb((int)i);            /* (at half: the LEDs are bright) */
        padled_set(i, (uint8_t)(((c >> 16) & 255u) >> 1), (uint8_t)(((c >> 8) & 255u) >> 1), (uint8_t)((c & 255u) >> 1));
    }
}

/* ------------------------------------------------------------------ storage --- */
/* Loupe's slots on the flash (loupe_api.h loupe_store_*): 32 KiB a session, sessions 0..2 in the stock VM after the
 * settings' sector, 3..7 in USRFLASH; the settings (slot 8) one sector. Written from its start, each sector erased
 * as the write reaches it; read through IRQ-off windows (storage_hw.c) */
#define SLOT_LEN 0x8000u
static uint32_t slot_base(int s)
{
    return s == LP_SETTINGS_SLOT ? FL_DATA_LO : s < 3 ? FL_DATA_LO + 0x1000u + (uint32_t)s * SLOT_LEN
                                                       : FL_SMP_LO + (uint32_t)(s - 3) * SLOT_LEN;
}
_Static_assert(FL_DATA_LO + 0x1000u + 3u * SLOT_LEN <= FL_DATA_HI, "sessions 0..2 inside Loupe's data area");
_Static_assert(FL_SMP_LO + 5u * SLOT_LEN <= FL_SMP_HI, "sessions 3..7 inside USRFLASH");
static struct {
    int8_t slot;
    uint8_t write, ok;
    uint32_t base, len, pos, erased;                    /* erased: bytes from the start ready to program */
} sio = {-1, 0, 0, 0, 0, 0, 0};

int loupe_store_open(int slot, int write)
{
    uint8_t m[4];
    if (!flash_ok || slot < 0 || slot > LP_SETTINGS_SLOT)
        return 0;
    sio.slot = (int8_t)slot;
    sio.write = (uint8_t)(write != 0);
    sio.ok = 1;
    sio.base = slot_base(slot);
    sio.len = slot == LP_SETTINGS_SLOT ? 0x1000u : SLOT_LEN;
    sio.pos = sio.erased = 0;
    if (write)
        return 1;
    if (st_read(sio.base, m, 4) || (m[0] & m[1] & m[2] & m[3]) == 0xFFu) {
        sio.slot = -1;
        return 0;                                       /* erased: an empty slot */
    }
    return 1;
}

int loupe_store_io(uint8_t *buf, int n)
{
    uint32_t k;
    if (sio.slot < 0 || n <= 0)
        return 0;
    fm1_wdt_feed();
    if (sio.write) {
        if (!sio.ok || sio.pos + (uint32_t)n > sio.len) {
            sio.ok = 0;                                 /* (a session too big for its slot) */
            return 0;
        }
        while (sio.erased < sio.pos + (uint32_t)n) {
            if (st_erase(sio.base + sio.erased)) {
                sio.ok = 0;
                return 0;
            }
            sio.erased += 0x1000u;
            fm1_wdt_feed();
        }
        if (st_prog(sio.base + sio.pos, buf, (uint32_t)n)) {
            sio.ok = 0;
            return 0;
        }
        sio.pos += (uint32_t)n;
        return n;
    }
    k = sio.len - sio.pos < (uint32_t)n ? sio.len - sio.pos : (uint32_t)n;
    if (k && st_read(sio.base + sio.pos, buf, k))
        return 0;
    sio.pos += k;
    return (int)k;
}

void loupe_store_close(int commit)
{
    if (sio.slot >= 0 && sio.write && (!commit || !sio.ok || sio.pos == 0u))
        st_erase(sio.base);                             /* deleted (nothing written), or a write cut short: the
                                                         * first sector goes, the slot reads as empty */
    sio.slot = -1;
}

/* ---------------------------------------------------------------- the loop --- */
static void enter_uboot(const char *why)
{
    fm1_audio_stop();
    screen_message("UPDATE MODE", why);
    fm1_delay_ms(20);
    usb_detach();
    fm1_delay_ms(30);
    bootguard.pending = 0;                              /* intentional: not a failed boot */
    fm1_enter_uboot();
}

/* what every pass checks: the watchdog, USB, the update protocol, the boot ROM's ways in */
static void system_poll(void)
{
    static uint32_t both_at;
    static uint8_t counting;
    uint32_t both = 1u << FM1_BTN_OCT_DOWN | 1u << FM1_BTN_OCT_UP;
    fm1_wdt_feed();
    usb_retry(fm1_ms);
    if (fm1_ms > 30000u && bootguard.pending) {        /* 30 s up: this boot is a good one */
        bootguard.pending = 0;
        bootguard.failed = 0;
        if (!safe_mode)
            bootguard.safe = 0;
    }
    if ((fm1_in.buttons & both) != both) {             /* OCTAVE- + OCTAVE+ held 5 s: the boot ROM (a countdown
                                                        * from 2 s; letting go cancels it) */
        if (counting) {
            counting = 0;
            screen_message(0, 0);
            if (safe_mode)
                screen_message("SAFE MODE", "INSTALL A FIRMWARE OVER USB");
            else
                screen_now();
        }
        both_at = fm1_ms;
    } else if (fm1_ms - both_at > 5000u) {
        enter_uboot("BOOT ROM (OCT- + OCT+)");
    } else if (fm1_ms - both_at > 2000u) {
        static const char *const N[4] = {"", "1", "2", "3"};
        uint32_t left = (5000u - (fm1_ms - both_at) + 999u) / 1000u;
        if (left != counting) {
            counting = (uint8_t)left;
            screen_message(N[left & 3u], "KEEP HOLDING: UPDATE MODE");
        }
    }
    ota_service();                                      /* the installers' handshake */
    if (usb.ota_req) {                                  /* an update: the package pulled and checked, the loader
                                                         * staged; returns only if nothing was committed */
        usb.ota_req = 0;
        if (flash_ok)
            ota_session();
        screen_message(0, 0);
        if (safe_mode)
            screen_message("SAFE MODE", "INSTALL A FIRMWARE OVER USB");
        else
            screen_now();
    }
    if (usb.uboot_req)                                  /* the soft key, F0 22 24 35 7D F7 */
        enter_uboot("BOOT ROM (USB)");
}

/* two boots in a row died early: no sound, no core, only what an update needs */
static void safe_loop(void)
{
    screen_message("SAFE MODE", "INSTALL A FIRMWARE OVER USB");
    usb_start();
    smk_uart_tx_init();
    fm1_timer5_start(isr_timer5, 4);
    fm1_guard_lock_top();
    fm1_irq_enable_all();
    for (;;)
        system_poll();
}

static void loupe_main(void)
{
    uint32_t f = irq_save(), load_at = 0;
    flash_ok = FL_JEDEC_OK(FL_FAR(fl_jedec_ram)());     /* the SMK-37's part: else no storage, no updates here */
    irq_restore(f);
    if (flash_ok) {
        fl_plain_window_init();                         /* (the trim and the stores read as plain text) */
        ota_boot_cleanup();                             /* a staging area an update left */
    }
    lcd_init();
    fm1_input_init();
    if (flash_ok)
        smk_trim_load(fm1_xip_ptr(SMK_TRIM_FLASH));     /* the unit's key and pad curves (USRTRIM: read only) */
    smk_pad_steps = 1;                                  /* every pad press comes to Loupe (smk_padq) */
    if (safe_mode) {
        safe_loop();
        return;
    }
    screen_message("LOUPE", LOUPE_VERSION);
    loupe_set_caps(LP_CAP_NO_TRS_IN);
    loupe_init();                                       /* (reads the settings from the flash) */
    loupe_set_caps(LP_CAP_NO_TRS_IN);
    {
        uint32_t i;
        for (i = 0; i < 2u * HALF_WORDS; i++)
            abuf[i] = 0;
    }
    fm1_audio_init(abuf, HALF_WORDS, isr_alnk0, 3);
    usb_start();
    smk_uart_tx_init();                                 /* the TRS jack: MIDI OUT */
    fm1_timer5_start(isr_timer5, 4);                    /* above the audio: the scan nests into a render */
    fm1_guard_lock_top();
    fm1_irq_enable_all();
    fm1_delay_ms(600);                                  /* the name a moment (the faders and wheels settle) */
    {
        uint32_t i;
        for (i = 0; i < 4u; i++)
            fader_seen[i] = fm1_in.fader[i];           /* (the faders where they are: no jump at start) */
        fm1_input_edges(&i);                           /* (presses during the splash: dropped) */
        kq_r = kq_w;
        keys_seen = fm1_in.keys;
    }
    screen_message(0, 0);
    screen_now();
    for (;;) {
        system_poll();
        inputs_poll();
        midi_in_main();
        loupe_control(fm1_ms);
        if (fm1_ms - load_at >= 500u) {                 /* the CPU readout (GLOBE page) */
            load_at = fm1_ms;
            loupe_set_load((int)((audio_load_q8 * 100u + 128u) >> 8) + 1);
        }
        leds_poll();
        if (lcd_idle()) {
            padled_flush();                             /* (between screen transfers: the same SPI) */
            screen_poll();
        }
    }
}

void fm1_cstart(void)
{
    extern uint32_t _data_start[], _data_end[], _data_load[], _bss_start[], _bss_end[];
    extern uint32_t _pool_start[], _pool_end[], _rt_start[], _rt_end[], _rt_load[], _ramx_start[], _ramx_end[];
    uint32_t *s, *d, p3, src, wdt, safe = 0;
    fm1_time_init();
    fm1_reset_reason();
    p3 = fm1_boot.p3_rst;
    src = fm1_boot.rst_src;
    wdt = fm1_boot.wdt_con;
    fm1_wdt_arm(0x0D);                                  /* 8 s */
    if (bootguard.magic != BOOTGUARD_MAGIC) {
        bootguard.magic = BOOTGUARD_MAGIC;
        bootguard.failed = bootguard.pending = bootguard.safe = 0;
    }
    if (bootguard.pending)                              /* the last boot died in its first 30 s */
        bootguard.failed++;
    bootguard.pending = 1;
    if (bootguard.failed >= 2u) {
        bootguard.failed = 0;
        if (bootguard.safe >= 2u) {                     /* safe mode died twice as well: the boot ROM */
            bootguard.safe = 0;
            bootguard.pending = 0;
            fm1_enter_uboot();
        }
        bootguard.safe++;
        safe = 1;
    }
    fm1_irq_init();
    for (d = _bss_start; d < _bss_end; d++)
        *d = 0;
    for (d = _pool_start; d < _pool_end; d++)
        *d = 0;
    for (d = _ramx_start; d < _ramx_end; d++)
        *d = 0;
    for (s = _data_load, d = _data_start; d < _data_end; s++, d++)
        *d = *s;
    for (s = _rt_load, d = _rt_start; d < _rt_end; s++, d++)
        *d = *s;                                        /* the flash driver's code that runs from RAM */
    safe_mode = (uint8_t)safe;                          /* (after the RAM is set up: it is in .bss) */
    fm1_mailbox_clear();
    fm1_guard_enable(FM1_GUARD_STACK | FM1_GUARD_WRITE | FM1_GUARD_BUS | FM1_GUARD_PC);
    fm1_boot.p3_rst = (uint8_t)p3;
    fm1_boot.rst_src = src;
    fm1_boot.wdt_con = (uint8_t)wdt;
    loupe_main();
    for (;;)
        ;
}
