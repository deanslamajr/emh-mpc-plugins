/* Offline tests for the LFO engine (lfo_core.c). No host, no ALSA. Run with core/test.sh.
 *
 * The phase checks compare the engine with an exact phase from integer arithmetic: for a period of P frames (an integer),
 * the phase at frame n is (n mod P) / P. Controls: a float phase accumulator (the SDK's dsp::LFO method) must fail the
 * same check, so the check can see the known bug. */
#include "lfo_core.h"
#include "rate_gate.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define SR 44100.0
static int fails, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* the distance between two phases on the circle */
static double pdist(double a, double b) { double d = fabs(a - b); return d > 0.5 ? 1.0 - d : d; }
static lfo_host_t host_none(void) { return (lfo_host_t){.ppq = -1.0, .bpm = 0.0}; }

/* ---- Free mode over a simulated year ---- */

/* exact phase for a period of num/den frames per cycle... expressed as cycles = n * den / num */
static double exact_phase(uint64_t n, uint64_t num, uint64_t den) {
    unsigned __int128 c = (unsigned __int128)n * den;
    return (double)(uint64_t)(c % num) / (double)num;
}

static void test_year_free(void) {
    lfo_t l;
    const uint64_t YEAR = (uint64_t)(365.0 * 86400.0 * SR);
    struct { double seconds; uint64_t num, den; const char *name; } cases[] = {
        {3600, (uint64_t)(3600 * SR), 1, "1 h"},
        {86400, (uint64_t)(86400 * SR), 1, "1 day"},
        {7, (uint64_t)(7 * SR), 1, "7 s"},
        {365 * 86400.0, YEAR, 1, "365 days"},
    };
    for (size_t c = 0; c < sizeof cases / sizeof cases[0]; c++) {
        lfo_init(&l, SR);
        lfo_set_table(&l, lfo_table(0));
        lfo_set_free_period(&l, cases[c].seconds);
        lfo_host_t h = host_none();
        double worst = 0.0;
        uint64_t at = 0;
        lfo_update(&l, &h);                         /* anchors at frame 0, phase 0 */
        /* checkpoints spread over the year, with odd offsets, and the last frames of the year */
        for (uint64_t n = 0; n <= YEAR; n += YEAR / 997 + 12345) {
            lfo_advance(&l, n - at); at = n;
            lfo_update(&l, &h);
            double d = pdist(l.base_ph, exact_phase(n, cases[c].num, cases[c].den));
            if (d > worst) worst = d;
        }
        lfo_advance(&l, YEAR - 1 - at); at = YEAR - 1;
        lfo_update(&l, &h);
        double d = pdist(l.base_ph, exact_phase(at, cases[c].num, cases[c].den));
        if (d > worst) worst = d;
        CHECK(worst < 1e-12, "year, Free %s: worst phase error %.3g", cases[c].name, worst);
        printf("  year, Free %-8s worst phase error %.3g cycles\n", cases[c].name, worst);
    }

    /* a period that is not a whole number of frames: 60/97 s = 2646000/97 frames */
    lfo_init(&l, SR);
    lfo_set_table(&l, lfo_table(0));
    lfo_set_free_period(&l, 60.0 / 97.0);
    lfo_host_t h = host_none();
    lfo_update(&l, &h);
    double worst = 0.0;
    uint64_t at = 0;
    for (uint64_t n = 0; n <= YEAR; n += YEAR / 991 + 777) {
        lfo_advance(&l, n - at); at = n;
        lfo_update(&l, &h);
        double d = pdist(l.base_ph, exact_phase(n, 2646000, 97));
        if (d > worst) worst = d;
    }
    CHECK(worst < 1e-8, "year, Free 60/97 s: worst phase error %.3g", worst);
    printf("  year, Free 60/97 s: worst phase error %.3g cycles\n", worst);
}

/* the control: a float accumulator, as in the SDK's dsp::LFO, at a 1-hour period over 1 hour */
static void test_control_float_accumulator(void) {
    const uint64_t P = (uint64_t)(3600 * SR);
    float ph = 0.0f, inc = (float)(1.0 / (double)P);
    for (uint64_t n = 0; n < P / 2; n++) { ph += inc; if (ph >= 1.0f) ph -= 1.0f; }
    double d = pdist(ph, exact_phase(P / 2, P, 1));
    CHECK(d > 0.01, "control: the float accumulator should be wrong after half an hour, error %.3g", d);
    printf("  control: float accumulator after 30 min of a 1 h period: phase %.4f, exact 0.5, error %.3g (must be large)\n", ph, d);
}

/* real block sizes, 32 to 512 frames, for 10 simulated minutes */
static void test_blocks(void) {
    lfo_t l;
    lfo_init(&l, SR);
    lfo_set_table(&l, lfo_table(0));
    lfo_set_free_period(&l, 7);
    lfo_host_t h = host_none();
    uint32_t s = 12345;
    uint64_t n = 0;
    double worst = 0.0;
    while (n < (uint64_t)(600 * SR)) {
        lfo_update(&l, &h);
        double d = pdist(l.base_ph, exact_phase(n, (uint64_t)(7 * SR), 1));
        if (d > worst) worst = d;
        s = s * 1103515245u + 12345u;
        uint64_t b = 32 + (s >> 16) % 481;
        lfo_advance(&l, b); n += b;
    }
    CHECK(worst < 1e-12, "blocks of 32 to 512 frames: worst phase error %.3g", worst);
}

/* ---- Free mode: rate change, reset, tempo change ---- */

static void test_free_changes(void) {
    lfo_t l;
    lfo_init(&l, SR);
    lfo_set_table(&l, lfo_table(0));
    lfo_set_free_hz(&l, 1.0 / 60.0);
    lfo_host_t h = host_none();
    lfo_update(&l, &h);
    lfo_advance(&l, (uint64_t)(15 * SR));
    lfo_update(&l, &h);
    CHECK(pdist(l.base_ph, 0.25) < 1e-12, "60 s period after 15 s: phase %.6f, want 0.25", l.base_ph);
    lfo_set_free_hz(&l, 0.1);
    lfo_update(&l, &h);
    CHECK(pdist(l.base_ph, 0.25) < 1e-12, "a rate change keeps the phase: %.6f, want 0.25", l.base_ph);
    lfo_advance(&l, (uint64_t)(5 * SR));
    lfo_update(&l, &h);
    CHECK(pdist(l.base_ph, 0.75) < 1e-12, "10 s period, 5 s later: phase %.6f, want 0.75", l.base_ph);

    lfo_reset_phase(&l, 0.1);
    lfo_update(&l, &h);
    CHECK(pdist(l.base_ph, 0.1) < 1e-12, "reset to 0.1: phase %.6f", l.base_ph);
    lfo_advance(&l, (uint64_t)(1 * SR));
    lfo_update(&l, &h);
    CHECK(pdist(l.base_ph, 0.2) < 1e-12, "1 s after the reset: phase %.6f, want 0.2", l.base_ph);

    /* Free mode does not use the tempo: a tempo change, or no tempo, changes nothing */
    lfo_init(&l, SR);
    lfo_set_table(&l, lfo_table(0));
    lfo_set_free_period(&l, 2);
    h = (lfo_host_t){.ppq = -1.0, .bpm = 120.0};
    lfo_update(&l, &h);
    lfo_advance(&l, (uint64_t)(1 * SR));
    h.bpm = 60.0;
    lfo_update(&l, &h);
    CHECK(pdist(l.base_ph, 0.5) < 1e-12, "Free, 2 s, 1 s later and a tempo change: phase %.6f, want 0.5", l.base_ph);
    h.bpm = 0.0;
    lfo_advance(&l, (uint64_t)(0.5 * SR));
    lfo_update(&l, &h);
    CHECK(pdist(l.base_ph, 0.75) < 1e-12, "Free, no tempo: runs on, phase %.6f, want 0.75", l.base_ph);

    /* switching into Free mode starts from the phase the LFO had */
    lfo_init(&l, SR);
    lfo_set_table(&l, lfo_table(0));
    lfo_set_sync(&l, LFO_SYNC_TEMPO);
    lfo_set_tempo_cycle(&l, 4, 1);
    h = (lfo_host_t){.ppq = 3.0, .bpm = 120.0};
    lfo_update(&l, &h);
    CHECK(pdist(l.base_ph, 0.75) < 1e-12, "Tempo, beat 3 of 4: phase %.6f", l.base_ph);
    lfo_set_sync(&l, LFO_SYNC_FREE);
    lfo_update(&l, &h);
    CHECK(pdist(l.base_ph, 0.75) < 1e-12, "Tempo to Free keeps the phase: %.6f", l.base_ph);
}

/* ---- Tempo mode ---- */

static void test_song(void) {
    lfo_t l;
    lfo_init(&l, SR);
    lfo_set_table(&l, lfo_table(0));
    lfo_set_sync(&l, LFO_SYNC_TEMPO);
    lfo_set_tempo_cycle(&l, 16, 1);                     /* 16 beats */
    lfo_host_t h = {.ppq = 0.0, .bpm = 120.0, .playing = 1};
    lfo_update(&l, &h);
    CHECK(pdist(l.base_ph, 0.0) < 1e-12, "Song, ppq 0: phase %.6f", l.base_ph);
    h.ppq = 8.0; lfo_update(&l, &h);
    CHECK(pdist(l.base_ph, 0.5) < 1e-12, "Song, ppq 8 of 16: phase %.6f", l.base_ph);
    h.ppq = 100.0; lfo_update(&l, &h);                  /* seek */
    CHECK(pdist(l.base_ph, 0.25) < 1e-12, "Song, seek to ppq 100: phase %.6f, want 0.25", l.base_ph);

    /* a loop of 8 beats played twice: the second pass gives the same values, bit for bit */
    enum { NB = 8 * 44100 / 2 / 128 };                  /* blocks in 8 beats at 120 BPM (4 s) */
    static double pass1[NB + 1];
    for (int pass = 0; pass < 2; pass++) {
        for (int b = 0; b <= NB; b++) {
            h.ppq = b * 128.0 * 120.0 / 60.0 / SR;
            lfo_update(&l, &h);
            lfo_advance(&l, 128);
            if (pass == 0) pass1[b] = l.out;
            else if (l.out != pass1[b]) { CHECK(0, "loop pass 2, block %d: %.9f, pass 1 %.9f", b, l.out, pass1[b]); break; }
        }
    }
    checks++;

    /* stopped: the song position does not move, so the value holds */
    h.ppq = 5.5; h.playing = 0;
    double v0 = lfo_update(&l, &h);
    for (int b = 0; b < 100; b++) { lfo_advance(&l, 128); lfo_update(&l, &h); }
    CHECK(l.out == v0, "Song, stopped: the value holds (%.9f, then %.9f)", v0, l.out);

    /* no song position: hold the phase, but a morph change still applies */
    h = host_none();
    double ph = l.base_ph;
    lfo_set_morph(&l, 1.0);
    lfo_update(&l, &h);
    CHECK(l.base_ph == ph, "Song, no position: the phase holds");

    /* triplet and dotted cycles: 2/3 beat and 3/2 beats */
    lfo_set_morph(&l, 0.0);
    h = (lfo_host_t){.ppq = 1.0, .bpm = 120.0, .playing = 1};
    lfo_set_tempo_cycle(&l, 2, 3);
    lfo_update(&l, &h);
    CHECK(pdist(l.base_ph, 0.5) < 1e-12, "Tempo, 2/3 beat (triplet) at ppq 1: phase %.9f, want 0.5", l.base_ph);
    CHECK(fabs(lfo_period_seconds(&l, 120.0) - 1.0 / 3.0) < 1e-12, "Tempo, 2/3 beat at 120 BPM: %.9f s", lfo_period_seconds(&l, 120.0));
    lfo_set_tempo_cycle(&l, 3, 2);
    lfo_update(&l, &h);
    CHECK(pdist(l.base_ph, 2.0 / 3.0) < 1e-12, "Tempo, 3/2 beats (dotted) at ppq 1: phase %.9f, want 2/3", l.base_ph);
    h.ppq = 1e6 + 0.75;                                 /* 1e6 beats = 666666 cycles + 1 beat; + 0.75 = 1.75 of 1.5 */
    lfo_update(&l, &h);
    CHECK(pdist(l.base_ph, 0.25 / 1.5) < 1e-9, "Tempo, 3/2 beats at ppq 1e6+0.75: phase %.9f, want %.9f", l.base_ph, 0.25 / 1.5);
    lfo_set_tempo_cycle(&l, 1, 24);                     /* the fastest: 16x triplet */
    h.ppq = 0.25;
    lfo_update(&l, &h);
    CHECK(pdist(l.base_ph, 0.0) < 1e-9, "Tempo, 1/24 beat at ppq 0.25: phase %.9f, want 0", l.base_ph);
    CHECK(lfo_period_seconds(&l, 0.0) == 0.0, "Tempo with no tempo: no period");

    /* a long song position: bar 10000 of a 3-bar (12-beat) cycle */
    lfo_set_tempo_cycle(&l, 12, 1);
    h.ppq = 40000.0 + 6.0;                              /* 40000 beats = 3333 periods + 4 beats; + 6 = 10 of 12 beats */
    lfo_update(&l, &h);
    CHECK(pdist(l.base_ph, 10.0 / 12.0) < 1e-9, "Song, ppq 40006, 3 bars: phase %.9f, want %.9f", l.base_ph, 10.0 / 12.0);
}

/* ---- tables and morph ---- */

static void test_morph(void) {
    const lfo_table_t *t = lfo_table(0);
    CHECK(t && t->nframes == 4 && !strcmp(t->name, "Basic"), "table 0 is Basic with 4 frames");
    double worst0 = 0, worst1 = 0, worst_mid = 0;
    for (int i = 0; i < LFO_FRAME_LEN; i++) {
        double x = (double)i / LFO_FRAME_LEN;
        worst0 = fmax(worst0, fabs(lfo_read(t, x, 0.0) - sin(2 * M_PI * x)));
        worst1 = fmax(worst1, fabs(lfo_read(t, x, 1.0) - (x < 0.5 ? 1.0 : -1.0)));
        /* morph 1/6 is halfway between frame 0 (sine) and frame 1 (triangle) */
        double tri = x < 0.25 ? 4 * x : x < 0.75 ? 2 - 4 * x : 4 * x - 4;
        worst_mid = fmax(worst_mid, fabs(lfo_read(t, x, 1.0 / 6.0) - 0.5 * (sin(2 * M_PI * x) + tri)));
    }
    CHECK(worst0 < 1e-6, "morph 0 = sine: error %.3g", worst0);
    CHECK(worst1 < 1e-9, "morph 1 = square: error %.3g", worst1);
    CHECK(worst_mid < 1e-6, "morph 1/6 = (sine + triangle) / 2: error %.3g", worst_mid);

    /* between grid points, linear in the phase */
    double x0 = 100.0 / LFO_FRAME_LEN, x1 = 101.0 / LFO_FRAME_LEN;
    double mid = lfo_read(t, 0.5 * (x0 + x1), 0.0), want = 0.5 * (lfo_read(t, x0, 0.0) + lfo_read(t, x1, 0.0));
    CHECK(fabs(mid - want) < 1e-9, "read between samples is linear: %.9f, want %.9f", mid, want);
    /* the wrap from the last sample to the first */
    double xe = (LFO_FRAME_LEN - 0.5) / LFO_FRAME_LEN;
    want = 0.5 * (lfo_read(t, (LFO_FRAME_LEN - 1.0) / LFO_FRAME_LEN, 0.0) + lfo_read(t, 0.0, 0.0));
    CHECK(fabs(lfo_read(t, xe, 0.0) - want) < 1e-9, "read across the frame wrap is linear");

    /* every table: values in -1 .. 1, and a small morph step gives a small change (no jump between frames) */
    for (int k = 0; k < lfo_table_count(); k++) {
        const lfo_table_t *tk = lfo_table(k);
        double lo = 1, hi = -1, worst_step = 0;
        for (int p = 0; p < 64; p++) {
            double x = (p + 0.37) / 64.0, prev = lfo_read(tk, x, 0.0);
            for (int m = 1; m <= 1000; m++) {
                double v = lfo_read(tk, x, m / 1000.0);
                worst_step = fmax(worst_step, fabs(v - prev));
                lo = fmin(lo, v); hi = fmax(hi, v);
                prev = v;
            }
        }
        /* the read is linear between frames, so a step of 0.001 moves at most (nframes - 1) / 1000 of the way between
         * two frames, and frames in -1 .. 1 differ by at most 2: gate and step tables with frames far apart stay in it */
        double bound = 2.0 * (tk->nframes - 1) / 1000.0 + 1e-9;
        CHECK(lo >= -1.0 - 1e-6 && hi <= 1.0 + 1e-6, "table %s: range %.6f .. %.6f", tk->name, lo, hi);
        CHECK(worst_step <= bound, "table %s: morph step 0.001 changes the value by %.6f (bound %.6f)", tk->name, worst_step, bound);
        printf("  table %-9s %d frames, range %.3f .. %.3f, worst change per 0.001 morph %.5f\n", tk->name, tk->nframes, lo, hi, worst_step);
    }
    CHECK(lfo_table(lfo_table_count()) == NULL && lfo_table(-1) == NULL, "out-of-range table is NULL");
}

/* ---- the built-in tables: names, frames, range, seamless loops, fixed content ---- */

static const char *const TABLE_NAMES[] = {
    "Basic", "Pulse", "Steps", "Random", "Envelope", "Curves", "Rhythm", "Harmonics", "Fold", "Bounce", "Noise", "S&H",
    "Drift", "Chaos", "Lorenz", "Glitch", "8-Bit", "Arp", "Tape", "Wobble", "Swing", "Funk", "Ratchet", "FM", "Sync",
    "Heartbeat",
};
#define N_NAMES ((int)(sizeof TABLE_NAMES / sizeof TABLE_NAMES[0]))

/* A weighted sum over every sample, recorded from a build of these tables (print new ones with PRINT_TABLE_SUMS=1). The weights tell frames and positions apart,
 * so a changed shape, a moved frame or a new seed changes it. The tolerance allows the last-bit differences between
 * libms and fused multiply-add (Lorenz integrates in double), not a change of shape. */
static const double TABLE_SUMS[N_NAMES] = {
    1452.408795, /* Basic */
    113.423077, /* Pulse */
    2526.083467, /* Steps */
    1692.073932, /* Random */
    2652.970377, /* Envelope */
    3286.933708, /* Curves */
    -1446.269231, /* Rhythm */
    2145.943562, /* Harmonics */
    2292.044658, /* Fold */
    1399.468646, /* Bounce */
    1054.439647, /* Noise */
    2469.497354, /* S&H */
    2046.662050, /* Drift */
    4398.290314, /* Chaos */
    2593.748568, /* Lorenz */
    1655.404579, /* Glitch */
    1978.497826, /* 8-Bit */
    3850.221114, /* Arp */
    759.511689, /* Tape */
    454.558308, /* Wobble */
    231.673098, /* Swing */
    -768.315386, /* Funk */
    -1689.385536, /* Ratchet */
    2993.351545, /* FM */
    2488.048946, /* Sync */
    -1259.229142, /* Heartbeat */
};

static double table_sum(const lfo_table_t *t) {
    double s = 0.0;
    for (int f = 0; f < t->nframes; f++)
        for (int i = 0; i < LFO_FRAME_LEN; i++) {
            double v = t->data[(size_t)f * LFO_FRAME_LEN + i];
            s += (v + 0.5 * fabs(v)) * (1 + (i * 31 + f * 7) % 13) / 13.0;
        }
    return s;
}

static int is_smooth(const char *name) {
    static const char *const S[] = {"Harmonics", "Fold", "Noise", "Drift", "Lorenz", "Tape", "FM"};
    for (size_t i = 0; i < sizeof S / sizeof S[0]; i++) if (!strcmp(name, S[i])) return 1;
    return 0;
}

/* A smooth frame loops: the step from the last sample to the first, and the bend there (second difference), are no
 * larger than the largest step and bend inside the frame. */
static int frame_loops(const float *d, double *wstep, double *step, double *wbend, double *bend) {
    const int L = LFO_FRAME_LEN;
    *step = *bend = 0.0;
    for (int i = 1; i < L - 1; i++) {
        *step = fmax(*step, fabs(d[i + 1] - d[i]));
        *bend = fmax(*bend, fabs(d[i + 1] - 2.0 * d[i] + d[i - 1]));
    }
    *wstep = fabs(d[0] - d[L - 1]);
    *wbend = fmax(fabs(d[0] - 2.0 * d[L - 1] + d[L - 2]), fabs(d[1] - 2.0 * d[0] + d[L - 1]));
    return *wstep <= 1.05 * *step + 1e-6 && *wbend <= 1.05 * *bend + 1e-6;
}

static void test_tables(void) {
    CHECK(lfo_table_count() == N_NAMES, "%d tables, want %d", lfo_table_count(), N_NAMES);
    int print_sums = getenv("PRINT_TABLE_SUMS") != NULL;
    for (int k = 0; k < lfo_table_count() && k < N_NAMES; k++) {
        const lfo_table_t *t = lfo_table(k);
        CHECK(!strcmp(t->name, TABLE_NAMES[k]), "table %d is %s, want %s", k, t->name, TABLE_NAMES[k]);
        CHECK(t->nframes >= 4 && t->nframes <= 16, "table %s: %d frames, want 4 .. 16", t->name, t->nframes);
        int bad = 0;
        for (int i = 0; i < t->nframes * LFO_FRAME_LEN; i++) {
            float v = t->data[i];
            if (!isfinite(v) || v < -1.0f || v > 1.0f) bad++;
        }
        CHECK(bad == 0, "table %s: %d samples not finite or outside -1 .. 1", t->name, bad);

        if (is_smooth(t->name)) {
            double worst = 0.0;
            for (int f = 0; f < t->nframes; f++) {
                double wstep, step, wbend, bend;
                int ok = frame_loops(t->data + (size_t)f * LFO_FRAME_LEN, &wstep, &step, &wbend, &bend);
                CHECK(ok, "table %s frame %d does not loop: end-to-start step %.5f (largest inside %.5f), bend %.5f (%.5f)",
                      t->name, f, wstep, step, wbend, bend);
                worst = fmax(worst, wstep);
            }
            printf("  table %-9s loops: largest end-to-start step %.5f\n", t->name, worst);
        }
        if (!strcmp(t->name, "Curves")) {             /* the control: a ramp jumps at the loop, so the check must fail */
            double wstep, step, wbend, bend;
            CHECK(!frame_loops(t->data, &wstep, &step, &wbend, &bend), "control: the Curves ramp should fail the loop check");
            printf("  control: Curves frame 0 end-to-start step %.3f, largest inside %.5f (must fail the loop check)\n", wstep, step);
        }

        double sum = table_sum(t);
        if (print_sums) printf("    %.6f, /* %s */\n", sum, t->name);
        CHECK(fabs(sum - TABLE_SUMS[k]) < 1e-3, "table %s: content sum %.6f, recorded %.6f", t->name, sum, TABLE_SUMS[k]);
    }
}

/* ---- output mapping ---- */

static void test_output(void) {
    lfo_t l;
    lfo_init(&l, SR);
    lfo_set_table(&l, lfo_table(0));
    lfo_set_free_period(&l, 4);
    lfo_host_t h = host_none();
    lfo_update(&l, &h);
    lfo_advance(&l, (uint64_t)SR);                      /* a quarter cycle: the sine peak */
    lfo_update(&l, &h);
    CHECK(fabs(l.out - 1.0) < 1e-6, "depth 1, center 0.5, sine peak: out %.6f, want 1", l.out);
    lfo_set_depth(&l, -1.0); lfo_update(&l, &h);
    CHECK(fabs(l.out - 0.0) < 1e-6, "depth -1 inverts: out %.6f, want 0", l.out);
    lfo_set_depth(&l, 0.5); lfo_set_center(&l, 0.9); lfo_update(&l, &h);
    CHECK(fabs(l.out - 1.0) < 1e-12, "center 0.9 + 0.25 clamps to 1: out %.6f", l.out);
    lfo_set_depth(&l, 0.0); lfo_set_center(&l, 0.3); lfo_update(&l, &h);
    CHECK(fabs(l.out - 0.3) < 1e-12, "depth 0: out = center %.6f", l.out);
    lfo_set_depth(&l, 1.0); lfo_set_center(&l, 0.5); lfo_set_phase_offset(&l, 0.5); lfo_update(&l, &h);
    CHECK(fabs(l.out - 0.0) < 1e-6, "phase offset 0.5 moves the peak to the trough: out %.6f", l.out);
    CHECK(pdist(l.phase, 0.75) < 1e-12 && pdist(l.base_ph, 0.25) < 1e-12, "the offset is in phase, not in base_ph");
}

/* ---- Max Rate as a hard limit (rate_gate.h, 0.4.1) ---- */

/* The most sends in any window [s, s + sr) of sr frames, with any start: a window that holds the most sends can start
 * at a send, so two pointers over the sorted send frames find it. */
static int worst_window(const uint64_t *s, int n, double sr) {
    int w = 0;
    for (int i = 0, j = 0; i < n; i++) {
        while ((double)(s[i] - s[j]) >= sr) j++;
        if (i - j + 1 > w) w = i - j + 1;
    }
    return w;
}

#define GATE_SECONDS 120
static uint64_t gate_sends[GATE_SECONDS * 100 + 16];

/* A long moving signal (a 1 Hz sine as 14-bit pitch bend, from a frame counter 3 years on) through one destination's
 * change-only rule and gate, one call per host block of B frames. old: the 0.4.0 rule (the schedule alone) as the fail
 * control; fresh: every call is a fresh send (a Reset in every block). Returns the sends; *mean the mean rate. */
static int gate_run(int max, double sr, int B, int old, int fresh, double *mean) {
    rate_gate_t g;
    memset(&g, 0, sizeof g);
    const uint64_t f0 = (uint64_t)(3.0 * 365 * 86400 * sr), len = (uint64_t)(GATE_SECONDS * sr);
    int n = 0, have = 0, last = -1;
    double gap = sr / max;
    for (uint64_t f = f0; f < f0 + len; f += (uint64_t)B) {
        int v = (int)lround(8191.5 + 8191.5 * sin(2 * M_PI * (double)(f - f0) / sr));
        if (!fresh && have && v == last) continue;                  /* the change-only rule */
        if (old) {                                                  /* engine.c 0.4.0, the schedule alone */
            double now = (double)f;
            if (have && now < g.next_f) continue;
            int keep = have && now - g.next_f < gap / 2;
            g.next_f = (keep ? g.next_f : now) + gap;
        } else if (!rg_try(&g, f, max, sr, fresh || !have)) continue;
        if (n < (int)(sizeof gate_sends / sizeof gate_sends[0])) gate_sends[n++] = f;
        have = 1; last = v;
    }
    *mean = n / (double)GATE_SECONDS;
    return n;
}

static void test_rate_gate(void) {
    static const int RATES[] = {10, 25, 50, 100}, BLOCKS[] = {64, 128, 256, 512};
    static const double SRS[] = {44100, 48000};
    int old_over = 0;
    printf("rate gate, %d s of a moving signal: worst 1 s window / mean sends a second, blocks 64 128 256 512\n", GATE_SECONDS);
    for (int si = 0; si < 2; si++)
        for (int ri = 0; ri < 4; ri++) {
            int max = RATES[ri];
            double sr = SRS[si];
            char row[200];
            int o = snprintf(row, sizeof row, "  %5.0f Hz, MAX RATE %3d:", sr, max);
            for (int bi = 0; bi < 4; bi++) {
                int B = BLOCKS[bi];
                double mean, omean;
                int n = gate_run(max, sr, B, 0, 0, &mean), w = worst_window(gate_sends, n, sr);
                /* the sender runs once per host block: sr / B blocks a second is the most it can send */
                double cap = sr / B < max ? sr / B : max;
                CHECK(w <= max, "rate gate %g Hz, %d/s, %d-frame blocks: %d sends in one 1 s window", sr, max, B, w);
                CHECK(mean >= 0.9 * cap, "rate gate %g Hz, %d/s, %d-frame blocks: mean %.2f/s, want >= %.2f", sr, max, B, mean,
                      0.9 * cap);
                o += snprintf(row + o, sizeof row - (size_t)o, " %3d/%6.2f%s", w, mean, cap < max ? "*" : "");
                int on = gate_run(max, sr, B, 1, 0, &omean);
                if (worst_window(gate_sends, on, sr) > max) old_over++;
                n = gate_run(max, sr, B, 0, 1, &mean);                       /* fresh sends obey the limit too */
                w = worst_window(gate_sends, n, sr);
                CHECK(w <= max && mean >= 0.9 * cap, "rate gate %g Hz, %d/s, %d-frame blocks, fresh sends: %d in 1 s, mean %.2f/s",
                      sr, max, B, w, mean);
            }
            printf("%s\n", row);
        }
    printf("  (* fewer blocks a second than MAX RATE: the sender runs once a block, so the mean is checked against sr / B)\n");
    /* the fail control: the 0.4.0 rule (the schedule alone) lets max + 1 sends into a window, so the check can see it */
    CHECK(old_over > 0, "control: the 0.4.0 schedule alone should exceed MAX RATE in some 1 s window (it did in %d of 32 cases)",
          old_over);
    printf("  control: the 0.4.0 schedule alone exceeds MAX RATE in %d of 32 cases\n", old_over);
}

/* ---- Position scanning ---- */
static void test_scan(void) {
    /* the shapes: Smooth Bounce over 4 cycles is a triangle, Wrap a ramp; Step holds one value a cycle; Range folds */
    CHECK(fabs(lfo_scan_pos(0, 1.0, LFO_SCAN_SMOOTH, 4, 1, LFO_SCAN_BOUNCE) - 0.5) < 1e-12 &&
          fabs(lfo_scan_pos(0, 2.0, LFO_SCAN_SMOOTH, 4, 1, LFO_SCAN_BOUNCE) - 1.0) < 1e-12 &&
          fabs(lfo_scan_pos(0, 3.0, LFO_SCAN_SMOOTH, 4, 1, LFO_SCAN_BOUNCE) - 0.5) < 1e-12 &&
          fabs(lfo_scan_pos(0, 3.0, LFO_SCAN_SMOOTH, 4, 1, LFO_SCAN_WRAP) - 0.75) < 1e-12,
          "Smooth: Bounce 0.5, 1, 0.5 at cycles 1, 2, 3 of 4; Wrap 0.75 at cycle 3");
    int held = 1;
    for (int c = 0; c < 8; c++)
        held &= lfo_scan_pos(0, c + 0.01, LFO_SCAN_STEP, 4, 1, LFO_SCAN_BOUNCE) == lfo_scan_pos(0, c + 0.99, LFO_SCAN_STEP, 4, 1, LFO_SCAN_BOUNCE);
    CHECK(held && lfo_scan_pos(0, 2.5, LFO_SCAN_STEP, 4, 1, LFO_SCAN_BOUNCE) == 1.0 &&
          lfo_scan_pos(0, 5.5, LFO_SCAN_STEP, 4, 1, LFO_SCAN_BOUNCE) == 0.5, "Step: one Position a whole cycle; Bounce 0, .5, 1, .5");
    CHECK(fabs(lfo_scan_pos(0.8, 2.0, LFO_SCAN_SMOOTH, 4, 0.5, LFO_SCAN_BOUNCE) - 0.7) < 1e-12 &&
          fabs(lfo_scan_pos(0.8, 3.0, LFO_SCAN_SMOOTH, 4, 0.5, LFO_SCAN_WRAP) - 0.175) < 1e-12 &&
          lfo_scan_pos(0.3, 2.0, LFO_SCAN_OFF, 4, 1, LFO_SCAN_BOUNCE) == 0.3,
          "Range past the top: Bounce folds (0.8 + 0.5 -> 0.7), Wrap wraps (0.8 + 0.375 -> 0.175); Off keeps Position");

    /* Free: the step changes exactly where the phase wraps, a rate change keeps the count, a reset restarts it */
    lfo_t l; lfo_init(&l, 44100);
    lfo_set_table(&l, lfo_table(0)); lfo_set_free_hz(&l, 10.0); lfo_set_scan(&l, LFO_SCAN_STEP, 64, 1.0, LFO_SCAN_WRAP);
    lfo_host_t h = {.ppq = -1};
    int wraps = 0, steps = 0, bad = 0; double lp = -1, lpos = -1;
    for (int b = 0; b < 44100 * 3 / 64; b++) {
        if (b == 1000) lfo_set_free_hz(&l, 7.0);         /* a rate change in the middle */
        lfo_update(&l, &h);
        if (lp >= 0) { int w = l.phase < lp, s = l.pos != lpos; wraps += w; steps += s; bad += w != s; }
        lp = l.phase; lpos = l.pos; lfo_advance(&l, 64);
    }
    CHECK(bad == 0 && wraps > 20, "Free Step: %d wraps, %d Position steps, %d out of place (a rate change included)", wraps, steps, bad);
    double before = l.cyc;
    lfo_reset_phase(&l, 0.0); lfo_update(&l, &h);
    CHECK(before > 20 && l.cyc < 1e-9 && l.pos == 0.0, "a reset restarts the scan: cycles %.3f then %.6f, Position %.3f", before, l.cyc, l.pos);

    /* Tempo: the same song position gives the same Position, and the step follows the phase offset */
    lfo_set_sync(&l, LFO_SYNC_TEMPO); lfo_set_tempo_cycle(&l, 1, 1); lfo_set_scan(&l, LFO_SCAN_STEP, 4, 1.0, LFO_SCAN_WRAP);
    lfo_host_t t = {.ppq = 1003.25, .bpm = 120};
    lfo_update(&l, &t); double p1 = l.pos;
    t.ppq = 3.25; lfo_update(&l, &t); double p2 = l.pos;          /* 1003 and 3 are both step 3 of 4 (mod 4) */
    lfo_set_phase_offset(&l, 0.8); lfo_update(&l, &t); double p3 = l.pos;   /* 3.25 + 0.8: cycle 4, step 0 */
    CHECK(p1 == p2 && fabs(p1 - 1.0) < 1e-12 && p3 == 0.0, "Tempo Step: song position 1003.25 and 3.25 give %.3f and %.3f (want 1), "
          "with offset 0.8 %.3f (want 0)", p1, p2, p3);
}


/* ---- 0.5 stage 1: the per destination chain, the cycle start, Scan On Trigger ---- */

static const int RATIO_P[9] = {1, 1, 1, 2, 1, 3, 2, 3, 4}, RATIO_Q[9] = {4, 3, 2, 3, 1, 2, 1, 1, 1};

/* A destination at p/q over one year of frames at the fastest rate (Free 10 Hz, a period of 4410 frames): its phase from
 * lfo_ratio_phase(whole, base_ph) against the exact (n x p mod 4410 q) / (4410 q). Control: frac(cycles x p / q) in
 * float must drift. */
static void test_ratio_year(void) {
    const uint64_t YEAR = (uint64_t)(365.0 * 86400.0 * SR);
    double worst = 0.0, worst_f = 0.0;
    for (int r = 0; r < 9; r++) {
        lfo_t l;
        lfo_init(&l, SR);
        lfo_set_table(&l, lfo_table(0));
        lfo_set_free_hz(&l, 10.0);
        lfo_host_t h = host_none();
        lfo_update(&l, &h);
        uint64_t at = 0;
        for (uint64_t n = 0; n <= YEAR; n += YEAR / 499 + 4321) {
            lfo_advance(&l, n - at); at = n;
            lfo_update(&l, &h);
            uint64_t P = 4410u * (uint64_t)RATIO_Q[r];
            double want = (double)((n * (uint64_t)RATIO_P[r]) % P) / (double)P;
            double d = pdist(lfo_ratio_phase(l.whole, l.base_ph, RATIO_P[r], RATIO_Q[r]), want);
            if (d > worst) worst = d;
            float fc = (float)l.base_cyc * (float)RATIO_P[r] / (float)RATIO_Q[r];
            double df = pdist((double)(fc - floorf(fc)), want);
            if (df > worst_f) worst_f = df;
        }
    }
    CHECK(worst < 1e-9, "year, Free 10 Hz, the 9 Rate ratios: worst destination phase error %.3g", worst);
    CHECK(worst_f > 0.01, "control: the destination phase as frac(cycles x p / q) in float should drift (error %.3g)", worst_f);
    printf("  year, Free 10 Hz, 9 ratios: worst destination phase error %.3g cycles; float control %.3g (must be large)\n",
           worst, worst_f);
    /* a negative whole count (a song position before the cycle start) still gives a phase in 0 .. 1 */
    double a = lfo_ratio_phase(-3, 0.5, 1, 2), b = lfo_ratio_phase(1, 0.5, 1, 2);
    CHECK(fabs(a - b) < 1e-15 && a >= 0.0 && a < 1.0, "ratio x1/2 at -2.5 and 1.5 cycles: %.6f and %.6f (want equal)", a, b);
}

/* The TEMPO rule (0.5): phase = (song position - cycle start) / cycle length. A cycle of 4 beats, a trigger at 5.3. */
static void test_cycle_start(void) {
    lfo_t l;
    lfo_init(&l, SR);
    lfo_set_table(&l, lfo_table(0));
    lfo_set_sync(&l, LFO_SYNC_TEMPO);
    lfo_set_tempo_cycle(&l, 4, 1);
    lfo_host_t h = {.ppq = 5.0, .bpm = 120, .playing = 1};
    lfo_update(&l, &h);
    double before = l.base_ph, rb = l.run_cyc - l.cyc;
    lfo_set_cycle_start(&l, 5.3);
    h.ppq = 5.3; lfo_update(&l, &h); double at = l.base_ph;
    h.ppq = 6.3; lfo_update(&l, &h); double after = l.base_ph;
    int64_t w = l.whole;
    CHECK(pdist(before, 0.25) < 1e-12 && pdist(at, 0.0) < 1e-12 && pdist(after, 0.25) < 1e-12 && w == 0 && rb == 0.0,
          "Tempo, cycle 4 beats: phase %.6f at 5.0 before the trigger (want 0.25), %.6f at the trigger at 5.3 (want 0), %.6f "
          "at 6.3 (want 0.25), whole %lld (want 0), run - heard before %.3g (want 0)", before, at, after, (long long)w, rb);
    /* the Run On clock does not move: song position 6.3 is 1.575 cycles */
    CHECK(fabs(l.run_cyc - 1.575) < 1e-12 && fabs(l.cyc - 0.25) < 1e-12, "Tempo after the trigger: run %.6f (want 1.575), "
          "heard %.6f (want 0.25)", l.run_cyc, l.cyc);
    h.ppq = 5.0; lfo_update(&l, &h);
    CHECK(pdist(l.base_ph, 0.925) < 1e-12 && l.whole == -1, "Tempo, 5.0 after a trigger at 5.3: phase %.6f (want 0.925), whole "
          "%lld (want -1)", l.base_ph, (long long)l.whole);
    lfo_set_cycle_start(&l, 0.0);                     /* a play start or a jump: back to 0 */
    h.ppq = 6.3; lfo_update(&l, &h);
    CHECK(pdist(l.base_ph, 0.575) < 1e-12, "Tempo, cycle start back to 0: phase %.6f at 6.3 (want 0.575)", l.base_ph);
    /* Free mode ignores the cycle start */
    lfo_set_sync(&l, LFO_SYNC_FREE); lfo_set_cycle_start(&l, 3.0); lfo_update(&l, &h); double f0 = l.base_ph;
    lfo_advance(&l, 44100); lfo_set_cycle_start(&l, 0.0); lfo_update(&l, &h);
    CHECK(pdist(l.base_ph, lfo_frac(f0 + 1.0)) < 1e-12, "Free ignores the cycle start: %.6f then %.6f (1 s at 1 s)", f0, l.base_ph);

    /* the transport: 128 frames at 120 BPM are 0.0058 beat */
    const double B = 128 * 120.0 / 60.0 / SR;
    int ev[] = {
        lfo_song_event(4.0, 0, 0.0, 4.0, 1),            /* play start */
        lfo_song_event(4.0, 1, B, 4.0, 0),              /* stop */
        lfo_song_event(8.0 - B, 1, B, 0.0, 1),          /* a loop of 2 bars jumps back */
        lfo_song_event(4.0, 1, B, 4.0 + B, 1),          /* plays on */
        lfo_song_event(4.0, 1, B, 4.0 + B - 0.07, 1),   /* a tempo change: 0.07 beat back (kit MIDI_TIMING) */
        lfo_song_event(4.0, 1, B, 4.0 + B + 0.0009, 1), /* jitter */
        lfo_song_event(4.0, 1, B, 4.0 + B + 1.5, 1),    /* a locate while playing */
        lfo_song_event(4.0, 0, 0.0, 12.0, 0),           /* a locate while stopped */
        lfo_song_event(4.0, 0, 0.0, 4.0, 0),            /* stopped, standing */
        lfo_song_event(-1.0, 1, B, 3.0, 1),             /* no position before */
    };
    int want[] = {LFO_SONG_PLAY, LFO_SONG_STOP, LFO_SONG_JUMP, LFO_SONG_NONE, LFO_SONG_NONE, LFO_SONG_NONE, LFO_SONG_JUMP,
                  LFO_SONG_LOCATE, LFO_SONG_NONE, LFO_SONG_NONE};
    int bad = 0;
    for (size_t i = 0; i < sizeof ev / sizeof ev[0]; i++) if (ev[i] != want[i]) { bad++; printf("  song event %zu: %d, want %d\n", i, ev[i], want[i]); }
    CHECK(bad == 0, "transport events: play, stop, loop jump, play on, tempo change, jitter, locate playing and stopped (%d wrong)", bad);
    /* control: a threshold of 0.05 beat would take the tempo change for a jump */
    CHECK(fabs((4.0 + B - 0.07) - (4.0 + B)) > 0.05, "control: the tempo change moves the position by more than 0.05 beat");
}

/* Run On: the scan of a destination does not restart at a trigger. Before any trigger it equals Restart exactly. */
static void test_scan_run_on(void) {
    lfo_t a, b;
    lfo_init(&a, SR); lfo_init(&b, SR);
    lfo_set_free_period(&a, 1.0); lfo_set_free_period(&b, 1.0);
    lfo_set_scan(&a, LFO_SCAN_STEP, 4, 1.0, LFO_SCAN_WRAP); lfo_set_scan(&b, LFO_SCAN_STEP, 4, 1.0, LFO_SCAN_WRAP);
    lfo_set_scan_run_on(&b, 1);
    lfo_host_t h = host_none();
    int same = 1;
    for (int k = 0; k < 400; k++) {                   /* 10.4 s, with a rate change at 5 s */
        if (k == 200) { lfo_set_free_period(&a, 0.7); lfo_set_free_period(&b, 0.7); }
        lfo_update(&a, &h); lfo_update(&b, &h);
        same &= a.pos == b.pos && a.cyc == b.cyc && b.run_cyc == b.cyc;
        lfo_advance(&a, 1147); lfo_advance(&b, 1147);
    }
    double run_before = b.run_cyc;
    lfo_reset_phase(&a, 0.0); lfo_reset_phase(&b, 0.0);
    lfo_update(&a, &h); lfo_update(&b, &h);
    double k = fmod(floor(b.run_cyc), 4.0);
    CHECK(same && a.pos == 0.0 && b.cyc < 1e-9 && fabs(b.pos - k / 3.0) < 1e-12 && b.run_cyc >= run_before,
          "Free Step scan: Restart and Run On equal before a reset (%d); after it Restart is at %.3f (want 0), Run On at "
          "%.3f (want %.3f: cycle %.2f of the clock that the reset does not move)", same, a.pos, b.pos, k / 3.0, b.run_cyc);
    /* Tempo: a cycle start at 5.3 restarts Restart's scan, and Run On follows the song position */
    lfo_set_sync(&a, LFO_SYNC_TEMPO); lfo_set_sync(&b, LFO_SYNC_TEMPO);
    lfo_set_tempo_cycle(&a, 1, 1); lfo_set_tempo_cycle(&b, 1, 1);
    lfo_set_cycle_start(&a, 5.3); lfo_set_cycle_start(&b, 5.3);
    h = (lfo_host_t){.ppq = 7.4, .bpm = 120, .playing = 1};
    lfo_update(&a, &h); lfo_update(&b, &h);
    CHECK(fabs(a.pos - 2.0 / 3.0) < 1e-12 && fabs(b.pos - 1.0) < 1e-12, "Tempo Step scan, cycle start 5.3, position 7.4: "
          "Restart at %.3f (want 0.667: cycle 2), Run On at %.3f (want 1: cycle 7)", a.pos, b.pos);
}

static void test_curve(void) {
    static const double C[7] = {-100, -50, -25, 0, 25, 50, 100};
    int ident = 1, ends = 1, mono = 1;
    for (int i = 0; i <= 1000; i++) ident &= lfo_curve(i / 1000.0, 0.0) == i / 1000.0;
    for (int c = 0; c < 7; c++) {
        ends &= lfo_curve(0.0, C[c]) == 0.0 && fabs(lfo_curve(1.0, C[c]) - 1.0) < 1e-15;
        double last = -1.0;
        for (int i = 0; i <= 1000; i++) { double y = lfo_curve(i / 1000.0, C[c]); mono &= y >= last; last = y; }
    }
    double h = lfo_curve(0.5, 100), want = expm1(4.0) / expm1(8.0);
    CHECK(ident && ends && mono && fabs(h - want) < 1e-15 && fabs(h - 0.018) < 0.001 && lfo_curve(0.5, -100) > 0.98,
          "Curve: 0 is the identity (%d), each of the 7 maps 0 to 0 and 1 to 1 (%d) and is monotonic (%d), +100 maps 0.5 to "
          "%.6f (want expm1(4)/expm1(8) = %.6f), -100 maps it to %.6f", ident, ends, mono, h, want, lfo_curve(0.5, -100));
    /* control: the other law of O3, x^(2^(Curve/50)), gives 0.0625 at +100 and fails the value check (0.001) */
    CHECK(fabs(pow(0.5, 4.0) - want) > 0.001, "control: the power law at +100 gives %.3f, far from %.3f", pow(0.5, 4.0), want);
}

static void test_minmax(void) {
    int ok = lfo_minmax(0.0, 0.2, 0.8, 1) == 0.2 && fabs(lfo_minmax(1.0, 0.2, 0.8, 1) - 0.8) < 1e-15
          && fabs(lfo_minmax(0.5, 0.2, 0.8, 1) - 0.5) < 1e-15;
    int clip = 1;
    for (int i = 0; i <= 100; i++) { double v = i / 100.0; clip &= lfo_minmax(v, 0.2, 0.8, 0) == (v < 0.2 ? 0.2 : v > 0.8 ? 0.8 : v); }
    int swap = 1;                                     /* Min above Max: the lower is the floor in both modes */
    for (int i = 0; i <= 100; i++) {
        double v = i / 100.0;
        swap &= lfo_minmax(v, 0.8, 0.2, 0) == lfo_minmax(v, 0.2, 0.8, 0) && lfo_minmax(v, 0.8, 0.2, 1) == lfo_minmax(v, 0.2, 0.8, 1);
    }
    int flat = lfo_minmax(0.1, 0.4, 0.4, 0) == 0.4 && lfo_minmax(0.9, 0.4, 0.4, 0) == 0.4 && lfo_minmax(0.1, 0.4, 0.4, 1) == 0.4
            && lfo_minmax(0.9, 0.4, 0.4, 1) == 0.4;
    int dflt = 1;
    for (int i = 0; i <= 1000; i++) dflt &= lfo_minmax(i / 1000.0, 0.0, 1.0, 0) == i / 1000.0;
    CHECK(ok && clip && swap && flat && dflt, "Min/Max: SCALE maps 0 to Min and 1 to Max (%d), CLIP is the clamp (%d), Min above "
          "Max gives the same in both modes (%d), Min = Max is a constant (%d), 0 .. 100 CLIP changes nothing (%d)",
          ok, clip, swap, flat, dflt);
    /* control: SCALE written as Min + v x (Max - Min) turns the shape upside down when Min is above Max */
    CHECK(0.8 + 0.0 * (0.2 - 0.8) != lfo_minmax(0.0, 0.8, 0.2, 1), "control: Min + v x (Max - Min) differs with Min above Max");
}

static int distinct(double (*f)(double, int, double, double), int n, double lo, double hi, double *vals, int cap) {
    int k = 0;
    for (int i = 0; i <= 10000; i++) {
        double y = f(i / 10000.0, n, lo, hi);
        int seen = 0;
        for (int j = 0; j < k; j++) seen |= vals[j] == y;
        if (!seen && k < cap) vals[k++] = y;
    }
    return k;
}
static double quant_wrong(double v, int n, double lo, double hi) { (void)lo; (void)hi; return round(v * n) / n; }

static void test_quantize(void) {
    double vals[64];
    int bad = 0;
    for (int n = 2; n <= 16; n++) if (distinct(lfo_quant_levels, n, 0.0, 1.0, vals, 64) != n) bad++;
    for (int n = 2; n <= 16; n++) {                   /* between Min 20 and Max 80 (O11, the recommendation (b)) */
        int k = distinct(lfo_quant_levels, n, 0.2, 0.8, vals, 64), in = 1;
        for (int j = 0; j < k; j++) in &= vals[j] >= 0.2 - 1e-12 && vals[j] <= 0.8 + 1e-12;
        if (k != n || !in) bad++;
    }
    int sbad = 0;
    for (int r = 1; r <= 24; r++) if (distinct(lfo_quant_semi, r, 0.0, 1.0, vals, 64) != 2 * r + 1) sbad++;
    int k = distinct(lfo_quant_semi, 2, 0.0, 1.0, vals, 64);
    int bends[5], nb = 0, bend_ok = k == 5;
    for (int j = 0; j < k && j < 5; j++) bends[nb++] = (int)lround(vals[j] * 16383.0) - 8192;
    static const int WANT[5] = {-8192, -4096, 0, 4095, 8191};
    for (int j = 0; j < 5 && bend_ok; j++) bend_ok = bends[j] == WANT[j];
    double in = lfo_quant_semi(0.1, 2, 0.3, 0.9);    /* a grid level below Min moves up to the first inside: 0.5 */
    CHECK(bad == 0 && sbad == 0 && bend_ok && in == 0.5, "Quantize: N levels give N distinct values over a sweep, from 0 to 1 "
          "and from Min 20 to Max 80 (%d of 30 wrong); SEMI with Bend Range R gives 2R + 1 (%d of 24 wrong); R 2 gives the bend "
          "values -8192 -4096 0 4095 8191 (%d); a level below Min 30 moves to %.3f (want 0.5)", bad, sbad, bend_ok, in);
    CHECK(distinct(quant_wrong, 8, 0.0, 1.0, vals, 64) == 9, "control: round(v x N) / N gives N + 1 levels, not N");
}

/* ---- 0.5 stage 3: Steps, Reverse, Skew, the random line, Scan RANDOM, Quantize Span ---- */

static double rev(double t) { return 1.0 - t; }          /* engine.c's Reverse */

/* a fail control for the repeat check: a "random line" from a generator seeded with the time of day */
static double line_clock(unsigned seed, int64_t cyc, double t, int steps) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    uint32_t s = (uint32_t)ts.tv_nsec ^ seed ^ (uint32_t)cyc ^ (uint32_t)(t * steps);
    for (int i = 0; i < 4; i++) { s ^= s << 13; s ^= s >> 17; s ^= s << 5; }
    return s / 2147483648.0 - 1.0;
}

static void test_stage3(void) {
    /* Skew 50 % is the identity, bit for bit; the half-cycle point moves to s; the warp is monotonic */
    int skew_bad = 0, mono_bad = 0, half_bad = 0;
    for (int i = 0; i <= 10000; i++) {
        double t = i / 10000.0;
        if (lfo_skew(t, 0.5) != t) skew_bad++;
        for (int j = 0; j <= 10; j++) {
            double s = j / 10.0;
            if (i && lfo_skew(t, s) < lfo_skew((i - 1) / 10000.0, s)) mono_bad++;
        }
    }
    for (int j = 1; j < 10; j++) if (fabs(lfo_skew(j / 10.0, j / 10.0) - 0.5) > 1e-15) half_bad++;
    CHECK(!skew_bad && !mono_bad && !half_bad && lfo_skew(0, 0.2) == 0 && fabs(lfo_skew(0.999999, 0.2) - 1) < 1e-5,
          "Skew: 50 %% gives t back bit for bit (%d of 10001 wrong), the warp rises (%d), s maps to 0.5 (%d of 9 wrong)",
          skew_bad, mono_bad, half_bad);
    /* Reverse twice is the identity (to the last bit of a phase in 0 .. 1) */
    int rev_bad = 0;
    for (int i = 0; i < 10000; i++) { double t = i / 10000.0 + 1e-7; if (fabs(rev(rev(t)) - t) > 0x1p-52) rev_bad++; }
    CHECK(!rev_bad, "Reverse twice gives t back (%d of 10000 off by more than 2^-52)", rev_bad);
    /* Steps N gives at most N distinct values per cycle (the sine table, 10001 times in one cycle), and exactly N */
    double vals[64];
    int steps_bad = 0;
    const lfo_table_t *sine = lfo_table(0);
    for (int n = 2; n <= 32; n++) {
        int k = 0;
        for (int i = 0; i <= 10000 && k <= 33; i++) {
            double y = lfo_read(sine, lfo_steps(i / 10000.0 * 0.99999999, n), 0.0);
            int seen = 0;
            for (int j = 0; j < k; j++) seen |= vals[j] == y;
            if (!seen && k < 64) vals[k++] = y;
        }
        if (k > n) steps_bad++;
    }
    int hold_bad = 0;                                   /* each step holds the value at its start */
    for (int i = 0; i < 1000; i++) { double t = i / 1000.0; if (lfo_steps(t, 8) != floor(t * 8) / 8) hold_bad++; }
    CHECK(!steps_bad && !hold_bad && lfo_steps(0.37, 1) == 0.37,
          "Steps: N of 2 .. 32 gives at most N values in a cycle (%d of 31 wrong), each step is its start (%d), Off gives t",
          steps_bad, hold_bad);
    /* the random line: the same in two runs and after a reset (the cycle numbers start again at 0); another seed
     * differs; Variance 0 is a constant line; two steps differ by at most Variance x 2; Smooth has no jump */
    enum { NC = 8, NS = 64 };
    static double a[NC][NS], b[NC][NS];
    int rep_bad = 0, seed_same = 0, var0_bad = 0, var_bad = 0, smooth_jump = 0, range_bad = 0;
    for (int run = 0; run < 2; run++)
        for (int cy = 0; cy < NC; cy++)
            for (int i = 0; i < NS; i++) {
                double t = (i + 0.5) / NS;
                double v = lfo_rnd_line(17, cy, t, 4, 0, 1.0);
                if (run == 0) a[cy][i] = v; else if (v != a[cy][i]) rep_bad++;
                b[cy][i] = lfo_rnd_line(18, cy, t, 4, 0, 1.0);
                if (lfo_rnd_line(17, cy, t, 4, run, 0.0) != 0.0) var0_bad++;
                if (fabs(v) > 1.0) range_bad++;
            }
    for (int cy = 0; cy < NC; cy++) for (int i = 0; i < NS; i++) seed_same += a[cy][i] == b[cy][i];
    double prev = lfo_rnd_line(5, 0, 0.0, 16, 0, 0.3);
    for (int n = 1; n < 16 * 40; n++) {
        double v = lfo_rnd_line(5, n / 16, (n % 16 + 0.5) / 16.0, 16, 0, 0.3);
        if (fabs(v - prev) > 0.6 + 1e-12) var_bad++;
        prev = v;
    }
    double last = lfo_rnd_line(17, 0, 0.0, 4, 1, 1.0);
    for (int n = 1; n <= 4 * 4096; n++) {               /* 4 cycles in fine steps: no step of the smooth line jumps */
        double v = lfo_rnd_line(17, n / 4096, (n % 4096) / 4096.0, 4, 1, 1.0);
        if (fabs(v - last) > 0.01) smooth_jump++;
        last = v;
    }
    int smooth_ends = 0;                                 /* Smooth meets Stepped at each step's start */
    for (int cy = 0; cy < NC; cy++)
        for (int k = 0; k < 4; k++) smooth_ends += lfo_rnd_line(17, cy, k / 4.0, 4, 1, 1.0) != lfo_rnd_line(17, cy, k / 4.0, 4, 0, 1.0);
    CHECK(!rep_bad && seed_same < 4 && !var0_bad && !var_bad && !smooth_jump && !smooth_ends && !range_bad,
          "the random line: two runs and a reset agree (%d of %d differ), Seed 18 differs from Seed 17 (%d equal), "
          "Variance 0 is constant (%d), steps at Variance 30 %% differ by 0.6 or less (%d of 639), Smooth has no jump (%d) "
          "and meets Stepped at each step start (%d), all in -1 .. 1 (%d)", rep_bad, NC * NS, seed_same, var0_bad, var_bad,
          smooth_jump, smooth_ends, range_bad);
    int clock_diff = 0;
    for (int cy = 0; cy < NC; cy++)
        for (int i = 0; i < NS; i++) clock_diff += line_clock(17, cy, (i + 0.5) / NS, 4) != line_clock(17, cy, (i + 0.5) / NS, 4);
    CHECK(clock_diff > 0, "control: a line seeded from the time of day fails the repeat check (%d of %d differ)", clock_diff,
          NC * NS);
    /* Scan RANDOM: the same Position sequence for the same seed and cycle numbers, another for another seed; each cycle
     * holds one Position; Bounce and Wrap keep it in 0 .. 1 */
    int sr_rep = 0, sr_seed = 0, sr_hold = 0, sr_range = 0, sr_distinct = 0;
    double seq[32];
    for (int cy = 0; cy < 32; cy++) {
        seq[cy] = lfo_scan_pos_seed(0.2, cy + 0.1, LFO_SCAN_RANDOM, 8, 1.0, LFO_SCAN_BOUNCE, 17);
        if (lfo_scan_pos_seed(0.2, cy + 0.1, LFO_SCAN_RANDOM, 8, 1.0, LFO_SCAN_BOUNCE, 17) != seq[cy]) sr_rep++;
        if (lfo_scan_pos_seed(0.2, cy + 0.9, LFO_SCAN_RANDOM, 8, 1.0, LFO_SCAN_BOUNCE, 17) != seq[cy]) sr_hold++;
        sr_seed += lfo_scan_pos_seed(0.2, cy + 0.1, LFO_SCAN_RANDOM, 8, 1.0, LFO_SCAN_BOUNCE, 18) == seq[cy];
        for (int sh = 0; sh < 2; sh++) {
            double p = lfo_scan_pos_seed(0.7, cy + 0.5, LFO_SCAN_RANDOM, 8, 0.8, sh, 3);
            if (p < 0.0 || p > 1.0) sr_range++;
        }
        if (cy && seq[cy] != seq[cy - 1]) sr_distinct++;
    }
    lfo_t l;
    lfo_init(&l, SR);
    lfo_set_table(&l, lfo_table(0));
    lfo_set_tempo_cycle(&l, 1, 1);
    lfo_set_sync(&l, LFO_SYNC_TEMPO);
    lfo_set_scan(&l, LFO_SCAN_RANDOM, 8, 1.0, LFO_SCAN_BOUNCE);
    lfo_set_scan_seed(&l, 17);
    int sr_core = 0;
    for (int cy = 0; cy < 32; cy++) {
        lfo_host_t h = {.ppq = cy + 0.1, .bpm = 120, .playing = 1};
        lfo_set_morph(&l, 0.2);
        lfo_update(&l, &h);
        if (l.pos != seq[cy]) sr_core++;
    }
    CHECK(!sr_rep && !sr_hold && sr_seed < 2 && !sr_range && sr_distinct >= 28 && !sr_core,
          "Scan RANDOM: the same seed and cycles give the same Positions (%d differ), a cycle holds one (%d), Seed 18 "
          "differs (%d equal), Bounce and Wrap stay in 0 .. 1 (%d out), %d of 31 cycles move, lfo_update reads the same "
          "sequence (%d differ)", sr_rep, sr_hold, sr_seed, sr_range, sr_distinct, sr_core);
    /* Quantize Span: Min 20, Max 80, Quantize 4 over a sweep of the full value range (spec 1.3). MIN-MAX gives 0.2,
     * 0.4, 0.6, 0.8; FULL puts its 4 levels at 0, 1/3, 2/3, 1, of which 1/3 and 2/3 lie inside; with no level inside
     * the nearest is held in Min .. Max (FULL and SEMI). */
    int kmm = distinct(lfo_quant_levels, 4, 0.2, 0.8, vals, 64);
    double mm[4];
    for (int j = 0; j < 4 && j < kmm; j++) mm[j] = vals[j];
    int mm_ok = kmm == 4 && fabs(mm[0] - 0.2) < 1e-12 && fabs(mm[1] - 0.4) < 1e-12 && fabs(mm[2] - 0.6) < 1e-12
                && fabs(mm[3] - 0.8) < 1e-12;
    double sw[64];
    int kf = 0;                                          /* the chain: the value is held in Min .. Max first */
    for (int i = 0; i <= 10000; i++) {
        double y = lfo_quant_full(lfo_minmax(i / 10000.0, 0.2, 0.8, 0), 4, 0.2, 0.8);
        int seen = 0;
        for (int j = 0; j < kf; j++) seen |= sw[j] == y;
        if (!seen && kf < 64) sw[kf++] = y;
    }
    int full_ok = kf == 2 && fabs(sw[0] - 1.0 / 3) < 1e-12 && fabs(sw[1] - 2.0 / 3) < 1e-12;
    double none_f = lfo_quant_full(0.55, 2, 0.3, 0.6), none_s = lfo_quant_semi(0.7, 1, 0.6, 0.9);
    CHECK(mm_ok && full_ok && none_f == 0.6 && none_s == 0.6,
          "Quantize Span, Min 20, Max 80, Quantize 4: MIN-MAX gives %d values (want 0.2 0.4 0.6 0.8), FULL gives %d (want "
          "1/3 and 2/3); no level inside: FULL N 2 in 0.3 .. 0.6 gives %.3f, SEMI R 1 in 0.6 .. 0.9 gives %.3f (want 0.6 "
          "each)", kmm, kf, none_f, none_s);
    kf = 0;
    for (int i = 0; i <= 10000; i++) {                   /* control: a FULL that ignores the span is MIN-MAX */
        double y = lfo_quant_levels(lfo_minmax(i / 10000.0, 0.2, 0.8, 0), 4, 0.2, 0.8);
        int seen = 0;
        for (int j = 0; j < kf; j++) seen |= sw[j] == y;
        if (!seen && kf < 64) sw[kf++] = y;
    }
    CHECK(kf == 4, "control: a FULL that ignores the span gives %d values, so the FULL check catches it", kf);
}

/* 0.5.8 (stage 4): the grid of Reset Quantize and Every N Bars, and the depth factor of Delay and Fade */
static void test_stage4(void) {
    /* the grid: 1/16 (0.25), Beat (1), Bar (4) */
    CHECK(lfo_grid_next(5.3, 1.0) == 6.0 && lfo_grid_next(6.0, 1.0) == 6.0 && lfo_grid_next(6.0 + 1e-12, 1.0) == 6.0 &&
          lfo_grid_next(6.001, 1.0) == 7.0 && lfo_grid_next(5.3, 0.25) == 5.5 && lfo_grid_next(5.3, 4.0) == 8.0 &&
          lfo_grid_next(0.0, 4.0) == 0.0, "grid next: 5.3 -> %g (want 6), 6.0 -> %g (6), 6.001 -> %g (7), 1/16: %g (5.5), "
          "bar: %g (8)", lfo_grid_next(5.3, 1.0), lfo_grid_next(6.0, 1.0), lfo_grid_next(6.001, 1.0),
          lfo_grid_next(5.3, 0.25), lfo_grid_next(5.3, 4.0));
    CHECK(lfo_grid_last(5.0, 16.0) == 0.0 && lfo_grid_last(16.0, 16.0) == 16.0 && lfo_grid_last(16.0 - 1e-12, 16.0) == 16.0 &&
          lfo_grid_last(31.99, 16.0) == 16.0 && lfo_grid_last(32.0, 16.0) == 32.0, "grid last: 5 -> %g (0), 16 -> %g (16), "
          "31.99 -> %g (16)", lfo_grid_last(5.0, 16.0), lfo_grid_last(16.0, 16.0), lfo_grid_last(31.99, 16.0));
    /* control: a plain ceil takes a position 1e-12 past a line (block rounding) to the next line */
    CHECK(ceil((6.0 + 1e-12) / 1.0) == 7.0, "control: a plain ceil moves 6 + 1e-12 to 7");
    /* the depth factor: defaults give exactly 1; Delay 2: 0 before 2, 1 after; Fade IN 4 after Delay 2: 0.5 at 4;
     * Fade OUT 4: 0.75 at 3, 0 from 6 on */
    int bad = 0;
    for (double t = -1.0; t < 100.0; t += 0.37) bad += lfo_delay_factor(t, 0.0, 0.0) != 1.0;
    CHECK(bad == 0, "the depth factor at Delay 0 and Fade 0 is exactly 1 (%d times not)", bad);
    CHECK(lfo_delay_factor(0.0, 2.0, 0.0) == 0.0 && lfo_delay_factor(1.999, 2.0, 0.0) == 0.0 &&
          lfo_delay_factor(2.0, 2.0, 0.0) == 1.0 && lfo_delay_factor(-3.0, 2.0, 0.0) == 0.0, "Delay 2: 0 at 0 and 1.999 "
          "and before the start, 1 at 2");
    CHECK(lfo_delay_factor(1.0, 2.0, -4.0) == 0.0 && fabs(lfo_delay_factor(4.0, 2.0, -4.0) - 0.5) < 1e-15 &&
          lfo_delay_factor(6.0, 2.0, -4.0) == 1.0 && lfo_delay_factor(60.0, 2.0, -4.0) == 1.0, "Fade IN 4 after Delay 2: "
          "0 at 1, %g at 4 (0.5), 1 at 6 and later", lfo_delay_factor(4.0, 2.0, -4.0));
    CHECK(fabs(lfo_delay_factor(1.0, 0.0, 4.0) - 0.75) < 1e-15 && lfo_delay_factor(4.0, 0.0, 4.0) == 0.0 &&
          lfo_delay_factor(9.0, 0.0, 4.0) == 0.0 && lfo_delay_factor(0.0, 0.0, 4.0) == 1.0, "Fade OUT 4: 1 at 0, %g at 1 "
          "(0.75), 0 from 4 on", lfo_delay_factor(1.0, 0.0, 4.0));
    /* control: a fade with the sides swapped gives another value */
    CHECK(fabs(lfo_delay_factor(4.0, 2.0, 4.0) - 0.5) < 1e-15 && lfo_delay_factor(3.0, 2.0, 4.0) != lfo_delay_factor(3.0, 2.0, -4.0),
          "control: Fade OUT and Fade IN differ at 3 (%g, %g)", lfo_delay_factor(3.0, 2.0, 4.0), lfo_delay_factor(3.0, 2.0, -4.0));
}

int main(void) {
    int nt = lfo_tables_init();
    CHECK(nt == 26 && lfo_tables_init() == 26, "26 built-in tables, init is idempotent");
    printf("core tests\n");
    test_control_float_accumulator();
    test_year_free();
    test_blocks();
    test_free_changes();
    test_song();
    test_morph();
    test_tables();
    test_scan();
    test_output();
    test_rate_gate();
    test_ratio_year();
    test_cycle_start();
    test_scan_run_on();
    test_curve();
    test_minmax();
    test_quantize();
    test_stage3();
    test_stage4();
    printf("%d checks, %d failed: %s\n", checks, fails, fails ? "FAILED" : "PASSED");
    return fails ? 1 : 0;
}
