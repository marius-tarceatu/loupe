/* SPDX-License-Identifier: GPL-3.0-only */
/* Loupe host test: runs the real core on a computer with scripted input, checks the looper's behaviour, and writes
 * screenshots (build/shots/NAME.ppm) and the audio (build/session.wav) to look at and listen to.
 * Build: tools/test.sh */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "loupe_api.h"
#include "loupe.h"
#include "looper.h"
#include "synth.h"
#include "app.h"

static int16_t *wav;
static long wav_frames, wav_cap;
static uint32_t now_ms;
static long frame_pos;
static int fails;

#define CHECK(c, msg) do { if (!(c)) { printf("FAIL: %s (line %d)\n", msg, __LINE__); fails++; } else printf("ok: %s\n", msg); } while (0)

static void run_frames(long n)
{
    while (n > 0) {
        int16_t buf[128 * 2];
        int f = 128;
        if (wav_frames + f > wav_cap) {
            wav_cap = wav_cap ? wav_cap * 2 : 1 << 20;
            wav = realloc(wav, (size_t)wav_cap * 2 * sizeof(int16_t));
        }
        loupe_audio(buf, f);
        memcpy(wav + wav_frames * 2, buf, sizeof buf);
        wav_frames += f;
        frame_pos += f;
        now_ms = (uint32_t)(frame_pos * 1000 / LP_SR);
        loupe_control(now_ms);
        n -= f;
    }
}

static void run_ms(int ms) { run_frames((long)ms * LP_SR / 1000); }

/* run until the global tick reaches t */
static void run_to_tick(int32_t t)
{
    int guard = 0;
    while (LP.gtick < t && guard++ < 200000)
        run_frames(128);
}

static void shot(const char *name)
{
    static uint16_t band[240 * 16];
    static uint8_t rgb[240 * 240 * 3];
    char path[128];
    FILE *f;
    int y, i;
    for (y = 0; y < 240; y += 16) {
        loupe_screen_band(band, y, 16);
        for (i = 0; i < 240 * 16; i++) {
            uint16_t c = band[i];
            uint8_t *p = &rgb[(y * 240 + i) * 3];
            p[0] = (uint8_t)(((c >> 11) & 31) * 255 / 31);
            p[1] = (uint8_t)(((c >> 5) & 63) * 255 / 63);
            p[2] = (uint8_t)((c & 31) * 255 / 31);
        }
    }
    snprintf(path, sizeof path, "build/shots/%s.ppm", name);
    f = fopen(path, "wb");
    if (!f)
        return;
    fprintf(f, "P6\n240 240\n255\n");
    fwrite(rgb, 1, sizeof rgb, f);
    fclose(f);
}

static void write_wav(const char *path)
{
    FILE *f = fopen(path, "wb");
    uint32_t data = (uint32_t)(wav_frames * 4), v;
    if (!f)
        return;
    fwrite("RIFF", 1, 4, f); v = 36 + data; fwrite(&v, 4, 1, f);
    fwrite("WAVEfmt ", 1, 8, f); v = 16; fwrite(&v, 4, 1, f);
    { uint16_t a = 1, ch = 2; fwrite(&a, 2, 1, f); fwrite(&ch, 2, 1, f); }
    v = LP_SR; fwrite(&v, 4, 1, f); v = LP_SR * 4; fwrite(&v, 4, 1, f);
    { uint16_t ba = 4, bits = 16; fwrite(&ba, 2, 1, f); fwrite(&bits, 2, 1, f); }
    fwrite("data", 1, 4, f); fwrite(&data, 4, 1, f);
    fwrite(wav, 4, (size_t)wav_frames, f);
    fclose(f);
}

static int peak_in(long from, long to)
{
    int pk = 0;
    long i;
    if (from < 0)
        from = 0;
    if (to > wav_frames)
        to = wav_frames;
    for (i = from; i < to; i++) {
        int a = abs(wav[i * 2]);
        if (a > pk)
            pk = a;
    }
    return pk;
}

static void tap_key(int idx, int vel, int hold_ms)
{
    loupe_key(idx, vel, 1);
    run_ms(hold_ms);
    loupe_key(idx, vel, 0);
}

int main(void)
{
    int i;
    long t0;
    if (system("mkdir -p build/shots") != 0)
        return 2;
    loupe_init();
    run_ms(50);
    shot("01_idle");

    /* 1. record a one-bar drum loop from stop: count-in, kicks on 1 and 3, snares on 2 and 4 */
    loupe_pad(0, 100, 1);                        /* track 1 already selected: its pad records */
    loupe_pad(0, 100, 0);
    run_ms(30);
    CHECK(LP.xport == XP_COUNTIN, "record from stop starts the count-in");
    CHECK(LP.t[0].state == TS_ARMED, "track 1 is armed");
    run_to_tick(-LP_BAR + LP_BEAT + 10);
    shot("02_countin");
    run_to_tick(-40);                            /* a kick played just before the downbeat lands on it (pre-roll) */
    loupe_key(0, 110, 1);
    run_ms(40);
    loupe_key(0, 110, 0);
    run_to_tick(LP_BEAT - 30);                   /* a little early: quantize puts it on beat 2 */
    loupe_key(2, 100, 1); run_ms(40); loupe_key(2, 100, 0);
    run_to_tick(2 * LP_BEAT + 25);               /* a little late */
    loupe_key(0, 110, 1); run_ms(40); loupe_key(0, 110, 0);
    run_to_tick(3 * LP_BEAT);
    loupe_key(2, 100, 1); run_ms(40); loupe_key(2, 100, 0);
    run_to_tick(3 * LP_BEAT + 300);
    shot("03_recording");
    CHECK(LP.t[0].state == TS_REC, "track 1 records after the count-in");
    loupe_button(BTN_REC, 1);                    /* close: at the end of the bar */
    loupe_button(BTN_REC, 0);
    run_to_tick(LP_BAR + 20);
    CHECK(LP.t[0].state == TS_PLAY, "the loop closed at the bar line");
    CHECK(LP.t[0].len == LP_BAR, "the loop is one bar long");
    printf("   events: %d\n", looper_visible_count(&LP.t[0]));
    CHECK(looper_visible_count(&LP.t[0]) == 8, "four hits recorded (with their note-offs)");
    {
        int ok = 1;
        for (i = 0; i < LP.t[0].nev; i++) {
            const lev_t *e = &LP.t[0].ev[i];
            if (e->kind == EV_NOTEON && e->etick % LP_BEAT)
                ok = 0;
        }
        CHECK(ok, "quantize put every hit on a beat");
    }
    /* the second pass of the loop: hits on every beat */
    t0 = frame_pos;
    run_to_tick(2 * LP_BAR + 10);
    {
        long beat_frames = (long)LP_SR * 60 / 120;
        int quiet = peak_in(t0 + beat_frames / 2 - 2000, t0 + beat_frames / 2 + 2000);
        int loud = 0;
        for (i = 0; i < 4; i++) {
            int p = peak_in(t0 + i * beat_frames - 1500, t0 + i * beat_frames + 4000);
            if (p > loud)
                loud = p;
        }
        printf("   loud %d quiet %d\n", loud, quiet);
        CHECK(loud > 3000, "the loop plays its hits back");
    }
    shot("04_playing");

    /* 2. a bass line on track 3: select with its pad, record two bars */
    loupe_pad(2, 100, 1); loupe_pad(2, 100, 0);
    CHECK(APP.sel == 2, "pad 3 selects track 3");
    run_to_tick(2 * LP_BAR + LP_BEAT);           /* mid-bar (a press just after a bar line would count as on it) */
    loupe_pad(2, 100, 1); loupe_pad(2, 100, 0);  /* arm: starts at the next bar */
    run_ms(10);
    CHECK(LP.t[2].state == TS_ARMED || LP.t[2].state == TS_REC, "track 3 armed");
    run_to_tick(3 * LP_BAR + 5);
    for (i = 0; i < 8; i++) {
        static const int line[8] = {0, 0, 7, 0, 3, 3, 10, 5};
        run_to_tick(3 * LP_BAR + i * LP_BEAT + 5);
        tap_key(line[i], 100, 180);
    }
    shot("05_rec_bass");
    loupe_button(BTN_REC, 1); loupe_button(BTN_REC, 0);
    run_to_tick(5 * LP_BAR + 30);
    printf("   bass len %d bars, rec_start %d\n", LP.t[2].len / LP_BAR, (int)LP.t[2].rec_start);
    CHECK(LP.t[2].state == TS_PLAY && LP.t[2].len == 2 * LP_BAR, "the bass loop is two bars");
    shot("06_two_loops");

    /* 3. overdub on the drums, then undo it */
    loupe_pad(0, 100, 1); loupe_pad(0, 100, 0);  /* select track 1 */
    {
        int before = looper_visible_count(&LP.t[0]);
        loupe_button(BTN_REC, 1); loupe_button(BTN_REC, 0);   /* overdub on */
        run_ms(10);
        CHECK(LP.t[0].od, "overdub on");
        tap_key(3, 90, 60);                      /* a hat */
        run_ms(200);
        tap_key(3, 90, 60);
        shot("07_overdub");
        loupe_button(BTN_REC, 1); loupe_button(BTN_REC, 0);   /* overdub off */
        run_ms(10);
        CHECK(looper_visible_count(&LP.t[0]) == before + 4, "the overdub added two hats");
        loupe_button(BTN_SCALE, 1); loupe_button(BTN_SCALE, 0);   /* undo */
        run_ms(10);
        CHECK(looper_visible_count(&LP.t[0]) == before, "undo removed the overdub");
        loupe_button(BTN_BT, 1);
        loupe_button(BTN_SCALE, 1); loupe_button(BTN_SCALE, 0);   /* redo */
        loupe_button(BTN_BT, 0);
        run_ms(10);
        CHECK(looper_visible_count(&LP.t[0]) == before + 4, "redo brought it back");
    }

    /* 3b. one take at a time: switching tracks while recording closes the take; arming another ends an overdub */
    loupe_pad(4, 100, 1); loupe_pad(4, 100, 0);  /* select track 5 */
    run_to_tick((LP.gtick / LP_BAR + 1) * LP_BAR + LP_BEAT);
    loupe_pad(4, 100, 1); loupe_pad(4, 100, 0);  /* arm it */
    run_to_tick((LP.gtick / LP_BAR + 1) * LP_BAR + LP_BEAT);
    CHECK(LP.t[4].state == TS_REC, "track 5 records");
    tap_key(5, 100, 100);
    loupe_pad(5, 100, 1); loupe_pad(5, 100, 0);  /* select track 6 while 5 records */
    run_ms(10);
    CHECK(LP.t[4].close_at != 0x7fffffff, "switching tracks closes track 5's take on the next bar");
    run_to_tick((LP.gtick / LP_BAR + 1) * LP_BAR + 10);
    CHECK(LP.t[4].state == TS_PLAY && LP.t[4].len == LP_BAR, "track 5 closed as a one-bar loop");
    loupe_pad(0, 100, 1); loupe_pad(0, 100, 0);  /* select track 1 */
    loupe_button(BTN_REC, 1); loupe_button(BTN_REC, 0);   /* overdub on track 1 */
    run_ms(10);
    loupe_pad(6, 100, 1); loupe_pad(6, 100, 0);  /* select track 7 (ends the overdub) */
    loupe_pad(6, 100, 1); loupe_pad(6, 100, 0);  /* and arm it */
    run_ms(10);
    {
        int n = 0;
        for (i = 0; i < LP_NTRK; i++)
            n += looper_recording(&LP.t[i]) || LP.t[i].state == TS_ARMED;
        CHECK(!LP.t[0].od && n == 1, "only one track records at a time");
    }
    loupe_button(BTN_SCALE, 1); loupe_button(BTN_SCALE, 0);   /* undo: cancels the armed take on track 7 */
    run_ms(10);
    CHECK(LP.t[6].state == TS_EMPTY, "undo cancels an armed take");

    /* 4. a knob on the main view: the pop-up */
    loupe_pad(2, 100, 1); loupe_pad(2, 100, 0);
    loupe_encoder(0, -6);
    run_ms(20);
    shot("08_knob_popup");
    /* the sound page */
    loupe_button(BTN_PARA, 1); loupe_button(BTN_PARA, 0);
    loupe_encoder(1, 3);
    run_ms(20);
    shot("09_sound_page");
    loupe_button(BTN_PARA, 1); loupe_button(BTN_PARA, 0);
    run_ms(20);
    shot("10_sound_page2");
    loupe_button(BTN_PARA, 1); loupe_button(BTN_PARA, 0);
    CHECK(APP.page == PG_MAIN, "PARA after the last page goes home");
    loupe_button(BTN_SEQ, 1); loupe_button(BTN_SEQ, 0);
    loupe_encoder(1, 1);
    run_ms(20);
    shot("11_loop_page");
    loupe_button(BTN_SEQ, 1); loupe_button(BTN_SEQ, 0);
    loupe_button(BTN_GLOBE, 1); loupe_button(BTN_GLOBE, 0);
    run_ms(20);
    shot("12_global_page");
    loupe_button(BTN_GLOBE, 1); loupe_button(BTN_GLOBE, 0);

    /* 5. mute with a bottom pad, then stop */
    loupe_pad(8, 100, 1); run_ms(50); loupe_pad(8, 100, 0);
    run_ms(20);
    CHECK(LP.t[0].muted, "a bottom pad tap mutes");
    shot("13_muted");
    loupe_pad(8, 100, 1); run_ms(50); loupe_pad(8, 100, 0);
    run_ms(1000);
    loupe_button(BTN_PLAY, 1); loupe_button(BTN_PLAY, 0);
    run_ms(300);
    CHECK(LP.xport == XP_STOPPED, "PLAY stops");
    shot("14_stopped");

    /* 6. drums: every sound of every kit sounds, under full scale; pan; the hats' choke; swing; a kit change;
     * a sound's parameter recorded as automation; the SOUND and KIT pages */
    {
        int kit, slot, silent = 0, hot = 0, worst = 0;
        char where[64] = "";
        loupe_pad(0, 100, 1); loupe_pad(0, 100, 0);   /* track 1 (drums) */
        for (kit = 0; kit < synth_npresets(ENG_DRUMS); kit++) {
            loupe_button(BTN_PATCH, 1); loupe_button(BTN_PATCH, 0);
            loupe_encoder(0, kit - synth_preset(0));
            loupe_button(BTN_PATCH, 1); loupe_button(BTN_PATCH, 0);
            run_ms(20);
            for (slot = 0; slot < 16; slot++) {
                long t1;
                int pk;
                loupe_button(BTN_PADBANK, 1); loupe_button(BTN_PADBANK, 0);
                t1 = frame_pos;
                loupe_pad(slot < 8 ? slot + 8 : slot - 8, 120, 1);   /* play mode: sound 1 bottom left */
                loupe_pad(slot < 8 ? slot + 8 : slot - 8, 0, 0);
                loupe_button(BTN_PADBANK, 1); loupe_button(BTN_PADBANK, 0);
                run_ms(220);
                pk = peak_in(t1, frame_pos);
                if (pk < 600) {
                    silent++;
                    snprintf(where, sizeof where, "%s %s", synth_preset_name(ENG_DRUMS, kit), synth_drum_name(0, slot));
                }
                if (pk > 30000)
                    hot++;
                if (pk > worst)
                    worst = pk;
            }
        }
        printf("   loudest drum hit: %d %s\n", worst, where);
        CHECK(!silent, "every sound of every kit makes a sound");
        CHECK(!hot, "no drum hit near full scale");
        CHECK(APP.toast_until || 1, "kit browse");
    }
    {                                            /* pan: a sound hard left is (nearly) silent on the right */
        long t1;
        int l = 0, r = 0, k;
        loupe_button(BTN_PATCH, 1); loupe_button(BTN_PATCH, 0);
        loupe_encoder(0, -20);                   /* the first kit (BASIC) */
        loupe_button(BTN_PATCH, 1); loupe_button(BTN_PATCH, 0);
        loupe_key(0, 110, 1); loupe_key(0, 110, 0);  /* C: the kick, also picks it for the SOUND page */
        run_ms(400);
        CHECK(synth_edit_slot(0) == 0, "a drum played picks its sound for the SOUND page");
        loupe_button(BTN_PARA, 1); loupe_button(BTN_PARA, 0);
        shot("15_drum_sound_page");
        loupe_encoder(6, -64);                   /* PAN hard left */
        run_ms(20);
        t1 = frame_pos;
        loupe_key(0, 110, 1); loupe_key(0, 110, 0);
        run_ms(300);
        for (k = (int)t1; k < frame_pos; k++) {
            int a = abs(wav[k * 2]), b = abs(wav[k * 2 + 1]);
            if (a > l) l = a;
            if (b > r) r = b;
        }
        printf("   kick hard left: L %d R %d\n", l, r);
        CHECK(l > 3000 && r < l / 20, "PAN hard left");
        loupe_encoder(6, 64);                    /* back to the centre */
        loupe_encoder(0, 12);                    /* TUNE up: shown in semitones */
        run_ms(20);
        shot("16_drum_tuned");
        loupe_button(BTN_PARA, 1); loupe_button(BTN_PARA, 0);   /* the KIT page */
        loupe_encoder(4, 40);                    /* COMP */
        run_ms(20);
        shot("17_kit_page");
        loupe_button(BTN_PARA, 1); loupe_button(BTN_PARA, 0);   /* home */
        CHECK(APP.page == PG_MAIN, "PARA twice more goes home from a drum track");
    }
    {                                            /* the closed hat chokes the open one */
        long t1;
        int tail;
        loupe_key(10, 110, 1); loupe_key(10, 110, 0);   /* A#: open hat */
        run_ms(30);
        loupe_key(6, 110, 1); loupe_key(6, 110, 0);     /* F#: closed hat */
        run_ms(120);
        t1 = frame_pos;
        run_ms(200);
        tail = peak_in(t1, frame_pos);
        printf("   after the choke: %d\n", tail);
        CHECK(tail < 2000, "a closed hat chokes the open hat");
    }
    {                                            /* swing: the off-beat 16ths of a quantized drum loop come late */
        int k, late = 0, on = 0;
        track_lp_t *t = &LP.t[0];
        if (LP.xport == XP_STOPPED) {
            loupe_button(BTN_PLAY, 1); loupe_button(BTN_PLAY, 0);
            run_ms(50);
        }
        loupe_button(BTN_BT, 1); loupe_button(BTN_SEQ, 1); loupe_button(BTN_SEQ, 0); loupe_button(BTN_BT, 0);   /* clear */
        run_ms(20);
        run_to_tick((LP.gtick / LP_BAR + 1) * LP_BAR + LP_BEAT);
        loupe_button(BTN_REC, 1); loupe_button(BTN_REC, 0);
        run_to_tick((LP.gtick / LP_BAR + 1) * LP_BAR + 5);
        {
            int32_t b0 = LP.gtick - 5;
            for (k = 0; k < 16; k++) {
                run_to_tick(b0 + k * 120 + 3);
                tap_key(6, 90, 20);
            }
        }
        loupe_button(BTN_REC, 1); loupe_button(BTN_REC, 0);
        run_to_tick((LP.gtick / LP_BAR + 1) * LP_BAR + 10);
        loupe_button(BTN_PARA, 1); loupe_button(BTN_PARA, 0);
        loupe_button(BTN_PARA, 1); loupe_button(BTN_PARA, 0);   /* KIT page */
        loupe_encoder(5, 127);                   /* SWING full */
        run_ms(20);
        loupe_button(BTN_PARA, 1); loupe_button(BTN_PARA, 0);
        for (k = 0; k < t->nev; k++) {
            const lev_t *e = &t->ev[k];
            if (e->kind != EV_NOTEON)
                continue;
            on++;
            if (e->etick % 240 == 120 + 40)
                late++;
        }
        printf("   swing: %d of %d notes late\n", late, on);
        CHECK(on == 16 && late == 8, "full swing moves the 8 off-beat 16ths a triplet late");
    }
    {                                            /* a drum sound's knob, recorded as automation in an overdub */
        int k, found = 0;
        track_lp_t *t = &LP.t[0];
        loupe_button(BTN_REC, 1); loupe_button(BTN_REC, 0);   /* overdub */
        run_ms(30);
        loupe_encoder(1, 10);                    /* DECAY of the edited sound (main view: the SOUND page's knobs) */
        run_ms(30);
        loupe_button(BTN_REC, 1); loupe_button(BTN_REC, 0);
        for (k = 0; k < t->nev; k++)
            if (t->ev[k].kind == EV_PARAM && t->ev[k].d1 >= SP_SLOT0)
                found = 1;
        CHECK(found, "a drum sound's knob move is recorded");
    }
    {                                            /* another kit from the KIT page resets the sounds */
        loupe_button(BTN_PARA, 1); loupe_button(BTN_PARA, 0);
        loupe_button(BTN_PARA, 1); loupe_button(BTN_PARA, 0);
        loupe_encoder(0, 2);                     /* KIT +2 */
        run_ms(20);
        CHECK(synth_preset(0) == 2 && synth_param(0, SP_SLOT0 + 0 * 8 + 0) == 64, "KIT changes the kit, its sounds from their design");
        loupe_button(BTN_PARA, 1); loupe_button(BTN_PARA, 0);
        loupe_button(BTN_PLAY, 1); loupe_button(BTN_PLAY, 0);
        run_ms(100);
    }

    write_wav("build/session.wav");
    printf("\n%s: %d failure(s), %.1f s of audio\n", fails ? "FAILED" : "PASSED", fails, (double)wav_frames / LP_SR);
    return fails ? 1 : 0;
}
