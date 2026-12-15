/* Offline host simulation for Super Wavetable LFO Turbo: a stand-in MPC host (VST2, 44100 Hz) around the real kit
 * wrapper, and a stand-in libasound (fake_asound.c, found through LD_LIBRARY_PATH) that keeps every event the plugin
 * sends.
 *
 * The main check is a model of the sender, block by block. A reference lfo_t (the same core, the same settings and the
 * same host input) gives the exact wave at each block, and the model gives the exact messages of each destination:
 *   - a destination sends when it is on, Output is On, and its value changed, at most Max Rate times a second;
 *   - its first value after a change of its settings leaves at once;
 *   - the destinations send in the order 1 to 4, each in its own format, on the channels of its Route pads that are
 *     on (0.4.0, the channel matrix), in the order A to D, each channel once. With no pad on it sends nothing (0.4.3:
 *     the lanes are the only routing, there is no own channel).
 * The plugin's events of each block must be exactly the model's. Other checks: 14-bit CC above CC 31 falls back to
 * 7-bit, NRPN is always the full message, the step buttons, MIDI input changes nothing, Tempo mode repeats a loop
 * exactly, Reset, the state chunk (with the Free-mode phase, and a chunk of 0.1.0), and port names. The channel matrix
 * has its own block of cases (C2 to C9 and C12 of the spec): the owner's example, no lit pad (0.4.3: "no lane"), a
 * channel in two lanes, message groups, the gates, the rate, changes that send at once, the chunk, the fold of an old
 * chunk (0.4.3), and fail controls of the model.
 *
 * The plugin's screen stands still while its page is hidden (engine.c, "the page rule"). The plugin takes the reads of a
 * thread named "MPC 3 Main" as the sign that its page shows. So the test has a stand-in for MPC's main thread
 * (mm_thread): it keeps the page "open" with 50 reads a second, as the device does, while the checks above and the
 * checks of the output windows run. The last block of checks is the page rule itself, on a new instance: shown at the
 * start, hidden after 1.5 s of changes with no read, what stands still and what goes on (D1 Mod, the MIDI output), no
 * wake from another thread's reads, the wake from a burst of name reads, and a stopped LFO. After the golden list come
 * the page cases of 0.5.6 (P1 to P4, page_wake_checks), with the stand-in in the device's way: it reads only what was
 * reported and what its view (LFO, DEST1 or none) shows.
 * Usage: sim (needs LD_LIBRARY_PATH to the stand-in libasound.so.2); "sim page" runs the page cases alone. */
#include <dlfcn.h>
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include "lfo_core.h"
void wrap_trace(int kind, int idx, float value);   /* engine.c: the diagnostic trace */

typedef struct AEffect AEffect;
typedef intptr_t (*cb_t)(AEffect *, int32_t, int32_t, intptr_t, void *, float);
struct AEffect {
    int32_t magic; intptr_t (*d)(AEffect *, int32_t, int32_t, intptr_t, void *, float);
    void (*p)(AEffect *, float **, float **, int32_t); void (*setP)(AEffect *, int32_t, float); float (*getP)(AEffect *, int32_t);
    int32_t np, nparams, ni, no, flags; intptr_t r1, r2; int32_t id, rq, oq; float io; void *object, *user; int32_t uid, ver;
    void (*pr)(AEffect *, float **, float **, int32_t); void (*pd)(AEffect *, double **, double **, int32_t); char fut[56];
};
typedef struct {
    double samplePos, sampleRate, ns, ppqPos, tempo, barStart, cycStart, cycEnd;
    int32_t tsn, tsd, smo, smf, stnc, flags;
} TI;
AEffect *VSTPluginMain(cb_t);
typedef struct { int32_t type, byteSize, deltaFrames, flags, noteLength, noteOffset; unsigned char midiData[4]; char detune, nov, r1, r2; } VMidi;
typedef struct { int32_t numEvents; intptr_t reserved; void *events[16]; } VEvents;
typedef struct {
    unsigned char type, flags, tag, queue; unsigned int sec, nsec; unsigned char sc, sp, dc, dp;
    unsigned char ch, u1, u2, u3; unsigned int param; int value;
} ev_t;

enum { effOpen = 0, effClose = 1, effGetParamDisplay = 7, effGetParamName = 8, effMainsChanged = 12, effGetChunk = 23, effSetChunk = 24, effProcessEvents = 25 };
enum { kPlaying = 1 << 1, kPpqValid = 1 << 9, kTempoValid = 1 << 10 };

static TI ti;
static int auto_n, auto_i; static float auto_v;   /* the last audioMasterAutomate (not of an output window column) */
/* the output window columns: reported by the wrapper's trace thread, counted apart (atomics: another thread) */
#include <stdatomic.h>
static int t_first = 1 << 30, t_new = 1 << 30, t_end = 1 << 30, t_skip0 = 1 << 30, t_skip1 = 0, t_skip2 = 1 << 30, t_skip3 = 0, t_tx = 1 << 30;
static int t_skip4 = 1 << 30, t_skip5 = 0, t_mt = 1 << 30;   /* 0.5.9: Scan On and Scan Mode (never reported), the meters */
static int t_rep0 = -1, t_rep1 = -1;   /* 0.5.3: Scan Cycles and Shape, inside t_skip0 .. t_skip1 but report keys */
static atomic_long t_reports, t_bad, t_txrep, t_mtrep;   /* t_reports: the windows and overlays; t_txrep: the text cells;
                                                          * t_mtrep: the meters (d1_mod .. d4_mod, 0.5.9) */
static _Atomic uint32_t rep_val[1024];          /* the last value that the trace thread of rep_main reported for each index */
static _Atomic(AEffect *) rep_main;             /* the first instance (S.e): other instances report the same indexes */
/* the page checks: the reports of one instance (rep_fx), of its screen parameters and of its other parameters */
static _Atomic(AEffect *) rep_fx;
static atomic_long rep_scr, rep_other;
static unsigned char scr[1024];   /* scr[i]: parameter i is a screen parameter (main fills it before an instance opens) */
/* 0.5 stage 2: every audioMasterAutomate of one instance (cnt_fx), by index, and the last value of each */
static _Atomic(AEffect *) cnt_fx;
static atomic_int auto_cnt[1024];
static _Atomic float auto_last[1024];
/* 0.5.5: the stand-in for MPC's main thread as the device behaves (mm_view, see mm_thread): each report of the
 * instance mm_fx marks its parameter (dev_dirty), and the stand-in reads it only if its view shows it */
static _Atomic(AEffect *) mm_fx;
static atomic_int mm_view;
static atomic_int dev_dirty[1024];
/* the report ticks of rep_fx: its reports of screen parameters, grouped into runs with less than 15 ms between two
 * reports (the reporter sends a tick's reports in one go, and its ticks are 33 ms or more apart) */
#define NBURST 4096
static atomic_long bu_t0[NBURST], bu_t1[NBURST], bu_last;
static atomic_int bu_n;
static long mono_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000L + t.tv_nsec / 1000; }
static void burst_note(void) {
    long t = mono_us(), last = atomic_exchange(&bu_last, t);
    int n = atomic_load(&bu_n);
    if (n == 0 || t - last > 15000) {
        if (n < NBURST) { atomic_store(&bu_t0[n], t); atomic_store(&bu_t1[n], t); atomic_store(&bu_n, n + 1); }
    } else atomic_store(&bu_t1[n - 1], t);
}
static intptr_t host(AEffect *e, int32_t op, int32_t i, intptr_t v, void *p, float f) {
    (void)v; (void)p;
    if (op == 0 && atomic_load(&mm_view) && e == atomic_load(&mm_fx) && i >= 0 && i < 1024) atomic_store(&dev_dirty[i], 1);
    if (op == 0 && e == atomic_load(&cnt_fx) && i >= 0 && i < 1024) { atomic_fetch_add(&auto_cnt[i], 1); atomic_store(&auto_last[i], f); }
    if (op == 0 && e == atomic_load(&rep_fx) && i >= 0 && i < (int)sizeof scr) {
        atomic_fetch_add(scr[i] ? &rep_scr : &rep_other, 1);
        if (scr[i]) burst_note();
    }
    /* rep_val (T3.13) takes every report of the first instance from its very first trace tick on. The trace thread
     * reports a cell only when it changes, so a text cell that never changes (D2's "off") is reported once, in the
     * instance's first tick, which can run before main sets t_first and rep_main. Gated on those, that one report was
     * lost at random and the cell read 0 forever (the flaky "6 / 9 of 56 cells": two or three VALUE texts "off"). So
     * the first instance that reports binds rep_main here (main opens S.e first), and no t_* range gates the store. */
    if (op == 0 && i >= 0 && i < 1024) {
        AEffect *none = NULL;
        atomic_compare_exchange_strong(&rep_main, &none, e);
        if (e == atomic_load(&rep_main)) { uint32_t b; memcpy(&b, &f, sizeof b); atomic_store(&rep_val[i], b); }
    }
    if (op == 0 && i >= t_first && i < t_new) {   /* t_new: the channel matrix's parameters, reported as any other */
        atomic_fetch_add(i >= t_mt ? &t_mtrep : i >= t_tx ? &t_txrep : &t_reports, 1);
        if (i >= t_end || (i >= t_skip0 && i <= t_skip1 && i != t_rep0 && i != t_rep1) || (i >= t_skip2 && i <= t_skip3)
            || (i >= t_skip4 && i <= t_skip5) || f < 0 || f > 1) atomic_fetch_add(&t_bad, 1);
        return 0;
    }
    if (op == 0) { auto_n++; auto_i = i; auto_v = f; return 0; }   /* audioMasterAutomate */
    if (op == 7) return (intptr_t)&ti;   /* audioMasterGetTime */
    if (op == 1) return 2400;            /* version */
    return 0;
}

/* parameters by key, from the generated params.h */
#include "params.h"
#define NP (int)(sizeof PARAMS / sizeof PARAMS[0])
#define NDEST 4
static int P(const char *key) {
    for (int i = 0; i < NP; i++) if (!strcmp(PARAMS[i].key, key)) return i;
    printf("FAIL no parameter \"%s\"\n", key); exit(1);
}
static int PD(int d, const char *name) { char k[32]; snprintf(k, sizeof k, "d%d_%s", d + 1, name); return P(k); }
static float pmin(int p) { return PARAMS[p].nopts ? 0 : PARAMS[p].min; }
static float pmax(int p) { return PARAMS[p].nopts ? PARAMS[p].nopts - 1 : PARAMS[p].max; }
#define P_TABLE P("table")
#define P_MORPH P("morph")
#define P_RATE P("rate")
#define P_SYNC P("sync")
#define P_PHASE P("phase")
#define P_MAXRATE P("max_rate")
#define P_OUTPUT P("output")
#define P_RESET P("reset")
#define P_LOG P("log")
#define P_CYCLE P("cycle")
/* destination 1, which the single-destination cases use */
#define P_ON PD(0, "on")
#define P_FORMAT PD(0, "format")
#define P_CC PD(0, "cc")
#define P_NMSB PD(0, "nrpn_msb")
#define P_NLSB PD(0, "nrpn_lsb")
#define P_LANE_A P("lane_a_chan")                 /* D1's channel: D1 is on lane A by default (0.4.3) */
#define P_DEPTH PD(0, "depth")
#define P_CENTER PD(0, "center")
#define P_VALUE PD(0, "value")
static const int RATE_HZ[] = {10, 25, 50, 100};
/* the Rate knob, as engine.c reads it (an independent copy: the test checks the labels and the cycles) */
static int tempo_index(double v) { int i = (int)lround(v / 900.0 * 44); return i < 0 ? 0 : i > 44 ? 44 : i; }
static void tempo_cycle(int i, int *num, int *den) {
    int k = i / 3 - 10, v = i % 3;
    *num = k < 0 ? 1 << -k : 1; *den = k > 0 ? 1 << k : 1;
    if (v == 0) { *num *= 3; *den *= 2; }
    if (v == 2) { *num *= 2; *den *= 3; }
}

static int fails, checks;
/* The Trace preference (engine.c PREF_DIR): the sim's plugin folder is /tmp, the folder of the sim binary */
#define PREF_FOLDER "/tmp/prefs"
#define PREF_NEW PREF_FOLDER "/swlt.prefs"
#define PREF_OLD "/tmp/swlt.prefs"
#define CHECK(c, ...) do { checks++; printf("%s ", (c) ? "ok  " : "FAIL"); printf(__VA_ARGS__); printf("\n"); if (!(c)) fails++; } while (0)

static const ev_t *(*fake_events)(int *);
static const char *(*fake_client_name)(int);
static int (*fake_client_count)(void);

/* ---- the plugin under test and its model ---- */
typedef struct {
    int on, format, cc, nmsb, nlsb, lsb;
    double depth, center;
    unsigned lanes;                 /* the Route pads: bit l = lane A + l */
    int have_last, last_v;
    uint64_t last_f;
    double next_f;
    uint64_t hist[100];             /* the frames of the last 100 sends, newest first (the hard limit, 0.4.1) */
    int nhist;
    int sends;
} mdest_t;
typedef struct {
    AEffect *e;
    lfo_t ref;
    mdest_t d[NDEST];
    int rate_i, output;
    int lane_ch[4];                 /* the channel of each lane, 0 .. 15 */
    int own_too;                    /* a fail control: the model also expects an "own channel" (9 + d) of each destination */
    int old_fallback;               /* a fail control: the model of 0.4.2, a destination with no pad on sends on channel 1 */
    double scan[4];                 /* the model's Scan, Scan Cycles (index), Scan Range (%), Scan Shape */
    int seen;                       /* events already read */
    int sends, errors;
    int vals[1 << 16], nvals;       /* the values that destination 1 sent in the current case */
    uint64_t sendf[1 << 16];        /* and the frame of each send */
} sut_t;

static sut_t S;
static float L[512], R[512], *o[2] = {L, R};

static void setv(int p, double v) {
    const char *k = PARAMS[p].key;                     /* the model follows */
    if (!strcmp(k, "rate")) {
        /* The tests give Rate as one knob over all speeds (0.1 .. 0.3: 45 Tempo steps from 1/1024 D, Free 1e-8 .. 10 Hz).
         * The plugin has a band (Rate Range) and a knob across it: set the band and the knob for the same speed. */
        int b; double r;
        if (S.ref.sync == LFO_SYNC_TEMPO) {
            static const int LO[3] = {30, 18, 0}, N[3] = {33, 12, 18};
            int idx = (int)lround(v / 900.0 * 44) + 18;
            b = idx >= 30 ? 0 : idx >= 18 ? 1 : 2; r = (idx - LO[b]) * 900.0 / (N[b] - 1);
        } else {
            b = v >= 600 ? 0 : v >= 300 ? 1 : 2; r = (v - (b == 0 ? 600 : b == 1 ? 300 : 0)) * 3.0;
        }
        int pb = P("rate_band");
        S.e->setP(S.e, pb, (float)(b / 2.0));
        S.e->setP(S.e, p, (float)(r / 900.0));
    } else
        S.e->setP(S.e, p, (float)((v - pmin(p)) / (pmax(p) - pmin(p))));
    if (k[0] == 'd' && k[1] >= '1' && k[1] <= '4' && k[2] == '_') {
        mdest_t *t = &S.d[k[1] - '1'];
        mdest_t was = *t;
        k += 3;
        if (!strcmp(k, "depth")) { t->depth = v; return; }
        if (!strcmp(k, "center")) { t->center = v; return; }
        if (!strcmp(k, "on")) t->on = (int)v;
        else if (!strcmp(k, "format")) t->format = (int)v;
        else if (!strcmp(k, "cc")) t->cc = (int)v;
        else if (!strcmp(k, "nrpn_msb")) t->nmsb = (int)v;
        else if (!strcmp(k, "nrpn_lsb")) t->nlsb = (int)v;
        else if (!strcmp(k, "cc_lsb")) t->lsb = (int)v;
        else if (!strncmp(k, "lane_", 5) && k[5] >= 'a' && k[5] <= 'd' && !k[6]) {   /* a Route pad */
            unsigned b = 1u << (k[5] - 'a');
            t->lanes = v > 0.5 ? t->lanes | b : t->lanes & ~b;
        }
        if (memcmp(&was, t, 6 * sizeof(int)) || was.lanes != t->lanes) t->have_last = 0;   /* only a real change sends again */
        return;
    }
    if (!strncmp(k, "lane_", 5) && k[5] >= 'a' && k[5] <= 'd' && !strcmp(k + 6, "_chan")) {   /* a lane's channel */
        int l = k[5] - 'a', c = (int)v - 1;
        if (c != S.lane_ch[l]) {
            S.lane_ch[l] = c;
            for (int d = 0; d < NDEST; d++) if (S.d[d].lanes >> l & 1u) S.d[d].have_last = 0;
        }
        return;
    }
    if (!strcmp(k, "morph")) lfo_set_morph(&S.ref, v / 100.0);
    else if (!strcmp(k, "rate")) { int num, den; tempo_cycle(tempo_index(v), &num, &den); lfo_set_tempo_cycle(&S.ref, num, den);
                                   lfo_set_free_hz(&S.ref, pow(10.0, v / 100.0 - 8.0)); }   /* Free: use round values of v */
    else if (!strcmp(k, "sync")) lfo_set_sync(&S.ref, (int)v);
    else if (!strcmp(k, "phase")) lfo_set_phase_offset(&S.ref, v / 360.0);
    else if (!strcmp(k, "max_rate")) S.rate_i = (int)v;
    else if (!strcmp(k, "scan") || !strcmp(k, "scan_cycles") || !strcmp(k, "scan_range") || !strcmp(k, "scan_shape")) {
        static const int CYC[] = {2, 4, 8, 16, 32, 64};
        if (!strcmp(k, "scan")) S.scan[0] = v; else if (!strcmp(k, "scan_cycles")) S.scan[1] = v;
        else if (!strcmp(k, "scan_range")) S.scan[2] = v; else S.scan[3] = v;
        lfo_set_scan(&S.ref, (int)S.scan[0], CYC[(int)S.scan[1]], S.scan[2] / 100.0, (int)S.scan[3]);
    }
    else if (!strcmp(k, "output")) { S.output = (int)v; for (int d = 0; d < NDEST; d++) S.d[d].have_last = 0; }
}
static void set_tempo(int i) { setv(P_RATE, i * 900.0 / 44); }
static void press(int p) { S.e->setP(S.e, p, 1.0f); S.e->setP(S.e, p, 0.0f); }
static void press_reset(void) {
    usleep(300 * 1000);                                /* the wrapper's debounce: 250 ms */
    press(P_RESET);
    lfo_reset_phase(&S.ref, 0.0);
    for (int d = 0; d < NDEST; d++) S.d[d].have_last = 0;
}

static int eff_format(const mdest_t *t) { return t->format == 1 && t->lsb == 0 && t->cc > 31 ? 0 : t->format; }

/* the channels of one destination, as the spec of the channel matrix says (an independent copy): the channels of its
 * lanes that are on, in the order A to D, each once; with no lane on, none (0.4.3, lanes only). Returns how many. */
static int chans(const mdest_t *t, int *ch) {
    int n = 0;
    for (int l = 0; l < 4; l++) {
        int dup = 0;
        if (!(t->lanes >> l & 1u)) continue;
        for (int j = 0; j < n; j++) dup |= ch[j] == S.lane_ch[l];
        if (!dup) ch[n++] = S.lane_ch[l];
    }
    if (S.own_too && n) {                            /* C12: also an own channel 9 + d, which the plugin has not */
        int own = 8 + (int)(t - S.d), dup = 0;
        for (int j = 0; j < n; j++) dup |= ch[j] == own;
        if (!dup) ch[n++] = own;
    }
    if (S.old_fallback && !n) ch[n++] = 0;           /* T3.6: 0.4.2's fallback to the own channel (default 1) */
    return n;
}

/* the events that the model expects of one destination for the value v: its message group on each of its channels in
 * turn; returns how many */
static int encode(const mdest_t *t, int v, ev_t *x) {
    int n = 0, ch[5], nc = chans(t, ch);
    for (int k = 0; k < nc; k++) {
#define EV(ty, pa, va) do { memset(&x[n], 0, sizeof x[n]); x[n].type = ty; x[n].param = pa; x[n].value = va; x[n].ch = (unsigned char)ch[k]; n++; } while (0)
        switch (eff_format(t)) {
        case 0: EV(10, t->cc, v); break;
        case 1: EV(10, t->cc, v >> 7); EV(10, t->lsb ? t->lsb - 1 : t->cc + 32, v & 127); break;
        case 2: EV(10, 99, t->nmsb); EV(10, 98, t->nlsb); EV(10, 6, v >> 7); EV(10, 38, v & 127); break;
        case 3: EV(13, 0, v - 8192); break;
        }
#undef EV
    }
    return n;
}

static void err(const char *what, uint64_t f, int got, int want) {
    if (S.errors++ < 8) printf("     model: %s at frame %llu: got %d, want %d\n", what, (unsigned long long)f, got, want);
}

/* one host block of n frames; the plugin's events must be exactly the model's */
static void block(int n) {
    lfo_host_t h = {.ppq = -1.0, .bpm = 0.0};
    if ((ti.flags & kPpqValid) && (ti.flags & kTempoValid) && ti.tempo > 0) { h.ppq = ti.ppqPos; h.bpm = ti.tempo; }
    h.playing = (ti.flags & kPlaying) != 0;
    lfo_update(&S.ref, &h);
    uint64_t f = S.ref.frames;
    double gap = 44100.0 / RATE_HZ[S.rate_i];
    ev_t want[4 * NDEST * 5];
    int nw = 0;
    for (int d = 0; d < NDEST; d++) {
        mdest_t *t = &S.d[d];
        double out = lfo_scale(S.ref.wave, t->depth / 100.0, t->center / 100.0);
        int v = eff_format(t) == 0 ? (int)lround(out * 127.0) : (int)lround(out * 16383.0);
        int chk[5];
        if (!S.output || !t->on || !chans(t, chk)) { t->have_last = 0; continue; }   /* rule 2: ON, MIDI OUT and a pad */
        if (t->have_last && v == t->last_v) continue;
        if (t->have_last && (double)f < t->next_f) continue;
        /* the hard limit: Max Rate sends in the last 44100 frames already, so one more would put Max Rate + 1 into a
         * window of 1 s (it holds for the first value after a change too) */
        int in_window = 0;
        for (int i = 0; i < t->nhist && f - t->hist[i] < 44100; i++) in_window++;
        if (in_window >= RATE_HZ[S.rate_i]) continue;
        int keep = t->have_last && (double)f - t->next_f < gap / 2;
        nw += encode(t, v, want + nw);
        t->next_f = (keep ? t->next_f : (double)f) + gap;
        memmove(t->hist + 1, t->hist, sizeof t->hist - sizeof t->hist[0]);
        t->hist[0] = f; if (t->nhist < 100) t->nhist++;
        t->have_last = 1; t->last_v = v; t->last_f = f; t->sends++; S.sends++;
        if (d == 0 && S.nvals < (1 << 16)) { S.sendf[S.nvals] = f; S.vals[S.nvals++] = v; }
    }
    S.e->pr(S.e, 0, o, n);
    lfo_advance(&S.ref, (uint64_t)n);
    if (ti.flags & kPlaying) ti.ppqPos += n * ti.tempo / 60.0 / 44100.0;

    int total;
    const ev_t *ev = fake_events(&total);
    int k = total - S.seen;
    const ev_t *mine = ev + S.seen;
    S.seen = total;
    if (k != nw) { err("number of events in the block", f, k, nw); return; }
    for (int i = 0; i < k; i++) {
        if (mine[i].queue != 253 || mine[i].dc != 254 || mine[i].dp != 253) err("event address", f, mine[i].dc, 254);
        else if (mine[i].ch != want[i].ch) err("channel", f, mine[i].ch, want[i].ch);
        else if (mine[i].type != want[i].type || mine[i].param != want[i].param) err("message type or number", f, (int)mine[i].param, (int)want[i].param);
        else if (mine[i].value != want[i].value) err("value", f, mine[i].value, want[i].value);
    }
}
static void run_seconds(double s) { long n = (long)(s * 44100.0 / 128.0); for (long i = 0; i < n; i++) block(128); }
static void begin_case(void) { S.sends = 0; S.errors = 0; S.nvals = 0; for (int d = 0; d < NDEST; d++) S.d[d].sends = 0; }
static int vmin(void) { int m = 1 << 30; for (int i = 0; i < S.nvals; i++) if (S.vals[i] < m) m = S.vals[i]; return m; }
static int vmax(void) { int m = -1; for (int i = 0; i < S.nvals; i++) if (S.vals[i] > m) m = S.vals[i]; return m; }

static void display(AEffect *e, int p, char *buf) { buf[0] = 0; e->d(e, effGetParamDisplay, p, 0, buf, 0); }
static int get_chunk(AEffect *e, char *out, int n) {
    void *p = NULL;
    intptr_t len = e->d(e, effGetChunk, 0, 0, &p, 0);
    if (len <= 0 || !p) return 0;
    snprintf(out, n, "%s", (const char *)p);
    return (int)len;
}

static AEffect *open_plugin(void) {
    AEffect *e = VSTPluginMain(host);
    e->d(e, effOpen, 0, 0, 0, 0);
    e->d(e, effMainsChanged, 0, 1, 0, 0);
    return e;
}

/* ---- a stand-in for MPC's main thread ----
 * A thread named "MPC 3 Main", which is the name that the kit wrapper looks for (PAGE_SIGNAL). It sets the name before
 * its first call into the plugin, because the wrapper asks a thread for its name once. While mm_page is 1 it reads the
 * name and the value text of one parameter (the value meter) of the instance mm_fx every 20 ms: the page shows. It
 * does one command at a time for the test: MM_BURST reads the names of all parameters (the page opens), MM_ONE reads
 * one name, MM_TAB reads the names of the mm_tab_n parameters in mm_tab (a switch of tab, run TR2: 111 names for the
 * Dest 1 page). mm_do() returns when the command is done.
 * 0.5.5, the device's way (mm_view not MV_OLD; device run TR, 2026-12-09): every 20 ms it reads the name and the
 * value text of each parameter that mm_fx reported since the last pass (dev_dirty), but only if the view shows it, and
 * keeps the value that it read (dev_seen: what the screen shows). Views: MV_LFO (the LFO window lw_NN, its playhead
 * lp_NN and its value meter lpos), MV_DEST1 (destination 1's window d1_tNN and its VALUE text cells d1_vcNN),
 * MV_CLOSED (no plugin page: it reads nothing). mm_page is not used then. */
enum { MM_BURST = 1, MM_ONE, MM_TAB };
enum { MV_OLD = 0, MV_LFO, MV_DEST1, MV_CLOSED };
static atomic_int mm_page, mm_cmd, mm_quit;
static int mm_param;
static int mm_tab[NP], mm_tab_n;
static int v_lw, v_lp, v_lpos, v_t1, v_vc1;      /* the first parameter of each part of a view (set by view_init) */
static _Atomic float dev_seen[1024];
static atomic_long dev_reads;
static int in_view(int view, int i) {
    if (view == MV_LFO) return (i >= v_lw && i < v_lw + 64) || (i >= v_lp && i < v_lp + 64) || i == v_lpos;
    if (view == MV_DEST1) return (i >= v_t1 && i < v_t1 + 64) || (i >= v_vc1 && i < v_vc1 + 10);
    return 0;
}
static void *mm_thread(void *arg) {
    (void)arg;
    prctl(PR_SET_NAME, (unsigned long)"MPC 3 Main", 0, 0, 0);
    char b[256];
    while (!atomic_load(&mm_quit)) {
        AEffect *fx = atomic_load(&mm_fx);
        int cmd = atomic_load(&mm_cmd), view = atomic_load(&mm_view);
        if (cmd == MM_BURST) for (int i = 0; i < NP; i++) fx->d(fx, effGetParamName, i, 0, b, 0);
        if (cmd == MM_ONE) fx->d(fx, effGetParamName, 0, 0, b, 0);
        if (cmd == MM_TAB) for (int k = 0; k < mm_tab_n; k++) fx->d(fx, effGetParamName, mm_tab[k], 0, b, 0);
        if (cmd) atomic_store(&mm_cmd, 0);
        if (view != MV_OLD) {
            for (int i = 0; i < NP; i++)
                if (atomic_exchange(&dev_dirty[i], 0) && in_view(view, i)) {
                    fx->d(fx, effGetParamName, i, 0, b, 0); fx->d(fx, effGetParamDisplay, i, 0, b, 0);
                    atomic_store(&dev_seen[i], fx->getP(fx, i)); atomic_fetch_add(&dev_reads, 1);
                }
        } else if (atomic_load(&mm_page)) { fx->d(fx, effGetParamName, mm_param, 0, b, 0); fx->d(fx, effGetParamDisplay, mm_param, 0, b, 0); }
        struct timespec t20 = {0, 20000000};
        nanosleep(&t20, NULL);
    }
    return NULL;
}
static void mm_do(int cmd) { atomic_store(&mm_cmd, cmd); while (atomic_load(&mm_cmd)) usleep(1000); }
/* A burst that the engine's display tick sees whole, never in part (build.sh compiles the engine with
 * SWLT_SIM_TICK_GATE: the tick skips while this gate is held). Without it a tick in the middle of the burst can count
 * fewer than PAGE_WAKE_NAMES names and wake the page as "read" (seen once in five runs, 2026-12-13). */
pthread_mutex_t swlt_sim_tick_gate = PTHREAD_MUTEX_INITIALIZER;
static void mm_burst_whole(void) {
    pthread_mutex_lock(&swlt_sim_tick_gate);
    mm_do(MM_BURST);
    pthread_mutex_unlock(&swlt_sim_tick_gate);
}
/* the page of fx shows (on = 1) or not; the stand-in is between two reads when this returns */
static void mm_show(AEffect *fx, int on) {
    atomic_store(&mm_page, 0);
    usleep(60 * 1000);
    atomic_store(&mm_fx, fx);
    atomic_store(&mm_page, on);
}
/* the reads of a thread with another name: the names of all parameters of the instance, once */
static void *other_thread(void *arg) {
    AEffect *fx = arg;
    char b[256];
    prctl(PR_SET_NAME, (unsigned long)"modrunner", 0, 0, 0);
    for (int i = 0; i < NP; i++) fx->d(fx, effGetParamName, i, 0, b, 0);
    return NULL;
}

/* ---- helpers of the page checks ---- */
/* A screen parameter, by its key: not an output (dN_mod) and not one of the 138 controls. An independent copy of the
 * rule in param_names.py. 0.5.7: the global Quantize and Quantize Span are retired (screen parameters), each destination
 * has its own (controls). */
static int is_screen(const char *k) {
    static const char *const G[] = {"table", "morph", "rate", "sync", "phase", "max_rate", "output", "reset", "log", "trace",
                                    "rate_band", "scan_on", "scan_mode", "scan_cycles", "scan_range", "scan_shape", "retrig",
                                    "lane_a_chan", "lane_b_chan", "lane_c_chan", "lane_d_chan",
                                    "freeze", "scan_trig",               /* 0.5 stage 1 */
                                    "reverse", "skew", "smooth", "steps", "rnd_mode", "rnd_kind", "rnd_amount",
                                    "rnd_variance", "rnd_steps", "rnd_seed",            /* stage 3 */
                                    "scan_seed",                                         /* 0.5.2 */
                                    "repeats", "trig_notes", "trig_note", "reset_quant", "delay", "fade", "cycle_reset",
                                    "reset_bars", "delay_mode",                          /* 0.5.8 */
                                    "level", "vel_level", "spread"};                     /* 0.5.9 */
    static const char *const D[] = {"on", "format", "cc", "nrpn_msb", "nrpn_lsb", "depth", "center", "cc_lsb", "mod",
                                    "lane_a", "lane_b", "lane_c", "lane_d",
                                    "min", "max", "curve", "phase", "pos", "rate", "freeze", "bend", "mmode",
                                    "quant", "qspan"};                                   /* 0.5.7 */
    if (k[0] == 'd' && k[1] >= '1' && k[1] <= '4' && k[2] == '_') {
        for (size_t i = 0; i < sizeof D / sizeof D[0]; i++) if (!strcmp(k + 3, D[i])) return 0;
        return 1;
    }
    for (size_t i = 0; i < sizeof G / sizeof G[0]; i++) if (!strcmp(k, G[i])) return 0;
    return 1;
}
/* About real time: 12 blocks of 128 frames (35 ms of audio), then 33 ms of sleep, so the display tick (30 a second on
 * the wall clock) sees the LFO move as on the device. The song position moves while the transport plays. */
static void rt_tick(AEffect *fx) {
    for (int b = 0; b < 12; b++) {
        fx->pr(fx, 0, o, 128);
        if (ti.flags & kPlaying) ti.ppqPos += 128 * ti.tempo / 60.0 / 44100.0;
    }
    struct timespec t33 = {0, 33333333};
    nanosleep(&t33, NULL);
}
/* what a host reads of an instance: the value of every parameter, and the 6 text readouts */
typedef struct { float v[NP]; char txt[6][64]; } snap_t;
static void snap(AEffect *fx, snap_t *s) {
    static const char *const T[6] = {"cycle", "port", "d1_value", "d2_value", "d3_value", "d4_value"};
    for (int i = 0; i < NP; i++) s->v[i] = fx->getP(fx, i);
    for (int k = 0; k < 6; k++) display(fx, P(T[k]), s->txt[k]);
}
/* how many of the 585 screen parameters differ in value, plus how many of the 6 texts differ */
static int snap_diff(const snap_t *a, const snap_t *b) {
    int n = 0;
    for (int i = 0; i < NP; i++) n += scr[i] && a->v[i] != b->v[i];
    for (int k = 0; k < 6; k++) n += strcmp(a->txt[k], b->txt[k]) != 0;
    return n;
}
/* n text cells from parameter p0 as the text they show (the glyph frames of engine.c GLYPHS) */
static void cells_text(AEffect *fx, int p0, int n, char *out) {
    static const char G[] = " 0123456789./!-:?abcdefghijklmnopqrstuvwxyzBNPR";
    for (int c = 0; c < n; c++) {
        int g = (int)lround(fx->getP(fx, p0 + c) * (sizeof G - 2));
        out[c] = g >= 0 && g < (int)sizeof G - 1 ? G[g] : '#';
    }
    out[n] = 0;
}
/* One pass of the MIDI comparison: Output off and on (each destination then sends its next value at once and starts
 * its rate schedule again), the song position to 0, then `ticks` ticks of rt_tick. *from .. *to: the pass's events in
 * the stand-in libasound. *mods: how many of the reads of D1 Mod, one after each tick, differ from the read before. */
static void midi_pass(AEffect *fx, int ticks, int *from, int *to, int *mods) {
    int pm = PD(0, "mod");
    float last = fx->getP(fx, pm);
    fx->setP(fx, P_OUTPUT, 0.0f);
    for (int b = 0; b < 345; b++) fx->pr(fx, 0, o, 128);   /* 1 s with no send: the Max Rate hard limit starts from none */
    fx->setP(fx, P_OUTPUT, 1.0f);
    ti.ppqPos = 0;
    fake_events(from);
    *mods = 0;
    for (int k = 0; k < ticks; k++) { rt_tick(fx); float m = fx->getP(fx, pm); *mods += m != last; last = m; }
    fake_events(to);
}

/* ---- the golden SEND list (see the end of main) ---- */
/* parameter `key` of instance g to v, in the parameter's own units (an option list: the option's index) */
static void gset(AEffect *g, const char *key, double v) {
    int p = P(key);
    g->setP(g, p, (float)((v - pmin(p)) / (pmax(p) - pmin(p))));
}
/* n blocks of 128 frames: render, move the song position while playing, and append each event as a line
 * "<block> <channel> <type> <number> <value>" */
static void golden_blocks(AEffect *g, int n, int *blk, char *out, size_t cap, size_t *len) {
    for (int b = 0; b < n; b++, (*blk)++) {
        int from, to;
        fake_events(&from);
        g->pr(g, 0, o, 128);
        if (ti.flags & kPlaying) ti.ppqPos += 128 * ti.tempo / 60.0 / 44100.0;
        const ev_t *ev = fake_events(&to);
        for (int i = from; i < to && *len + 64 < cap; i++)
            *len += (size_t)snprintf(out + *len, cap - *len, "%d %d %d %u %d\n", *blk, ev[i].ch, ev[i].type, ev[i].param, ev[i].value);
    }
}
/* The scenario of the regression control, on a new instance: four destinations (D1 7-bit CC 1, D2 14-bit CC 2 Depth -60
 * Center 40, D3 NRPN 3/7 Depth 80 Center 60, D4 pitch bend), each on its default lane, 50/s, Position 30. TEMPO: a
 * cycle of 2 beats with a Step scan of 4 cycles, 3 s of play, a loop jump back to beat 1, 2 s, a stop of 0.5 s, then
 * play from beat 7.25 for 2 s. FREE: no scan, 1 Hz, Phase 90, a Reset, 3 s, then 0.316 Hz for 2 s. No Reset and no
 * note in TEMPO: 0.4.3 dropped both there. `tweak` (or NULL) is set to tv after the settings. Returns the bytes. */
static const char *golden_tw2; static double golden_tv2;     /* 0.5 stage 3: a second tweak (Random Mode and Seed) */
static int golden_run(const char *tweak, double tv, char *out, size_t cap) {
    AEffect *g = open_plugin();
    TI keep = ti;
    size_t len = 0; int blk = 0;
    out[0] = 0;
    gset(g, "max_rate", 2); gset(g, "morph", 30);
    gset(g, "d2_on", 1); gset(g, "d3_on", 1); gset(g, "d4_on", 1);
    gset(g, "d2_format", 1); gset(g, "d2_depth", -60); gset(g, "d2_center", 40);
    gset(g, "d3_format", 2); gset(g, "d3_nrpn_msb", 3); gset(g, "d3_nrpn_lsb", 7); gset(g, "d3_depth", 80); gset(g, "d3_center", 60);
    gset(g, "d4_format", 3);
    if (tweak) gset(g, tweak, tv);
    if (golden_tw2) gset(g, golden_tw2, golden_tv2);
    gset(g, "sync", 0); gset(g, "rate_band", 0); gset(g, "rate", 450);
    gset(g, "scan_on", 1); gset(g, "scan_mode", 1); gset(g, "scan_cycles", 1); gset(g, "scan_range", 100); gset(g, "scan_shape", 1);
    ti.tempo = 120; ti.flags = kTempoValid | kPpqValid | kPlaying; ti.ppqPos = 0;
    golden_blocks(g, 1034, &blk, out, cap, &len);              /* 3 s */
    ti.ppqPos = 1.0;                                            /* a loop jump */
    golden_blocks(g, 689, &blk, out, cap, &len);
    ti.flags = kTempoValid | kPpqValid;                         /* stop */
    golden_blocks(g, 172, &blk, out, cap, &len);
    ti.ppqPos = 7.25; ti.flags = kTempoValid | kPpqValid | kPlaying;
    golden_blocks(g, 689, &blk, out, cap, &len);
    gset(g, "scan_on", 0); gset(g, "sync", 1); gset(g, "rate", 600); gset(g, "phase", 90);
    usleep(300 * 1000);
    g->setP(g, P("reset"), 1.0f); g->setP(g, P("reset"), 0.0f);
    golden_blocks(g, 1034, &blk, out, cap, &len);
    gset(g, "rate", 450);
    golden_blocks(g, 689, &blk, out, cap, &len);
    g->d(g, effClose, 0, 0, 0, 0);
    ti = keep;
    return (int)len;
}

/* ---- 0.5 stage 1 (the build spec of 2026-12-07, section 1.1): each check on a new instance of its own ----
 * The instance's destinations are decoded from the events: D1 to D4 send on lanes A to D, channels 1 to 4 (the
 * defaults). R1 keeps, for each block, the song position that the plugin saw, the value that each destination sent (or
 * none), and the "+ Dn Mod" outputs read after the block. The expected values come from an independent model of the
 * chain (s1_model): the table read of the core, then Depth and Center, Curve, Min and Max written out again here. */
#define S1B 8192
static struct { int n; double ppq[S1B]; int sent[NDEST][S1B], val[NDEST][S1B]; float mod[NDEST][S1B]; } R1;
static int s1_fmt[NDEST], s1_cc[NDEST];             /* the format (0 7-bit, 1 14-bit, 2 NRPN, 3 bend) and CC of each */
static void s1_begin(void) { R1.n = 0; for (int d = 0; d < NDEST; d++) { s1_fmt[d] = 0; s1_cc[d] = d + 1; } }
static void s1_run(AEffect *g, int nb) {
    for (int b = 0; b < nb && R1.n < S1B; b++) {
        int i = R1.n++, from, to, hi[NDEST] = {0}, lo[NDEST] = {0};
        R1.ppq[i] = (ti.flags & kPpqValid) ? ti.ppqPos : -1.0;
        fake_events(&from);
        g->pr(g, 0, o, 128);
        if (ti.flags & kPlaying) ti.ppqPos += 128 * ti.tempo / 60.0 / 44100.0;
        const ev_t *ev = fake_events(&to);
        for (int d = 0; d < NDEST; d++) R1.sent[d][i] = 0;
        for (int k = from; k < to; k++) {
            int d = ev[k].ch;
            if (d < 0 || d >= NDEST) continue;
            int f = s1_fmt[d], p = (int)ev[k].param;
            if (f == 3 && ev[k].type == 13) { R1.val[d][i] = ev[k].value + 8192; R1.sent[d][i] = 1; }
            else if (f == 0 && p == s1_cc[d]) { R1.val[d][i] = ev[k].value; R1.sent[d][i] = 1; }
            else if (f == 1 && p == s1_cc[d]) hi[d] = ev[k].value;
            else if (f == 1 && p == s1_cc[d] + 32) { R1.val[d][i] = hi[d] << 7 | ev[k].value; R1.sent[d][i] = 1; }
            else if (f == 2 && p == 6) hi[d] = ev[k].value;
            else if (f == 2 && p == 38) { lo[d] = ev[k].value; R1.val[d][i] = hi[d] << 7 | lo[d]; R1.sent[d][i] = 1; }
        }
        for (int d = 0; d < NDEST; d++) R1.mod[d][i] = g->getP(g, PD(d, "mod"));
    }
}
/* the value of a destination for a phase and a Position (table Basic), written out apart from the engine */
static double s1_model(double phase, double pos, double depth, double center, double curve, double mn, double mx, int scale) {
    double v = lfo_scale(lfo_read(lfo_table(0), phase - floor(phase), pos), depth / 100.0, center / 100.0);
    double k = 8.0 * curve / 100.0;
    if (k != 0.0) v = (exp(k * v) - 1.0) / (exp(k) - 1.0);
    double a = mn / 100.0, b = mx / 100.0, l = a < b ? a : b, h = a < b ? b : a;
    return scale ? l + v * (h - l) : v < l ? l : v > h ? h : v;
}
static double s1_fr(double x) { return x - floor(x); }
static void s1_note(AEffect *g) {
    VMidi ev; VEvents es = {1, 0, {&ev}};
    memset(&ev, 0, sizeof ev); ev.type = 1; ev.byteSize = sizeof ev;
    ev.midiData[0] = 0x90; ev.midiData[1] = 60; ev.midiData[2] = 100;
    g->d(g, effProcessEvents, 0, 0, &es, 0);
}
static void s1_reset(AEffect *g) { usleep(450 * 1000);   /* the wrapper's debounce, and RESET_QUIET_S 0.4 s */ g->setP(g, P("reset"), 1.0f); g->setP(g, P("reset"), 0.0f); }
static void s1_play(double ppq) { ti.tempo = 120; ti.ppqPos = ppq; ti.flags = kTempoValid | kPpqValid | kPlaying; }
/* blocks from..to-1 where |mod of d - want(i)| > tol; want from a function of the block */
typedef double (*s1_want_t)(int i, void *arg);
static int s1_miss(int d, int from, int to, s1_want_t want, void *arg, double tol) {
    int bad = 0;
    for (int i = from; i < to && i < R1.n; i++) if (fabs(R1.mod[d][i] - want(i, arg)) > tol) bad++;
    return bad;
}
/* the chain of one destination at the song position minus a start, at a ratio, with Min, Max, mode */
typedef struct { double start, ratio, depth, center, curve, mn, mx; int scale; double end; } s1_t;
static double s1_tempo(int i, void *arg) {
    const s1_t *a = arg;
    double c = (R1.ppq[i] - a->start) * a->ratio;
    if (a->end > 0.0 && (c < 0.0 || c >= a->end - 1.0 / 2048)) c = a->end - 1.0 / 2048;   /* One-shot, Half: the rest */
    return s1_model(c, 0.0, a->depth, a->center, a->curve, a->mn, a->mx, a->scale);
}

#define S1_BEATS (128 * 120.0 / 60.0 / 44100.0)   /* the beats of one block at 120 BPM */
/* a stop as MPC makes it: the host reports song position 0 while stopped (device run S1 of 0.4.4, check 8) */
static void s1_stop_mpc(void) { ti.tempo = 120; ti.ppqPos = 0.0; ti.flags = kTempoValid | kPpqValid; }

#define S1_END 638                         /* 0.5 stage 1's keys are 599 .. 637 */
static void stage1_checks(void) {
    const double TOL = 2e-6;                          /* the Mod output reads back with 6 decimals */
    TI keep = ti;

    /* Min 20 and Max 80 (CLIP) hold every D1 send in 25 .. 102; D2 at x2 plays two of its cycles per LFO cycle */
    { AEffect *g = open_plugin(); s1_begin();
      gset(g, "max_rate", 3); gset(g, "d2_on", 1); gset(g, "d1_min", 20); gset(g, "d1_max", 80); gset(g, "d2_rate", 6);
      s1_play(0.0); s1_run(g, 1378);
      int lo = 999, hi = -1, n = 0;
      for (int i = 0; i < R1.n; i++) if (R1.sent[0][i]) { n++; if (R1.val[0][i] < lo) lo = R1.val[0][i]; if (R1.val[0][i] > hi) hi = R1.val[0][i]; }
      s1_t a1 = {0, 1, 100, 50, 0, 20, 80, 0, 0}, a2 = {0, 2, 100, 50, 0, 0, 100, 0, 0}, a2x1 = a2;
      a2x1.ratio = 1;
      int m1 = s1_miss(0, 0, R1.n, s1_tempo, &a1, TOL), m2 = s1_miss(1, 0, R1.n, s1_tempo, &a2, TOL);
      int c2 = s1_miss(1, 0, R1.n, s1_tempo, &a2x1, TOL);
      int up1 = 0, up2 = 0;
      for (int i = 1; i < R1.n; i++) { up1 += R1.mod[0][i - 1] < 0.5 && R1.mod[0][i] >= 0.5; up2 += R1.mod[1][i - 1] < 0.5 && R1.mod[1][i] >= 0.5; }
      CHECK(n > 100 && lo == 25 && hi == 102 && m1 == 0 && m2 == 0 && abs(up2 - 2 * up1) <= 1 && up1 >= 7,
            "stage 1: D1 Min 20 Max 80: %d sends in %d .. %d (want 25 .. 102), D1 and D2 (x2) off the model in %d and %d of %d "
            "blocks (want 0), %d and %d cycles in 4 s (want D2 twice D1, +-1)", n, lo, hi, m1, m2, R1.n, up1, up2);
      CHECK(c2 > R1.n / 2, "stage 1 fail control: D2 against a model at x1 is off in %d of %d blocks (want most)", c2, R1.n);
      g->d(g, effClose, 0, 0, 0, 0); }

    /* the Min/Max mode: D1 Center 50, Depth 100, Min 20, Max 80; SCALE for 2 s, then CLIP (the control) for 2 s */
    { AEffect *g = open_plugin(); s1_begin();
      gset(g, "max_rate", 3); gset(g, "d1_min", 20); gset(g, "d1_max", 80); gset(g, "d1_mmode", 1);
      s1_play(0.0); s1_run(g, 689);
      int ns = R1.n;
      gset(g, "d1_mmode", 0); s1_run(g, 689);
      s1_t sc = {0, 1, 100, 50, 0, 20, 80, 1, 0}, cl = {0, 1, 100, 50, 0, 20, 80, 0, 0};
      int flat_s = 0, flat_c = 0, lo = 999, hi = -1, step = 0;
      for (int i = 0; i < R1.n; i++) {
          int at = fabs(R1.mod[0][i] - 0.2) < 1e-6 || fabs(R1.mod[0][i] - 0.8) < 1e-6;
          if (i < ns) {
              flat_s += at;
              if (R1.sent[0][i]) {
                  if (R1.val[0][i] < lo) lo = R1.val[0][i];
                  if (R1.val[0][i] > hi) hi = R1.val[0][i];
                  if (abs(R1.val[0][i] - (int)lround(s1_tempo(i, &sc) * 127)) > 1) step++;
              }
          } else flat_c += at;
      }
      int ms = s1_miss(0, 1, ns, s1_tempo, &sc, TOL), mc = s1_miss(0, ns + 1, R1.n, s1_tempo, &cl, TOL);
      int ctl = s1_miss(0, ns + 1, R1.n, s1_tempo, &sc, TOL);   /* the CLIP half, as a build that ignores the mode sends it */
      CHECK(lo <= 26 && hi >= 101 && step == 0 && ms == 0 && flat_s * 100 < ns && mc == 0 && flat_c * 5 > R1.n - ns,
            "stage 1 Min/Max mode: SCALE sends span %d .. %d (want 25 .. 102), %d sends more than one step off Min + v x "
            "(Max - Min) and %d blocks off the model (want 0), %d of %d blocks at Min or Max (want under 1%%); CLIP: %d blocks "
            "off the model (want 0), %d of %d at Min or Max (want over 20%%)", lo, hi, step, ms, flat_s, ns, mc, flat_c, R1.n - ns);
      CHECK(ctl > (R1.n - ns) / 5, "stage 1 fail control: the CLIP half against the SCALE model is off in %d blocks (a build "
            "that ignores d1_mmode fails the SCALE half)", ctl);
      g->d(g, effClose, 0, 0, 0, 0); }

    /* Freeze: D1 alone, then the master, then D2's own pad over the master's release */
    { AEffect *g = open_plugin(); s1_begin();
      gset(g, "max_rate", 3); gset(g, "d2_on", 1); gset(g, "d3_on", 1); gset(g, "d4_on", 1);
      s1_play(0.0); s1_run(g, 345);
      int f0 = R1.n; gset(g, "d1_freeze", 1); s1_run(g, 689);
      int f1 = R1.n; gset(g, "d1_freeze", 0); s1_run(g, 345);
      int m0 = R1.n; gset(g, "freeze", 1); s1_run(g, 689);
      int m1 = R1.n; gset(g, "d2_freeze", 1); s1_run(g, 172);
      int m2 = R1.n; gset(g, "freeze", 0); s1_run(g, 345);
      int m3 = R1.n;
      int d1s = 0, d1c = 1, others = 0, all = 0, allc = 1, d2s = 0, d2c = 1, back = 0;
      for (int i = f0; i < f1; i++) { d1s += R1.sent[0][i]; d1c &= R1.mod[0][i] == R1.mod[0][f0]; others += R1.sent[1][i]; }
      for (int i = m0; i < m2; i++) for (int d = 0; d < NDEST; d++) { all += R1.sent[d][i]; allc &= R1.mod[d][i] == R1.mod[d][m0]; }
      for (int i = m2; i < m3; i++) { d2s += R1.sent[1][i]; d2c &= R1.mod[1][i] == R1.mod[1][m0]; back += R1.sent[0][i] + R1.sent[2][i]; }
      s1_t a = {0, 1, 100, 50, 0, 0, 100, 0, 0};
      double want = s1_tempo(f1, &a);
      int first = R1.sent[0][f1] && R1.val[0][f1] == (int)lround(want * 127) && fabs(R1.mod[0][f1] - want) < TOL;
      CHECK(d1s == 0 && d1c && others > 50 && first, "stage 1 Freeze D1: %d D1 sends in 2 s (want 0), its Mod constant (%d), "
            "D2 sends %d (want many), the first block after the release sends the running cycle's value (%d)", d1s, d1c, others, first);
      CHECK(all == 0 && allc && d2s == 0 && d2c && back > 50, "stage 1 master Freeze: %d sends of all four in 2.5 s (want 0), "
            "the Mods constant (%d); after the master's release D2, held by its own pad, sends %d (want 0) and keeps the "
            "master's value (%d), D1 and D3 send %d (want many)", all, allc, d2s, d2c, back);
      int unfrozen = 0;
      for (int i = f1; i < m0; i++) unfrozen += R1.sent[0][i];
      CHECK(unfrozen > 20, "stage 1 Freeze fail control: the same count over the 1 s after the release finds %d D1 sends (a "
            "build that kept sending while frozen fails the rule)", unfrozen);
      g->d(g, effClose, 0, 0, 0, 0); }

    /* the Mod output rule: "+ Dn Mod" is the value that the format rounds, for each format, with Curve, Min, Max and
     * Quantize 8, then Quantize SEMI (D4 bend, Bend Range 2: 5 values; D1 7-bit is not snapped) */
    { AEffect *g = open_plugin(); s1_begin();
      s1_fmt[1] = 1; s1_fmt[2] = 2; s1_fmt[3] = 3;
      gset(g, "max_rate", 3); gset(g, "d2_on", 1); gset(g, "d3_on", 1); gset(g, "d4_on", 1);
      gset(g, "d2_format", 1); gset(g, "d3_format", 2); gset(g, "d4_format", 3);
      gset(g, "d1_min", 20); gset(g, "d1_max", 80); gset(g, "d1_curve", 5); gset(g, "d2_curve", 1); gset(g, "d3_max", 70);
      gset(g, "d4_rate", 2); gset(g, "quantize", 8);
      s1_play(0.0); s1_run(g, 1034);
      int nq = R1.n;
      gset(g, "quantize", 17); gset(g, "d4_bend", 2); s1_run(g, 1034);
      int bad = 0, n = 0, pre = 0, semi_bad = 0, semi_mod = 0, d1vals[128] = {0}, d1n = 0;
      for (int i = 0; i < R1.n; i++) for (int d = 0; d < NDEST; d++) {
          if (!R1.sent[d][i]) continue;
          double sc = s1_fmt[d] == 0 ? 127.0 : 16383.0;
          n++;
          if (fabs(R1.mod[d][i] * sc - R1.val[d][i]) > 0.51) bad++;
          if (d == 0 && i < nq) {   /* the control: the value before Min and Max (and Quantize) */
              double v = s1_model(R1.ppq[i], 0, 100, 50, 50, 0, 100, 0);
              if (fabs(v * sc - R1.val[d][i]) > 0.51) pre++;
          }
          if (i >= nq && d == 3) { int b = R1.val[3][i] - 8192; semi_bad += b != -8192 && b != -4096 && b != 0 && b != 4095 && b != 8191; }
          if (i >= nq && d == 0 && !d1vals[R1.val[0][i] & 127]++) d1n++;
      }
      for (int i = nq + 1; i < R1.n; i++) { double m = R1.mod[3][i] * 4; semi_mod += fabs(m - lround(m)) > 1e-5; }
      CHECK(n > 400 && bad == 0 && semi_bad == 0 && semi_mod == 0 && d1n > 20, "stage 1 Mod output rule: %d sends of 7-bit, "
            "14-bit, NRPN and bend, %d of them off the rounded Mod value (want 0); SEMI: %d bend sends off -8192 -4096 0 4095 "
            "8191 and %d Mod reads off 0 .25 .5 .75 1 (want 0), D1 (7-bit) keeps %d values (want many: not snapped)",
            n, bad, semi_bad, semi_mod, d1n);
      CHECK(pre > 20, "stage 1 fail control: D1's value before Min and Max is off its sends %d times (a build that takes the "
            "Mod value there fails the rule)", pre);
      g->d(g, effClose, 0, 0, 0, 0); }

    /* Trigger Mode, TEMPO, a cycle of 1 beat. Free: a note changes nothing, a Reset restarts the cycle (TEMPO and FREE).
     * Retrig: a note moves the cycle start. With Log On: the TRIG and JUMP lines. */
    { AEffect *g = open_plugin(); s1_begin();
      unlink("/tmp/swlt.log");
      g->setP(g, P("log"), 1.0f);
      s1_play(0.0); s1_run(g, 345);
      s1_note(g); s1_run(g, 172);
      int r0 = R1.n; s1_reset(g); s1_run(g, 345);
      s1_t a0 = {0, 1, 100, 50, 0, 0, 100, 0, 0}, ar = a0;
      ar.start = R1.ppq[r0];
      int note_free = s1_miss(0, 0, r0, s1_tempo, &a0, TOL), rst = s1_miss(0, r0, R1.n, s1_tempo, &ar, TOL);
      int rst_ctl = s1_miss(0, r0, R1.n, s1_tempo, &a0, TOL);
      gset(g, "retrig", 1);
      int n0 = R1.n; s1_note(g); s1_run(g, 345);
      s1_t an = a0; an.start = R1.ppq[n0];
      int note_rt = s1_miss(0, n0, R1.n, s1_tempo, &an, TOL);
      ti.ppqPos = 1.0; int j0 = R1.n; s1_run(g, 172);   /* a loop jump: the cycle start goes back to 0 */
      int jump = s1_miss(0, j0, R1.n, s1_tempo, &a0, TOL);
      CHECK(note_free == 0 && rst == 0 && rst_ctl > 100 && note_rt == 0 && jump == 0, "stage 1 Trigger Mode TEMPO: Free, a note "
            "changes nothing (%d blocks off, want 0), a Reset at beat %.3f restarts the cycle there (%d off, want 0; the old "
            "cycle %d off); Retrig, a note at beat %.3f moves the cycle start (%d off); a loop jump puts it back to 0 (%d off)",
            note_free, R1.ppq[r0], rst, rst_ctl, R1.ppq[n0], note_rt, jump);
      /* FREE sync, 1 Hz: the Reset re-anchors the phase */
      gset(g, "retrig", 0); gset(g, "sync", 1); gset(g, "rate", 600);
      s1_run(g, 172);
      int f0 = R1.n; s1_reset(g); s1_run(g, 345);
      int fbad = 0;
      for (int i = f0; i < R1.n; i++) if (fabs(R1.mod[0][i] - s1_model((i - f0) * 128.0 / 44100.0, 0, 100, 50, 0, 0, 100, 0)) > TOL) fbad++;
      CHECK(fbad == 0, "stage 1 Trigger Mode Free in FREE sync: a Reset restarts the cycle (%d of %d blocks off, want 0)", fbad, R1.n - f0);
      g->setP(g, P("log"), 0.0f);
      usleep(300 * 1000);
      int trig[5] = {0}, jumps = 0, starts_ok = 0;
      FILE *lf = fopen("/tmp/swlt.log", "r"); char ll[256];
      while (lf && fgets(ll, sizeof ll, lf)) {
          if (!strncmp(ll, "JUMP ", 5) && strstr(ll, " ppq=1.0000 ") && strstr(ll, " play=1")) jumps++;
          if (strncmp(ll, "TRIG ", 5)) continue;
          static const char *const SRC[5] = {"src=param", "src=note", "src=play", "src=jump", "src=locate"};
          for (int k = 0; k < 5; k++) trig[k] += strstr(ll, SRC[k]) != NULL;
          if (strstr(ll, "src=jump") && strstr(ll, " start=0.0000")) starts_ok++;
          if (strstr(ll, "src=note mode=retrig sync=tempo")) { char want[32]; snprintf(want, sizeof want, " start=%.4f", R1.ppq[n0]); starts_ok += strstr(ll, want) != NULL; }
      }
      if (lf) fclose(lf);
      CHECK(trig[0] == 2 && trig[1] == 1 && trig[2] == 1 && trig[3] == 1 && jumps == 1 && starts_ok == 2,
            "stage 1 log: TRIG lines param %d (want 2), note %d (want 1: Free lets no note in), play %d (want 1), jump %d (want "
            "1); JUMP lines to beat 1 while playing %d (want 1); the jump's start 0 and the note's start at its beat (%d of 2)",
            trig[0], trig[1], trig[2], trig[3], jumps, starts_ok);
      g->d(g, effClose, 0, 0, 0, 0); }

    /* Hold: a play start latches the value at cycle start 0, a note the value of that moment, a loop jump the play
     * start's value again */
    { AEffect *g = open_plugin(); s1_begin();
      gset(g, "retrig", 2);
      ti.tempo = 120; ti.ppqPos = 0.3; ti.flags = kTempoValid | kPpqValid; s1_run(g, 10);   /* stopped */
      s1_play(0.3); int p0 = R1.n; s1_run(g, 260);           /* 1.5 beats: the note comes at another phase */
      int n0 = R1.n; s1_note(g); s1_run(g, 345);
      ti.ppqPos = 0.3; int j0 = R1.n; s1_run(g, 172);
      double vp = s1_model(0.3, 0, 100, 50, 0, 0, 100, 0), vn = s1_model(R1.ppq[n0], 0, 100, 50, 0, 0, 100, 0);
      int bp = 0, bn = 0, bj = 0;
      for (int i = p0; i < n0; i++) bp += fabs(R1.mod[0][i] - vp) > TOL;
      for (int i = n0; i < j0; i++) bn += fabs(R1.mod[0][i] - vn) > TOL;
      for (int i = j0; i < R1.n; i++) bj += fabs(R1.mod[0][i] - vp) > TOL;
      CHECK(bp == 0 && bn == 0 && bj == 0 && fabs(vp - vn) > 0.01, "stage 1 Hold: the play start at beat 0.3 latches %.4f (%d "
            "blocks off), a note at beat %.3f latches %.4f (%d off), the loop jump back to 0.3 latches %.4f again (%d off)",
            vp, bp, R1.ppq[n0], vn, bn, vp, bj);
      g->d(g, effClose, 0, 0, 0, 0); }

    /* One-shot and Half, D1 x1, D2 x2, D3 x1/2: before the first note each rests at its own end value; a note plays its
     * own cycle (Half: half of it) and then rests; a play start returns to the rest */
    for (int half = 0; half < 2; half++) {
      AEffect *g = open_plugin(); s1_begin();
      double end = half ? 0.5 : 1.0;
      gset(g, "retrig", half ? 4 : 3); gset(g, "d2_on", 1); gset(g, "d3_on", 1); gset(g, "d2_rate", 6); gset(g, "d3_rate", 2);
      s1_play(0.0); s1_run(g, 345);
      int n0 = R1.n; s1_note(g); s1_run(g, 1034);
      ti.flags = kTempoValid | kPpqValid; s1_run(g, 20);
      s1_play(3.0); int p0 = R1.n; s1_run(g, 172);
      static const double RAT[3] = {1, 2, 0.5};
      int rest = 0, shot = 0, back = 0, ends[3] = {0};
      for (int d = 0; d < 3; d++) {
          s1_t r = {1e9, RAT[d], 100, 50, 0, 0, 100, 0, end}, s = {R1.ppq[n0], RAT[d], 100, 50, 0, 0, 100, 0, end};
          rest += s1_miss(d, 0, n0, s1_tempo, &r, TOL);
          shot += s1_miss(d, n0, p0 - 20, s1_tempo, &s, TOL);
          back += s1_miss(d, p0, R1.n, s1_tempo, &r, TOL);
          /* the block where the shot ended: the first from which the Mod stays at the rest value */
          double rv = s1_tempo(0, &r);
          int k = p0 - 21;
          while (k > n0 && fabs(R1.mod[d][k] - rv) < TOL) k--;
          ends[d] = k + 1 - n0;
      }
      /* at 120 BPM a beat is 172.27 blocks: x1 ends after one cycle, x2 after half of it, x1/2 after two (Half: halves) */
      int at_ok = abs(ends[0] - (int)(172.27 * end)) <= 2 && abs(ends[1] - (int)(172.27 * end / 2)) <= 2
                  && abs(ends[2] - (int)(172.27 * end * 2)) <= 2;
      CHECK(rest == 0 && shot == 0 && back == 0 && at_ok, "stage 1 %s: before the note D1, D2 (x2) and D3 (x1/2) rest at their "
            "end value (%d blocks off), the shot follows each own cycle and rests (%d off), a play start rests again (%d off); "
            "the shots end after %d, %d and %d blocks (want about %.0f, %.0f, %.0f)", half ? "Half" : "One-shot", rest, shot,
            back, ends[0], ends[1], ends[2], 172.27 * end, 172.27 * end / 2, 172.27 * end * 2);
      g->d(g, effClose, 0, 0, 0, 0);
    }

    /* Scan On Trigger, FREE 1 Hz, a Step scan of 4 cycles (Wrap): after a Reset at 2.5 s, Restart reads Position 0 and
     * Run On the step of the clock that the Reset does not move (cycle 2: Position 2/3) */
    for (int run = 0; run < 2; run++) {
      AEffect *g = open_plugin(); s1_begin();
      gset(g, "sync", 1); gset(g, "rate", 600); gset(g, "scan_on", 1); gset(g, "scan_mode", 1); gset(g, "scan_cycles", 1);
      gset(g, "scan_range", 100); gset(g, "scan_shape", 1); gset(g, "scan_trig", run);
      ti.flags = kTempoValid; s1_run(g, 861);                         /* 2.5 s */
      int r0 = R1.n; s1_reset(g); s1_run(g, 100);
      int b0 = 0, b2 = 0;
      for (int i = r0; i < R1.n; i++) {
          double ph = (i - r0) * 128.0 / 44100.0;
          b0 += fabs(R1.mod[0][i] - s1_model(ph, 0.0, 100, 50, 0, 0, 100, 0)) > TOL;
          b2 += fabs(R1.mod[0][i] - s1_model(ph, 2.0 / 3.0, 100, 50, 0, 0, 100, 0)) > TOL;
      }
      if (!run) CHECK(b0 == 0 && b2 > 50, "stage 1 Scan On Trigger Restart: after the Reset the scan reads Position 0 (%d of %d "
                      "blocks off, want 0; against Position 2/3: %d off)", b0, R1.n - r0, b2);
      else CHECK(b2 == 0 && b0 > 50, "stage 1 Scan On Trigger Run On: after the Reset the scan reads Position 2/3, cycle 2 of "
                 "the clock that the Reset does not move (%d of %d blocks off, want 0; against Position 0: %d off)", b2, R1.n - r0, b0);
      g->d(g, effClose, 0, 0, 0, 0);
    }

    /* the state chunk: all 39 new keys round-trip; a chunk of 0.4.3 (without them) loads with their defaults */
    { static const char *const NK[] = {"min", "max", "curve", "phase", "pos", "rate", "freeze", "bend", "mmode"};
      static const double NV[] = {12, 77, 5, 45, -30, 7, 1, 7, 1};
      AEffect *g = open_plugin(), *g2 = open_plugin();
      char k[32], ch[8192], c43[8192] = "";
      for (int d = 0; d < NDEST; d++) for (int j = 0; j < 9; j++) { snprintf(k, sizeof k, "d%d_%s", d + 1, NK[j]); gset(g, k, NV[j]); }
      gset(g, "freeze", 1); gset(g, "scan_trig", 1); gset(g, "quantize", 9); gset(g, "retrig", 3);
      g->pr(g, 0, o, 128);
      int len = get_chunk(g, ch, sizeof ch);
      g2->d(g2, effSetChunk, 0, len, ch, 0);
      int same = 0, in = 0;
      for (int i = 599; i < S1_END; i++) {
          same += g2->getP(g2, i) == g->getP(g, i) && g->getP(g, i) != PARAMS[i].def;
          char t[40]; snprintf(t, sizeof t, ";%s=", PARAMS[i].key); in += strstr(ch, t) != NULL;
      }
      same += g2->getP(g2, P("retrig")) == g->getP(g, P("retrig"));
      /* the same chunk less the 39 keys of 0.5: what 0.4.3 saved */
      char tmp[8192]; snprintf(tmp, sizeof tmp, "%s", ch);
      for (char *t = strtok(tmp, ";"); t; t = strtok(NULL, ";")) {
          char key[40]; snprintf(key, sizeof key, "%s", t); char *q = strchr(key, '='); if (q) *q = 0;
          int isnew = 0; for (int i = 599; i < NP; i++) isnew |= !strcmp(key, PARAMS[i].key);
          if (!isnew) { if (*c43) strcat(c43, ";"); strcat(c43, t); }
      }
      g2->d(g2, effSetChunk, 0, (int)strlen(c43) + 1, c43, 0);
      int dflt = 0;
      for (int i = 599; i < S1_END; i++) dflt += fabsf(g2->getP(g2, i) - PARAMS[i].def) < 1e-6f;
      CHECK(NP == 727 && same == 40 && in == 39 && dflt == 39 && len < 4096, "stage 1 state chunk: %d of the 39 new keys in it, %d of "
            "39 and Trigger Mode round-trip (want 40), a 0.4.3 chunk loads with %d of 39 at their default (want 39); %d bytes "
            "(want under 4096)", in, same, dflt, len);
      g->d(g, effClose, 0, 0, 0, 0); g2->d(g2, effClose, 0, 0, 0, 0); }

    /* the log for tools/analyze_swlt.py --model (build.sh runs it on /tmp/sim_model.log, the second observer of the
     * chain): TEMPO, a cycle of 1 beat, D1 7-bit and D2 14-bit, each with Rate x2, Phase 30 + own 90, Position 30 + own
     * 40, Curve +50, Min 20, Max 80 (D1 SCALE, D2 CLIP). Retrig: a note; a loop jump; a stop; a locate; play again;
     * then (0.4.5) a stop as MPC makes it (ppq 0), a Reset at the stop, and the resume where play stopped. */
    { AEffect *g = open_plugin(); s1_begin();
      unlink("/tmp/swlt.log");
      g->setP(g, P("log"), 1.0f);
      gset(g, "max_rate", 3); gset(g, "phase", 30); gset(g, "morph", 30); gset(g, "retrig", 1);
      gset(g, "d2_on", 1); gset(g, "d2_format", 1);
      for (int d = 1; d <= 2; d++) {
          char k[16];
          snprintf(k, sizeof k, "d%d_rate", d); gset(g, k, 6);
          snprintf(k, sizeof k, "d%d_phase", d); gset(g, k, 90);
          snprintf(k, sizeof k, "d%d_pos", d); gset(g, k, 40);
          snprintf(k, sizeof k, "d%d_curve", d); gset(g, k, 5);
          snprintf(k, sizeof k, "d%d_min", d); gset(g, k, 20);
          snprintf(k, sizeof k, "d%d_max", d); gset(g, k, 80);
      }
      gset(g, "d1_mmode", 1);
      usleep(300 * 1000);                               /* the writer opens the log; it drains its ring each 50 ms */
#define S1_SLOW(n) for (int k_ = 0; k_ < (n); k_ += 20) { s1_run(g, 20); usleep(20 * 1000); }
      s1_play(0.0); S1_SLOW(300);
      s1_note(g); S1_SLOW(300);
      ti.ppqPos = 1.0; S1_SLOW(200);
      ti.flags = kTempoValid | kPpqValid; S1_SLOW(60);
      ti.ppqPos = 6.5; S1_SLOW(20);
      s1_play(6.5); S1_SLOW(300);
      { double st = ti.ppqPos;                          /* where play stops */
        s1_stop_mpc(); S1_SLOW(60);
        s1_reset(g); S1_SLOW(40);
        s1_play(st); S1_SLOW(200); }
#undef S1_SLOW
      usleep(300 * 1000);
      g->setP(g, P("log"), 0.0f);
      g->d(g, effClose, 0, 0, 0, 0);
      FILE *in = fopen("/tmp/swlt.log", "r"), *out = fopen("/tmp/sim_model.log", "w");
      char ll[512]; int sends = 0, trig = 0, jump = 0;
      while (in && out && fgets(ll, sizeof ll, in)) {
          fputs(ll, out);
          sends += !strncmp(ll, "SEND ", 5) && strstr(ll, " dph=") && strstr(ll, " pos=");
          trig += !strncmp(ll, "TRIG ", 5); jump += !strncmp(ll, "JUMP ", 5);
      }
      if (in) fclose(in);
      if (out) fclose(out);
      CHECK(sends > 300 && trig == 7 && jump == 2, "stage 1 model log: %d SEND lines with dph= and pos= (want over 300), %d "
            "TRIG lines (want 7: play, note, jump, locate, play, the Reset at the MPC stop, play), "
            "%d JUMP lines (want 2: the loop jump and the locate); in /tmp/sim_model.log", sends, trig, jump); }
    ti = keep;
}

/* ---- 0.4.5: the LFO stands still at a stop (TEMPO) ----
 * MPC reports song position 0 for every block while stopped and the true position at the resume (device run
 * S1 of 0.4.4, check 8). The host here does the same. The design rule: in TEMPO the LFO stands still at a stop and a
 * One-shot waits; a trigger at a stop sets the cycle start to the standing position (where play stopped); a play
 * start puts the cycle start back to 0. */
/* ---- 0.5 stage 2: the views of the Dest pages (the build spec, section 1.2) ----
 * The header keys LEVEL, WAVE and OUT set dN_view. The engine derives dN_outfmt (0 unless view OUT, then the format + 1)
 * and dN_curvepic (0 unless view LEVEL, then the curve + 1) for the when= panels with two conditions, and reports each
 * change to the host. The Bend Range step keys move dN_bend by one and stop at 1 and 24. */
static int s2_opt(AEffect *g, const char *key) { int p = P(key); return (int)lround(g->getP(g, p) * (PARAMS[p].nopts - 1)); }
static int s2_of(int view, int fmt) { return view == 2 ? fmt + 1 : 0; }
static int s2_cp(int view, int curve) { return view == 0 ? curve + 1 : 0; }
static void s2_keys(int d, char k[5][24]) {
    static const char *const N[5] = {"view", "format", "curve", "outfmt", "curvepic"};
    for (int j = 0; j < 5; j++) snprintf(k[j], 24, "d%d_%s", d + 1, N[j]);
}
static int s2_bend(AEffect *g, int d) { int p = PD(d, "bend"); return (int)lround(pmin(p) + g->getP(g, p) * (pmax(p) - pmin(p))); }
static void s2_press(AEffect *g, int p) { g->setP(g, p, 1.0f); g->setP(g, p, 0.0f); }

static void stage2_checks(void) {
    /* after a set of each input: each destination, view (3), format (4) and curve (7). The input that is set last turns
     * with the combination, so each of the three is the last set in a third of them. Fail control: the same reads against
     * an engine that ignores the view in the derive step (Out Format = format + 1, Curve Picture = curve + 1). */
    { AEffect *g = open_plugin();
      int n = 0, bad = 0, ctl = 0;
      char k[5][24];
      for (int d = 0; d < NDEST; d++) {
          s2_keys(d, k);
          for (int v = 0; v < 3; v++) for (int f = 0; f < 4; f++) for (int c = 0; c < 7; c++, n++) {
              const double val[3] = {v, f, c};
              for (int j = 1; j <= 3; j++) gset(g, k[(n + j) % 3], val[(n + j) % 3]);   /* input n % 3 is set last */
              int of = s2_opt(g, k[3]), cp = s2_opt(g, k[4]);
              bad += of != s2_of(v, f) || cp != s2_cp(v, c) || s2_opt(g, k[0]) != v;
              ctl += of != f + 1 || cp != c + 1;
          }
      }
      CHECK(n == 336 && bad == 0, "stage 2 derive: %d of %d combinations of destination, view, format and curve give another "
            "Out Format or Curve Picture than the rule (want 0 of 336), with each input the last set in a third", bad, n);
      CHECK(ctl == n, "stage 2 derive fail control: an engine that ignores the view would be off in %d of %d (want all)", ctl, n);
      g->d(g, effClose, 0, 0, 0, 0); }

    /* after a state chunk load: the chunk holds each view (O27 (a)) and no derived key; the loading instance derives them.
     * 84 chunks, each with another combination on each destination, so each destination meets all 84. A chunk of 0.4.5
     * (no view) loads with view Level. Fail control: the loading instance starts in another view (OUT, NRPN, Curve +100),
     * so a load that keeps the old derived keys fails. */
    { AEffect *g = open_plugin(), *g2 = open_plugin();
      int bad = 0, stale = 0, inview = 0, inderived = 0, old_bad = 0;
      char ch[8192], k[5][24];
      for (int i = 0; i < 84; i++) {
          for (int d = 0; d < NDEST; d++) {
              s2_keys(d, k);
              gset(g, k[0], (i + d) % 3); gset(g, k[1], (i + d) % 4); gset(g, k[2], (i + d) % 7);
              gset(g2, k[1], 2); gset(g2, k[2], 6); gset(g2, k[0], 2);        /* the loader: view OUT, NRPN, Curve +100 */
          }
          int len = get_chunk(g, ch, sizeof ch);
          g2->d(g2, effSetChunk, 0, len, ch, 0);
          inview += strstr(ch, ";d1_view=") && strstr(ch, ";d4_view=");
          inderived += strstr(ch, "outfmt") || strstr(ch, "curvepic");
          for (int d = 0; d < NDEST; d++) {
              int v = (i + d) % 3, f = (i + d) % 4, c = (i + d) % 7;
              s2_keys(d, k);
              int of = s2_opt(g2, k[3]), cp = s2_opt(g2, k[4]);
              bad += s2_opt(g2, k[0]) != v || of != s2_of(v, f) || cp != s2_cp(v, c);
              stale += of != s2_of(2, 2) || cp != s2_cp(2, 6);                 /* what the loader showed before */
          }
          if (i == 83) {                       /* the same chunk without the views: what 0.4.5 saved */
              char old[8192] = "", tmp[8192];
              snprintf(tmp, sizeof tmp, "%s", ch);
              for (char *t = strtok(tmp, ";"); t; t = strtok(NULL, ";"))
                  if (!(t[0] == 'd' && !strncmp(t + 2, "_view=", 6))) { if (*old) strcat(old, ";"); strcat(old, t); }
              for (int d = 0; d < NDEST; d++) { s2_keys(d, k); gset(g2, k[0], 2); }
              g2->d(g2, effSetChunk, 0, (int)strlen(old) + 1, old, 0);
              for (int d = 0; d < NDEST; d++) {
                  s2_keys(d, k);
                  old_bad += s2_opt(g2, k[0]) != 0 || s2_opt(g2, k[3]) != 0 || s2_opt(g2, k[4]) != (i + d) % 7 + 1;
              }
          }
      }
      CHECK(bad == 0 && inview == 84 && inderived == 0 && old_bad == 0, "stage 2 state chunk: %d of 336 loads give another "
            "view, Out Format or Curve Picture (want 0); the view of D1 and D4 in %d of 84 chunks (want 84), a derived key in %d "
            "(want 0); a chunk of 0.4.5 (no view) loads with view Level and its derived keys: %d of 4 off (want 0)",
            bad, inview, inderived, old_bad);
      CHECK(stale > 200, "stage 2 state chunk fail control: a load that kept the loader's derived keys would be off in %d of 336 "
            "(want over 200)", stale);
      g->d(g, effClose, 0, 0, 0, 0); g2->d(g2, effClose, 0, 0, 0, 0); }

    /* the host hears it: a change of a derived key goes out as audioMasterAutomate with the engine's value (the kit's
     * mpc_engine_changed path), so MPC switches the when= panels without a tap. A set that changes nothing sends no
     * report. Then a chunk load that changes the view reports too. */
    { AEffect *g = open_plugin();
      int po = P("d2_outfmt"), pc = P("d2_curvepic"), p1 = P("d1_outfmt"), p1c = P("d1_curvepic");
      for (int b = 0; b < 400; b++) g->pr(g, 0, o, 128);   /* past the report's quiet time from the start */
      atomic_store(&cnt_fx, g);
      for (int i = 0; i < 1024; i++) atomic_store(&auto_cnt[i], 0);
      gset(g, "d2_format", 2); gset(g, "d2_view", 2);         /* OUT with NRPN: Out Format 3, Curve Picture Hidden */
      for (int b = 0; b < 100; b++) g->pr(g, 0, o, 128);
      int r1o = atomic_load(&auto_cnt[po]), r1c = atomic_load(&auto_cnt[pc]), r1x = atomic_load(&auto_cnt[p1]) + atomic_load(&auto_cnt[p1c]);
      float v1o = atomic_load(&auto_last[po]), v1c = atomic_load(&auto_last[pc]);
      for (int i = 0; i < 1024; i++) atomic_store(&auto_cnt[i], 0);
      gset(g, "d2_view", 2); gset(g, "d2_format", 2);         /* the same again: nothing changes */
      for (int b = 0; b < 100; b++) g->pr(g, 0, o, 128);
      int r2 = atomic_load(&auto_cnt[po]) + atomic_load(&auto_cnt[pc]);
      char ch[8192];
      AEffect *h = open_plugin();
      gset(h, "d2_curve", 1);                                   /* a chunk with D2 in view Level, Curve -50 */
      int len = get_chunk(h, ch, sizeof ch);
      for (int i = 0; i < 1024; i++) atomic_store(&auto_cnt[i], 0);
      g->d(g, effSetChunk, 0, len, ch, 0);
      for (int b = 0; b < 100; b++) g->pr(g, 0, o, 128);
      int r3o = atomic_load(&auto_cnt[po]), r3c = atomic_load(&auto_cnt[pc]);
      float v3o = atomic_load(&auto_last[po]), v3c = atomic_load(&auto_last[pc]);
      atomic_store(&cnt_fx, NULL);
      /* 0.5.7: Out Format has 7 options and Curve Picture 12 (the QUANT view's states after the old ones) */
      const float wo = 3.0f / (PARAMS[po].nopts - 1), wc = 2.0f / (PARAMS[pc].nopts - 1);
      CHECK(r1o == 1 && r1c == 1 && fabsf(v1o - wo) < 1e-6f && v1c == 0.0f && r1x == 0 && r3o == 1 && r3c == 1
            && v3o == 0.0f && fabsf(v3c - wc) < 1e-6f,
            "stage 2 reports: D2 to OUT with NRPN reports Out Format %d time(s) at %.3f and Curve Picture %d at %.3f (want 1 at "
            "%.3f, 1 at 0); D1's derived keys %d (want 0); a chunk with D2 in Level and Curve -50 reports %d at %.3f and %d at "
            "%.3f (want 1 at 0, 1 at %.3f)", r1o, v1o, r1c, v1c, wo, r1x, r3o, v3o, r3c, v3c, wc);
      CHECK(r2 == 0 && r1o + r1c > 0, "stage 2 reports fail control: the same set again reports %d time(s) (want 0), against %d "
            "for the change", r2, r1o + r1c);
      g->d(g, effClose, 0, 0, 0, 0); h->d(h, effClose, 0, 0, 0, 0); }

    /* the Bend Range step keys: one press moves dN_bend by one, and the value stops at 1 and 24. The wrapper takes one press
     * of a key in 250 ms (debounce), so a second press of the same key waits 300 ms. Control: the first presses must move
     * the value (10 to 11 and back), so a key that does nothing fails; a model without the stops (25, 0) is off. */
    { AEffect *g = open_plugin();
      int got[NDEST][4], bad = 0, nostop = 0;
      for (int d = 0; d < NDEST; d++) {
          gset(g, PARAMS[PD(d, "bend")].key, 10);
          s2_press(g, PD(d, "bend_next")); got[d][0] = s2_bend(g, d);
          s2_press(g, PD(d, "bend_prev")); got[d][1] = s2_bend(g, d);
      }
      usleep(300 * 1000);
      for (int d = 0; d < NDEST; d++) {
          gset(g, PARAMS[PD(d, "bend")].key, 24); s2_press(g, PD(d, "bend_next")); got[d][2] = s2_bend(g, d);
          gset(g, PARAMS[PD(d, "bend")].key, 1); s2_press(g, PD(d, "bend_prev")); got[d][3] = s2_bend(g, d);
      }
      for (int d = 0; d < NDEST; d++) {
          bad += got[d][0] != 11 || got[d][1] != 10 || got[d][2] != 24 || got[d][3] != 1;
          nostop += got[d][2] != 25 || got[d][3] != 0;
      }
      CHECK(bad == 0, "stage 2 Bend Range keys: + from 10 gives %d, - gives %d, + at 24 gives %d, - at 1 gives %d (D1; want 11, "
            "10, 24, 1); %d of 4 destinations off (want 0)", got[0][0], got[0][1], got[0][2], got[0][3], bad);
      CHECK(nostop == NDEST, "stage 2 Bend Range fail control: a key without the stops (25 and 0) would be off on %d of 4", nostop);
      g->d(g, effClose, 0, 0, 0, 0); }
}

/* ---- 0.4.7: the Scan controls while Scan is off (the owner, S2.2 item 10) ----
 * Mode, Cycles, Range and Shape (and Scan Seed since 0.5.2) take no set from the host while Scan is off (a tap, a Q-Link, automation): the engine
 * keeps the old value, the host reads it back, and the engine reports it (audioMasterAutomate) after the quiet time.
 * A state chunk still sets them. Fail controls: the same sets with Scan on take; Range and Seed send no report, and
 * Mode, Cycles and Shape (0.5.3) are reported once with the new value, not the old one. */
enum { NSCAN = 5 };
static const char *const SCAN_KEYS[NSCAN] = {"scan_mode", "scan_cycles", "scan_range", "scan_shape", "scan_seed"};
/* ---- 0.5 stage 3 (the build spec, sections 2.2 and 3.2): the LFO tab's controls, through the host interface ---- */
static int s3_num(AEffect *g, const char *key) { int p = P(key); return (int)lround(pmin(p) + g->getP(g, p) * (pmax(p) - pmin(p))); }
/* a new instance: D1 only, on lane A, FREE at 1 Hz (rate 600), Max Rate 100/s, playing; `blocks` blocks into R1 */
static AEffect *s3_open(void) {
    AEffect *g = open_plugin();
    s1_begin();
    gset(g, "max_rate", 3); gset(g, "sync", 1); gset(g, "rate_band", 0); gset(g, "rate", 600);
    s1_play(0.0);
    return g;
}
/* the distinct D1 Mod values of blocks from .. R1.n-1 (to 1e-4), at most 64, sorted */
static int s3_levels(int from, double *lv) {
    int n = 0;
    for (int i = from; i < R1.n; i++) {
        double v = R1.mod[0][i]; int k = 0;
        while (k < n && fabs(lv[k] - v) > 1e-4) k++;
        if (k == n && n < 64) lv[n++] = v;
    }
    for (int a = 1; a < n; a++) for (int b = a; b > 0 && lv[b] < lv[b - 1]; b--) { double t = lv[b]; lv[b] = lv[b - 1]; lv[b - 1] = t; }
    return n;
}
static int s3_is(const double *lv, int n, const double *want, int nw) {
    if (n != nw) return 0;
    for (int k = 0; k < n; k++) if (fabs(lv[k] - want[k]) > 2e-3) return 0;
    return 1;
}
static void s3_fmt(char *out, size_t cap, const double *lv, int n) {
    size_t l = 0; out[0] = 0;
    for (int k = 0; k < n && k < 8 && l + 12 < cap; k++) l += (size_t)snprintf(out + l, cap - l, "%s%.3f", k ? " " : "", lv[k]);
    if (n > 8) snprintf(out + l, cap - l, " ..");
}

static void stage3_checks(void) {
    TI keep = ti;
    /* Smooth: the D1 value moves toward the chain's value by at most a = 1 - exp(-dt / tau) of the distance a block (the
     * Mod output is read after each block), tau = Smooth/100 x 1/8 of the cycle (1 s: 0.125 s at Smooth 100), and the
     * distance is at most 1. Steps 4 on the sine makes jumps of 0.5. Fail control: Smooth 0 breaks the bound. */
    { double worst[2] = {0, 0}; int over[2] = {0, 0};
      for (int run = 0; run < 2; run++) {
          AEffect *g = s3_open();
          gset(g, "steps", 4); gset(g, "smooth", run ? 0 : 100);
          s1_run(g, 1400);
          const double a = 1.0 - exp(-(128.0 / 44100.0) / 0.125);   /* the most a block moves (distance at most 1) */
          for (int i = 101; i < R1.n; i++) {
              double dv = fabs(R1.mod[0][i] - R1.mod[0][i - 1]), bound = a + 2e-6;
              if (dv / bound > worst[run]) worst[run] = dv / bound;
              over[run] += dv > bound;
          }
          g->d(g, effClose, 0, 0, 0, 0);
      }
      CHECK(over[0] == 0 && worst[0] > 0.3, "Smooth 100, Steps 4, 1 Hz: %d changes of D1 over the slew bound (want 0), the "
            "largest at %.2f of the bound (want 0.3 .. 1)", over[0], worst[0]);
      CHECK(over[1] > 0 && worst[1] > 2, "Smooth fail control: Smooth 0 breaks the slew bound %d times, at most %.1f times "
            "it (want some, over 2)", over[1], worst[1]); }

    /* Quantize Span through the engine: D1 Min 20, Max 80 (Clip), Quantize 4, the sine for 2 s. MIN-MAX: 0.2 0.4 0.6 0.8;
     * FULL: the levels 0, 1/3, 2/3, 1 inside Min .. Max: 1/3 and 2/3 (the record: no level inside, the nearest, clamped).
     * SEMI (D1 pitch bend, Bend range 2) is the same with either span. Fail control: Quantize Off gives many values. */
    { double lv[4][64]; int nl[4]; char t[4][96];
      static const struct { int q, span, fmt; } C[4] = {{4, 0, 0}, {4, 1, 0}, {1, 0, 0}, {17, 0, 3}};
      for (int c = 0; c < 4; c++) {
          AEffect *g = s3_open();
          gset(g, "d1_min", 20); gset(g, "d1_max", 80); gset(g, "d1_format", C[c].fmt);
          gset(g, "quantize", C[c].q); gset(g, "qspan", C[c].span);
          s1_run(g, 700);
          nl[c] = s3_levels(50, lv[c]); s3_fmt(t[c], sizeof t[c], lv[c], nl[c]);
          g->d(g, effClose, 0, 0, 0, 0);
      }
      static const double MM[4] = {0.2, 0.4, 0.6, 0.8}, FU[2] = {1 / 3.0, 2 / 3.0};
      CHECK(s3_is(lv[0], nl[0], MM, 4) && s3_is(lv[1], nl[1], FU, 2), "Quantize Span, D1 Min 20 Max 80 Quantize 4: MIN-MAX "
            "gives %s (want 0.200 0.400 0.600 0.800), FULL gives %s (want 0.333 0.667)", t[0], t[1]);
      CHECK(nl[2] > 20, "Quantize Span fail control: Quantize Off gives %d values (want over 20)", nl[2]);
      /* SEMI with each span: the same list of values */
      int diff = 0, n = 0;
      for (int span = 0; span < 2; span++) {
          AEffect *g = s3_open();
          gset(g, "d1_min", 20); gset(g, "d1_max", 80); gset(g, "d1_format", 3); gset(g, "quantize", 17); gset(g, "qspan", span);
          s1_run(g, 700);
          static float first[S1B];
          for (int i = 0; i < R1.n; i++) { if (!span) first[i] = R1.mod[0][i]; else { diff += first[i] != R1.mod[0][i]; n++; } }
          g->d(g, effClose, 0, 0, 0, 0);
      }
      CHECK(n == 700 && diff == 0 && nl[3] >= 3 && nl[3] < 20, "Quantize SEMI on a pitch bend: %d values (want 3 .. 19: semitones "
            "of Bend 2 inside Min .. Max), and %d of %d blocks differ between MIN-MAX and FULL (want 0)", nl[3], diff, n); }

    /* The rows of direct keys (variant C): a set of Steps or Quantize moves its row, a key of the row sets the value, the
     * off-row key (Other) is lit for a value off the row and a set of it changes nothing; the - and + keys step the value.
     * Fail control: a model with no copy (the row stays where the host set it) misses some of the same reads. */
    { AEffect *g = open_plugin();
      int bad = 0, nocopy = 0, n = 0;
#define S3_ROW(set_key, set_v, read_key, want, row_key_before) do { gset(g, set_key, set_v); n++; \
        int got_ = strcmp(read_key, "steps") && strcmp(read_key, "quantize") ? s2_opt(g, read_key) : s3_num(g, read_key); \
        if (got_ != (want)) { bad++; printf("     %s set to %g: %s reads %d (want %d)\n", set_key, (double)(set_v), read_key, got_, want); } \
        nocopy += (row_key_before) != (want); } while (0)
      /* steps_keys: Off 2 3 4 6 8 12 16 24 32 Other (0 .. 10); quant_keys: Off 2 3 4 8 12 16 SEMI Other (0 .. 8) */
      /* the last argument: what the no-copy model reads (a key row stays at its default 0, a value at the host's last set) */
      S3_ROW("steps", 8, "steps_keys", 5, 0);
      S3_ROW("steps", 5, "steps_keys", 10, 0);
      S3_ROW("steps_keys", 3, "steps", 4, 5);
      S3_ROW("steps_keys", 10, "steps", 4, 5);          /* Other: no change */
      S3_ROW("steps_keys", 0, "steps", 1, 5);
      S3_ROW("quantize", 8, "quant_keys", 4, 0);
      S3_ROW("quantize", 5, "quant_keys", 8, 0);
      S3_ROW("quant_keys", 7, "quantize", 17, 5);
      S3_ROW("quant_keys", 8, "quantize", 17, 5);       /* Other: no change */
      S3_ROW("quant_keys", 0, "quantize", 1, 5);
#undef S3_ROW
      /* the steppers: Steps 4 + gives 5 (Other), - twice gives 3 ("3"); Quantize 16 + stays 16, SEMI - gives 16 */
/* a press, then a block (the kit's hold); 300 ms first: a momentary key ignores a second press within 250 ms (the kit's
 * debounce_ms, one tap reaches the plugin as two presses on the Live III) */
#define S3_PRESS(k) do { usleep(300 * 1000); s2_press(g, P(k)); g->pr(g, 0, o, 128); } while (0)
      gset(g, "steps", 4); S3_PRESS("steps_next"); int s5 = s3_num(g, "steps"), k5 = s2_opt(g, "steps_keys");
      S3_PRESS("steps_prev"); S3_PRESS("steps_prev"); int s3 = s3_num(g, "steps"), k3 = s2_opt(g, "steps_keys");
      gset(g, "quantize", 16); S3_PRESS("quantize_next"); int q16 = s3_num(g, "quantize"), qk = s2_opt(g, "quant_keys");
      gset(g, "rnd_mode", 1);                           /* 0.5.1: Seed and Steps take a set only while Mode is not Off */
      gset(g, "rnd_seed", 99); S3_PRESS("rnd_seed_next"); int sd = s3_num(g, "rnd_seed");
      gset(g, "rnd_steps", 1); S3_PRESS("rnd_steps_prev"); int rs = s3_num(g, "rnd_steps");
      S3_PRESS("rnd_steps_next"); int rs2 = s3_num(g, "rnd_steps");
#undef S3_PRESS
      CHECK(n == 10 && bad == 0 && s5 == 5 && k5 == 10 && s3 == 3 && k3 == 2 && q16 == 17 && qk == 7 && sd == 99 && rs == 1 && rs2 == 2,
            "Steps and Quantize rows: %d of %d copies wrong (want 0); Steps 4 + gives %d, key %d (want 5, Other 10), - - gives "
            "%d, key %d (want 3, key 2); Quantize 16 + gives %d, key %d (want 17 SEMI, key 7: the kit's step_of on a number "
            "goes to its max); Seed 99 + %d (want 99); Random Steps 1 - %d, + %d (want 1, 2)", bad, n, s5, k5, s3, k3, q16,
            qk, sd, rs, rs2);
      CHECK(nocopy == n, "rows fail control: an engine with no copy between value and row misses %d of %d (want all)",
            nocopy, n);
      g->d(g, effClose, 0, 0, 0, 0); }
    ti = keep;
}

static void scan_lock_checks(void) {
    AEffect *g = open_plugin();
    const double to[NSCAN] = {1, 4, 30, 1, 37}, back[NSCAN] = {0, 2, 100, 0, 0};   /* new values, and the defaults */
    float was[NSCAN], now[NSCAN], rep_v[NSCAN];
    int rep[NSCAN], ign = 0, repd = 0, took = 0, quiet = 0, nudge_ign = 0;
    for (int b = 0; b < 400; b++) g->pr(g, 0, o, 128);    /* past the report's quiet time from the start */
    atomic_store(&cnt_fx, g);
    for (int i = 0; i < 1024; i++) atomic_store(&auto_cnt[i], 0);
    for (int k = 0; k < NSCAN; k++) { was[k] = g->getP(g, P(SCAN_KEYS[k])); gset(g, SCAN_KEYS[k], to[k]); now[k] = g->getP(g, P(SCAN_KEYS[k])); }
    for (int k = 0; k < NSCAN; k++) {                          /* a Q-Link event: the value read back + 1/128 */
        int p = P(SCAN_KEYS[k]);
        g->setP(g, p, g->getP(g, p) + 1.0f / 128); nudge_ign += g->getP(g, p) == was[k];
    }
    for (int b = 0; b < 100; b++) g->pr(g, 0, o, 128);    /* 290 ms: past the quiet time of 150 ms */
    for (int k = 0; k < NSCAN; k++) {
        int p = P(SCAN_KEYS[k]);
        rep[k] = atomic_load(&auto_cnt[p]); rep_v[k] = atomic_load(&auto_last[p]);
        ign += now[k] == was[k] && now[k] != (float)((to[k] - pmin(p)) / (pmax(p) - pmin(p)));
        repd += rep[k] == 1 && rep_v[k] == was[k];
    }
    CHECK(ign == NSCAN && repd == NSCAN && nudge_ign == NSCAN,
          "0.4.7 Scan off: %d of 5 sets of Mode, Cycles, Range, Shape, Seed (0.5.2) are ignored (want 5), %d of 5 Q-Link "
          "nudges (want 5); each reported once with the old value: %d of 5 (want 5; Range reported %d time(s) at %.3f)",
          ign, nudge_ign, repd, rep[2], rep_v[2]);
    /* fail control: Scan on, the same sets take; Range and Seed send no report, Mode, Cycles and Shape (0.5.3: each
     * changed its option) are reported once with the new value */
    gset(g, "scan_on", 1);
    for (int i = 0; i < 1024; i++) atomic_store(&auto_cnt[i], 0);
    for (int k = 0; k < NSCAN; k++) {
        int p = P(SCAN_KEYS[k]);
        gset(g, SCAN_KEYS[k], to[k]);
        took += fabsf(g->getP(g, p) - (float)((to[k] - pmin(p)) / (pmax(p) - pmin(p)))) < 1e-6f;
    }
    for (int b = 0; b < 100; b++) g->pr(g, 0, o, 128);
    for (int k = 0; k < NSCAN; k++) {
        int p = P(SCAN_KEYS[k]), opt = k != 2 && k != 4;   /* 0 Mode, 1 Cycles, 3 Shape: option lists */
        quiet += opt ? atomic_load(&auto_cnt[p]) == 1 && atomic_load(&auto_last[p]) == g->getP(g, p)
                     : atomic_load(&auto_cnt[p]) == 0;
    }
    CHECK(took == NSCAN && quiet == NSCAN, "0.4.7 Scan off fail control: with Scan on the same sets take (%d of 5); Range "
          "and Seed send no report, Mode, Cycles, Shape one with the new value (0.5.3) (%d of 5)", took, quiet);
    /* a state chunk still sets them: a chunk with Scan off and the new values loads into an instance with Scan off at the
     * defaults; then that instance still ignores a host set */
    char ch[8192];
    int len = get_chunk(g, ch, sizeof ch);                 /* Scan on, the new values */
    char *on = strstr(ch, ";scan_on=1;");
    if (on) on[9] = '0';                                   /* the same chunk with Scan off */
    AEffect *h = open_plugin();
    int set = 0, after = 0;
    for (int k = 0; k < NSCAN; k++) gset(h, SCAN_KEYS[k], back[k]);
    h->d(h, effSetChunk, 0, len, ch, 0);
    for (int k = 0; k < NSCAN; k++) {
        int p = P(SCAN_KEYS[k]);
        set += fabsf(h->getP(h, p) - (float)((to[k] - pmin(p)) / (pmax(p) - pmin(p)))) < 1e-6f;
        gset(h, SCAN_KEYS[k], back[k]);
        after += fabsf(h->getP(h, p) - (float)((to[k] - pmin(p)) / (pmax(p) - pmin(p)))) < 1e-6f;
    }
    CHECK(on && h->getP(h, P("scan_on")) == 0.0f && set == NSCAN && after == NSCAN, "0.4.7 Scan off: a state chunk with Scan "
          "off sets Mode, Cycles, Range, Shape, Seed (%d of 5, want 5), and a host set after it is still ignored (%d of 5 kept, "
          "want 5)",
          set, after);
    atomic_store(&cnt_fx, NULL);
    g->d(g, effClose, 0, 0, 0, 0); h->d(h, effClose, 0, 0, 0, 0);
}

/* ---- 0.5.3 (device run QL; the owner, 2026-12-09: "report back, as Sync and On"): a Q-Link turn of Scan, Scan Mode,
 * Scan Cycles or Scan Shape. MPC sends its own count, 1/128 of the range an event; the kit's settle() moves the engine one
 * option on the first event, ahead of that count, and MPC lit the key of its own count. The engine now reports a taken set
 * that changed the option, after the quiet time, as Sync: a turn of 6 events 10 ms apart moves one option, sends no
 * report up to 116 ms after the last event, and one report with the engine's value by 290 ms. Scan is turned last, On
 * to Off. A tap on the option that the engine holds sends no report. With Scan off, a Q-Link event on Mode, Cycles or
 * Shape is still locked: ignored, and reported once with the old value. Fail control (run by hand): a build
 * without the 0.5.3 report fails the turn checks. */
static void scan_report_checks(void) {
    static const char *const K[4] = {"scan_mode", "scan_cycles", "scan_shape", "scan_on"};
    AEffect *g = open_plugin();
    for (int b = 0; b < 400; b++) g->pr(g, 0, o, 128);    /* past the report's quiet time from the start */
    atomic_store(&cnt_fx, g);
    gset(g, "scan_on", 1);
    for (int b = 0; b < 100; b++) g->pr(g, 0, o, 128);    /* Scan's own report goes */
    int moved = 0, early = 0, once = 0, val = 0, cnt[4], tap = -1, lock_ign = 0, lock_rep = 0;
    for (int k = 0; k < 4; k++) {
        int p = P(K[k]);
        float was = g->getP(g, p), dir = k == 3 ? -1.0f : 1.0f, pos = was;
        for (int i = 0; i < 1024; i++) atomic_store(&auto_cnt[i], 0);
        for (int ev = 0; ev < 6; ev++) {                   /* a turn of 6 events, one every 10 ms: MPC's count */
            pos += dir / 128; g->setP(g, p, pos);
            for (int b = 0; b < 3; b++) g->pr(g, 0, o, 128);
        }
        float now = g->getP(g, p);
        moved += fabsf(now - was - dir / (float)(pmax(p) - pmin(p))) < 1e-6f;   /* one option on */
        for (int b = 0; b < 40; b++) g->pr(g, 0, o, 128); /* 116 ms after the last event: inside the quiet time */
        early += atomic_load(&auto_cnt[p]) == 0;
        for (int b = 0; b < 60; b++) g->pr(g, 0, o, 128); /* 290 ms after it */
        cnt[k] = atomic_load(&auto_cnt[p]);
        once += cnt[k] == 1;
        val += cnt[k] >= 1 && atomic_load(&auto_last[p]) == now;
        if (k == 2) {                                      /* Scan still on: a tap on the option that the engine holds */
            for (int i = 0; i < 1024; i++) atomic_store(&auto_cnt[i], 0);
            g->setP(g, P("scan_mode"), g->getP(g, P("scan_mode")));
            for (int b = 0; b < 100; b++) g->pr(g, 0, o, 128);
            tap = atomic_load(&auto_cnt[P("scan_mode")]);
        }
    }
    CHECK(moved == 4 && early == 4 && once == 4 && val == 4,
          "0.5.3 a Q-Link turn of Scan Mode, Cycles, Shape, Scan: moves one option %d of 4, no report 116 ms after (%d of 4), "
          "one report by 290 ms (%d of 4: %d %d %d %d time(s)) with the engine's value (%d of 4) (want 4 each)",
          moved, early, once, cnt[0], cnt[1], cnt[2], cnt[3], val);
    CHECK(tap == 0, "0.5.3 a tap on the Scan Mode option that the engine holds: %d report(s) (want 0)", tap);
    for (int k = 0; k < 3; k++) {                          /* Scan is off now: the lock holds */
        int p = P(K[k]);
        float was = g->getP(g, p);
        for (int i = 0; i < 1024; i++) atomic_store(&auto_cnt[i], 0);
        g->setP(g, p, was + 1.0f / 128);
        lock_ign += g->getP(g, p) == was;
        for (int b = 0; b < 100; b++) g->pr(g, 0, o, 128);
        lock_rep += atomic_load(&auto_cnt[p]) == 1 && atomic_load(&auto_last[p]) == was;
    }
    CHECK(g->getP(g, P("scan_on")) == 0.0f && lock_ign == 3 && lock_rep == 3, "0.5.3 Scan off after the turn: a Q-Link "
          "event on Mode, Cycles, Shape is ignored (%d of 3) and reported once with the old value (%d of 3) (want 3, 3)",
          lock_ign, lock_rep);
    atomic_store(&cnt_fx, NULL);
    g->d(g, effClose, 0, 0, 0, 0);
}

/* ---- 0.5.2: Scan Seed (the owner, 2026-12-09: Scan RANDOM gets its own seed) ----
 * Scan RANDOM's places come from scan_seed, not from the Random Seed: D1 at 1 Hz (FREE, table Basic) for 5 cycles with
 * Scan RANDOM, Range 100 %. The same Scan Seed twice gives the same Mod values; another Random Seed (60, set while
 * Random Mode is Add, then Mode Off again, so the random line plays no part) gives the same values too; Scan Seed 18
 * gives other values (the control that the run sees the places at all). A build that still reads rnd_seed fails the
 * Random Seed check. Then the derived key scan_pane: Scan x 2 + (Mode Random) for all 6 cases and after a state chunk,
 * each change reported (a step through Scan on may report on the way); fail control: a model on Scan Mode alone misses some of them. */
static int seed_run(int scan_seed, int rnd_seed, float *out, int *rnd_read) {
    AEffect *g = s3_open();
    gset(g, "rnd_mode", 1); gset(g, "rnd_seed", rnd_seed); *rnd_read = s3_num(g, "rnd_seed"); gset(g, "rnd_mode", 0);
    gset(g, "scan_on", 1); gset(g, "scan_mode", 2); gset(g, "scan_range", 100); gset(g, "scan_seed", scan_seed);
    int got = s3_num(g, "scan_seed");
    s1_run(g, 1750);
    for (int i = 0; i < R1.n; i++) out[i] = R1.mod[0][i];
    int n = R1.n;
    g->d(g, effClose, 0, 0, 0, 0);
    return got == scan_seed ? n : -1;
}
static void scan_seed_checks(void) {
    TI keep = ti;
    static float a[S1B], b[S1B], c[S1B], d[S1B];
    int ra, rb, rc, rd;
    int na = seed_run(17, 0, a, &ra), nb = seed_run(17, 0, b, &rb), nc = seed_run(17, 60, c, &rc), nd = seed_run(18, 0, d, &rd);
    int same = 0, rnd = 0, other = 0;
    for (int i = 0; i < na && i < S1B; i++) { same += a[i] != b[i]; rnd += a[i] != c[i]; other += a[i] != d[i]; }
    CHECK(na == 1750 && nb == na && same == 0, "0.5.2 Scan Seed: Scan RANDOM with Scan Seed 17 twice: %d of %d D1 values "
          "differ (want 0)", same, na);
    CHECK(nc == na && rc == 60 && rnd == 0, "0.5.2 Scan Seed: the Random Seed (read back %d, want 60) does not move Scan "
          "RANDOM: %d of %d D1 values differ from Random Seed 0 (want 0)", rc, rnd, na);
    CHECK(nd == na && other > 100, "0.5.2 Scan Seed control: Scan Seed 18 gives other places: %d of %d D1 values differ "
          "(want over 100)", other, na);

    AEffect *g = open_plugin();
    for (int bl = 0; bl < 400; bl++) g->pr(g, 0, o, 128);
    atomic_store(&cnt_fx, g);
    int bad = 0, mode_only = 0, n = 0, rep_bad = 0;
    for (int on = 0; on < 2; on++)
        for (int m = 0; m < 3; m++) {
            int was = s2_opt(g, "scan_pane");
            for (int i = 0; i < 1024; i++) atomic_store(&auto_cnt[i], 0);
            gset(g, "scan_on", 1); gset(g, "scan_mode", m); gset(g, "scan_on", on);
            for (int bl = 0; bl < 100; bl++) g->pr(g, 0, o, 128);
            int want = on * 2 + (m == 2), got = s2_opt(g, "scan_pane");
            n++; bad += got != want; mode_only += (m == 2) + 2 != want;   /* the model: the live panel of Mode, Scan ignored */
            rep_bad += want != was && atomic_load(&auto_cnt[P("scan_pane")]) == 0;   /* a change is reported */
            if (got != want) printf("     Scan %d Mode %d: scan_pane %d (want %d)\n", on, m, got, want);
        }
    char ch[8192];
    gset(g, "scan_on", 1); gset(g, "scan_mode", 2);
    int len = get_chunk(g, ch, sizeof ch);
    AEffect *h = open_plugin();
    int before = s2_opt(h, "scan_pane");
    h->d(h, effSetChunk, 0, len, ch, 0);
    int loaded = s2_opt(h, "scan_pane");
    CHECK(n == 6 && bad == 0 && rep_bad == 0 && before == 0 && loaded == 3, "0.5.2 scan_pane: Scan x 2 + (Mode Random) in "
          "%d of 6 cases wrong (want 0), %d report faults (want 0); a state chunk with Scan on, Mode Random: %d -> %d "
          "(want 0 -> 3)", bad, rep_bad, before, loaded);
    CHECK(mode_only >= 3, "0.5.2 scan_pane fail control: a model on Scan Mode alone misses %d of 6 (want 3 or more)", mode_only);
    atomic_store(&cnt_fx, NULL);
    g->d(g, effClose, 0, 0, 0, 0); h->d(h, effClose, 0, 0, 0, 0);
    ti = keep;
}

/* ---- 0.5.1: the Random controls while Random Mode is Off (the owner, 2026-12-09) ----
 * While Mode is Off, Kind, Amount, Variance, Steps and Seed take no set from the host (a tap, a step key, a Q-Link,
 * automation): the engine keeps the old value and reports it (audioMasterAutomate) after the quiet time, as for the Scan
 * controls (0.4.7). In Replace only Amount is locked. A state chunk still sets them. Mode is never locked. Fail control:
 * a build with the lock removed (rnd_locked returns 0) fails the Off, Replace and chunk checks; the Add check is the
 * control that the same sets take when the lock is open. */
static const char *const RND_KEYS[5] = {"rnd_kind", "rnd_amount", "rnd_variance", "rnd_steps", "rnd_seed"};
static float rnd_norm(int p, double v) { return (float)((v - pmin(p)) / (pmax(p) - pmin(p))); }
static int rnd_is(AEffect *g, int k, double v) { int p = P(RND_KEYS[k]); return fabsf(g->getP(g, p) - rnd_norm(p, v)) < 1e-6f; }
/* a press of a step key, then a block (the kit's hold); 300 ms first (the kit's debounce, see S3_PRESS) */
static void rnd_press(AEffect *g, const char *k) { usleep(300 * 1000); s2_press(g, P(k)); g->pr(g, 0, o, 128); }
static void rnd_lock_checks(void) {
    AEffect *g = open_plugin();
    const double to[5] = {1, 20, 40, 9, 33}, def[5] = {0, 50, 100, 4, 0};   /* new values, and the defaults */
    float was[5], rep_v[5];
    int rep[5], ign = 0, repd = 0, nudge_ign = 0;
    for (int b = 0; b < 400; b++) g->pr(g, 0, o, 128);    /* past the report's quiet time from the start */
    atomic_store(&cnt_fx, g);
    for (int i = 0; i < 1024; i++) atomic_store(&auto_cnt[i], 0);
    /* Off: a host set, a Q-Link event (the value read back + 1/128), and the step keys of Steps and Seed */
    for (int k = 0; k < 5; k++) { was[k] = g->getP(g, P(RND_KEYS[k])); gset(g, RND_KEYS[k], to[k]); ign += rnd_is(g, k, def[k]); }
    for (int k = 0; k < 5; k++) {
        int p = P(RND_KEYS[k]);
        g->setP(g, p, g->getP(g, p) + 1.0f / 128); nudge_ign += g->getP(g, p) == was[k];
    }
    rnd_press(g, "rnd_steps_next"); rnd_press(g, "rnd_seed_next");
    int step_ign = rnd_is(g, 3, def[3]) + rnd_is(g, 4, def[4]);
    for (int b = 0; b < 100; b++) g->pr(g, 0, o, 128);    /* 290 ms: past the quiet time of 150 ms */
    for (int k = 0; k < 5; k++) {
        int p = P(RND_KEYS[k]);
        rep[k] = atomic_load(&auto_cnt[p]); rep_v[k] = atomic_load(&auto_last[p]);
        repd += rep[k] == 1 && rep_v[k] == was[k];
    }
    CHECK(ign == 5 && nudge_ign == 5 && step_ign == 2 && repd == 5,
          "0.5.1 Random Off: %d of 5 sets of Kind, Amount, Variance, Steps, Seed are ignored (want 5), %d of 5 Q-Link "
          "nudges (want 5), %d of 2 step keys (want 2); each reported once with the old value: %d of 5 (want 5; Amount "
          "reported %d time(s) at %.3f)", ign, nudge_ign, step_ign, repd, rep[1], rep_v[1]);
    /* Replace: Amount is locked, the others take, Mode is never locked */
    gset(g, "rnd_mode", 2);
    int mode2 = s2_opt(g, "rnd_mode") == 2;
    for (int i = 0; i < 1024; i++) atomic_store(&auto_cnt[i], 0);
    for (int k = 0; k < 5; k++) gset(g, RND_KEYS[k], to[k]);
    int amt_kept = rnd_is(g, 1, def[1]), took = 0;
    for (int k = 0; k < 5; k++) took += k != 1 && rnd_is(g, k, to[k]);
    rnd_press(g, "rnd_steps_next");
    int steps_took = rnd_is(g, 3, to[3] + 1);
    for (int b = 0; b < 100; b++) g->pr(g, 0, o, 128);
    int amt_rep = atomic_load(&auto_cnt[P("rnd_amount")]), quiet = 0;
    for (int k = 0; k < 5; k++) quiet += k != 1 && atomic_load(&auto_cnt[P(RND_KEYS[k])]) == 0;
    CHECK(mode2 && amt_kept && amt_rep == 1 && atomic_load(&auto_last[P("rnd_amount")]) == was[1],
          "0.5.1 Random Replace: Mode takes the set (%d), Amount is ignored (%d) and reported once with the old value "
          "(%d time(s))", mode2, amt_kept, amt_rep);
    CHECK(took == 4 && steps_took && quiet == 4, "0.5.1 Random Replace: Kind, Variance, Steps, Seed take a set (%d of 4, "
          "want 4), the Steps + key takes (%d), and no report (%d of 4)", took, steps_took, quiet);
    /* Add: all five take again (the control: the same sets as under Off) */
    gset(g, "rnd_mode", 1);
    int open_n = 0;
    for (int k = 0; k < 5; k++) { gset(g, RND_KEYS[k], def[k]); gset(g, RND_KEYS[k], to[k]); open_n += rnd_is(g, k, to[k]); }
    CHECK(s2_opt(g, "rnd_mode") == 1 && open_n == 5, "0.5.1 Random Add: the lock opens again, %d of 5 sets take (want 5)",
          open_n);
    /* a state chunk with Mode Off and the new values loads into an instance at the defaults (Mode Off); then a host set
     * on that instance is still ignored */
    char ch[8192];
    int len = get_chunk(g, ch, sizeof ch);                 /* Mode Add, the new values */
    char *m = strstr(ch, ";rnd_mode=1;");
    if (m) m[10] = '0';                                    /* the same chunk with Mode Off */
    AEffect *h = open_plugin();
    int set = 0, after = 0;
    h->d(h, effSetChunk, 0, len, ch, 0);
    for (int k = 0; k < 5; k++) {
        set += rnd_is(h, k, to[k]);
        gset(h, RND_KEYS[k], def[k]);
        after += rnd_is(h, k, to[k]);
    }
    CHECK(m && s2_opt(h, "rnd_mode") == 0 && set == 5 && after == 5, "0.5.1 Random Off: a state chunk with Mode Off sets "
          "Kind, Amount, Variance, Steps, Seed (%d of 5, want 5), and a host set after it is still ignored (%d of 5 kept, "
          "want 5)", set, after);
    atomic_store(&cnt_fx, NULL);
    g->d(g, effClose, 0, 0, 0, 0); h->d(h, effClose, 0, 0, 0, 0);
}

/* ---- 0.5.7: Quantize per destination (the owner's decisions of 2026-12-09) ----
 * Q1 a destination's Quantize acts on that destination only: D1 at 4 (MIN-MAX) and D3 at 8 (FULL), D2 and D4 Off; D2's and
 *    D4's SEND values and Mod outputs equal a run with Quantize Off everywhere, D1 has its 4 levels, D3 changed. Fail
 *    control (build.sh test): a build where every destination reads destination 1's Quantize (SWLT_QUANT_D1_ALL) fails Q1.
 * Q2 SEMI stays stored on a destination whose Format leaves Pitch Bend and acts as Off there (its Mod output equals the
 *    Quantize Off run), and acts again after the Format is back on Pitch Bend (the semitones of Bend Range 2). A host set of
 *    SEMI on a 7-bit destination stops at 16 (its key is hidden there): from Quantize, its row with SEMI and the + key.
 * Q3 a state chunk with the global quantize=4 and qspan=1 (Full) and no key of a destination (0.5.6 or older) loads into
 *    all four; a chunk with the keys of each destination loads those, not the global pair.
 * Q4 a host set of the retired global Quantize or Quantize Span (old automation) writes all four destinations, SEMI too.
 * Q5 the view QUANT's derived keys: dN_outfmt 5 + (Pitch Bend), dN_curvepic 8 + the span + 2 while SEMI is stored on a
 *    Format that is not Pitch Bend.
 * Q6 a Q-Link turn of D1 Quantize (Q13) and D1 Quantize Span (Q14): as the Scan lists of 0.5.3, the engine moves one step,
 *    sends no report 116 ms after the last event and one with its own value by 290 ms; the row key follows. A tap on the
 *    held span sends none; a Q-Link event past 16 on a 7-bit destination is kept at 16 and reported. */
static int qd_num(AEffect *g, int d, const char *name) { return s3_num(g, PARAMS[PD(d, name)].key); }
static int qd_opt(AEffect *g, int d, const char *name) { return s2_opt(g, PARAMS[PD(d, name)].key); }
static void qd_set(AEffect *g, int d, const char *name, double v) { gset(g, PARAMS[PD(d, name)].key, v); }
static int qd_distinct(int d, int from, double *lv) {
    int n = 0;
    for (int i = from; i < R1.n; i++) {
        double v = R1.mod[d][i]; int k = 0;
        while (k < n && fabs(lv[k] - v) > 1e-4) k++;
        if (k == n && n < 64) lv[n++] = v;
    }
    return n;
}
static void quant_dest_checks(void) {
    TI keep = ti;
    static float base[NDEST][S1B];
    static int bsent[NDEST][S1B], bval[NDEST][S1B];
    const int NB = 700;
    /* Q1 */
    { int diff[NDEST] = {0}, nsent[NDEST] = {0}, nl1, nl3;
      double lv[64];
      for (int run = 0; run < 2; run++) {
          AEffect *g = s3_open();
          gset(g, "d2_on", 1); gset(g, "d3_on", 1); gset(g, "d4_on", 1);
          if (run) { qd_set(g, 0, "quant", 4); qd_set(g, 2, "quant", 8); qd_set(g, 2, "qspan", 1); }
          s1_run(g, NB);
          for (int d = 0; d < NDEST; d++) for (int i = 0; i < R1.n; i++) {
              if (!run) { base[d][i] = R1.mod[d][i]; bsent[d][i] = R1.sent[d][i]; bval[d][i] = R1.val[d][i]; continue; }
              diff[d] += base[d][i] != R1.mod[d][i] || bsent[d][i] != R1.sent[d][i] || (R1.sent[d][i] && bval[d][i] != R1.val[d][i]);
              nsent[d] += R1.sent[d][i];
          }
          if (run) { nl1 = qd_distinct(0, 50, lv); nl3 = qd_distinct(2, 50, lv); }
          g->d(g, effClose, 0, 0, 0, 0);
      }
      CHECK(diff[1] == 0 && diff[3] == 0 && nsent[1] > 100 && nsent[3] > 100 && nl1 == 4 && diff[2] > 100 && nl3 <= 8,
            "quant Q1 per destination: D1 Quantize 4, D3 Quantize 8 FULL, D2 and D4 Off: D2 and D4 differ from the run with "
            "Quantize Off everywhere in %d and %d of %d blocks (want 0 and 0; %d and %d sends), D1 has %d levels (want 4), D3 "
            "differs in %d blocks with %d levels (want over 100, at most 8)", diff[1], diff[3], NB, nsent[1], nsent[3], nl1,
            diff[2], nl3); }
    /* Q2 */
    { int stored = 0, same = 0, ongrid = 0, npb = 0, off_grid = 0, nlv; char txt[32] = "";
      double lv[64];
      AEffect *g = s3_open();
      s1_run(g, 500);
      for (int i = 0; i < R1.n; i++) base[0][i] = R1.mod[0][i];
      g->d(g, effClose, 0, 0, 0, 0);
      for (int i = 50; i < 500; i++) { double m = base[0][i] * 4; off_grid += fabs(m - lround(m)) > 1e-5; }
      g = s3_open();
      gset(g, "d1_format", 3); gset(g, "d1_quant", 17); gset(g, "d1_format", 0);
      stored = s3_num(g, "d1_quant"); display(g, P("d1_quant"), txt);
      s1_run(g, 500);
      for (int i = 0; i < 500; i++) same += base[0][i] == R1.mod[0][i];
      gset(g, "d1_format", 3); s1_fmt[0] = 3;
      s1_run(g, 500);
      for (int i = 501; i < R1.n; i++) { double m = R1.mod[0][i] * 4; npb++; ongrid += fabs(m - lround(m)) < 1e-5; }
      nlv = qd_distinct(0, 501, lv);
      int pb_semi = s3_num(g, "d1_quant");
      g->d(g, effClose, 0, 0, 0, 0);
      /* the stop at 16 on a 7-bit destination: Quantize, the row with SEMI, the + key; on Pitch Bend the + key gives SEMI */
      g = open_plugin();
      int a, b, c, dpb, bk;
      gset(g, "d1_quant", 17); a = s3_num(g, "d1_quant");
      gset(g, "d1_quant", 4); gset(g, "d1_qkeys", 7); b = s3_num(g, "d1_quant"); bk = s2_opt(g, "d1_qkeys");
      gset(g, "d1_quant", 16); usleep(300 * 1000); s2_press(g, P("d1_quant_next")); g->pr(g, 0, o, 128); c = s3_num(g, "d1_quant");
      gset(g, "d1_format", 3); usleep(300 * 1000); s2_press(g, P("d1_quant_next")); g->pr(g, 0, o, 128); dpb = s3_num(g, "d1_quant");
      g->d(g, effClose, 0, 0, 0, 0);
      s1_fmt[0] = 0;
      CHECK(stored == 17 && !strcmp(txt, "SEMI") && same == 500 && npb == 499 && ongrid == npb && nlv >= 3 && pb_semi == 17,
            "quant Q2 SEMI kept on 7-bit CC: D1 reads %d \"%s\" (want 17 \"SEMI\"), its Mod output equals the Quantize Off run "
            "in %d of 500 blocks (want 500); back on Pitch Bend %d of %d blocks lie on the semitones of Bend 2 (want all), %d "
            "levels (want 3 or more), D1 reads %d (want 17)", stored, txt, same, ongrid, npb, nlv, pb_semi);
      CHECK(off_grid > 100, "quant Q2 fail control: the Quantize Off run has %d of 450 blocks off the semitones (want over 100)",
            off_grid);
      CHECK(a == 16 && b == 16 && bk == 6 && c == 16 && dpb == 17, "quant Q2 SEMI on 7-bit CC stops at 16: a set of Quantize 17 "
            "gives %d, the SEMI key of the row %d (row key %d), the + key at 16 %d (want 16, 16, 6, 16); on Pitch Bend the + "
            "key at 16 gives %d (want 17)", a, b, bk, c, dpb); }
    /* Q3 */
    { AEffect *g = open_plugin(), *h = open_plugin(), *h2 = open_plugin(), *h3 = open_plugin();
      char ch[8192], old[8192] = "", tmp[8192];
      qd_set(g, 0, "quant", 8); qd_set(g, 1, "qspan", 1); qd_set(g, 3, "format", 3);
      int len = get_chunk(g, ch, sizeof ch);
      snprintf(tmp, sizeof tmp, "%s", ch);
      int dropped = 0, glob = 0;
      for (char *t = strtok(tmp, ";"); t; t = strtok(NULL, ";")) {
          if (t[0] == 'd' && (!strncmp(t + 2, "_quant=", 7) || !strncmp(t + 2, "_qspan=", 7))) { dropped++; continue; }
          char tok[64];
          if (!strncmp(t, "quantize=", 9)) { snprintf(tok, sizeof tok, "quantize=4"); glob++; }
          else if (!strncmp(t, "qspan=", 6)) { snprintf(tok, sizeof tok, "qspan=1"); glob++; }
          else snprintf(tok, sizeof tok, "%s", t);
          if (*old) strcat(old, ";");
          strcat(old, tok);
      }
      h->d(h, effSetChunk, 0, (int)strlen(old) + 1, old, 0);
      int all = 0;
      for (int d = 0; d < NDEST; d++) all += qd_num(h, d, "quant") == 4 && qd_opt(h, d, "qspan") == 1;
      /* the chunk as saved (each destination's keys, the global pair Off and Min-Max): D1 8, D2 Full, the others Off */
      h2->d(h2, effSetChunk, 0, len, ch, 0);
      int own = qd_num(h2, 0, "quant") == 8 && qd_opt(h2, 1, "qspan") == 1 && qd_num(h2, 1, "quant") == 1
                && qd_num(h2, 3, "quant") == 1 && qd_opt(h2, 0, "qspan") == 0;
      /* the same chunk with the global pair 4 and Full but each destination's keys: the destinations keep their own */
      char mixed[8192]; snprintf(mixed, sizeof mixed, "%s", ch);
      char *q = strstr(mixed, ";quantize=1;"), *sp = strstr(mixed, ";qspan=0;");
      if (q) q[10] = '4';
      if (sp) sp[7] = '1';
      h3->d(h3, effSetChunk, 0, len, mixed, 0);
      int mix = q && sp && qd_num(h3, 0, "quant") == 8 && qd_num(h3, 2, "quant") == 1 && qd_opt(h3, 2, "qspan") == 0
                && s3_num(h3, "quantize") == 4;
      /* a short chunk of 0.5.6's form: global SEMI, D4 on Pitch Bend: all four SEMI, D1 (7-bit) shows the SEMI hint */
      static const char c56[] = "v=3;lanes_only=1;quantize=17;qspan=0;d4_format=3;d1_view=3;d4_view=3";
      AEffect *h4 = open_plugin();
      h4->d(h4, effSetChunk, 0, sizeof c56, (void *)c56, 0);
      int semi = 0;
      for (int d = 0; d < NDEST; d++) semi += qd_num(h4, d, "quant") == 17;
      int cp1 = qd_opt(h4, 0, "curvepic"), cp4 = qd_opt(h4, 3, "curvepic"), of1 = qd_opt(h4, 0, "outfmt"), of4 = qd_opt(h4, 3, "outfmt");
      CHECK(dropped == 8 && glob == 2 && all == 4 && semi == 4 && cp1 == 10 && of1 == 5 && cp4 == 8 && of4 == 6,
            "quant Q3 old chunk: without the 8 keys of the destinations (%d dropped) and with quantize=4 qspan=1 (%d), %d of 4 "
            "destinations load Quantize 4 and Full (want 4); a 0.5.6 chunk with quantize=17 gives SEMI to %d of 4 (want 4), D1 "
            "(7-bit) in view QUANT: Out Format %d, Curve Picture %d (want 5, 10: the row without SEMI, the SEMI hint), D4 (Pitch "
            "Bend): %d, %d (want 6, 8)", dropped, glob, all, semi, of1, cp1, of4, cp4);
      CHECK(own && mix, "quant Q3 control: a chunk with each destination's keys loads those (%d), also with the global pair "
            "set to 4 and Full in it (%d, want 1 and 1)", own, mix);
      g->d(g, effClose, 0, 0, 0, 0); h->d(h, effClose, 0, 0, 0, 0); h2->d(h2, effClose, 0, 0, 0, 0);
      h3->d(h3, effClose, 0, 0, 0, 0); h4->d(h4, effClose, 0, 0, 0, 0); }
    /* Q4 */
    { AEffect *g = open_plugin();
      int q4 = 0, sp = 0, semi = 0, row = 0, one = 0;
      qd_set(g, 1, "quant", 8); qd_set(g, 2, "qspan", 1);
      gset(g, "quantize", 4);
      for (int d = 0; d < NDEST; d++) q4 += qd_num(g, d, "quant") == 4 && qd_opt(g, d, "qkeys7") == 3 && qd_opt(g, d, "qkeys") == 3;
      gset(g, "qspan", 1);
      for (int d = 0; d < NDEST; d++) sp += qd_opt(g, d, "qspan") == 1;
      gset(g, "quantize", 17);                             /* SEMI on all four: the global path keeps it on 7-bit too */
      for (int d = 0; d < NDEST; d++) semi += qd_num(g, d, "quant") == 17 && qd_opt(g, d, "qkeys7") == 7;
      gset(g, "quant_keys", 2);                            /* a key of the global's hidden row: "3" */
      for (int d = 0; d < NDEST; d++) row += qd_num(g, d, "quant") == 3;
      qd_set(g, 2, "quant", 12);                           /* control: a destination's own set moves only it */
      for (int d = 0; d < NDEST; d++) one += qd_num(g, d, "quant") == (d == 2 ? 12 : 3);
      CHECK(q4 == 4 && sp == 4 && semi == 4 && row == 4 && one == 4, "quant Q4 the retired global: a host set of Quantize 4 "
            "writes %d of 4 destinations with their rows, Quantize Span Full %d, Quantize SEMI %d (on 7-bit too), its row's key "
            "\"3\" %d (want 4 each); control: D3's own set moves D3 only (%d of 4 as wanted)", q4, sp, semi, row, one);
      g->d(g, effClose, 0, 0, 0, 0); }
    /* Q5 */
    { AEffect *g = open_plugin();
      int n = 0, bad = 0, ctl = 0;
      static const int QV[3] = {1, 4, 17};
      for (int d = 0; d < NDEST; d++) for (int f = 0; f < 4; f++) for (int s = 0; s < 2; s++) for (int qi = 0; qi < 3; qi++, n++) {
          qd_set(g, d, "view", 0);
          qd_set(g, d, "format", 3); qd_set(g, d, "quant", QV[qi]); qd_set(g, d, "format", f); qd_set(g, d, "qspan", s);
          qd_set(g, d, "view", 3);
          int of = qd_opt(g, d, "outfmt"), cp = qd_opt(g, d, "curvepic"), semi_off = QV[qi] == 17 && f != 3;
          bad += of != 5 + (f == 3) || cp != 8 + s + 2 * semi_off || qd_num(g, d, "quant") != QV[qi] || qd_opt(g, d, "view") != 3;
          ctl += semi_off && cp == 8 + s;
      }
      CHECK(n == 96 && bad == 0, "quant Q5 view QUANT: %d of %d combinations of destination, Format, span and Quantize (Off, "
            "4, SEMI) give another Out Format (want 5 + Pitch Bend) or Curve Picture (want 8 + span + 2 for SEMI off Pitch "
            "Bend) (want 0)", bad, n);
      CHECK(ctl == 0, "quant Q5 SEMI off Pitch Bend: %d of the 24 cases show the plain span hint, not the SEMI one (want 0)", ctl);
      g->d(g, effClose, 0, 0, 0, 0); }
    /* Q6 */
    { static const char *const K[2] = {"d1_quant", "d1_qspan"};
      AEffect *g = open_plugin();
      for (int b = 0; b < 400; b++) g->pr(g, 0, o, 128);
      atomic_store(&cnt_fx, g);
      int moved = 0, early = 0, once = 0, val = 0, cnt[2], rowrep = 0, tap = -1, clamp_kept = 0, clamp_rep = 0;
      for (int k = 0; k < 2; k++) {
          int p = P(K[k]);
          float was = g->getP(g, p), pos = was;
          for (int i = 0; i < 1024; i++) atomic_store(&auto_cnt[i], 0);
          for (int ev = 0; ev < 6; ev++) {
              pos += 1.0f / 128; g->setP(g, p, pos);
              for (int b = 0; b < 3; b++) g->pr(g, 0, o, 128);
          }
          float now = g->getP(g, p);
          moved += fabsf(now - was - 1.0f / (float)(pmax(p) - pmin(p))) < 1e-6f;
          for (int b = 0; b < 40; b++) g->pr(g, 0, o, 128);
          early += atomic_load(&auto_cnt[p]) == 0;
          for (int b = 0; b < 60; b++) g->pr(g, 0, o, 128);
          cnt[k] = atomic_load(&auto_cnt[p]);
          once += cnt[k] == 1;
          val += cnt[k] >= 1 && atomic_load(&auto_last[p]) == now;
          if (k == 0) rowrep = atomic_load(&auto_cnt[P("d1_qkeys7")]) >= 1 && atomic_load(&auto_cnt[P("d1_qkeys")]) >= 1;
      }
      for (int i = 0; i < 1024; i++) atomic_store(&auto_cnt[i], 0);
      g->setP(g, P("d1_qspan"), g->getP(g, P("d1_qspan")));
      for (int b = 0; b < 100; b++) g->pr(g, 0, o, 128);
      tap = atomic_load(&auto_cnt[P("d1_qspan")]);
      int p = P("d1_quant");
      gset(g, "d1_quant", 16);
      for (int b = 0; b < 100; b++) g->pr(g, 0, o, 128);
      for (int i = 0; i < 1024; i++) atomic_store(&auto_cnt[i], 0);
      float at16 = g->getP(g, p);
      g->setP(g, p, at16 + 1.0f / 128);
      clamp_kept = s3_num(g, "d1_quant") == 16;
      for (int b = 0; b < 100; b++) g->pr(g, 0, o, 128);
      clamp_rep = atomic_load(&auto_cnt[p]) == 1 && atomic_load(&auto_last[p]) == at16;
      atomic_store(&cnt_fx, NULL);
      CHECK(moved == 2 && early == 2 && once == 2 && val == 2 && rowrep, "quant Q6 a Q-Link turn of D1 Quantize (Q13) and D1 "
            "Quantize Span (Q14): moves one step %d of 2, no report 116 ms after (%d of 2), one report by 290 ms (%d of 2: %d "
            "%d time(s)) with the engine's value (%d of 2) (want 2 each); the rows of Quantize reported too (%d)", moved, early,
            once, cnt[0], cnt[1], val, rowrep);
      CHECK(tap == 0 && clamp_kept && clamp_rep, "quant Q6 a tap on the held span: %d report(s) (want 0); a Q-Link event past 16 "
            "on 7-bit CC is kept at 16 (%d) and reported once at 16 (%d)", tap, clamp_kept, clamp_rep);
      g->d(g, effClose, 0, 0, 0, 0); }
    ti = keep;
}

/* ---- 0.5.8: the TRIG tab (stage 4, the build spec of 2026-12-10, "Host tests") ----
 * Each case on new instances, TEMPO at 120 BPM unless named, D1 at its defaults (Depth 100, Center 50). The expected
 * values come from s1_model and a depth factor written out here (Center + factor x (value - Center)), not from the
 * engine or core/lfo_core.c. Each case has a fail control: the same reads on a run where the feature is off or set
 * otherwise must miss. A build where a note-off clears nothing (SWLT_NO_NOTE_OFF, build.sh test) fails T2 only.
 * T1 the defaults of the new keys keep the golden SEND list (in main, with the golden list).
 * T2 FIRST NOTE: a chord of 3 fires once, a 4th note while it is held does not fire, a note-off on another channel
 *    clears its note, and a note after all are released fires.
 * T3 ONE NOTE 60 fires on channels 1 and 3, not on note 61; the TRIG and NOTE lines of the log.
 * T4 Reset Quantize Beat, TEMPO: a note at beat 5.3 starts the cycle at 6.0, the old cycle runs until 6.0.
 * T5 Reset Quantize Beat, FREE: while playing the phase re-anchors at the next beat; while stopped at once.
 * T6 Delay 2 beats: WAIT is Center for 2 beats, then phase 0; RUN is Center for 2 beats, then the phase of 2 beats in.
 *    The texts of Delay and Fade in TEMPO and FREE.
 * T7 Fade IN 4 beats after a Delay of 1 beat: the factor goes 0 to 1 over 4 beats; Fade OUT 4: 1 to 0, then Center.
 * T8 Delay and Fade count from a play start and from each line of EVERY N BARS (1 bar), also after a play from 5.
 * T9 PLAY START: a play from beat 5 starts the wave at 5; OFF follows the song position.
 * T10 EVERY 4 BARS: the cycle start moves to each 16-beat line while playing; nothing moves while stopped.
 * T11 Repeats 3 with ONE-SHOT: D1 at x1 rests after 3 cycles of the LFO, D2 at x2 after 1.5.
 * T12 MIDI Learn: with no read of a screen parameter (the page closed), notes trigger in each Trigger Mode and with
 *    each Trigger Notes, and the plugin reports no parameter change.
 * T13 FREE stalls at Center while stopped (device, 2026-12-11): a Fade a little right of the middle reads OFF in TEMPO
 *    and must act as OFF after Sync FREE too. */
static void s4_midi(AEffect *g, int st, int n, int v) {
    VMidi ev; VEvents es = {1, 0, {&ev}};
    memset(&ev, 0, sizeof ev); ev.type = 1; ev.byteSize = sizeof ev;
    ev.midiData[0] = (char)st; ev.midiData[1] = (char)n; ev.midiData[2] = (char)v;
    g->d(g, effProcessEvents, 0, 0, &es, 0);
}
/* D1 at its defaults, t beats (or seconds) after the cycle start: Delay d, Fade f (negative: IN), WAIT or RUN, a ratio */
static double s4_val(double t, double ratio, double d, double f, int wait) {
    double fac = 1.0;
    if (d > 0.0 && t < d) fac = 0.0;
    else if (f != 0.0) {
        double u = t - (d > 0.0 ? d : 0.0), r = u >= fabs(f) ? 1.0 : u / fabs(f);
        fac = f < 0.0 ? r : 1.0 - r;
    }
    double ph = (wait ? t - d : t) * ratio;
    double v = s1_model(ph - floor(ph), 0, 100, 50, 0, 0, 100, 0);
    return 0.5 + fac * (v - 0.5);
}
/* blocks from..to-1 where D1 is off the value of a cycle start st(i) (a song position) */
typedef double (*s4_start_t)(int i, void *arg);
static int s4_miss(int from, int to, s4_start_t st, void *arg, double ratio, double d, double f, int wait) {
    int bad = 0;
    for (int i = from; i < to && i < R1.n; i++)
        bad += fabs(R1.mod[0][i] - s4_val(R1.ppq[i] - st(i, arg), ratio, d, f, wait)) > 2e-6;
    return bad;
}
/* a list of cycle starts: block b[k] on starts at s[k] */
typedef struct { int n; int b[8]; double s[8]; } s4_seg_t;
static double s4_seg(int i, void *arg) {
    const s4_seg_t *a = arg; double s = 0.0;
    for (int k = 0; k < a->n; k++) if (i >= a->b[k]) s = a->s[k];
    return s;
}
static double s4_bars(int i, void *arg) { double n = *(double *)arg; return floor(R1.ppq[i] / n + 1e-9) * n; }
static int s4_first(double ppq) { for (int i = 0; i < R1.n; i++) if (R1.ppq[i] >= ppq - 1e-9) return i; return R1.n; }
#define S4_BEATS(x) ((int)ceil((x) / S1_BEATS))
static int s4_count(const char *path, const char *a, const char *b) {
    int n = 0; char ll[256]; FILE *f = fopen(path, "r");
    while (f && fgets(ll, sizeof ll, f)) n += strstr(ll, a) != NULL && (!b || strstr(ll, b) != NULL);
    if (f) fclose(f);
    return n;
}

/* the reports of cnt_fx since its counters were cleared, less the outputs (dN_mod) */
static int s4_reps(void) {
    int n = 0;
    for (int i = 0; i < NP; i++) {
        const char *k = PARAMS[i].key;
        if (k[0] == 'd' && !strcmp(k + 2, "_mod")) continue;
        n += atomic_load(&auto_cnt[i]);
    }
    return n;
}

static void trig_checks(void) {
    TI keep = ti;
    /* T2 FIRST NOTE, and its control EACH NOTE */
    { int bad[2] = {0}, n0 = 0, n1 = 0, n3 = 0;
      for (int run = 0; run < 2; run++) {
          AEffect *g = open_plugin(); s1_begin();
          gset(g, "retrig", 1); gset(g, "d1_rate", 0); gset(g, "trig_notes", run ? 0 : 1);
          s1_play(0.0); s1_run(g, 100);
          n0 = R1.n; s4_midi(g, 0x90, 60, 100); s4_midi(g, 0x90, 64, 100); s4_midi(g, 0x90, 67, 100); s1_run(g, 100);
          n1 = R1.n; s4_midi(g, 0x90, 72, 100); s1_run(g, 100);
          s4_midi(g, 0x80, 60, 0); s4_midi(g, 0x90, 64, 0); s4_midi(g, 0x82, 67, 0); s4_midi(g, 0x80, 72, 0); s1_run(g, 50);
          n3 = R1.n; s4_midi(g, 0x90, 60, 100); s1_run(g, 200);
          s4_seg_t sg = {3, {0, n0, n3}, {0, R1.ppq[n0], R1.ppq[n3]}};
          bad[run] = s4_miss(0, R1.n, s4_seg, &sg, 0.25, 0, 0, 1);
          g->d(g, effClose, 0, 0, 0, 0);
      }
      CHECK(bad[0] == 0, "trig T2 FIRST NOTE: a chord of 3 at beat %.3f fires once, a 4th note held over it at %.3f does not "
            "fire, a note-off on channel 3 clears its note, a note at %.3f after all are released fires: %d of %d blocks "
            "off (want 0)", R1.ppq[n0], R1.ppq[n1], R1.ppq[n3], bad[0], R1.n);
      CHECK(bad[1] > 50, "trig T2 fail control: EACH NOTE fires on the 4th note: %d blocks off the FIRST NOTE starts (want "
            "over 50)", bad[1]); }
    /* T3 ONE NOTE 60, and its control EACH NOTE (note 61 fires); the log */
    { int bad[2] = {0}, n0 = 0, n1 = 0, n2 = 0, notes = 0, trig = 0, trig3 = 0, t61 = 0, off3 = 0;
      for (int run = 0; run < 2; run++) {
          AEffect *g = open_plugin(); s1_begin();
          if (!run) { unlink("/tmp/swlt.log"); g->setP(g, P("log"), 1.0f); }
          gset(g, "retrig", 1); gset(g, "d1_rate", 0); gset(g, "trig_notes", run ? 0 : 2); gset(g, "trig_note", 60);
          s1_play(0.0); s1_run(g, 100);
          n0 = R1.n; s4_midi(g, 0x90, 60, 100); s1_run(g, 100);
          s4_midi(g, 0x80, 60, 0); n1 = R1.n; s4_midi(g, 0x92, 60, 90); s1_run(g, 100);
          s4_midi(g, 0x82, 60, 0); n2 = R1.n; s4_midi(g, 0x90, 61, 100); s1_run(g, 200);
          s4_seg_t sg = {3, {0, n0, n1}, {0, R1.ppq[n0], R1.ppq[n1]}};
          bad[run] = s4_miss(0, R1.n, s4_seg, &sg, 0.25, 0, 0, 1);
          if (!run) {                                  /* the log worker writes it within its tick */
              usleep(300 * 1000);
              notes = s4_count("/tmp/swlt.log", "NOTE ", NULL);
              trig = s4_count("/tmp/swlt.log", "src=note", " st=0x90 n=60");
              trig3 = s4_count("/tmp/swlt.log", "src=note", " st=0x92 n=60");
              t61 = s4_count("/tmp/swlt.log", "src=note", " n=61");
              off3 = s4_count("/tmp/swlt.log", "NOTE ", " st=0x82 n=60 v=0");
              g->setP(g, P("log"), 0.0f);
          }
          g->d(g, effClose, 0, 0, 0, 0);
      }
      CHECK(bad[0] == 0 && notes == 5 && trig == 1 && trig3 == 1 && t61 == 0 && off3 == 1, "trig T3 ONE NOTE 60: fires on "
            "channel 1 at beat %.3f and on channel 3 at %.3f, not on note 61 at %.3f: %d blocks off (want 0); log: %d NOTE "
            "lines (want 5: 3 note-ons, 2 note-offs), TRIG lines with st=0x90 n=60 %d, st=0x92 n=60 %d (want 1 and 1), with "
            "n=61 %d (want 0), the note-off on channel 3 %d (want 1)", R1.ppq[n0], R1.ppq[n1], R1.ppq[n2], bad[0], notes, trig,
            trig3, t61, off3);
      CHECK(bad[1] > 50, "trig T3 fail control: EACH NOTE fires on note 61: %d blocks off the ONE NOTE starts (want over 50)",
            bad[1]); }
    /* T4 Reset Quantize Beat, TEMPO; the control Off starts at the note */
    { int old = 0, now = 0, ctl = 0, n0 = 0, L = 0;
      for (int run = 0; run < 2; run++) {
          AEffect *g = open_plugin(); s1_begin();
          gset(g, "retrig", 1); gset(g, "d1_rate", 0); gset(g, "reset_quant", run ? 0 : 2);
          s1_play(5.0); s1_run(g, S4_BEATS(0.3));
          n0 = R1.n; s1_note(g); s1_run(g, S4_BEATS(2.0));
          L = s4_first(6.0);
          s4_seg_t a0 = {1, {0}, {0}}, a6 = {1, {0}, {6.0}};
          if (!run) { old = s4_miss(0, L, s4_seg, &a0, 0.25, 0, 0, 1); now = s4_miss(L, R1.n, s4_seg, &a6, 0.25, 0, 0, 1); }
          else ctl = s4_miss(n0, L, s4_seg, &a0, 0.25, 0, 0, 1);
          g->d(g, effClose, 0, 0, 0, 0);
      }
      CHECK(old == 0 && now == 0 && L > n0 + 50, "trig T4 Reset Quantize Beat, TEMPO: a note at beat %.3f; the old cycle runs "
            "until 6.0 (%d blocks off, want 0), from 6.0 the cycle starts at 6.0 (%d off, want 0)", R1.ppq[n0], old, now);
      CHECK(ctl > 50, "trig T4 fail control: Reset Quantize Off starts at the note: %d of %d blocks before 6.0 off the old "
            "cycle (want over 50)", ctl, L - n0); }
    /* T5 Reset Quantize Beat, FREE at 1 Hz: playing, the next beat; stopped, at once. Control: Off, playing. */
    { static float base[S1B];
      int same = 0, line = 0, stop = 0, ctl = 0, n0 = 0, n2 = 0, L = 0, nb = S4_BEATS(2.0);
      for (int run = 0; run < 3; run++) {
          AEffect *g = s3_open();
          gset(g, "retrig", 1); gset(g, "reset_quant", run == 2 ? 0 : 2);
          s1_run(g, S4_BEATS(0.3));
          n0 = R1.n; if (run) s1_note(g); s1_run(g, nb);
          L = s4_first(1.0);
          if (!run) { for (int i = 0; i < R1.n; i++) base[i] = R1.mod[0][i]; g->d(g, effClose, 0, 0, 0, 0); continue; }
          int bl = 0;
          for (int i = L; i < R1.n; i++)
              bl += fabs(R1.mod[0][i] - s1_model((R1.ppq[i] - 1.0) * 0.5, 0, 100, 50, 0, 0, 100, 0)) > 1e-5;
          if (run == 2) { ctl = bl; g->d(g, effClose, 0, 0, 0, 0); continue; }
          line = bl;
          for (int i = 0; i < L; i++) same += base[i] == R1.mod[0][i];
          s1_stop_mpc(); s1_run(g, 50);
          n2 = R1.n; s1_note(g); s1_run(g, 200);
          for (int i = n2; i < R1.n; i++)
              stop += fabs(R1.mod[0][i] - s1_model((i - n2) * 128.0 / 44100.0, 0, 100, 50, 0, 0, 100, 0)) > 1e-5;
          g->d(g, effClose, 0, 0, 0, 0);
      }
      CHECK(same == L && line == 0 && stop == 0, "trig T5 Reset Quantize Beat, FREE: a note at beat 0.3 while playing; the "
            "old cycle runs on until beat 1 (%d of %d blocks equal the run with no note, want all), from beat 1 the phase is "
            "the time since beat 1 (%d off, want 0); stopped, a note re-anchors at once (%d of 200 off, want 0)", same, L,
            line, stop);
      CHECK(ctl > 50, "trig T5 fail control: Reset Quantize Off re-anchors at the note: %d blocks off the beat-1 phase (want "
            "over 50)", ctl); }
    /* T6 Delay 2 beats, WAIT and RUN, x1/4 (a cycle of 4 beats); the texts */
    { int bad[2] = {0}, cross[2] = {0}, n0 = 0;
      for (int run = 0; run < 2; run++) {
          AEffect *g = open_plugin(); s1_begin();
          gset(g, "retrig", 1); gset(g, "d1_rate", 0); gset(g, "delay", 4.0); gset(g, "delay_mode", run);
          s1_play(0.0); s1_run(g, S4_BEATS(3.0));
          n0 = R1.n; s1_note(g); s1_run(g, S4_BEATS(6.0));
          s4_seg_t sg = {2, {0, n0}, {0, R1.ppq[n0]}};
          bad[run] = s4_miss(0, R1.n, s4_seg, &sg, 0.25, 2.0, 0, !run);
          cross[run] = s4_miss(0, R1.n, s4_seg, &sg, 0.25, 2.0, 0, run);
          g->d(g, effClose, 0, 0, 0, 0);
      }
      CHECK(bad[0] == 0 && bad[1] == 0, "trig T6 Delay 2 beats, from the play start and from a note at beat %.3f: WAIT is "
            "Center for 2 beats, then the wave from phase 0 (%d blocks off); RUN is Center for 2 beats, then the phase of 2 "
            "beats after the start (%d off) (want 0 and 0)", R1.ppq[n0], bad[0], bad[1]);
      CHECK(cross[0] > 100 && cross[1] > 100, "trig T6 fail control: the WAIT run read as RUN and the RUN run as WAIT: %d and "
            "%d blocks off (want over 100 each)", cross[0], cross[1]);
      AEffect *g = open_plugin();
      char t[6][32];
      gset(g, "delay", 4.0); display(g, P("delay"), t[0]);
      gset(g, "delay", 1.0); display(g, P("delay"), t[1]);
      gset(g, "delay", 0.0); display(g, P("delay"), t[2]);
      gset(g, "fade", -6.0); display(g, P("fade"), t[3]);
      gset(g, "fade", 0.0); display(g, P("fade"), t[4]);
      gset(g, "sync", 1); gset(g, "delay", 1.5); display(g, P("delay"), t[5]);
      char t6[32]; gset(g, "fade", 2.0); display(g, P("fade"), t6);
      char e1[32], e10[32], e0[32]; gset(g, "delay", 1.0); display(g, P("delay"), e1);
      gset(g, "delay", 10.0); display(g, P("delay"), e10); gset(g, "delay", 0.8); display(g, P("delay"), e0);
      g->d(g, effClose, 0, 0, 0, 0);
      /* FREE (the owner, option c): the Off band (under 10/11), then linearly 0 s at its edge to 10 s at the end */
      CHECK(atof(e1) > 0.0 && atof(e1) < 0.2 && strstr(e1, " s") && !strcmp(e10, "10.00 s") && !strcmp(e0, "Off"),
            "trig T6 FREE scale: Delay 1.0 (just past the Off band) \"%s\" (want under 0.20 s), 10 \"%s\" (want \"10.00 "
            "s\"), 0.8 (in the band) \"%s\" (want \"Off\")", e1, e10, e0);
      CHECK(!strcmp(t[0], "2 beats") && !strcmp(t[1], "1/4 beat") && !strcmp(t[2], "Off") && !strcmp(t[3], "IN 4 beats")
            && !strcmp(t[4], "OFF") && !strcmp(t[5], "0.65 s") && !strcmp(t6, "OUT 1.20 s"), "trig T6 texts: TEMPO Delay "
            "\"%s\" \"%s\" \"%s\" (want \"2 beats\" \"1/4 beat\" \"Off\"), Fade \"%s\" \"%s\" (want \"IN 4 beats\" \"OFF\"); "
            "FREE Delay \"%s\" Fade \"%s\" (want \"0.65 s\" \"OUT 1.20 s\")", t[0], t[1], t[2], t[3], t[4], t[5], t6); }
    /* T7 Fade IN and OUT 4 beats after a Delay of 1 beat (WAIT), x1 */
    { int bad[2] = {0}, ctl = 0, n0 = 0;
      for (int run = 0; run < 2; run++) {
          AEffect *g = open_plugin(); s1_begin();
          gset(g, "retrig", 1); gset(g, "delay", 3.0); gset(g, "fade", run ? 6.0 : -6.0);
          s1_play(0.0); s1_run(g, S4_BEATS(1.5));
          n0 = R1.n; s1_note(g); s1_run(g, S4_BEATS(7.0));
          s4_seg_t sg = {2, {0, n0}, {0, R1.ppq[n0]}};
          bad[run] = s4_miss(0, R1.n, s4_seg, &sg, 1.0, 1.0, run ? 4.0 : -4.0, 1);
          if (!run) ctl = s4_miss(n0, R1.n, s4_seg, &sg, 1.0, 1.0, 0, 1);
          g->d(g, effClose, 0, 0, 0, 0);
      }
      CHECK(bad[0] == 0 && bad[1] == 0, "trig T7 Fade after a Delay of 1 beat: IN 4 beats goes 0 to 1 over 4 beats (%d "
            "blocks off), OUT 4 beats goes 1 to 0, then Center (%d off) (want 0 and 0)", bad[0], bad[1]);
      CHECK(ctl > 100, "trig T7 fail control: the Fade IN run read with no Fade: %d blocks off (want over 100)", ctl); }
    /* T8 Delay 2 and Fade IN 1, EVERY 1 BAR (4 beats), x1/4: from the play start and each line; a play from beat 5 */
    { int bad = 0, late = 0, ctl = 0, p5 = 0; double four = 4.0;
      for (int run = 0; run < 2; run++) {
          AEffect *g = open_plugin(); s1_begin();
          gset(g, "d1_rate", 0); gset(g, "delay", 4.0); gset(g, "fade", -3.0); gset(g, "reset_bars", 0);
          gset(g, "cycle_reset", run ? 0 : 2);
          s1_play(0.0); s1_run(g, S4_BEATS(13.0));
          if (run) ctl = s4_miss(0, R1.n, s4_bars, &four, 0.25, 2.0, -1.0, 1);
          else {
              bad = s4_miss(0, R1.n, s4_bars, &four, 0.25, 2.0, -1.0, 1);
              ti.flags = kTempoValid | kPpqValid; s1_run(g, 20);
              s1_play(5.0); p5 = R1.n; s1_run(g, S4_BEATS(6.0));
              late = s4_miss(p5, R1.n, s4_bars, &four, 0.25, 2.0, -1.0, 1);
          }
          g->d(g, effClose, 0, 0, 0, 0);
      }
      CHECK(bad == 0 && late == 0, "trig T8 Delay 2 beats and Fade IN 1 beat count from the play start at 0 and from each "
            "line of EVERY 1 BAR (%d blocks off), and after a play from beat 5 from the line at 4 (%d off) (want 0 and 0)",
            bad, late);
      CHECK(ctl > 100, "trig T8 fail control: Cycle Reset Off, read as if each bar were a cycle start: %d blocks off (want "
            "over 100)", ctl); }
    /* T9 PLAY START from beat 5, and OFF, x1/4 */
    { int bad[2] = {0}, cross[2] = {0};
      for (int run = 0; run < 2; run++) {
          AEffect *g = open_plugin(); s1_begin();
          gset(g, "d1_rate", 0); gset(g, "cycle_reset", run ? 0 : 1);
          s1_play(5.0); s1_run(g, S4_BEATS(4.0));
          s4_seg_t a5 = {1, {0}, {5.0}}, a0 = {1, {0}, {0}};
          bad[run] = s4_miss(0, R1.n, s4_seg, run ? &a0 : &a5, 0.25, 0, 0, 1);
          cross[run] = s4_miss(0, R1.n, s4_seg, run ? &a5 : &a0, 0.25, 0, 0, 1);
          g->d(g, effClose, 0, 0, 0, 0);
      }
      CHECK(bad[0] == 0 && bad[1] == 0, "trig T9 a play from beat 5: PLAY START begins the wave at 5 (%d blocks off), OFF "
            "follows the song position (%d off) (want 0 and 0)", bad[0], bad[1]);
      CHECK(cross[0] > 100 && cross[1] > 100, "trig T9 fail control: PLAY START read as OFF and OFF as PLAY START: %d and %d "
            "blocks off (want over 100 each)", cross[0], cross[1]); }
    /* T10 EVERY 4 BARS (16 beats), x1/3 (a cycle of 3 beats): 40 beats of play, then an MPC stop */
    { int bad = 0, ctl = 0, moved = 0, lines = 0, slines = 0, s0 = 0; double sixteen = 16.0;
      for (int run = 0; run < 2; run++) {
          AEffect *g = open_plugin(); s1_begin();
          if (!run) { unlink("/tmp/swlt.log"); g->setP(g, P("log"), 1.0f); }
          gset(g, "d1_rate", 1); gset(g, "reset_bars", 2); gset(g, "cycle_reset", run ? 0 : 2);
          s1_play(0.0); s1_run(g, S4_BEATS(40.0));
          if (run) { ctl = s4_miss(0, R1.n, s4_bars, &sixteen, 1.0 / 3, 0, 0, 1); g->d(g, effClose, 0, 0, 0, 0); continue; }
          bad = s4_miss(0, R1.n, s4_bars, &sixteen, 1.0 / 3, 0, 0, 1);
          usleep(200 * 1000);
          lines = s4_count("/tmp/swlt.log", "src=bars", NULL);
          s1_stop_mpc(); s1_run(g, 3);
          s0 = R1.n; s1_run(g, 600);
          for (int i = s0; i < R1.n; i++) moved += R1.mod[0][i] != R1.mod[0][s0];
          g->setP(g, P("log"), 0.0f); usleep(300 * 1000);
          slines = s4_count("/tmp/swlt.log", "src=bars", NULL) - lines;
          g->d(g, effClose, 0, 0, 0, 0);
      }
      CHECK(bad == 0 && lines == 2 && moved == 0 && slines == 0, "trig T10 EVERY 4 BARS: in 40 beats of play the cycle starts "
            "at 0, 16 and 32 (%d blocks off, want 0; %d TRIG lines src=bars, want 2); 600 blocks while stopped: %d moved, %d "
            "more lines (want 0 and 0)", bad, lines, moved, slines);
      CHECK(ctl > 100, "trig T10 fail control: Cycle Reset Off read as EVERY 4 BARS: %d blocks off (want over 100)", ctl); }
    /* T11 Repeats 3, ONE-SHOT: D1 x1, D2 x2 */
    { int bad[2] = {0}, ctl = 0, n0 = 0;
      for (int run = 0; run < 2; run++) {
          AEffect *g = open_plugin(); s1_begin();
          gset(g, "retrig", 3); gset(g, "repeats", run ? 1 : 3); gset(g, "d2_on", 1); gset(g, "d2_rate", 6);
          s1_play(0.0); s1_run(g, 345);
          n0 = R1.n; s1_note(g); s1_run(g, S4_BEATS(5.0));
          for (int d = 0; d < 2; d++) {
              s1_t r = {1e9, d ? 2.0 : 1.0, 100, 50, 0, 0, 100, 0, 3.0}, s = r;
              s.start = R1.ppq[n0];
              if (!run) bad[d] = s1_miss(d, 0, n0, s1_tempo, &r, 2e-6) + s1_miss(d, n0, R1.n, s1_tempo, &s, 2e-6);
              else if (!d) ctl = s1_miss(d, n0, R1.n, s1_tempo, &s, 2e-6);
          }
          g->d(g, effClose, 0, 0, 0, 0);
      }
      CHECK(bad[0] == 0 && bad[1] == 0, "trig T11 Repeats 3, ONE-SHOT, a note at beat %.3f: D1 at x1 plays 3 of its cycles "
            "and rests after 3 beats (%d blocks off), D2 at x2 rests after 1.5 beats (%d off) (want 0 and 0)", R1.ppq[n0],
            bad[0], bad[1]);
      CHECK(ctl > 100, "trig T11 fail control: Repeats 1 read as Repeats 3: D1 %d blocks off (want over 100)", ctl); }
    /* T12 MIDI Learn: the page closed, Trigger Modes Retrig, Hold, One-shot, Half with EACH NOTE, and Retrig with FIRST
     * NOTE and with ONE NOTE (a note 60 on channel 3). The note run goes in real time (12 blocks, then 33 ms): the page
     * starts shown and hides after PAGE_HIDE_S (1.5 s) of changes with no read of a screen parameter; R1 reads only the
     * outputs. After 2.5 s the note comes; for 1 s more the plugin must report nothing. Each case against the same run
     * with no note. Fail controls: in the first 0.5 s, while the page is shown, it reports; a change of a derived key
     * reports. */
    { static const int MODE[6] = {1, 2, 3, 4, 1, 1}, NOTES[6] = {0, 0, 0, 0, 1, 2};
      static float base[S1B];
      int fired = 0, reps = 0, shown = 0, ctl = 0, diff[6] = {0};
      for (int c = 0; c < 6; c++) for (int run = 0; run < 2; run++) {
          AEffect *g = open_plugin(); s1_begin();
          gset(g, "retrig", MODE[c]); gset(g, "trig_notes", NOTES[c]); gset(g, "d1_rate", 0);
          s1_play(0.0);
          if (run) { atomic_store(&cnt_fx, g); for (int i = 0; i < 1024; i++) atomic_store(&auto_cnt[i], 0); }
          for (int k = 0; k < 75; k++) {
              s1_run(g, 12);
              if (!run) continue;
              usleep(33 * 1000);
              if (k == 15) shown += s4_reps();
          }
          if (run) for (int i = 0; i < 1024; i++) atomic_store(&auto_cnt[i], 0);
          int n0 = R1.n;
          if (run) s4_midi(g, c == 5 ? 0x92 : 0x90, 60, 100);
          for (int k = 0; k < 30; k++) {
              s1_run(g, 12);
              if (!run) continue;
              if (k == 2) s4_midi(g, c == 5 ? 0x82 : 0x80, 60, 0);
              usleep(33 * 1000);
          }
          if (!run) { for (int i = 0; i < R1.n; i++) base[i] = R1.mod[0][i]; g->d(g, effClose, 0, 0, 0, 0); continue; }
          for (int i = n0; i < R1.n; i++) diff[c] += base[i] != R1.mod[0][i];
          fired += diff[c] > 50;
          reps += s4_reps();
          if (c == 5) {                                    /* the counter hears: a change of a derived key reports */
              for (int i = 0; i < 1024; i++) atomic_store(&auto_cnt[i], 0);
              gset(g, "d2_format", 2); gset(g, "d2_view", 2);
              for (int b = 0; b < 100; b++) g->pr(g, 0, o, 128);
              ctl = atomic_load(&auto_cnt[P("d2_outfmt")]);
          }
          atomic_store(&cnt_fx, NULL);
          g->d(g, effClose, 0, 0, 0, 0);
      }
      CHECK(fired == 6 && reps == 0, "trig T12 MIDI Learn, the page closed: a note moves the output in %d of 6 cases (want 6: "
            "Retrig, Hold, One-shot, Half, FIRST NOTE, ONE NOTE on channel 3; blocks moved %d %d %d %d %d %d), and the plugin "
            "reports %d parameter changes in the second after the note (want 0)", fired, diff[0], diff[1], diff[2], diff[3],
            diff[4], diff[5], reps);
      CHECK(shown > 0 && ctl > 0, "trig T12 fail controls: while the page is shown (the first 0.5 s) the plugin reports (%d "
            "reports in the 6 cases, want 1 or more); a change of D2's Format and view reports its derived key (%d, want 1 or "
            "more)", shown, ctl); }
    /* T13 FREE stalls at Center while stopped (device, 2026-12-11, 0.5.8 .so 62ae1bf3): Retrig, D1 Depth 70 Center 55,
     * Fade 0.5 (TEMPO shows OFF: under the first of its 11 steps). TEMPO plays with 4 notes, an MPC stop, a host set of
     * Sync FREE (Rate 360: 0.158 Hz), a set of D1 CC, then 10 s stopped. D1 must swing around Center, as with Fade 0:
     * Depth 70 at 0.158 Hz reaches 0.20 and 0.90. 0.5.8 read 0.5 as a Fade OUT of 0.5 s in FREE and held 0.55. The second
     * run is the same from a new instance in FREE, stopped, with no note. The texts of Fade 0.5: OFF in both syncs. Fail
     * control: a real Fade OUT (2: OUT 1.20 s in FREE) parks D1 at Center, so the measure sees a stall. */
    { double lo[3], hi[3]; char tx[2][32];
      for (int run = 0; run < 3; run++) {
          AEffect *g = open_plugin(); s1_begin();
          gset(g, "retrig", 1); gset(g, "d1_depth", 70); gset(g, "d1_center", 55); gset(g, "rate", 360);
          gset(g, "fade", run == 2 ? 2.0 : 0.5);
          if (run == 0) display(g, P("fade"), tx[0]);
          if (run != 1) {
              s1_play(0.0); s1_run(g, 200);
              for (int k = 0; k < 4; k++) { s1_note(g); s1_run(g, 150); s4_midi(g, 0x80, 60, 0); s1_run(g, 50); }
          }
          s1_stop_mpc(); s1_run(g, 50);
          gset(g, "sync", 1); s1_run(g, 20); gset(g, "d1_cc", 5);
          if (run == 0) display(g, P("fade"), tx[1]);
          s1_run(g, 800);                                  /* 2.3 s: past the control's Fade OUT from the last cycle start */
          int n0 = R1.n; s1_run(g, (int)(10.0 * 44100 / 128));
          lo[run] = 9; hi[run] = -9;
          for (int i = n0; i < R1.n; i++) {
              if (R1.mod[0][i] < lo[run]) lo[run] = R1.mod[0][i];
              if (R1.mod[0][i] > hi[run]) hi[run] = R1.mod[0][i];
          }
          g->d(g, effClose, 0, 0, 0, 0);
      }
      CHECK(lo[0] < 0.21 && hi[0] > 0.89 && lo[1] < 0.21 && hi[1] > 0.89 && !strcmp(tx[0], "OFF") && !strcmp(tx[1], "OFF"),
            "trig T13 FREE stalls at Center while stopped: Fade 0.5 (\"%s\" in TEMPO, \"%s\" in FREE, want OFF and OFF); "
            "after TEMPO play with notes, a stop and Sync FREE, D1 over 10 s stopped reads %.4f .. %.4f; FREE from the start "
            "%.4f .. %.4f (want 0.20 .. 0.90 each)", tx[0], tx[1], lo[0], hi[0], lo[1], hi[1]);
      CHECK(fabs(lo[2] - 0.55) < 1e-6 && fabs(hi[2] - 0.55) < 1e-6, "trig T13 fail control: a Fade OUT of 1.20 s in FREE holds "
            "D1 at Center: %.4f .. %.4f (want 0.55 .. 0.55)", lo[2], hi[2]); }
    ti = keep;
}

/* ---- 0.4.9: Min stays below Max (the owner, 2026-12-08) ----
 * A set of dN_min at or above dN_max stops at dN_max - 1, a set of dN_max at or below dN_min stops at dN_min + 1, and
 * the other one does not move. The host hears the kept value (audioMasterAutomate after the quiet time). A state chunk
 * loads as saved, and a pair with Min at or above Max loads as Min = Max - 1 (Max > 0), else Max = Min + 1.
 * Fail controls: a model without the stop (the value as set) is off in every stop case; a set that the stop does not
 * touch sends no report; a chunk with Min above the loader's Max loads as saved. */
static double mm_get(AEffect *g, const char *key) { return g->getP(g, P(key)) * 100.0; }
static int mm_is(double got, double want) { return fabs(got - want) < 1e-3; }
/* the chunk ch with "key=<old>" set to "key=<val>" */
static void chunk_set(char *ch, int cap, const char *key, double val) {
    char tok[40], out[8192]; snprintf(tok, sizeof tok, ";%s=", key);
    char *a = strstr(ch, tok); if (!a) return;
    char *b = strchr(a + 1, ';'); if (!b) return;
    snprintf(out, sizeof out, "%.*s%s%g%s", (int)(a - ch), ch, tok, val, b);
    snprintf(ch, cap, "%s", out);
}
static void minmax_stop_checks(void) {
    AEffect *g = open_plugin();
    char k_min[16], k_max[16];
    int bad = 0, nostop = 0, rep_ok = 0, quiet = 0, nudge = 0, other = 0;
    double got[NDEST][5];
    for (int b = 0; b < 400; b++) g->pr(g, 0, o, 128);    /* past the report's quiet time from the start */
    atomic_store(&cnt_fx, g);
    for (int d = 0; d < NDEST; d++) {
        snprintf(k_min, sizeof k_min, "d%d_min", d + 1); snprintf(k_max, sizeof k_max, "d%d_max", d + 1);
        int pm = P(k_min), px = P(k_max);
        gset(g, k_min, 30); gset(g, k_max, 70);
        for (int b = 0; b < 100; b++) g->pr(g, 0, o, 128);
        /* a set that the stop does not touch: no report */
        for (int i = 0; i < 1024; i++) atomic_store(&auto_cnt[i], 0);
        gset(g, k_min, 40); gset(g, k_min, 30); gset(g, k_max, 60); gset(g, k_max, 70);
        for (int b = 0; b < 100; b++) g->pr(g, 0, o, 128);
        quiet += atomic_load(&auto_cnt[pm]) == 0 && atomic_load(&auto_cnt[px]) == 0;
        /* Min above Max: stops at Max - 1, Max stays; reported once with the kept value */
        for (int i = 0; i < 1024; i++) atomic_store(&auto_cnt[i], 0);
        gset(g, k_min, 85); got[d][0] = mm_get(g, k_min); other += mm_is(mm_get(g, k_max), 70);
        for (int b = 0; b < 100; b++) g->pr(g, 0, o, 128);
        rep_ok += atomic_load(&auto_cnt[pm]) == 1 && fabsf(atomic_load(&auto_last[pm]) - 0.69f) < 1e-5f && atomic_load(&auto_cnt[px]) == 0;
        gset(g, k_min, 30);
        /* Max below Min: stops at Min + 1, Min stays */
        for (int i = 0; i < 1024; i++) atomic_store(&auto_cnt[i], 0);
        gset(g, k_max, 10); got[d][1] = mm_get(g, k_max); other += mm_is(mm_get(g, k_min), 30);
        for (int b = 0; b < 100; b++) g->pr(g, 0, o, 128);
        rep_ok += atomic_load(&auto_cnt[px]) == 1 && fabsf(atomic_load(&auto_last[px]) - 0.31f) < 1e-5f && atomic_load(&auto_cnt[pm]) == 0;
        gset(g, k_max, 70);
        /* equal values are refused, both ways */
        gset(g, k_min, 70); got[d][2] = mm_get(g, k_min); gset(g, k_min, 30);
        gset(g, k_max, 30); got[d][3] = mm_get(g, k_max); gset(g, k_max, 70);
        /* a Q-Link event past Max: the value read back + 1/128 (0.78) at Min 69.5 */
        gset(g, k_min, 69.5); g->setP(g, pm, g->getP(g, pm) + 1.0f / 128); got[d][4] = mm_get(g, k_min); gset(g, k_min, 30);
        bad += !mm_is(got[d][0], 69) || !mm_is(got[d][1], 31) || !mm_is(got[d][2], 69) || !mm_is(got[d][3], 31)
               || !mm_is(got[d][4], 69);
        nostop += !mm_is(got[d][0], 85) && !mm_is(got[d][1], 10) && !mm_is(got[d][2], 70) && !mm_is(got[d][3], 30);
        nudge += mm_is(got[d][4], 69);
    }
    for (int b = 0; b < 100; b++) g->pr(g, 0, o, 128);
    CHECK(bad == 0 && other == 2 * NDEST && rep_ok == 2 * NDEST && nudge == NDEST,
          "0.4.9 Min below Max: at Min 30 / Max 70, Min set to 85 keeps %.0f, Max set to 10 keeps %.0f, Min set to 70 keeps "
          "%.0f, Max set to 30 keeps %.0f, a Q-Link event from Min 69.5 keeps %.1f (D1; want 69, 31, 69, 31, 69); %d of 4 "
          "destinations off (want 0); the other control unmoved %d of 8, each stop reported once with the kept value %d of 8 "
          "(want 8, 8)", got[0][0], got[0][1], got[0][2], got[0][3], got[0][4], bad, other, rep_ok);
    CHECK(nostop == NDEST && quiet == NDEST, "0.4.9 Min below Max fail controls: a model without the stop (the value as "
          "set) is off on %d of 4 destinations in all 4 cases (want 4); sets inside the range send no report on %d of 4 "
          "(want 4)", nostop, quiet);

    /* the state chunk: Min above Max loads as Min = Max - 1, Max 0 as Max = Min + 1, Min = Max as Min = Max - 1, Min 100
     * with Max 0 as 99/100; each mended value reported. A valid pair above the loader's Max loads as saved. */
    char ch[8192];
    gset(g, "d1_min", 30); gset(g, "d1_max", 70);
    int len = get_chunk(g, ch, sizeof ch);
    (void)len;
    static const double CM[NDEST][2] = {{80, 40}, {50, 0}, {60, 60}, {100, 0}}, WANT[NDEST][2] = {{39, 40}, {50, 51}, {59, 60}, {99, 100}};
    for (int d = 0; d < NDEST; d++) {
        snprintf(k_min, sizeof k_min, "d%d_min", d + 1); snprintf(k_max, sizeof k_max, "d%d_max", d + 1);
        chunk_set(ch, sizeof ch, k_min, CM[d][0]); chunk_set(ch, sizeof ch, k_max, CM[d][1]);
    }
    AEffect *h = open_plugin();
    for (int b = 0; b < 400; b++) h->pr(h, 0, o, 128);
    atomic_store(&cnt_fx, h);
    for (int i = 0; i < 1024; i++) atomic_store(&auto_cnt[i], 0);
    h->d(h, effSetChunk, 0, (int)strlen(ch) + 1, ch, 0);
    for (int b = 0; b < 100; b++) h->pr(h, 0, o, 128);
    int cbad = 0, crep = 0, asis = 0;
    for (int d = 0; d < NDEST; d++) {
        snprintf(k_min, sizeof k_min, "d%d_min", d + 1); snprintf(k_max, sizeof k_max, "d%d_max", d + 1);
        double mn = mm_get(h, k_min), mx = mm_get(h, k_max);
        cbad += !mm_is(mn, WANT[d][0]) || !mm_is(mx, WANT[d][1]);
        asis += mm_is(mn, CM[d][0]) && mm_is(mx, CM[d][1]);
        int pm = P(k_min), px = P(k_max), mm = WANT[d][0] != CM[d][0], xm = WANT[d][1] != CM[d][1];
        crep += atomic_load(&auto_cnt[pm]) == mm && atomic_load(&auto_cnt[px]) == xm
                && (!mm || fabsf(atomic_load(&auto_last[pm]) - (float)(WANT[d][0] / 100)) < 1e-5f)
                && (!xm || fabsf(atomic_load(&auto_last[px]) - (float)(WANT[d][1] / 100)) < 1e-5f);
    }
    /* a valid pair above the loader's own Max loads as saved (the chunk first sets the defaults 0/100); a stop while
     * loading would have loaded 80/40 above as 80/81, not 39/40 */
    gset(h, "d1_min", 30); gset(h, "d1_max", 70);
    chunk_set(ch, sizeof ch, "d1_min", 80); chunk_set(ch, sizeof ch, "d1_max", 90);
    h->d(h, effSetChunk, 0, (int)strlen(ch) + 1, ch, 0);
    double c_mn = mm_get(h, "d1_min"), c_mx = mm_get(h, "d1_max");
    atomic_store(&cnt_fx, NULL);
    CHECK(cbad == 0 && crep == NDEST && mm_is(c_mn, 80) && mm_is(c_mx, 90),
          "0.4.9 Min below Max, state chunk: Min/Max 80/40, 50/0, 60/60, 100/0 load as 39/40, 50/51, 59/60, 99/100 (%d of 4 "
          "off, want 0), each mended value reported once and nothing else (%d of 4, want 4); 80/90 into an instance at 30/70 "
          "loads as %.0f/%.0f (want 80/90)", cbad, crep, c_mn, c_mx);
    CHECK(asis == 0, "0.4.9 Min below Max, state chunk fail control: a load as saved would match %d of 4 (want 0)", asis);
    g->d(g, effClose, 0, 0, 0, 0); h->d(h, effClose, 0, 0, 0, 0);
}

static void stop_hold_checks(void) {
    const double TOL = 2e-6, PH = 30.0 / 360.0;   /* Phase 30 */
    TI keep = ti;

    /* TEMPO, a cycle of 1 beat, D1 7-bit, Phase 30, Log On. Stopped before the first play (ppq 0.3 as reported), play
     * from 0 to about 5.3 beats, STOP for 20 blocks, a RESET at the stop, 20 more blocks, then the resume at the
     * standing position. */
    { AEffect *g = open_plugin(); s1_begin();
      unlink("/tmp/swlt.log");
      g->setP(g, P("log"), 1.0f);
      gset(g, "max_rate", 3); gset(g, "phase", 30);
      usleep(300 * 1000);                                    /* the writer opens the log */
      ti.tempo = 120; ti.ppqPos = 0.3; ti.flags = kTempoValid | kPpqValid; s1_run(g, 10);
      int pre = 0;
      for (int i = 0; i < 10; i++) pre += fabs(R1.mod[0][i] - s1_model(0.3 + PH, 0, 100, 50, 0, 0, 100, 0)) > TOL;
      s1_play(0.0);
      for (int k = 0; k < 913; k += 100) { s1_run(g, k + 100 > 913 ? 913 - k : 100); usleep(20 * 1000); }
      int lp = R1.n - 1;                                     /* the last playing block */
      double stand = R1.ppq[lp] + S1_BEATS;
      double held = s1_model(stand + PH, 0, 100, 50, 0, 0, 100, 0), old = s1_model(0.0 + PH, 0, 100, 50, 0, 0, 100, 0);
      int hv = (int)lround(held * 127), ov = (int)lround(old * 127);
      s1_stop_mpc(); int s0 = R1.n; s1_run(g, 20);
      int moved = 0, sends = 0, off = 0, ctl = 0;
      for (int i = s0; i < R1.n; i++) {
          sends += R1.sent[0][i];
          moved += R1.sent[0][i] && R1.val[0][i] != hv;
          off += fabs(R1.mod[0][i] - held) > TOL || R1.mod[0][i] != R1.mod[0][s0];
          ctl += fabs(R1.mod[0][i] - s1_model(R1.ppq[i] + PH, 0, 100, 50, 0, 0, 100, 0)) > TOL;   /* ppq 0: the old rule */
      }
      CHECK(pre == 0, "stop hold: before the first play the phase follows the song position as reported (0.3: %d of 10 "
            "blocks off, want 0)", pre);
      CHECK(moved == 0 && sends <= 1 && off == 0, "stop hold TEMPO: play to beat %.4f, STOP with the host at ppq 0 for 20 "
            "blocks: %d sends of a new value (want 0; %d sends in all, want at most 1: a value the Max Rate gate held), "
            "\"+ D1 Mod\" off the standing value %.6f or not constant in %d blocks (want 0)", stand, moved, sends, held, off);
      CHECK(ctl == R1.n - s0 && hv != ov && fabs(held - old) > 0.01, "stop hold fail control: the old rule (phase from ppq 0 "
            "while stopped) is off in %d of %d blocks and sends %d instead of %d at the STOP", ctl, R1.n - s0, ov, hv);
      /* a RESET at the stop: the cycle start goes to the standing position, so the phase is 0 + Phase */
      int r0 = R1.n; s1_reset(g); s1_run(g, 20);
      double rv = s1_model(0.0 + PH, 0, 100, 50, 0, 0, 100, 0);
      int roff = 0;
      for (int i = r0; i < R1.n; i++) roff += fabs(R1.mod[0][i] - rv) > TOL;
      int first = R1.sent[0][r0] && R1.val[0][r0] == (int)lround(rv * 127);
      CHECK(first && roff == 0 && (int)lround(rv * 127) != hv, "stop hold RESET at the stop: the next block sends %d (want "
            "%d, the value at phase 0 + Phase), \"+ D1 Mod\" off it in %d of 20 blocks (want 0)",
            R1.sent[0][r0] ? R1.val[0][r0] : -1, (int)lround(rv * 127), roff);
      /* the resume at the standing position: the play start puts the cycle start back to 0 */
      s1_play(stand); int p0 = R1.n; s1_run(g, 172);
      int poff = 0, pctl = 0;
      for (int i = p0; i < R1.n; i++) {
          poff += fabs(R1.mod[0][i] - s1_model(R1.ppq[i] + PH, 0, 100, 50, 0, 0, 100, 0)) > TOL;
          pctl += fabs(R1.mod[0][i] - s1_model(R1.ppq[i] - stand + PH, 0, 100, 50, 0, 0, 100, 0)) > TOL;
      }
      CHECK(poff == 0 && pctl > 100, "stop hold resume at beat %.4f: the cycle start back at 0, %d of %d blocks off the model "
            "(want 0; with the cycle start kept at the stop: %d off)", stand, poff, R1.n - p0, pctl);
      g->setP(g, P("log"), 0.0f);
      usleep(300 * 1000);
      char want_stop[48], want_trig[96];
      snprintf(want_stop, sizeof want_stop, " ppq=0.0000 stand=%.4f", stand);
      snprintf(want_trig, sizeof want_trig, "src=param mode=free sync=tempo ppq=%.4f start=%.4f", stand, stand);
      int stop_ok = 0, trig_ok = 0, play_ok = 0;
      FILE *lf = fopen("/tmp/swlt.log", "r"); char ll[256];
      while (lf && fgets(ll, sizeof ll, lf)) {
          if (!strncmp(ll, "STOP ", 5)) stop_ok += strstr(ll, want_stop) != NULL;
          if (!strncmp(ll, "TRIG ", 5) && strstr(ll, want_trig)) trig_ok++;
          if (!strncmp(ll, "TRIG ", 5) && strstr(ll, "src=play") && strstr(ll, " start=0.0000")) play_ok++;
      }
      if (lf) fclose(lf);
      CHECK(stop_ok == 1 && trig_ok == 1 && play_ok == 2, "stop hold log: the STOP line has the host's ppq 0 and stand=%.4f "
            "(%d, want 1), the RESET's TRIG line has ppq and start at the standing position (%d, want 1), the two play "
            "starts' TRIG lines start=0 (%d, want 2)", stand, stop_ok, trig_ok, play_ok);
      g->d(g, effClose, 0, 0, 0, 0); }

    /* One-shot, stopped mid-shot: the output waits at the shot's value of the standing position until play, and the
     * resume returns it to the rest (the stage 1 rule of a play start) */
    { AEffect *g = open_plugin(); s1_begin();
      gset(g, "max_rate", 3); gset(g, "retrig", 3);
      s1_play(0.0); s1_run(g, 345);
      int n0 = R1.n; s1_note(g); s1_run(g, 43);              /* a quarter beat into the shot */
      double stand = R1.ppq[R1.n - 1] + S1_BEATS;
      s1_t sh = {R1.ppq[n0], 1, 100, 50, 0, 0, 100, 0, 1.0}, rest = {1e9, 1, 100, 50, 0, 0, 100, 0, 1.0};
      double wait = s1_model(stand - R1.ppq[n0], 0, 100, 50, 0, 0, 100, 0), rv = s1_tempo(0, &rest);
      s1_stop_mpc(); int s0 = R1.n; s1_run(g, 40);
      int off = 0, moved = 0, ctl = 0;
      for (int i = s0; i < R1.n; i++) {
          off += fabs(R1.mod[0][i] - wait) > TOL;
          moved += R1.sent[0][i] && R1.val[0][i] != (int)lround(wait * 127);
          /* the control: a shot that runs on through the stop, as if the song position moved */
          double c = stand + (i - s0) * S1_BEATS - sh.start;
          ctl += fabs(R1.mod[0][i] - s1_model(c, 0, 100, 50, 0, 0, 100, 0)) > TOL;
      }
      s1_play(stand); int p0 = R1.n; s1_run(g, 86);
      int back = s1_miss(0, p0, R1.n, s1_tempo, &rest, TOL);
      CHECK(off == 0 && moved == 0 && back == 0 && fabs(wait - rv) > 0.01, "stop hold One-shot: stopped a quarter beat into "
            "the shot, \"+ D1 Mod\" waits at %.6f (%d of 40 blocks off, %d sends of another value, want 0); the resume "
            "rests at %.6f (%d off)", wait, off, moved, rv, back);
      CHECK(ctl >= 39, "stop hold One-shot fail control: a shot that runs on through the stop is off in %d of 40 "
            "stopped blocks (want all but the first)", ctl);
      g->d(g, effClose, 0, 0, 0, 0); }
    ti = keep;
}

/* ---- the page wakes of 0.5.6: the read wake and the TRACE wake, no probe (device runs TR and TR2, 2026-12-09) ----
 * Each case on a new instance, Sync FREE, the LFO running, Log On, with the stand-in for MPC's main thread in the
 * device's way (mm_view): it reads a parameter only after a report of it, and only if its view shows it.
 *   P1 tap: view LFO, Trace LIVE then OFF. Only text cells change, and no view shows them, so the page hides 1.5 to 3 s
 *      after OFF and the window stays empty (the rule, as run TR found it). A set of Trace LIVE wakes the page: within
 *      3 ticks the stand-in has the LFO window's columns, and the log says "wake=write".
 *   P2 tab switch: view LFO, Trace OFF, hidden; then view DEST1 and the stand-in does what MPC does on a switch of tab
 *      (run TR2): it reads the names of the new view's parameters once, 111 of them (MM_TAB: fewer than the 200 of a
 *      name burst). The page is shown within 0.2 s with "wake=read", and then the D1 VALUE cells that the stand-in has
 *      follow the engine's (Steps 3, 3.6 s a cycle: a new D1 value each 1.2 s, so the shown page stays shown).
 *   P3 closed: view CLOSED, Trace LIVE: hidden about 1.5 s after the start, still hidden 5 s later, and no report of a
 *      screen parameter while hidden (as 0.5.4). P3b: then one name read of MPC 3 Main wakes it ("wake=read").
 *   P4 the known gap (engine.c, the page rule): view DEST1, Trace OFF, D1's text slower than 1.5 s (D1 Rate x1/4: a new
 *      value each 4.8 s) and D2's fast (D2 On, Rate x4). The page hides, stays hidden, and the D1 VALUE cells of the
 *      stand-in stand still while D1's MIDI output moves on. A hard check of the behaviour of 0.5.6, so that a change
 *      shows: if it fails, update the known gap in engine.c and README.md with it.
 * Fail controls (build.sh test): a build with SWLT_NO_READ_WAKE fails P2 and P3b, one with SWLT_NO_WRITE_WAKE fails P1. */
typedef struct { double t; char kind; char wake[8]; unsigned names; } pgline_t;
/* the PAGE lines of /tmp/swlt.log, and the times of D1's SEND lines */
static int pg_log(pgline_t *pl, int max, double *s1, int *ns1, int maxs) {
    FILE *f = fopen("/tmp/swlt.log", "r");
    char line[512];
    int n = 0;
    *ns1 = 0;
    while (f && fgets(line, sizeof line, f)) {
        double t;
        if (!strncmp(line, "PAGE  t=", 8) && n < max && sscanf(line + 8, "%lf", &t) == 1) {
            const char *w = strstr(line, " wake="), *nm = strstr(line, " names=");
            pl[n].t = t; pl[n].kind = strstr(line, " shown ") ? 's' : 'h';
            pl[n].names = nm ? (unsigned)strtoul(nm + 7, NULL, 10) : 0;
            snprintf(pl[n].wake, sizeof pl[n].wake, "%.*s", w ? (int)strcspn(w + 6, " \n") : 1, w ? w + 6 : "-");
            n++;
        } else if (!strncmp(line, "SEND  t=", 8) && strstr(line, " d=1 ") && *ns1 < maxs && sscanf(line + 8, "%lf", &t) == 1)
            s1[(*ns1)++] = t;
    }
    if (f) fclose(f);
    return n;
}
static double mono_s(void) { return mono_us() / 1e6; }
static int seen_nonzero(int p0, int n) { int k = 0; for (int i = 0; i < n; i++) k += atomic_load(&dev_seen[p0 + i]) != 0.0f; return k; }
static void seen_text(int p0, int n, char *out) {
    static const char G[] = " 0123456789./!-:?abcdefghijklmnopqrstuvwxyzBNPR";
    for (int c = 0; c < n; c++) {
        int g = (int)lround(atomic_load(&dev_seen[p0 + c]) * (sizeof G - 2));
        out[c] = g >= 0 && g < (int)sizeof G - 1 ? G[g] : '#';
    }
    out[n] = 0;
}
static AEffect *pp_open(int view) {
    unlink("/tmp/swlt.log");
    for (int i = 0; i < 1024; i++) { atomic_store(&dev_dirty[i], 0); atomic_store(&dev_seen[i], 0.0f); }
    AEffect *e = open_plugin();
    atomic_store(&rep_fx, e);
    atomic_store(&mm_fx, e); atomic_store(&mm_view, view);
    e->setP(e, P_LOG, 1.0f);
    e->setP(e, P_SYNC, 1.0f);                      /* Free */
    e->setP(e, P("trace"), 0.0f);                  /* Live, whatever swlt.prefs says */
    return e;
}
static void pp_close(AEffect *e) {
    atomic_store(&rep_fx, NULL);
    atomic_store(&mm_view, MV_CLOSED);             /* the stand-in stops reading it */
    usleep(60 * 1000);
    e->d(e, effClose, 0, 0, 0, 0);                 /* joins the log worker: the log is complete */
}
/* the D1 text slow or fast against PAGE_HIDE_S: 3.6 s a cycle and Steps 3, a new value each 1.2 s at D1 Rate x1 */
static void pp_steps(AEffect *e) {
    e->setP(e, P("rate_band"), 0.0f);            /* Normal: 600 + v / 3 abs units */
    e->setP(e, P_RATE, 433.1f / 900.0f);         /* 10^(744.37 / 100 - 8) = 0.278 Hz: 3.6 s a cycle */
    e->setP(e, P("steps"), 2.0f / 31.0f);        /* Steps 3 */
}
static void page_wake_checks(void) {
    v_lw = P("lw_01"); v_lp = P("lp_01"); v_lpos = P("lpos"); v_t1 = P("d1_t01"); v_vc1 = P("d1_vc01");
    mm_tab_n = 0;                                  /* the Dest 1 tab: the first 111 parameters of D1 */
    for (int i = 0; i < NP && mm_tab_n < 111; i++) if (!strncmp(PARAMS[i].key, "d1_", 3)) mm_tab[mm_tab_n++] = i;
    int TR = P("trace");
    pthread_t mm;
    ti.flags = kTempoValid;                        /* the transport stops; Free runs on */
    atomic_store(&mm_quit, 0); atomic_store(&mm_page, 0); atomic_store(&mm_view, MV_CLOSED);
    if (pthread_create(&mm, NULL, mm_thread, NULL)) { CHECK(0, "page P: no stand-in thread"); return; }
    static pgline_t pl[64];
    static double s1[4096];
    int npl, ns1;

    /* P1 */
    { AEffect *e = pp_open(MV_LFO);
      double t0 = mono_s();
      while (mono_s() - t0 < 1.5) rt_tick(e);
      int lw_live = seen_nonzero(v_lw, 64);
      double t_off = mono_s();
      e->setP(e, TR, 1.0f);                        /* Off */
      while (mono_s() - t_off < 3.5) rt_tick(e);
      int lw_off = seen_nonzero(v_lw, 64);
      double t_tap = mono_s();
      e->setP(e, TR, 0.0f);                        /* Live */
      int ticks = 0, lw_on = 0;
      while (ticks < 3 && lw_on < 60) { rt_tick(e); ticks++; lw_on = seen_nonzero(v_lw, 64); }
      for (int k = 0; k < 15; k++) rt_tick(e);
      pp_close(e);
      npl = pg_log(pl, 64, s1, &ns1, 4096);
      double t_h = 0, t_s = 0; int early = 0; const char *wake = "none";
      for (int i = 0; i < npl; i++) {
          if (pl[i].kind == 'h' && pl[i].t > t_off && !t_h) t_h = pl[i].t;
          if (pl[i].kind == 's' && pl[i].t > t_off && pl[i].t < t_tap) early++;
          if (pl[i].kind == 's' && pl[i].t >= t_tap && !t_s) { t_s = pl[i].t; wake = pl[i].wake; }
      }
      CHECK(lw_live >= 60 && lw_off == 0 && t_h > 0 && t_h - t_off >= 1.5 && t_h - t_off <= 3.0 && early == 0,
            "page P1 the rule: view LFO, Trace LIVE: the stand-in has %d of 64 window columns (want 60 or more); after OFF %d "
            "(want 0), hidden %.2f s after OFF (want 1.5 to 3), %d wake(s) before the tap (want 0)", lw_live, lw_off,
            t_h > 0 ? t_h - t_off : -1.0, early);
      CHECK(lw_on >= 60 && t_s > 0 && t_s - t_tap <= 0.2 && !strcmp(wake, "write"),
            "page P1 tap: Trace LIVE set while hidden: in %d tick(s) the stand-in has %d of 64 window columns (want 60 or more "
            "within 3), shown %.2f s after the set (want 0.2 or less) with wake=%s (want write)",
            ticks, lw_on, t_s > 0 ? t_s - t_tap : -1.0, wake); }

    /* P2 */
    { AEffect *e = pp_open(MV_LFO);
      int VC = v_vc1;
      pp_steps(e);
      e->setP(e, TR, 1.0f);                        /* Off */
      double t_off = mono_s();
      while (mono_s() - t_off < 3.0) rt_tick(e);
      double t_sw = mono_s();
      atomic_store(&mm_view, MV_DEST1);
      mm_do(MM_TAB);                               /* the switch of tab: MPC reads the names of the new view */
      char seen[16], eng[16], last[16] = "";
      int run = 0, worst = 0, changes = 0, samples = 0;
      while (mono_s() - t_sw < 4.0) {
          rt_tick(e);
          if (mono_s() - t_sw < 0.5) continue;
          seen_text(VC, 10, seen); cells_text(e, VC, 10, eng);
          samples++;
          run = strcmp(seen, eng) ? run + 1 : 0;
          if (run > worst) worst = run;
          if (last[0] && strcmp(seen, last)) changes++;
          snprintf(last, sizeof last, "%s", seen);
      }
      pp_close(e);
      npl = pg_log(pl, 64, s1, &ns1, 4096);
      double t_h = 0, t_s = 0; unsigned names = 0; int rehid = 0; const char *wake = "none";
      for (int i = 0; i < npl; i++) {
          if (pl[i].kind == 'h' && pl[i].t > t_off && pl[i].t < t_sw) t_h = pl[i].t;
          if (pl[i].kind == 's' && pl[i].t > t_sw && !t_s) { t_s = pl[i].t; wake = pl[i].wake; names = pl[i].names; }
          if (pl[i].kind == 'h' && t_s && pl[i].t > t_s) rehid++;
      }
      CHECK(t_h > 0 && t_s > 0 && t_s - t_sw <= 0.2 && !strcmp(wake, "read") && rehid == 0,
            "page P2 tab switch: view LFO, Trace OFF: hidden %.2f s after OFF (want before the switch at %.2f s); view DEST1 "
            "and %d name reads: shown %.2f s after the switch (want 0.2 or less) with wake=%s names=%u (want read), hidden "
            "again %d time(s) (want 0)", t_h > 0 ? t_h - t_off : -1.0, t_sw - t_off, mm_tab_n,
            t_s > 0 ? t_s - t_sw : -1.0, wake, names, rehid);
      CHECK(samples >= 60 && changes >= 2 && worst <= 3,
            "page P2 tab switch: from 0.5 to 4 s after the switch the D1 VALUE cells of the stand-in follow the engine's: %d "
            "samples (want 60 or more), %d changes seen (want 2 or more), at most %d samples in a row differ (want 3 or "
            "less), last \"%s\"", samples, changes, worst, last); }

    /* P3 and P3b */
    { AEffect *e = pp_open(MV_CLOSED);
      double t0 = mono_s();
      while (mono_s() - t0 < 7.0) rt_tick(e);
      double t_rd = mono_s();
      mm_do(MM_ONE);
      for (int k = 0; k < 9; k++) rt_tick(e);
      pp_close(e);
      npl = pg_log(pl, 64, s1, &ns1, 4096);
      double t_h = 0, t_s = 0; int early = 0; const char *wake = "none";
      for (int i = 0; i < npl; i++) {
          if (pl[i].kind == 'h' && !t_h) t_h = pl[i].t;
          if (pl[i].kind == 's' && pl[i].t < t_rd) early++;
          if (pl[i].kind == 's' && pl[i].t >= t_rd && !t_s) { t_s = pl[i].t; wake = pl[i].wake; }
      }
      /* the hide tick's own reports go out with it (engine.c page_changed): count the ticks that start 0.1 s later */
      int nb = 0;
      for (int k = 0; k < atomic_load(&bu_n) && k < NBURST; k++) {
          long a = atomic_load(&bu_t0[k]);
          nb += t_h > 0 && a > (long)((t_h + 0.1) * 1e6) && a < (long)(t_rd * 1e6);
      }
      double hid = t_h > 0 ? t_rd - t_h : 0;
      CHECK(t_h > 0 && t_h - t0 >= 1.3 && t_h - t0 <= 3.0 && early == 0 && hid >= 5.0 && nb == 0,
            "page P3 closed: view CLOSED, Trace LIVE: hidden %.2f s after the start (want about 1.5), still hidden %.1f s later "
            "(%d wakes, want 0); while hidden the screen is reported in %d ticks (want 0)", t_h > 0 ? t_h - t0 : -1.0, hid,
            early, nb);
      CHECK(t_s > 0 && t_s - t_rd <= 0.2 && !strcmp(wake, "read"),
            "page P3b: one name read of MPC 3 Main wakes the hidden page (since 0.5.5): shown %.2f s after the read (want 0.2 "
            "or less) with wake=%s (want read)", t_s > 0 ? t_s - t_rd : -1.0, wake); }

    /* P4 */
    { AEffect *e = pp_open(MV_DEST1);
      int VC = v_vc1;
      pp_steps(e);
      e->setP(e, PD(0, "rate"), 0.0f);             /* D1 x1/4: a new D1 value each 4.8 s */
      e->setP(e, PD(1, "on"), 1.0f);
      e->setP(e, PD(1, "rate"), 1.0f);             /* D2 x4: a new D2 value each 0.3 s */
      e->setP(e, TR, 1.0f);                        /* Off */
      double t_off = mono_s(), t_seen = 0;
      char seen[16], last[16] = "";
      while (mono_s() - t_off < 15.0) {
          rt_tick(e);
          seen_text(VC, 10, seen);
          if (strcmp(seen, last)) { t_seen = mono_s(); snprintf(last, sizeof last, "%s", seen); }
      }
      pp_close(e);
      npl = pg_log(pl, 64, s1, &ns1, 4096);
      double t_h = 0; int shown_after = 0, sends_after = 0;
      for (int i = 0; i < npl; i++) if (pl[i].kind == 'h' && pl[i].t > t_off && !t_h) t_h = pl[i].t;
      for (int i = 0; i < npl; i++) shown_after += t_h > 0 && pl[i].kind == 's' && pl[i].t > t_h;
      for (int i = 0; i < ns1; i++) sends_after += t_h > 0 && s1[i] > t_h + 0.3;
      CHECK(t_h > 0 && shown_after == 0 && sends_after >= 1 && t_seen < t_h + 0.3,
            "page P4 known gap (expected in 0.5.6): view DEST1, Trace OFF, D1 text slow, D2 fast: hidden %.2f s after OFF "
            "(want a hide), %d wake(s) after it (want 0), %d D1 SEND(s) after it (want 1 or more), the stand-in's D1 VALUE "
            "last changed %.2f s after the hide (want before 0.3 s), last \"%s\"", t_h > 0 ? t_h - t_off : -1.0, shown_after,
            sends_after, t_h > 0 ? t_seen - t_h : -1.0, last); }

    atomic_store(&mm_quit, 1); pthread_join(mm, NULL);
    atomic_store(&mm_view, MV_OLD);
    unlink(PREF_NEW);                              /* the cases set Trace after 2 s, which a new instance would read */
}

/* ---- 0.5.9 (stage 5, the MASTER tab; the build spec of 2026-12-13) ----
 * Each case on new instances, TEMPO at 120 BPM (a cycle of a beat at the defaults) unless named. The expected values
 * come from s1_model and the Level factor written out here (Center + factor x (value - Center)), not from the engine.
 * Each case has a fail control. Two test builds of build.sh: Level that does nothing (SWLT_LEVEL_OFF) must fail M2 and
 * M3 only, Spread that does nothing (SWLT_NO_SPREAD) M4 only.
 * M1 the defaults of the three keys keep the golden SEND list (in main, with the golden list).
 * M2 Level 0: each destination sends its Center. Level 50 %: half the swing around Center.
 * M3 Velocity to Level 100 %: full before any note, a trigger note of velocity 64 gives 64/127 of the swing, 127 full;
 *    a project load (a state chunk) forgets the velocity.
 * M4 Spread 45: destination N is (N - 1) x 45 degrees later. TEMPO against the model; FREE against the run with Spread
 *    0 and the destinations' own Phase 45, 90, 135 (the same sum).
 * M5 Freeze On holds all four and sends nothing new, Off releases; the Dest pads keep their own state, and a destination
 *    that its own pad holds stays held after the master turns off.
 * M6 the meters: while the page shows, the reporter sends "+ Dn Mod" at d1_mod .. d4_mod as the meter's frame (30
 *    frames: engine.c MT_FRAMES), and the last report of each is the frame of its Mod now.
 * M7 MIDI Learn: with the page closed, host writes of Level, Velocity to Level and Spread and notes for 2 s: no report
 *    of any parameter (outputs included) but the written ones. */
#define MT_FR 30
static double m5_lvl(double v, double c, double f) { return c + f * (v - c); }
static void master_checks(void) {
    TI keep = ti;
    static const double DEP[NDEST] = {100, 60, -80, 40}, CEN[NDEST] = {50, 30, 70, 50};
    /* M2 Level 0 and Level 50 %, four destinations; control: the Level 50 run read as Level 100 */
    { int c0 = 0, bad50 = 0, ctl = 0, sent0 = 0, vals0[NDEST] = {-1, -1, -1, -1}, many0 = 0;
      for (int run = 0; run < 2; run++) {
          AEffect *g = open_plugin(); s1_begin();
          gset(g, "max_rate", 3);
          for (int d = 0; d < NDEST; d++) { gset(g, PARAMS[PD(d, "on")].key, 1); gset(g, PARAMS[PD(d, "depth")].key, DEP[d]);
                                            gset(g, PARAMS[PD(d, "center")].key, CEN[d]); }
          gset(g, "level", run ? 50 : 0);
          s1_play(0.0); s1_run(g, 700);
          for (int i = 0; i < R1.n; i++) for (int d = 0; d < NDEST; d++) {
              double full = s1_model(R1.ppq[i], 0, DEP[d], CEN[d], 0, 0, 100, 0);
              if (!run) {
                  c0 += fabs(R1.mod[d][i] - CEN[d] / 100.0) > 2e-6;
                  if (R1.sent[d][i]) { sent0++; if (vals0[d] < 0) vals0[d] = R1.val[d][i]; else many0 += R1.val[d][i] != vals0[d]; }
              } else {
                  bad50 += fabs(R1.mod[d][i] - m5_lvl(full, CEN[d] / 100.0, 0.5)) > 2e-6;
                  ctl += fabs(R1.mod[d][i] - full) > 2e-6;
              }
          }
          g->d(g, effClose, 0, 0, 0, 0);
      }
      CHECK(c0 == 0 && sent0 >= 4 && many0 == 0 && bad50 == 0, "master M2 Level: at 0 each of 4 destinations reads its Center "
            "in 700 blocks (%d reads off, want 0) and sends one value only (%d sends, %d other values, want 4 or more and 0); "
            "at 50 %% the swing is half around Center (%d of 2800 reads off, want 0)", c0, sent0, many0, bad50);
      CHECK(ctl > 1000, "master M2 fail control: the Level 50 %% run read as full swing misses (%d of 2800 reads, want over "
            "1000)", ctl); }
    /* M3 Velocity to Level 100 %, Retrig, D1 at x1: before any note full, a note of velocity 64 at beat ~1.5 gives 64/127
     * from there, a note of 127 full; then a note of 64 and a state chunk: full again. Control: Velocity to Level 0. */
    { int pre = 0, v64 = 0, v127 = 0, ctl = 0, n0 = 0, n1 = 0;
      double a_full = 0, a64 = 0, a_load = 0;
      for (int run = 0; run < 2; run++) {
          AEffect *g = open_plugin(); s1_begin();
          gset(g, "retrig", 1); gset(g, "vel_level", run ? 0 : 100);
          s1_play(0.0); s1_run(g, S4_BEATS(1.5));
          n0 = R1.n; s4_midi(g, 0x90, 60, 64); s1_run(g, S4_BEATS(2.0));
          s4_midi(g, 0x80, 60, 0); n1 = R1.n; s4_midi(g, 0x90, 62, 127); s1_run(g, S4_BEATS(2.0));
          for (int i = 0; i < R1.n; i++) {
              double st = i < n0 ? 0.0 : i < n1 ? R1.ppq[n0] : R1.ppq[n1];
              double full = s1_model(R1.ppq[i] - st, 0, 100, 50, 0, 0, 100, 0);
              double f = i >= n0 && i < n1 ? 64.0 / 127.0 : 1.0;
              int off = fabs(R1.mod[0][i] - m5_lvl(full, 0.5, f)) > 2e-6;
              if (run) { ctl += off; continue; }
              if (i < n0) { pre += off; if (fabs(R1.mod[0][i] - 0.5) > a_full) a_full = fabs(R1.mod[0][i] - 0.5); }
              else if (i < n1) v64 += off;
              else v127 += off;
          }
          if (!run) {                                   /* a note of 64, then the project's own chunk loads */
              char ch[8192];
              s4_midi(g, 0x90, 64, 64); int a = R1.n; s1_run(g, S4_BEATS(1.0));
              for (int i = a; i < R1.n; i++) if (fabs(R1.mod[0][i] - 0.5) > a64) a64 = fabs(R1.mod[0][i] - 0.5);
              int len = get_chunk(g, ch, sizeof ch);
              g->d(g, effSetChunk, 0, len, ch, 0);
              a = R1.n; s1_run(g, S4_BEATS(1.0));
              for (int i = a; i < R1.n; i++) if (fabs(R1.mod[0][i] - 0.5) > a_load) a_load = fabs(R1.mod[0][i] - 0.5);
          }
          g->d(g, effClose, 0, 0, 0, 0);
      }
      CHECK(pre == 0 && v64 == 0 && v127 == 0 && fabs(a64 - a_full * 64.0 / 127.0) < 0.01 && fabs(a_load - a_full) < 0.01,
            "master M3 Velocity to Level 100 %%: before any note full swing (%d reads off), after a note of velocity 64 the "
            "swing is 64/127 = 0.504 of full (%d off), after a note of 127 full (%d off) (want 0, 0, 0); the swing after a "
            "note of 64 %.3f (want %.3f), after a state chunk loads %.3f (want %.3f: full)", pre, v64, v127, a64,
            a_full * 64.0 / 127.0, a_load, a_full);
      CHECK(ctl > 100, "master M3 fail control: Velocity to Level 0 with the same notes misses the velocity reads (%d blocks, "
            "want over 100)", ctl); }
    /* M4 Spread 45, TEMPO (the model) and FREE (the same sum as the destinations' own Phase); controls: Spread 0 */
    { static float a[NDEST][S1B];
      int tb = 0, tctl = 0, fsame = 0, fmoved = 0, fctl = 0, n = 0;
      for (int run = 0; run < 2; run++) {
          AEffect *g = open_plugin(); s1_begin();
          for (int d = 1; d < NDEST; d++) gset(g, PARAMS[PD(d, "on")].key, 1);
          gset(g, "max_rate", 3); gset(g, "spread", run ? 0 : 45);
          s1_play(0.0); s1_run(g, 700);
          for (int i = 0; i < R1.n; i++) for (int d = 1; d < NDEST; d++) {
              int off = fabs(R1.mod[d][i] - s1_model(R1.ppq[i] + d * 45.0 / 360.0, 0, 100, 50, 0, 0, 100, 0)) > 2e-6;
              if (run) tctl += off; else tb += off;
          }
          tb += !run && fabs(R1.mod[0][350] - s1_model(R1.ppq[350], 0, 100, 50, 0, 0, 100, 0)) > 2e-6;   /* D1 adds 0 */
          g->d(g, effClose, 0, 0, 0, 0);
      }
      for (int run = 0; run < 3; run++) {               /* FREE 1 Hz: Spread 45; Spread 0 with Phase 45/90/135; Spread 0 */
          AEffect *g = s3_open();
          for (int d = 1; d < NDEST; d++) gset(g, PARAMS[PD(d, "on")].key, 1);
          if (run == 0) gset(g, "spread", 45);
          if (run == 1) for (int d = 1; d < NDEST; d++) gset(g, PARAMS[PD(d, "phase")].key, d * 45.0);
          s1_run(g, 700); n = R1.n;
          for (int i = 0; i < n; i++) for (int d = 1; d < NDEST; d++) {
              if (run == 0) { a[d][i] = R1.mod[d][i]; fmoved += fabs(R1.mod[d][i] - R1.mod[0][i]) > 1e-3; }
              else if (run == 1) fsame += R1.mod[d][i] == a[d][i];
              else fctl += fabs(R1.mod[d][i] - a[d][i]) > 1e-3;
          }
          g->d(g, effClose, 0, 0, 0, 0);
      }
      CHECK(tb == 0 && fsame == 3 * n && fmoved > 1000, "master M4 Spread 45: TEMPO, D2, D3, D4 are 45, 90, 135 degrees "
            "later than D1 (%d of 2101 reads off the model, want 0); FREE, Spread 45 equals the destinations' own Phase 45, "
            "90, 135 in %d of %d reads (want all), and D2 .. D4 differ from D1 in %d (want over 1000)", tb, fsame, 3 * n, fmoved);
      CHECK(tctl > 1000 && fctl > 1000, "master M4 fail controls: with Spread 0 the TEMPO reads miss the model (%d, want over "
            "1000) and FREE differs from the Spread 45 run (%d, want over 1000)", tctl, fctl); }
    /* M5 Freeze On holds all four, Off releases; D1's own pad; control: the same span with no Freeze */
    { int held = 0, sends = 0, after = 0, pads = 0, own = 0, moved_ctl = 0, n0 = 0, n1 = 0, n2 = 0;
      for (int run = 0; run < 2; run++) {
          AEffect *g = open_plugin(); s1_begin();
          gset(g, "max_rate", 3);
          for (int d = 1; d < NDEST; d++) gset(g, PARAMS[PD(d, "on")].key, 1);
          s1_play(0.0); s1_run(g, 200);
          if (!run) gset(g, "freeze", 1);
          n0 = R1.n; s1_run(g, 300);
          if (!run) gset(g, "freeze", 0);
          n1 = R1.n; s1_run(g, 300);
          for (int i = n0; i < n1; i++) for (int d = 0; d < NDEST; d++) {
              if (run) { moved_ctl += d == 0 && R1.mod[0][i] != R1.mod[0][n0]; continue; }
              held += R1.mod[d][i] != R1.mod[d][n0];
              sends += i > n0 && R1.sent[d][i];
          }
          if (!run) {
              for (int i = n1; i < R1.n; i++) for (int d = 0; d < NDEST; d++)
                  after += fabs(R1.mod[d][i] - s1_model(R1.ppq[i], 0, 100, 50, 0, 0, 100, 0)) > 2e-6;
              for (int d = 0; d < NDEST; d++) pads += g->getP(g, PD(d, "freeze")) != 0.0f;
              /* D1's own pad, then the master on and off: D1 stays held, D2 moves, D1's pad still reads On */
              gset(g, "d1_freeze", 1); s1_run(g, 10); gset(g, "freeze", 1); s1_run(g, 50); gset(g, "freeze", 0);
              n2 = R1.n; s1_run(g, 200);
              int d1h = 0, d2m = 0;
              for (int i = n2; i < R1.n; i++) { d1h += R1.mod[0][i] != R1.mod[0][n2]; d2m += R1.mod[1][i] != R1.mod[1][n2]; }
              own = d1h == 0 && d2m > 100 && g->getP(g, PD(0, "freeze")) == 1.0f && g->getP(g, P("freeze")) == 0.0f;
          }
          g->d(g, effClose, 0, 0, 0, 0);
      }
      CHECK(held == 0 && sends == 0 && after == 0 && pads == 0 && own, "master M5 Freeze: On holds all four for 300 blocks "
            "(%d reads moved, %d sends, want 0 and 0), Off releases them onto the wave (%d of 1200 reads off, want 0), the 4 "
            "Dest pads stay Off (%d On, want 0); D1 held by its own pad stays held after the master turns off, D2 moves (%d)",
            held, sends, after, pads, own);
      CHECK(moved_ctl > 100, "master M5 fail control: with no Freeze D1 moves in %d of 300 blocks (want over 100)", moved_ctl); }
    /* M6 the meters while the page shows (real time: the reporter runs on the wall clock). D1 moves, D2 stands at 0.1,
     * D3 at 0.9, D4 swings around 0.5. Control: each meter read against the next destination's Mod. */
    { AEffect *g = open_plugin(); s1_begin();
      static const double MD[NDEST] = {100, 0, 0, 40}, MC[NDEST] = {50, 10, 90, 50};
      for (int d = 0; d < NDEST; d++) { gset(g, PARAMS[PD(d, "on")].key, 1); gset(g, PARAMS[PD(d, "depth")].key, MD[d]);
                                        gset(g, PARAMS[PD(d, "center")].key, MC[d]); }
      atomic_store(&cnt_fx, g); for (int i = 0; i < 1024; i++) atomic_store(&auto_cnt[i], 0);
      s1_play(0.0);
      for (int k = 0; k < 24; k++) rt_tick(g);          /* 0.8 s: the page shows from the start */
      s1_stop_mpc(); for (int k = 0; k < 3; k++) rt_tick(g);
      usleep(300 * 1000);                               /* the reporter sends its last tick */
      int bad = 0, offf = 0, cross = 0, n1 = atomic_load(&auto_cnt[PD(0, "mod")]);
      char got[64] = "";
      for (int d = 0; d < NDEST; d++) {
          float r = atomic_load(&auto_last[PD(d, "mod")]), m = g->getP(g, PD(d, "mod")), m2 = g->getP(g, PD((d + 1) % NDEST, "mod"));
          bad += atomic_load(&auto_cnt[PD(d, "mod")]) == 0 || lround(r * (MT_FR - 1)) != lround(m * (MT_FR - 1));
          offf += lround(r * 255) != lround(lround(r * (MT_FR - 1)) * 255.0 / (MT_FR - 1));   /* the byte of a frame */
          cross += lround(r * (MT_FR - 1)) != lround(m2 * (MT_FR - 1));
          snprintf(got + strlen(got), sizeof got - strlen(got), " %ld/%ld", lround(r * (MT_FR - 1)), lround(m * (MT_FR - 1)));
      }
      atomic_store(&cnt_fx, NULL);
      g->d(g, effClose, 0, 0, 0, 0);
      CHECK(bad == 0 && offf == 0 && n1 >= 10, "master M6 meters, the page shown: the last report of each of d1_mod .. d4_mod "
            "is the frame of its Mod now (meter/Mod frames%s; %d wrong, want 0), every report on one of the %d frames (%d off, "
            "want 0), D1's meter reported %d times in 0.8 s (want 10 or more)", got, bad, MT_FR, offf, n1);
      CHECK(cross >= 3, "master M6 fail control: each meter read against the next destination's Mod misses in %d of 4 (want "
            "3 or more)", cross); }
    /* M7 MIDI Learn: the page closes (no read for 1.5 s of changes), then 2 s of host writes and notes */
    { AEffect *g = open_plugin(); s1_begin();
      for (int d = 1; d < NDEST; d++) gset(g, PARAMS[PD(d, "on")].key, 1);
      gset(g, "retrig", 1); gset(g, "vel_level", 50);
      atomic_store(&cnt_fx, g); for (int i = 0; i < 1024; i++) atomic_store(&auto_cnt[i], 0);
      s1_play(0.0);
      int shown = 0, shown_mt = 0;
      for (int k = 0; k < 75; k++) {                    /* 2.5 s: shown at first, hidden after PAGE_HIDE_S */
          s1_run(g, 12); usleep(33 * 1000);
          if (k == 15) { for (int i = 0; i < NP; i++) shown += atomic_load(&auto_cnt[i]);
                         for (int d = 0; d < NDEST; d++) shown_mt += atomic_load(&auto_cnt[PD(d, "mod")]); }
      }
      for (int i = 0; i < 1024; i++) atomic_store(&auto_cnt[i], 0);
      int n0 = R1.n;
      for (int k = 0; k < 60; k++) {                    /* 2 s of writes and notes */
          if (k % 6 == 0) { gset(g, "level", 100 - k); gset(g, "vel_level", k); gset(g, "spread", k); }
          if (k % 15 == 0) s4_midi(g, 0x90, 60, 40 + k);
          if (k % 15 == 3) s4_midi(g, 0x80, 60, 0);
          s1_run(g, 12); usleep(33 * 1000);
      }
      usleep(300 * 1000);
      int reps = 0, wr = 0, moved = 0; char which[96] = "";
      for (int i = 0; i < NP; i++) {
          int c = atomic_load(&auto_cnt[i]);
          if (i == P("level") || i == P("vel_level") || i == P("spread")) { wr += c; continue; }
          if (c && strlen(which) < 60) snprintf(which + strlen(which), sizeof which - strlen(which), " %s", PARAMS[i].key);
          reps += c;
      }
      for (int i = n0 + 1; i < R1.n; i++) moved += R1.mod[1][i] != R1.mod[1][i - 1];
      atomic_store(&cnt_fx, NULL);
      g->d(g, effClose, 0, 0, 0, 0);
      CHECK(reps == 0 && moved > 300, "master M7 MIDI Learn, the page closed: 2 s of host writes to Level, Velocity to Level "
            "and Spread and 4 notes: %d reports of other parameters, outputs included (want 0;%s), %d of the written ones; "
            "D2 Mod moved in %d of %d blocks (want over 300)", reps, which, wr, moved, R1.n - n0 - 1);
      CHECK(shown > 0 && shown_mt > 0, "master M7 fail control: while the page shows (the first 0.5 s) the plugin reports %d "
            "changes, %d of them the meters (want over 0 and over 0)", shown, shown_mt); }
    ti = keep;
}

int main(int argc, char **argv) {
    unlink(PREF_NEW); unlink(PREF_OLD); rmdir(PREF_FOLDER);   /* the default Trace (Live), not one from an earlier run;
                                                                 the plugin makes the folder itself */
    void *fa = dlopen("libasound.so.2", RTLD_NOW);
    if (!fa) { printf("FAIL no stand-in libasound.so.2 on LD_LIBRARY_PATH\n"); return 1; }
    fake_events = (const ev_t *(*)(int *))dlsym(fa, "fake_events");
    fake_client_name = (const char *(*)(int))dlsym(fa, "fake_client_name");
    fake_client_count = (int (*)(void))dlsym(fa, "fake_client_count");
    if (!fake_events || !fake_client_name || !fake_client_count) { printf("FAIL the stand-in libasound has no fake_* calls\n"); return 1; }

    ti.sampleRate = 44100; ti.tempo = 120; ti.tsn = 4; ti.tsd = 4; ti.flags = kTempoValid;
    lfo_tables_init();
    { int n = 0;
      if (NP > (int)sizeof scr) { printf("FAIL scr[] is too short for %d parameters\n", NP); return 1; }
      for (int i = 0; i < NP; i++) n += scr[i] = (unsigned char)is_screen(PARAMS[i].key);
      CHECK(NP == 727 && n == 585 && !strcmp(PARAMS[565].key, "d4_mod") && !strcmp(PARAMS[566].key, "d1_lane_a")
            && !strcmp(PARAMS[598].key, "d4_go") && !strcmp(PARAMS[599].key, "d1_min") && !strcmp(PARAMS[637].key, "d4_mmode")
            && !strcmp(PARAMS[638].key, "d1_view") && !strcmp(PARAMS[657].key, "d4_bend_next")
            && !strcmp(PARAMS[658].key, "reverse") && !strcmp(PARAMS[679].key, "quant_keys")
            && !strcmp(PARAMS[680].key, "scan_seed") && !strcmp(PARAMS[683].key, "scan_pane")
            && !strcmp(PARAMS[684].key, "d1_quant") && !strcmp(PARAMS[707].key, "d4_qkeys7")
            && !strcmp(PARAMS[708].key, "repeats") && !strcmp(PARAMS[716].key, "delay_mode")
            && !strcmp(PARAMS[723].key, "trig_go") && !strcmp(PARAMS[724].key, "level")
            && !strcmp(PARAMS[725].key, "vel_level") && !strcmp(PARAMS[726].key, "spread"),
            "%d parameters, %d of them screen parameters (want 727 and 585); the channel matrix's are 566 (%s) .. 598 (%s), "
            "after d4_mod at 565 (%s); 0.5 stage 1's are 599 (%s) .. 637 (%s); stage 2's 638 (%s) .. 657 (%s); stage 3's "
            "658 (%s) .. 679 (%s); 0.5.2's 680 (%s) .. 683 (%s); 0.5.7's 684 (%s) .. 707 (%s); 0.5.8's 708 (%s) .. 723 (%s); "
            "0.5.9's 724 (%s) .. 726 (%s)",
            NP, n, PARAMS[566].key, PARAMS[598].key, PARAMS[565].key, PARAMS[599].key, PARAMS[637].key, PARAMS[638].key,
            PARAMS[657].key, PARAMS[658].key, PARAMS[679].key, PARAMS[680].key, PARAMS[683].key, PARAMS[684].key,
            PARAMS[707].key, PARAMS[708].key, PARAMS[723].key, PARAMS[724].key, PARAMS[NP - 1].key); }
    if (argc > 1 && !strcmp(argv[1], "trig")) {       /* 0.5.8's cases alone (build.sh test: the fail control of T2) */
        trig_checks();
        printf("%d checks, %d failed: %s\n", checks, fails, fails ? "FAILED" : "PASSED");
        return fails ? 1 : 0;
    }
    if (argc > 1 && !strcmp(argv[1], "master")) {     /* 0.5.9's cases alone (build.sh test: the fail controls of M2 .. M4) */
        master_checks();
        printf("%d checks, %d failed: %s\n", checks, fails, fails ? "FAILED" : "PASSED");
        return fails ? 1 : 0;
    }
    if (argc > 1 && !strcmp(argv[1], "quant")) {      /* 0.5.7's cases alone (build.sh test: the fail control of Q1) */
        quant_dest_checks();
        printf("%d checks, %d failed: %s\n", checks, fails, fails ? "FAILED" : "PASSED");
        return fails ? 1 : 0;
    }
    if (argc > 1 && !strcmp(argv[1], "page")) {       /* the page cases alone (build.sh test: the fail controls) */
        page_wake_checks();
        printf("%d checks, %d failed: %s\n", checks, fails, fails ? "FAILED" : "PASSED");
        return fails ? 1 : 0;
    }
    S.e = open_plugin();
    { AEffect *none = NULL; atomic_compare_exchange_strong(&rep_main, &none, S.e); }   /* if no report came yet (see host) */
    struct timespec opened; clock_gettime(CLOCK_MONOTONIC, &opened);
    /* T3.2: a new instance reads the params.json default of every control (the kit can apply them, so create() and
     * params.json must agree): the 4 diagonal pads On (0.4.3), the 12 others Off, the lane channels 1 to 4 */
    { int nctl = 0, bad = 0;
      for (int i = 0; i < NP; i++) {
          const char *k = PARAMS[i].key;
          if (is_screen(k) || (k[0] == 'd' && !strcmp(k + 2, "_mod"))) continue;
          nctl++;
          float v = S.e->getP(S.e, i);
          if (fabsf(v - PARAMS[i].def) > 1e-4f && bad++ < 4) printf("     %s reads %g, params.json default %g\n", k, v, PARAMS[i].def);
      }
      int diag = 1;
      for (int d = 0; d < NDEST; d++) for (int l = 0; l < 4; l++) {
          char k[16]; snprintf(k, sizeof k, "d%d_lane_%c", d + 1, 'a' + l);
          diag &= S.e->getP(S.e, P(k)) == (d == l ? 1.0f : 0.0f);
      }
      CHECK(nctl == 138 && bad == 0 && diag, "T3.2 a new instance: %d controls (want 138), %d of them not at their params.json "
            "default (want 0), the pads D1-A, D2-B, D3-C, D4-D on and the 12 others off (%d)", nctl, bad, diag); }
    pthread_t mm; mm_param = P("lpos");
    atomic_store(&mm_fx, S.e); atomic_store(&mm_page, 1);   /* the page of S.e shows from here on */
    if (pthread_create(&mm, NULL, mm_thread, NULL)) { printf("FAIL no thread for the stand-in of MPC's main thread\n"); return 1; }
    t_first = P("d1_t01"); t_end = P("d4_mod") + 1; t_new = P("d1_lane_a");    /* the 4 destination windows, the LFO window, its overlays, the texts, the meters */
    t_skip0 = P("lw_64") + 1; t_skip1 = P("lp_01") - 1;  /* the settings inside that range: never reported, */
    t_rep0 = P("scan_cycles"); t_rep1 = P("scan_shape");  /* but these two (0.5.3: a set that changed them is reported) */
    t_skip2 = P("rst_lit") + 1; t_skip3 = P("d1_vc01") - 1; t_tx = P("d1_vc01");
    t_skip4 = P("cy_16") + 1; t_skip5 = P("d1_mod") - 1; t_mt = P("d1_mod");   /* 0.5.9 */
    /* the model starts with the plugin's defaults: Basic, morph 0, Tempo at "beat", depth 100, center 50, 7-bit CC 1,
     * D1 on lane A (ch 1) .. D4 on lane D (0.4.3), 50/s */
    lfo_init(&S.ref, 44100.0);
    lfo_set_table(&S.ref, lfo_table(0)); lfo_set_sync(&S.ref, LFO_SYNC_TEMPO); lfo_set_tempo_cycle(&S.ref, 1, 1);
    S.rate_i = 2; S.output = 1;
    for (int d = 0; d < NDEST; d++) S.d[d] = (mdest_t){.on = d == 0, .cc = d + 1, .depth = 100, .center = 50, .lanes = 1u << d};
    for (int l = 0; l < 4; l++) S.lane_ch[l] = l;       /* lanes A to D on channels 1 to 4 */
    CHECK(fake_client_count() == 1 && !strcmp(fake_client_name(0), "Super Wavetable LFO Turbo"),
          "port name: \"%s\"", fake_client_count() ? fake_client_name(0) : "(none)");
    char buf[4096], buf2[4096];
    /* the wrapper hands out a name in full (kit patch 06, vst.json PARAM_NAME_MAX 96): the kit's 32 cut it at 31 */
    { int cut = 0, longest = 0, warned = 0, tilde = 0, outs = 0;
      for (int i = 0; i < NP; i++) {
          memset(buf, '#', 255); buf[255] = 0;
          S.e->d(S.e, effGetParamName, i, 0, buf, 0);
          int len = (int)strlen(PARAMS[i].name);
          cut += strcmp(buf, PARAMS[i].name) != 0;
          if (len > longest) longest = len;
          tilde += !strncmp(buf, "~ ", 2);   /* the marker that hides a parameter in Mod Runner's lists */
          warned += !strncmp(buf, "~ Not a mod source: try D", 25);
      }
      for (int d = 0; d < NDEST; d++) {      /* the outputs sort first: "+ D1 Mod" .. "+ D4 Mod" */
          char want[16]; snprintf(want, sizeof want, "+ D%d Mod", d + 1);
          S.e->d(S.e, effGetParamName, PD(d, "mod"), 0, buf, 0);
          outs += !strcmp(buf, want);
      }
      CHECK(cut == 0 && longest >= 60 && longest <= 80 && warned == 585 && tilde == 585 && outs == NDEST,
            "names: the host gets %d of %d cut (want 0), the longest has %d characters (want 60 .. 80), %d are warnings "
            "and %d have the marker (want 585: the screen parameters), %d outputs named \"+ Dn Mod\" (want 4)",
            cut, NP, longest, warned, tilde, outs); }
    /* T3.5: the 82 keys that 0.4.3 removed are gone from the host: no name has their old names */
    { static const char *const GONE[] = {"D1 Chan", "D2 Chan", "D3 Chan", "D4 Chan", "(Fill ", "(Pointer)", "Playhead Look",
                                         "D1 Lanes", "D2 Lanes", "D3 Lanes", "D4 Lanes"};
      int hit = 0; char first[128] = "";
      for (int i = 0; i < NP; i++) {
          S.e->d(S.e, effGetParamName, i, 0, buf, 0);
          for (size_t g = 0; g < sizeof GONE / sizeof GONE[0]; g++)
              if (strstr(buf, GONE[g]) && !hit++) snprintf(first, sizeof first, "%d \"%s\"", i, buf);
      }
      CHECK(hit == 0, "T3.5 the removed parameters are gone: %d names with \"Dn Chan\", \"(Fill \", \"(Pointer)\", \"Playhead Look\" "
            "or \"Dn Lanes\" (want 0) %s", hit, first); }
    display(S.e, P_RATE, buf);
    CHECK(!strcmp(buf, "beat"), "Rate shows \"%s\" (want the default \"beat\")", buf);
    display(S.e, P_SYNC, buf);
    CHECK(!strcmp(buf, "Tempo"), "Sync shows \"%s\" (want \"Tempo\")", buf);
    /* the data wheel and Q-Links on the whole-number controls, with the Live III model (device trace, 2026-11-21): MPC
     * keeps its own count, 0.01 for a wheel click and 1/128 for a Q-Link event, from the read-back value (rounded to
     * 0.01 for the wheel). It does not follow the read-back value after that, and it sends nothing when its count is
     * at an end. The plugin follows MPC's position: a full turn reaches both ends, no event moves the value the wrong
     * way, and none moves it more than 2 steps (CC has 120 values on the wheel's 101 positions). */
    { const int WP[] = {P_CC, P_NMSB, P_NLSB, P_LANE_A};
      static const float RATE[] = {0.01f, 1.0f / 128};
      int bad = 0, ends = 0;
      for (int k = 0; k < 4; k++) for (int r = 0; r < 2; r++) {
          int p = WP[k]; float span = pmax(p) - pmin(p);
          setv(p, pmin(p) + 1);
          float h = S.e->getP(S.e, p), v = h * span, nv;
          if (r == 0) h = roundf(h * 100) / 100;
          for (int c = 0; c < 140 && h < 1; c++) {
              h = fminf(1, h + RATE[r]); S.e->setP(S.e, p, h); nv = S.e->getP(S.e, p) * span;
              if (nv < v - 0.01f || nv > v + 2.01f) bad++;
              v = nv;
          }
          if (fabsf(v - span) > 0.01f) { ends++; printf("     %s: the top is %.0f, want %.0f\n", r ? "Q-Link" : "wheel", v, span); }
          for (int c = 0; c < 140 && h > 0; c++) {
              h = fmaxf(0, h - RATE[r]); S.e->setP(S.e, p, h); nv = S.e->getP(S.e, p) * span;
              if (nv > v + 0.01f || nv < v - 2.01f) bad++;
              v = nv;
          }
          if (fabsf(v) > 0.01f) { ends++; printf("     %s: the bottom is %.0f, want 0\n", r ? "Q-Link" : "wheel", v); }
      }
      CHECK(ends == 0, "CC, NRPN MSB/LSB, Lane A Channel with MPC's own count (Live III): a full turn of the wheel or a Q-Link reaches both ends (%d missed)", ends);
      CHECK(bad == 0, "CC, NRPN MSB/LSB, Lane A Channel with MPC's own count (Live III): each event moves 0 to 2 steps the right way (%d wrong)", bad);
      setv(P_CC, 1); setv(P_NMSB, 0); setv(P_NLSB, 0); setv(P_LANE_A, 1); }
    /* the Tempo list: labels and cycle lengths at 120 BPM, read through the plugin's Rate text and Cycle readout */
    { static const struct { int i; const char *label; const char *cycle; } T[] = {
          {0, "1/1024 dotted", "/ 12m48s"}, {1, "1/1024", "/ 8m32s"}, {2, "1/1024 triplet", "/ 5m41s"}, {28, "1/2", "/ 1.0s"},
          {30, "beat dotted", "/ 0.8s"}, {31, "beat", "/ 0.5s"}, {32, "beat triplet", "/ 0.3s"}, {34, "2x", "/ 0.2s"},
          {44, "16x triplet", "/ 0.0s"}};
      int bad = 0;
      ti.flags = kTempoValid | kPpqValid; ti.ppqPos = 0;
      for (size_t k = 0; k < sizeof T / sizeof T[0]; k++) {
          set_tempo(T[k].i);
          run_seconds(0.01);
          display(S.e, P_RATE, buf); display(S.e, P_CYCLE, buf2);
          if (strcmp(buf, T[k].label) || !strstr(buf2, T[k].cycle)) { bad++; printf("     index %d: \"%s\", \"%s\" (want \"%s\", \"%s\")\n", T[k].i, buf, buf2, T[k].label, T[k].cycle); }
      }
      CHECK(bad == 0, "Tempo list: %d of %d labels and cycle lengths wrong (1/1024 dotted .. 16x triplet)", bad, (int)(sizeof T / sizeof T[0]));
      ti.flags = kTempoValid; set_tempo(31); run_seconds(0.01); }

    /* 1: Free, 0.1 Hz (Rate 700), 12 s of a sine in 7-bit CC, from a Reset */
    setv(P_SYNC, 1); setv(P_RATE, 700);
    display(S.e, P_RATE, buf);
    CHECK(!strcmp(buf, "0.100 hertz = 10.0 seconds"), "Rate in Free mode shows \"%s\" (want \"0.100 hertz = 10.0 seconds\")", buf);
    press_reset();
    begin_case();
    run_seconds(12);
    CHECK(S.errors == 0 && vmin() == 0 && vmax() == 127 && S.vals[0] == 64,
          "7-bit CC 1, Free 0.1 Hz sine, 12 s: %d sends, %d model errors, range %d..%d, first %d (want 0 errors, 0..127, 64)",
          S.sends, S.errors, vmin(), vmax(), S.nvals ? S.vals[0] : -1);

    /* 2: 14-bit CC 1 at 100/s on channel 5 (lane A on channel 5), with odd block sizes */
    begin_case();
    setv(P_FORMAT, 1); setv(P_MAXRATE, 3); setv(P_LANE_A, 5);
    for (int i = 0; i < 40000; i++) block(32 + (i * 37) % 481);
    CHECK(S.errors == 0 && S.sends > 1000, "14-bit CC 1, ch 5, 100/s, blocks of 32..512: %d sends, %d model errors", S.sends, S.errors);

    /* 2b: Max Rate holds its mean with MPC's 128-frame blocks (device 2026-11-22: 100/s gave 86/s), and no window of
     * 1 s holds more than Max Rate sends (0.4.1, a hard limit; 0.4.0 let Max Rate + 1 in, device check F). Pitch bend
     * at 1 Hz changes its value in every block, so the gate alone sets the rate. */
    for (int r = 0; r < 4; r++) {
        begin_case();
        setv(P_FORMAT, 3); setv(P_MAXRATE, r); setv(P_RATE, 800);
        run_seconds(10.5);
        int peak = 0; uint64_t mingap = ~0ull;
        for (int i = 0; i < S.nvals; i++) {
            int n = 0;
            for (int j = i; j < S.nvals && S.sendf[j] < S.sendf[i] + 44100; j++) n++;
            if (n > peak) peak = n;
            if (i && S.sendf[i] - S.sendf[i - 1] < mingap) mingap = S.sendf[i] - S.sendf[i - 1];
        }
        double gap = 44100.0 / RATE_HZ[r];
        double mean = S.nvals > 1 ? (S.nvals - 1) * 44100.0 / (double)(S.sendf[S.nvals - 1] - S.sendf[0]) : 0;
        CHECK(S.errors == 0 && fabs(mean - RATE_HZ[r]) < 0.01 * RATE_HZ[r] + 0.2 && peak <= RATE_HZ[r] && mingap >= gap / 2,
              "Max Rate %d/s, 128-frame blocks: mean %.2f/s, peak %d in 1 s, shortest gap %llu frames (interval %.0f), %d model errors",
              RATE_HZ[r], mean, peak, (unsigned long long)mingap, gap, S.errors);
    }
    setv(P_FORMAT, 1); setv(P_MAXRATE, 3); setv(P_RATE, 700);      /* back to case 2's settings for case 3 */

    /* 3: 14-bit with CC 74 (no LSB controller): 7-bit on CC 74 only */
    begin_case();
    setv(P_CC, 74);
    run_seconds(10);
    { int total; const ev_t *ev = fake_events(&total); int c106 = 0;
      for (int i = 0; i < total; i++) c106 += ev[i].param == 106;
      CHECK(S.errors == 0 && c106 == 0 && S.sends > 5, "14-bit on CC 74: 7-bit, %d sends, %d model errors, CC 106 %d (want 0)", S.sends, S.errors, c106); }
    display(S.e, P_VALUE, buf);
    CHECK(!strncmp(buf, "7b! ", 4), "Value shows the fallback: \"%s\"", buf);
    display(S.e, PD(0, "cc_lsb"), buf);
    CHECK(!strcmp(buf, "none"), "LSB CC Auto with MSB 74 shows \"%s\" (want \"none\")", buf);

    /* 3b: 14-bit with MSB 74 and a picked LSB controller 20: 14-bit on CC 74 and CC 20 */
    begin_case();
    setv(PD(0, "cc_lsb"), 21);
    run_seconds(10);
    { int total; const ev_t *ev = fake_events(&total); int c20 = 0, c106 = 0;
      for (int i = 0; i < total; i++) { c20 += ev[i].param == 20; c106 += ev[i].param == 106; }
      display(S.e, PD(0, "cc_lsb"), buf); display(S.e, P_VALUE, buf2);
      CHECK(S.errors == 0 && S.sends > 5 && c20 > 5 && c106 == 0 && !strcmp(buf, "20") && !strncmp(buf2, "14b ", 4),
            "14-bit on CC 74 with LSB CC 20: %d sends, %d on CC 20, %d on CC 106, %d model errors, LSB shows \"%s\", Value \"%s\"",
            S.sends, c20, c106, S.errors, buf, buf2); }
    setv(P_CC, 1); setv(PD(0, "cc_lsb"), 0);
    display(S.e, PD(0, "cc_lsb"), buf);
    CHECK(!strcmp(buf, "Auto 33"), "LSB CC Auto with MSB 1 shows \"%s\" (want \"Auto 33\")", buf);
    setv(P_CC, 74);

    /* 4: NRPN 3/7, 1 Hz, Depth -50, Center 40, Phase 90 */
    begin_case();
    setv(P_FORMAT, 2); setv(P_NMSB, 3); setv(P_NLSB, 7); setv(P_RATE, 800);
    setv(P_DEPTH, -50); setv(P_CENTER, 40); setv(P_PHASE, 90);
    run_seconds(12);
    CHECK(S.errors == 0 && S.sends > 300, "NRPN 3/7, the full message each time: %d sends, %d model errors", S.sends, S.errors);

    /* 5: pitch bend, morph 50 (between triangle and saw), 10/s */
    begin_case();
    setv(P_FORMAT, 3); setv(P_MAXRATE, 0); setv(P_MORPH, 50);
    run_seconds(12);
    CHECK(S.errors == 0 && S.sends >= 100 && S.sends <= 121, "pitch bend, 10/s: %d sends (want 100..121), %d model errors", S.sends, S.errors);

    /* 6: Output Off: nothing leaves */
    begin_case();
    setv(P_OUTPUT, 0);
    run_seconds(5);
    CHECK(S.sends == 0 && S.errors == 0, "Output Off: %d sends", S.sends);
    setv(P_OUTPUT, 1);
    run_seconds(1);

    /* the step buttons: minus, plus, minus 10 and plus 10 move the number by that much and stop at the ends. A second
     * press of the same button within the debounce time (one tap arrives as two presses) does nothing. */
    { int bad = 0;
#define NOW(p) (int)lroundf(S.e->getP(S.e, p) * (pmax(p) - pmin(p)) + pmin(p))
#define STEP(btn, p, want) do { press(P(btn)); if (NOW(p) != (want)) { bad++; printf("     %s: %d, want %d\n", btn, NOW(p), want); } } while (0)
      setv(P_CC, 5);
      STEP("d1_cc_next", P_CC, 6); STEP("d1_cc_up10", P_CC, 16); STEP("d1_cc_dn10", P_CC, 6); STEP("d1_cc_prev", P_CC, 5);
      STEP("d1_cc_prev", P_CC, 5);                      /* at once again: the debounce holds it back */
      usleep(300 * 1000);
      STEP("d1_cc_prev", P_CC, 4);
      setv(P_CC, 115); STEP("d1_cc_up10", P_CC, 119);
      setv(P_CC, 3); STEP("d1_cc_dn10", P_CC, 0);
      STEP("d3_nrpn_lsb_up10", PD(2, "nrpn_lsb"), 10); STEP("d3_nrpn_msb_next", PD(2, "nrpn_msb"), 1);
      STEP("d4_nrpn_lsb_prev", PD(3, "nrpn_lsb"), 0);
      setv(P("lane_c_chan"), 16); STEP("lane_c_chan_next", P("lane_c_chan"), 16); STEP("lane_c_chan_prev", P("lane_c_chan"), 15);
      setv(P("lane_a_chan"), 1); STEP("lane_a_chan_prev", P("lane_a_chan"), 1);
      if (NOW(P_CC) != 0 || NOW(PD(1, "cc")) != 2 || NOW(P("lane_b_chan")) != 2) bad++;   /* a button moves no other number */
      CHECK(bad == 0, "step buttons: minus, plus, minus 10, plus 10, the ends, the debounce, a lane's channel (%d wrong)", bad);
      setv(P("lane_c_chan"), 3);
#undef STEP
#undef NOW
      setv(P_CC, 1); }

    /* four destinations at once, each with its own format, number, lane, Depth and Center, at 50/s with odd block
     * sizes: 7-bit CC 1 on lane A (ch 1), 14-bit CC 2 on lane B (ch 2), NRPN 3/7 on lane C (ch 3), pitch bend on lane D
     * (ch 16): the default pads, and lane D moved */
    setv(P_FORMAT, 0); setv(P_DEPTH, 100); setv(P_CENTER, 50); setv(P_MAXRATE, 2); setv(P_MORPH, 0); setv(P_PHASE, 0);
    setv(P_LANE_A, 1);
    setv(PD(1, "format"), 1); setv(PD(1, "cc"), 2); setv(PD(1, "depth"), -50); setv(PD(1, "center"), 40);
    setv(PD(2, "format"), 2); setv(PD(2, "nrpn_msb"), 3); setv(PD(2, "nrpn_lsb"), 7);
    setv(PD(3, "format"), 3); setv(P("lane_d_chan"), 16); setv(PD(3, "depth"), 30); setv(PD(3, "center"), 80);
    setv(PD(1, "on"), 1); setv(PD(2, "on"), 1); setv(PD(3, "on"), 1);
    begin_case();
    for (int i = 0; i < 3000; i++) block(32 + (i * 37) % 481);
    CHECK(S.errors == 0 && S.d[0].sends > 100 && S.d[1].sends > 500 && S.d[2].sends > 500 && S.d[3].sends > 500,
          "four destinations (7-bit, 14-bit, NRPN, pitch bend): sends %d, %d, %d, %d, %d model errors",
          S.d[0].sends, S.d[1].sends, S.d[2].sends, S.d[3].sends, S.errors);
    begin_case();
    setv(PD(1, "on"), 0);
    run_seconds(3);
    display(S.e, PD(1, "value"), buf); display(S.e, PD(2, "value"), buf2);
    CHECK(S.errors == 0 && S.d[1].sends == 0 && S.d[0].sends > 20 && S.d[2].sends > 100 && S.d[3].sends > 100 && !strcmp(buf, "off") && !strncmp(buf2, "NRPN ", 5),
          "destination 2 off: it sends %d, the others %d, %d, %d, readouts \"%s\" and \"%s\", %d model errors",
          S.d[1].sends, S.d[0].sends, S.d[2].sends, S.d[3].sends, buf, buf2, S.errors);
    {   /* "dN_mod", the numeric output for a router: it moves while its destination is on, also with Output off, and it holds
         * its last value while the destination is off */
        float lo1 = 2, hi1 = -1, lo2 = 2, hi2 = -1;
        for (int i = 0; i < 400; i++) { block(128); float a = S.e->getP(S.e, PD(0, "mod")), b2 = S.e->getP(S.e, PD(1, "mod"));
            if (a < lo1) lo1 = a; if (a > hi1) hi1 = a; if (b2 < lo2) lo2 = b2; if (b2 > hi2) hi2 = b2; }
        CHECK(hi1 - lo1 > 0.05f && lo1 >= 0 && hi1 <= 1, "D1 Mod moves while destination 1 is on: %f to %f", lo1, hi1);
        CHECK(hi2 == lo2, "D2 Mod holds its value while destination 2 is off: %f to %f", lo2, hi2);
        setv(P_OUTPUT, 0); lo1 = 2; hi1 = -1;
        for (int i = 0; i < 400; i++) { block(128); float a = S.e->getP(S.e, PD(0, "mod")); if (a < lo1) lo1 = a; if (a > hi1) hi1 = a; }
        CHECK(hi1 - lo1 > 0.05f, "D1 Mod moves with Output Off: %f to %f", lo1, hi1);
        setv(P_OUTPUT, 1);
    }
    begin_case();
    setv(P_OUTPUT, 0);
    run_seconds(2);
    CHECK(S.sends == 0 && S.errors == 0, "Output Off with three destinations on: %d sends", S.sends);
    setv(P_OUTPUT, 1); setv(PD(2, "on"), 0); setv(PD(3, "on"), 0);
    setv(P_FORMAT, 3); setv(P_MAXRATE, 0);
    run_seconds(1);
    /* A Q-Link sweep: MPC sets the same option many times. Only the change sends (device, 2026-11-20). */
    setv(P_SYNC, 1); setv(P_RATE, 0); setv(P_MAXRATE, 3);
    run_seconds(0.5);
    begin_case();
    setv(P_FORMAT, 2);
    for (int i = 0; i < 10; i++) { setv(P_FORMAT, 2); run_seconds(0.02); }
    CHECK(S.sends == 1 && S.errors == 0, "the same format set 11 times: %d send (want 1), %d model errors", S.sends, S.errors);
    /* Format follows MPC's own count, rounded ("follow_host", the owner's choice after D2 step 8, 2026-11-21). A fast Q-Link
     * turn as the device trace shows it: MPC sends its count, 1/128 a step every 10 ms, now and then from the read-back. */
    setv(P_FORMAT, 0); run_seconds(0.3);
    auto_n = 0;
    { int bad = 0, back = 0, prev = 0; char t[64]; float pos = 0;
      for (int k = 1; k <= 128; k++) {
          pos = k == 40 ? S.e->getP(S.e, P_FORMAT) + 1.0f / 128 : pos + 1.0f / 128;   /* one restart from the read-back */
          S.e->setP(S.e, P_FORMAT, pos);
          run_seconds(0.01);
          display(S.e, P_FORMAT, t);
          int now = t[0] == '7' ? 0 : t[0] == '1' ? 1 : t[0] == 'N' ? 2 : 3;
          bad += now != (int)lroundf(pos * 3); back += now < prev; prev = now;
      }
      run_seconds(0.3);
      CHECK(bad == 0 && back == 0 && prev == 3 && auto_n == 0,
            "Format follows MPC's count: %d events off the rounded count, %d steps back, ends on %d (want 0, 0, 3), %d reports (want 0)",
            bad, back, prev, auto_n); }
    { char t[64]; int clicks = 0;                       /* the data wheel: 0.01 a click from 7-BIT */
      setv(P_FORMAT, 0); run_seconds(0.3);
      for (float pos = 0; ; ) { pos += 0.01f; clicks++; S.e->setP(S.e, P_FORMAT, pos); run_seconds(0.01); display(S.e, P_FORMAT, t); if (t[0] != '7' || clicks > 100) break; }
      CHECK(clicks == 17 && t[0] == '1', "the data wheel: %d clicks from 7-BIT to \"%s\" (want 17 to 14-bit)", clicks, t); }
    { char t[64];                                        /* a tap on an option button sends the option's own value */
      S.e->setP(S.e, P_FORMAT, 2.0f / 3); run_seconds(0.01); display(S.e, P_FORMAT, t);
      CHECK(t[0] == 'N', "a tap on NRPN shows \"%s\"", t); }
    { char t[64]; auto_n = 0;                            /* Table still settles and reports when the turn stops */
      int tb = P("table");
      S.e->setP(S.e, tb, 0); run_seconds(0.3); auto_n = 0;
      S.e->setP(S.e, tb, 1.0f / 128); run_seconds(0.3); display(S.e, tb, t);
      CHECK(auto_n == 1 && auto_i == tb && S.e->getP(S.e, tb) > 0.0f, "a Q-Link step on Table: steps to \"%s\", %d report(s) (want 1)", t, auto_n);
      S.e->setP(S.e, tb, 0); run_seconds(0.3); }
    setv(P_FORMAT, 1); run_seconds(0.3);
    S.d[0].format = 1;

    /* The channel matrix (0.4.0, the Route sub-page): lanes A to D, each a channel, and a pad per destination and lane.
     * Every case above ran with the default pads (0.4.3: D1 on lane A .. D4 on lane D). The model compares every event
     * of every block: the channel, the message and the value, in order. So "the same block" is "the same frame" here. */
    {
        int PL[NDEST][4];
        for (int d = 0; d < NDEST; d++) for (int l = 0; l < 4; l++) { char k[16]; snprintf(k, sizeof k, "d%d_lane_%c", d + 1, 'a' + l); PL[d][l] = P(k); }
        int LC[4] = {P("lane_a_chan"), P("lane_b_chan"), P("lane_c_chan"), P("lane_d_chan")};
        int total, from;
        const ev_t *ev;
        setv(P_SYNC, 1); setv(P_RATE, 800); setv(P_MAXRATE, 2); setv(P_MORPH, 0); setv(P_PHASE, 0);   /* Free 1 Hz, 50/s */
        /* C2, the owner's example: D1 (7-bit CC 1), D2 (7-bit CC 74) and D4 (pitch bend) to track X on lane A (ch 1),
         * D3 (7-bit CC 7) and D4 to track Y on lane B (ch 2). The default pads go off first; lane D back to ch 4. */
        setv(P_FORMAT, 0); setv(P_CC, 1); setv(PD(1, "format"), 0); setv(PD(1, "cc"), 74); setv(PD(2, "format"), 0);
        setv(PD(2, "cc"), 7); setv(PD(3, "format"), 3); setv(LC[3], 4);
        for (int d = 0; d < NDEST; d++) for (int l = 0; l < 4; l++) setv(PL[d][l], 0);
        for (int d = 0; d < NDEST; d++) { setv(PD(d, "on"), 1); setv(PD(d, "depth"), 100 - 20 * d); setv(PD(d, "center"), 50); }
        setv(PL[0][0], 1); setv(PL[1][0], 1); setv(PL[3][0], 1); setv(PL[2][1], 1); setv(PL[3][1], 1);
        { char b[8], b2[8]; display(S.e, PL[3][0], b); display(S.e, PL[3][2], b2);
          CHECK(!strcmp(b, "On") && !strcmp(b2, "Off"), "a pad on shows \"%s\", one off \"%s\" (want On, Off)", b, b2); }
        begin_case();
        fake_events(&from);
        run_seconds(4);
        ev = fake_events(&total);
        { int own = 0, pb = 0, pairs = 0, bad = 0, ch[16] = {0};
          for (int i = from; i < total; i++) {
              ch[ev[i].ch & 15]++;
              own += ev[i].ch >= 8;
              if (ev[i].type == 13) {
                  pb++;
                  if (ev[i].ch == 0) { if (i + 1 < total && ev[i + 1].type == 13 && ev[i + 1].ch == 1 && ev[i + 1].value == ev[i].value) pairs++; else bad++; }
              }
          }
          CHECK(S.errors == 0 && S.d[0].sends > 50 && S.d[3].sends > 50 && own == 0 && bad == 0 && pairs == S.d[3].sends && pb == 2 * pairs
                && ch[0] == S.d[0].sends + S.d[1].sends + S.d[3].sends && ch[1] == S.d[2].sends + S.d[3].sends,
                "C2 the owner's example: D1, D2, D4 on ch 1, D3 and D4 on ch 2: sends %d, %d, %d, %d, events on ch 1 %d, ch 2 %d, "
                "on channels 9 and up %d (want 0), D4 as pairs ch 1 then ch 2 of one value %d of %d bends, %d model errors",
                S.d[0].sends, S.d[1].sends, S.d[2].sends, S.d[3].sends, ch[0], ch[1], own, 2 * pairs, pb, S.errors); }
        /* C12, a fail control of the model: a plugin that also sent on the own channel would fail the comparison */
        begin_case(); S.own_too = 1;
        run_seconds(0.5);
        int ctl_errors = S.errors;
        S.own_too = 0; begin_case();
        run_seconds(0.5);
        CHECK(ctl_errors > 0 && S.errors == 0, "C12 fail control: a model that also wants an own channel finds %d errors (want some), "
              "the right model then %d (want 0)", ctl_errors, S.errors);
        for (int d = 0; d < NDEST; d++) for (int l = 0; l < 4; l++) setv(PL[d][l], 0);
        for (int d = 1; d < NDEST; d++) setv(PD(d, "on"), 0);
        run_seconds(0.5);
        /* T3.4 (was C3, the fallback), no lit pad: D1 on, MIDI OUT on, all of D1's pads off: it sends nothing, and VALUE
         * reads "no lane". T3.6: a model with 0.4.2's fallback (no pad: channel 1) finds errors here. Then one pad on:
         * the next value leaves in the same block. */
        { char vt[32];
          begin_case(); fake_events(&from);
          run_seconds(2);
          fake_events(&total);
          int quiet = total - from, err0 = S.errors;
          display(S.e, P_VALUE, vt);
          CHECK(quiet == 0 && err0 == 0 && S.d[0].sends == 0 && !strcmp(vt, "no lane"),
                "T3.4 no lit pad: D1 on and MIDI OUT on with no pad sends %d events in 2 s (want 0), VALUE \"%s\" (want \"no lane\"), "
                "%d model errors", quiet, vt, err0);
          begin_case(); S.old_fallback = 1;
          run_seconds(0.5);
          int ctl = S.errors;
          S.old_fallback = 0; S.d[0].nhist = 0; S.d[0].have_last = 0;   /* the control's sends were the model's only */
          CHECK(ctl > 0, "T3.6 fail control: a model with 0.4.2's fallback (no pad: channel 1) finds %d errors in T3.4 (want some)", ctl);
          begin_case();
          setv(PL[0][0], 1);
          fake_events(&from); block(128); ev = fake_events(&total);
          int first = total - from == 1 && ev[from].ch == 0 && ev[from].param == 1;
          run_seconds(1);
          display(S.e, P_VALUE, vt);
          CHECK(first && S.errors == 0 && S.d[0].sends > 20 && !strncmp(vt, "7b ", 3),
                "T3.4 one pad on (lane A): the next value leaves in the same block on ch 1 (%d: %d events), then %d sends, "
                "VALUE \"%s\", %d model errors", first, total - from, S.d[0].sends, vt, S.errors); }
        /* C4, a channel in two lanes: lanes A and B on channel 3, D1 on both: one message group per value, on ch 3 */
        setv(LC[0], 3); setv(LC[1], 3); setv(PL[0][0], 1); setv(PL[0][1], 1);
        begin_case(); fake_events(&from);
        run_seconds(2);
        ev = fake_events(&total);
        { int c2 = 0, other = 0;
          for (int i = from; i < total; i++) { c2 += ev[i].ch == 2; other += ev[i].ch != 2; }
          CHECK(S.errors == 0 && S.d[0].sends > 50 && c2 == S.d[0].sends && other == 0,
                "C4 a channel in two lanes: %d values, %d messages on ch 3, %d elsewhere (want one each, 0), %d model errors",
                S.d[0].sends, c2, other, S.errors); }
        setv(LC[0], 1); setv(LC[1], 2);
        /* C5, message groups: NRPN 3/7 on lanes A and B: CC 99, 98, 6, 38 on ch 1, then the same four on ch 2. The same
         * for 14-bit CC 1 (CC 1, CC 33 on each). */
        for (int f = 2; f >= 1; f--) {
            setv(P_FORMAT, f); setv(P_NMSB, 3); setv(P_NLSB, 7);
            begin_case(); fake_events(&from);
            run_seconds(2);
            ev = fake_events(&total);
            int g = f == 2 ? 4 : 2, bad = 0, n = total - from;
            static const int NR[4] = {99, 98, 6, 38}, C14[2] = {1, 33};
            for (int i = 0; i + 2 * g <= n; i += 2 * g)
                for (int j = 0; j < 2 * g; j++) {
                    const ev_t *x = &ev[from + i + j], *y = &ev[from + i + j % g];
                    bad += x->ch != (j < g ? 0 : 1) || (int)x->param != (f == 2 ? NR[j % g] : C14[j % g]) || x->value != y->value;
                }
            CHECK(S.errors == 0 && S.d[0].sends > 50 && n == 2 * g * S.d[0].sends && bad == 0,
                  "C5 %s on lanes A and B: %d values, %d messages (want %d a value: the group on ch 1, then on ch 2), %d out of "
                  "order, %d model errors", f == 2 ? "NRPN" : "14-bit CC", S.d[0].sends, n, 2 * g, bad, S.errors);
        }
        setv(P_FORMAT, 0);
        run_seconds(0.5);
        /* C6, the gates: D1 off, then MIDI OUT off: nothing on any lane; the pads keep their state; D1 Mod holds while
         * D1 is off */
        { int pm = PD(0, "mod"), moved = 0;
          setv(P_ON, 0);
          begin_case(); fake_events(&from);
          float m0 = S.e->getP(S.e, pm);
          for (int i = 0; i < 300; i++) { block(128); moved += S.e->getP(S.e, pm) != m0; }
          fake_events(&total);
          int off_events = total - from;
          float pa = S.e->getP(S.e, PL[0][0]), pb2 = S.e->getP(S.e, PL[0][1]);
          setv(P_ON, 1); setv(P_OUTPUT, 0);
          begin_case(); fake_events(&from);
          run_seconds(1);
          fake_events(&total);
          CHECK(S.errors == 0 && off_events == 0 && total - from == 0 && moved == 0 && pa == 1.0f && pb2 == 1.0f,
                "C6 gates: D1 off sends %d events, MIDI OUT off %d (want 0, 0), the pads read %g and %g (want 1, 1), D1 Mod "
                "moved %d times while D1 was off (want 0), %d model errors", off_events, total - from, pa, pb2, moved, S.errors);
          setv(P_OUTPUT, 1); }
        /* C7, the rate: D1 on 4 lanes (ch 1 to 4) at MAX RATE 100, 7-bit, 10 Hz: 100 values and 400 messages a second */
        setv(PL[0][2], 1); setv(PL[0][3], 1); setv(P_MAXRATE, 3); setv(P_RATE, 900);
        run_seconds(0.5);
        begin_case(); fake_events(&from);
        run_seconds(10);
        fake_events(&total);
        { double vps = S.d[0].sends / 10.0, mps = (total - from) / 10.0;
          CHECK(S.errors == 0 && fabs(vps - 100) <= 2 && total - from == 4 * S.d[0].sends,
                "C7 rate: D1 on 4 lanes at 100/s: %.1f values and %.1f messages a second (want 100 and 400), %d model errors",
                vps, mps, S.errors); }
        /* C8, changes send at once: a still LFO (0.00001 Hz), D1 on lane A. A pad, then a lane's channel, sends the next
         * value at once on all channels of D1; a channel of a lane that D1 does not use sends nothing. */
        setv(PL[0][1], 0); setv(PL[0][2], 0); setv(PL[0][3], 0); setv(P_RATE, 300); setv(P_MAXRATE, 0);
        run_seconds(1);
        { int n_pad, n_chan, n_other, ok_pad = 1, ok_chan = 1;
          begin_case(); fake_events(&from);
          run_seconds(0.5);
          fake_events(&total);
          int quiet = total - from;
          setv(PL[0][1], 1);                              /* pad B on */
          fake_events(&from); block(128); ev = fake_events(&total);
          n_pad = total - from;
          ok_pad = n_pad == 2 && ev[from].ch == 0 && ev[from + 1].ch == 1 && ev[from].value == ev[from + 1].value;
          run_seconds(0.5);
          setv(LC[1], 6);                                 /* lane B to channel 6 */
          fake_events(&from); block(128); ev = fake_events(&total);
          n_chan = total - from;
          ok_chan = n_chan == 2 && ev[from].ch == 0 && ev[from + 1].ch == 5 && ev[from].value == ev[from + 1].value;
          run_seconds(0.5);
          setv(LC[2], 9);                                 /* lane C: no pad of D1 */
          fake_events(&from); run_seconds(0.5); fake_events(&total);
          n_other = total - from;
          CHECK(S.errors == 0 && quiet == 0 && ok_pad && ok_chan && n_other == 0,
                "C8 changes: a still LFO sends %d; pad B on: %d events in the next block (want ch 1 and ch 2, one value: %d); lane "
                "B to ch 6: %d (want ch 1 and ch 6: %d); lane C's channel: %d (want 0), %d model errors",
                quiet, n_pad, ok_pad, n_chan, ok_chan, n_other, S.errors); }
        /* C9, the chunk, is in case 11 below: it uses the second instance of that case */
        /* back to the cases' settings: the default pads (D1-A .. D4-D), lanes 1 to 4, D1 7-bit .. 14-bit CC 1 on ch 1
         * alone, Free 1e-8 Hz, 100/s */
        for (int d = 0; d < NDEST; d++) for (int l = 0; l < 4; l++) setv(PL[d][l], d == l);
        for (int l = 0; l < 4; l++) setv(LC[l], l + 1);
        for (int d = 1; d < NDEST; d++) setv(PD(d, "depth"), 100);
        setv(PD(1, "cc"), 2); setv(PD(2, "cc"), 3); setv(PD(3, "format"), 3); setv(PD(1, "format"), 1); setv(PD(2, "format"), 2);
        setv(P_CC, 1); setv(P_DEPTH, 100); setv(P_FORMAT, 1); setv(P_RATE, 0); setv(P_MAXRATE, 3);
        run_seconds(0.3);
    }

    /* 7: MIDI into the plugin's own track (its own output fed back, NRPN, Q-Link CCs) changes nothing */
    get_chunk(S.e, buf, sizeof buf);
    { static const unsigned char m[9][3] = {{0xB4, 99, 0}, {0xB4, 98, 1}, {0xB4, 6, 127}, {0xB4, 38, 127},
                                            {0xB0, 20, 127}, {0xB0, 21, 0}, {0xB0, 1, 99}, {0xE4, 0, 64}, {0x90, 60, 100}};
      VMidi ev[9]; VEvents es = {9, 0, {0}};   /* the note: Retrigger is Off */
      for (int i = 0; i < 9; i++) { memset(&ev[i], 0, sizeof ev[i]); ev[i].type = 1; ev[i].byteSize = sizeof ev[i]; memcpy(ev[i].midiData, m[i], 3); es.events[i] = &ev[i]; }
      begin_case();
      S.e->d(S.e, effProcessEvents, 0, 0, &es, 0);
      run_seconds(2); }
    get_chunk(S.e, buf2, sizeof buf2);
    *strstr(buf, "fph=") = 0; *strstr(buf2, "fph=") = 0;
    CHECK(!strcmp(buf, buf2) && S.errors == 0, "MIDI input changes no setting and no send (%d model errors)", S.errors);

    /* 8: Tempo mode, Rate 1/32 (32 beats = 8 bars, 16 s at 120 BPM), 7-bit at 100/s: the value changes at most 25 times a second, slower than
     * the rate gate, so every change leaves at once and a loop played twice sends the same values */
    setv(P_FORMAT, 0); setv(P_CC, 1); setv(P_MAXRATE, 3); setv(P_MORPH, 0); setv(P_DEPTH, 100); setv(P_CENTER, 50); setv(P_PHASE, 0);
    setv(P_SYNC, 0); set_tempo(16);
    ti.flags = kTempoValid | kPpqValid | kPlaying; ti.ppqPos = 0;
    begin_case();
    run_seconds(16.0);
    int n1 = S.nvals;
    static int pass1[1 << 16];
    memcpy(pass1, S.vals, sizeof(int) * (size_t)n1);
    ti.ppqPos = 0;                                    /* the loop jumps back */
    S.nvals = 0;
    run_seconds(16.0);
    CHECK(S.errors == 0 && n1 > 200 && S.nvals == n1 && !memcmp(pass1, S.vals, sizeof(int) * (size_t)n1),
          "Tempo, 8 bars, loop twice: pass 1 %d values, pass 2 %d, same %d, %d model errors", n1, S.nvals,
          S.nvals == n1 && !memcmp(pass1, S.vals, sizeof(int) * (size_t)n1), S.errors);
    /* 8b: Position scanning on the same loop: Step, 4 cycles, Wrap, then Smooth, 2 cycles, Bounce, 60%. Each plays
     * 4 cycles twice from song position 0: the model (the core's scan) matches, and both passes send the same values. */
    for (int sc = 0; sc < 2; sc++) {
        setv(P("scan"), sc ? 1 : 2); setv(P("scan_cycles"), sc ? 0 : 1); setv(P("scan_range"), sc ? 60 : 100);
        setv(P("scan_shape"), sc ? 0 : 1); setv(P_TABLE, 0);
        static int sp1[1 << 16];
        int m1 = 0, again = 1, err1 = 0;
        for (int pass = 0; pass < 2; pass++) {
            ti.ppqPos = 0; begin_case();
            run_seconds(64.0);
            if (pass == 0) { m1 = S.nvals; memcpy(sp1, S.vals, sizeof(int) * (size_t)m1); err1 = S.errors; }
            else again = S.nvals == m1 && !memcmp(sp1, S.vals, sizeof(int) * (size_t)m1);
        }
        CHECK(err1 == 0 && S.errors == 0 && m1 > 200 && again, "%s scan, 4 cycles twice: %d values, same %d, %d and %d model errors",
              sc ? "Smooth Bounce" : "Step Wrap", m1, again, err1, S.errors);
    }
    { lfo_t a = S.ref; double p[4];                    /* Step Wrap, 4 cycles: Position 0, 1/3, 2/3, 1 in cycles 0 .. 3 */
      for (int c = 0; c < 4; c++) p[c] = lfo_scan_pos(0.0, c + 0.5, LFO_SCAN_STEP, 4, 1.0, LFO_SCAN_WRAP);
      (void)a;
      CHECK(fabs(p[0]) < 1e-12 && fabs(p[1] - 1.0 / 3) < 1e-12 && fabs(p[2] - 2.0 / 3) < 1e-12 && fabs(p[3] - 1) < 1e-12,
            "Step Wrap over 4 cycles: Position %.3f %.3f %.3f %.3f (want 0, 1/3, 2/3, 1)", p[0], p[1], p[2], p[3]); }
    /* back to the defaults, Scan off last: while Scan is off the Scan controls take no set (0.4.7) */
    setv(P("scan_cycles"), 2); setv(P("scan_range"), 100); setv(P("scan_shape"), 0); setv(P("scan"), 0);
    display(S.e, P_CYCLE, buf);
    CHECK(strstr(buf, "/ 16.0s") != NULL, "Cycle shows \"%s\" (want 8 bars at 120 BPM: / 16.0s)", buf);
    ti.flags = kTempoValid;                            /* stopped, and the host gives no position */
    begin_case();
    run_seconds(2);
    /* a value that the rate gate held back can still leave once; after that, nothing */
    CHECK(S.errors == 0 && S.sends <= 1, "Tempo, no song position: holds, %d sends (at most 1)", S.sends);
    display(S.e, P_CYCLE, buf);
    CHECK(!strcmp(buf, "no song pos"), "Cycle shows \"%s\"", buf);

    /* 9: Reset in Free mode: the next value is the phase-0 value (Rate 600: 0.01 Hz, a 100 s cycle) */
    setv(P_SYNC, 1); setv(P_RATE, 600); setv(P_FORMAT, 0);
    run_seconds(10);
    begin_case();
    press_reset();
    run_seconds(0.1);
    CHECK(S.errors == 0 && S.nvals >= 1 && S.vals[0] == 64, "Reset: first value %d (want 64), %d model errors", S.nvals ? S.vals[0] : -1, S.errors);
    run_seconds(25);                                   /* a quarter of the cycle */
    display(S.e, P_CYCLE, buf);
    CHECK(!strncmp(buf, "25.", 3) && strstr(buf, "/ 1m40s"), "Cycle shows \"%s\" (want 25.x s of 1m40s)", buf);
    /* Reset by a Q-Link turn: small values from 0.0078 up (MPC's 1/128 steps), 20 ms apart in real time, 0.5 s of audio
     * between them: one reset at the start of each turn, so the Cycle readout counts from the first tick */
    { struct timespec t20 = {0, 20000000};
      usleep(500 * 1000);
      for (int q = 1; q <= 12; q++) {
          S.e->setP(S.e, P_RESET, q / 128.0f);
          if (q == 1) { lfo_reset_phase(&S.ref, 0.0); for (int d = 0; d < NDEST; d++) S.d[d].have_last = 0; }
          run_seconds(0.5); nanosleep(&t20, NULL);
      }
      display(S.e, P_CYCLE, buf);
      usleep(600 * 1000);
      for (int q = 1; q <= 3; q++) {                                     /* a second turn, after a rest */
          S.e->setP(S.e, P_RESET, q / 128.0f);
          if (q == 1) { lfo_reset_phase(&S.ref, 0.0); for (int d = 0; d < NDEST; d++) S.d[d].have_last = 0; }
          run_seconds(0.5); nanosleep(&t20, NULL);
      }
      display(S.e, P_CYCLE, buf2);
      CHECK(!strncmp(buf, "6.0s", 4) && !strncmp(buf2, "1.5s", 4) && S.errors == 0,
            "Reset by Q-Link: one reset a turn: Cycle \"%s\" after 12 ticks (want 6.0s), \"%s\" after a second turn of 3 (want 1.5s), "
            "%d model errors", buf, buf2, S.errors);
      run_seconds(25.0); }                       /* the round trip below wants a phase past 0.2 */
    /* Retrigger On: each note-on resets the phase (the Cycle readout counts from it); a note-off and a note-on of velocity
     * 0 do not. Then Off again. */
    { VMidi ev; VEvents es = {1, 0, {&ev}};
      memset(&ev, 0, sizeof ev); ev.type = 1; ev.byteSize = sizeof ev;
      setv(P("retrig"), 1);
      ev.midiData[0] = 0x92; ev.midiData[1] = 60; ev.midiData[2] = 100;
      S.e->d(S.e, effProcessEvents, 0, 0, &es, 0);
      lfo_reset_phase(&S.ref, 0.0); for (int d = 0; d < NDEST; d++) S.d[d].have_last = 0;
      run_seconds(5.0);
      display(S.e, P_CYCLE, buf);
      ev.midiData[0] = 0x82; ev.midiData[2] = 0; S.e->d(S.e, effProcessEvents, 0, 0, &es, 0); run_seconds(1.0);
      ev.midiData[0] = 0x92; ev.midiData[2] = 0; S.e->d(S.e, effProcessEvents, 0, 0, &es, 0); run_seconds(1.0);
      display(S.e, P_CYCLE, buf2);
      CHECK(!strncmp(buf, "5.0s", 4) && !strncmp(buf2, "7.0s", 4) && S.errors == 0,
            "Retrigger On: Cycle \"%s\" 5 s after a note-on (want 5.0s), \"%s\" after a note-off and a velocity 0 (want 7.0s), "
            "%d model errors", buf, buf2, S.errors);
      setv(P("retrig"), 0);
      run_seconds(25.0); }

    /* 10: Log On writes what the plugin sends to <folder of the binary>/swlt.log; it is read at the end */
    unlink("/tmp/swlt.log");
    setv(P_MAXRATE, 3); setv(P_RATE, 800);              /* 1 Hz: many sends in 3 s */
    S.e->setP(S.e, P_LOG, 1.0f);
    begin_case();
    wrap_trace(0, P_CC, 0.25f);                         /* the diagnostic trace: one set, then the same read twice */
    wrap_trace(1, P_CC, 0.5f); wrap_trace(1, P_CC, 0.5f);
    run_seconds(3);
    int log_sends = S.sends, log_errors = S.errors;
    /* then D1 on lanes A and B (ch 1, ch 2) for 1 s: one SEND line for each channel, with lane=A and lane=B */
    setv(P("d1_lane_b"), 1);
    begin_case();
    run_seconds(1);
    int log_lane_sends = S.sends; log_errors += S.errors;
    setv(P("d1_lane_b"), 0);
    usleep(1200 * 1000);                               /* at least one heartbeat */
    S.e->setP(S.e, P_LOG, 0.0f);
    run_seconds(1);                                    /* sends with Log Off are not logged */

    /* the slowest Free rate: 1e-8 Hz, a cycle of 1e8 s */
    setv(P_RATE, 0);
    run_seconds(0.1);
    display(S.e, P_CYCLE, buf); display(S.e, P_RATE, buf2);
    CHECK(strstr(buf, "/ 1157d09h") != NULL && !strcmp(buf2, "10.0 nanohertz = 3 years 62 days 9 hours"),
          "slowest Free rate: Cycle \"%s\", Rate \"%s\" (want / 1157d09h, 10.0 nanohertz = 3 years 62 days 9 hours)", buf, buf2);
    setv(P_RATE, 600);

    /* 11: the state chunk: a second instance takes the settings and the Free-mode phase. C9 of the channel matrix: with
     * pads on and lane channels moved, the lanes round-trip too (T3.8). */
    setv(P_MORPH, 25); setv(P_DEPTH, 80); setv(P_LANE_A, 9); setv(P_CC, 11); setv(P_FORMAT, 1);
    setv(P("d1_lane_b"), 1); setv(P("d3_lane_d"), 1); setv(P("lane_b_chan"), 6); setv(P("lane_d_chan"), 16);
    run_seconds(1);
    int len = get_chunk(S.e, buf, sizeof buf);
    double fph = atof(strstr(buf, "fph=") + 4);
    AEffect *e2 = open_plugin();
    CHECK(fake_client_count() == 2 && !strcmp(fake_client_name(1), "Super Wavetable LFO Turbo 2"), "second port name: \"%s\"",
          fake_client_count() > 1 ? fake_client_name(1) : "(none)");
    e2->d(e2, effSetChunk, 0, len, buf, 0);
    float b2l[128], b2r[128], *o2[2] = {b2l, b2r};
    e2->pr(e2, 0, o2, 128);
    get_chunk(e2, buf2, sizeof buf2);
    double fph2 = atof(strstr(buf2, "fph=") + 4);
    *strstr(buf, "fph=") = 0;
    char *f2 = strstr(buf2, "fph="); *f2 = 0;
    CHECK(!strcmp(buf, buf2) && fabs(fph - fph2) < 1e-12 && fph > 0.2, "chunk round trip: settings equal %d, phase %.9f then %.9f\n     %s",
          !strcmp(buf, buf2), fph, fph2, buf);
    { int has = strstr(buf2, ";d1_lane_b=1;") && strstr(buf2, ";d3_lane_d=1;") && strstr(buf2, ";d1_lane_a=1;")
                && strstr(buf2, ";d2_lane_a=0;") && strstr(buf2, ";lane_a_chan=9;") && strstr(buf2, ";lane_b_chan=6;")
                && strstr(buf2, ";lane_d_chan=16;") && e2->getP(e2, P("d1_lane_b")) == 1.0f && e2->getP(e2, P("d1_lane_a")) == 1.0f
                && e2->getP(e2, P("d3_lane_d")) == 1.0f && e2->getP(e2, P("d2_lane_a")) == 0.0f && e2->getP(e2, P("d2_lane_b")) == 1.0f;
      CHECK(has && len < 4096 && !strncmp(buf2, "v=3;lanes_only=1;", 17),
            "C9, T3.8 chunk: the lanes round-trip (%d: the pads and lane channels in the chunk and in the second instance), the "
            "chunk starts \"v=3;lanes_only=1;\" and has %d bytes (want under 4096)", has, len); }
    /* T3.9 rollback: the chunk without "lanes_only=1" and without the 39 keys of 0.5 stage 1 has exactly 0.4.2's keys
     * less d1_chan .. d4_chan, in 0.4.2's order (a fixed copy of 0.4.2's STATE_KEYS and DEST_KEYS, engine.c of f713e7f),
     * so 0.4.2 reads a 0.4.3 project, and 0.4.3 a 0.4.4 one (each ignores the keys it does not know) */
    { static const char *const OLD_STATE[] = {"table", "morph", "rate", "sync", "phase", "max_rate", "output", "log", "trace",
          "scan", "scan_cycles", "scan_range", "scan_shape", "rate_band", "retrig", "scan_on", "scan_mode", "lane_a_chan",
          "lane_b_chan", "lane_c_chan", "lane_d_chan"};
      static const char *const OLD_DEST[] = {"on", "format", "cc", "nrpn_msb", "nrpn_lsb", "chan", "depth", "center", "cc_lsb",
          "lane_a", "lane_b", "lane_c", "lane_d"};
      char want[2048] = "v;", got[2048] = "", tmp[4096], k[32];
      for (size_t i = 0; i < sizeof OLD_STATE / sizeof OLD_STATE[0]; i++) { strcat(want, OLD_STATE[i]); strcat(want, ";"); }
      for (int d = 0; d < NDEST; d++)
          for (size_t i = 0; i < sizeof OLD_DEST / sizeof OLD_DEST[0]; i++)
              if (strcmp(OLD_DEST[i], "chan")) { snprintf(k, sizeof k, "d%d_%s;", d + 1, OLD_DEST[i]); strcat(want, k); }
      snprintf(tmp, sizeof tmp, "%s", buf2);
      for (char *t = strtok(tmp, ";"); t; t = strtok(NULL, ";")) {
          char *q = strchr(t, '='); if (q) *q = 0;
          int isnew = 0; for (int i = 599; i < NP; i++) isnew |= !strcmp(t, PARAMS[i].key);
          if (strcmp(t, "lanes_only") && !isnew) { strcat(got, t); strcat(got, ";"); }
      }
      CHECK(!strcmp(got, want), "T3.9 rollback: the chunk less lanes_only has 0.4.2's keys less dN_chan, in order (%d)\n     %s",
            !strcmp(got, want), got); }
    e2->d(e2, effClose, 0, 0, 0, 0);
    AEffect *e3 = open_plugin();
    CHECK(fake_client_count() == 3 && !strcmp(fake_client_name(2), "Super Wavetable LFO Turbo 2"), "a closed slot is used again: \"%s\"",
          fake_client_count() > 2 ? fake_client_name(2) : "(none)");
    /* the pads of an instance as a 16-letter text, D1 A..D, then D2 .. D4: "1" on, "0" off */
#define PADS(fx, out) do { for (int d_ = 0; d_ < NDEST; d_++) for (int l_ = 0; l_ < 4; l_++) { char k_[16]; \
        snprintf(k_, sizeof k_, "d%d_lane_%c", d_ + 1, 'a' + l_); (out)[4 * d_ + l_] = (fx)->getP((fx), P(k_)) != 0.0f ? '1' : '0'; } \
        (out)[16] = 0; } while (0)
    { /* T3.7 the fold: a v=3 chunk of before the lanes (the same text without the lane keys and without the marker, with
       * the own channels d1_chan=9 and d2_chan=3 of then) into an instance with other pads on and a lane channel moved:
       * no marker and no lit pad, so Dn lights on lane n and the lanes take the saved channels (1 where none is saved) */
      char old[4096] = "", c3[4096], pads[20];
      e3->setP(e3, P("d2_lane_c"), 1.0f); e3->setP(e3, P("d4_lane_a"), 1.0f); e3->setP(e3, P("lane_a_chan"), 1.0f);
      int lit0 = e3->getP(e3, P("d2_lane_c")) == 1.0f && e3->getP(e3, P("d4_lane_a")) == 1.0f;
      for (char *tok = strtok(buf, ";"); tok; tok = strtok(NULL, ";"))
          if (!strstr(tok, "lane")) { strcat(old, tok); strcat(old, ";"); }
      strcat(old, "d1_chan=9;d2_chan=3;fph=0.5");
      e3->d(e3, effSetChunk, 0, (int)strlen(old) + 1, old, 0);
      get_chunk(e3, c3, sizeof c3);
      PADS(e3, pads);
      int folded = !strcmp(pads, "1000010000100001") && strstr(c3, ";lane_a_chan=9;lane_b_chan=3;lane_c_chan=1;lane_d_chan=1;")
                   && strstr(c3, ";d1_cc=11;") && !strncmp(c3, "v=3;lanes_only=1;", 17) && !strstr(c3, "d1_chan");
      CHECK(lit0 && folded && !strncmp(old, "v=3;", 4) && !strstr(old, "lane"),
            "T3.7 fold: a v=3 chunk without lane keys and without the marker into an instance with 2 other pads on (%d) folds "
            "(%d): pads %s (want 1000010000100001), lanes on the saved channels 9, 3 and 1, 1, its other settings loaded",
            lit0, folded, pads);
      /* the marker's fail control: the same kind of chunk with "lanes_only=1" and all pads off stays all off, and its
       * dN_chan token is ignored; without the marker it folds */
      static const char mk[] = "v=3;lanes_only=1;lane_a_chan=7;d1_on=1;d1_chan=5;fph=0.5";
      static const char nomk[] = "v=3;lane_a_chan=7;d1_on=1;d1_chan=5;fph=0.5";
      char vt[32], pads2[20];
      e3->d(e3, effSetChunk, 0, sizeof mk, (void *)mk, 0);
      PADS(e3, pads); display(e3, PD(0, "value"), vt);
      float la = e3->getP(e3, P("lane_a_chan")), lb = e3->getP(e3, P("lane_b_chan"));
      e3->d(e3, effSetChunk, 0, sizeof nomk, (void *)nomk, 0);
      PADS(e3, pads2);
      float la2 = e3->getP(e3, P("lane_a_chan"));
      CHECK(!strcmp(pads, "0000000000000000") && fabsf(la - 6 / 15.0f) < 1e-4f && fabsf(lb - 1 / 15.0f) < 1e-4f
            && !strcmp(vt, "no lane") && !strcmp(pads2, "1000010000100001") && fabsf(la2 - 4 / 15.0f) < 1e-4f,
            "T3.7 marker: a chunk with lanes_only=1 and no pad loads all off (pads %s, lane A ch %.0f, B ch %.0f: want 7 and 2), "
            "D1 VALUE \"%s\" (want \"no lane\"); the same without the marker folds (pads %s, lane A ch %.0f: want 5)",
            pads, la * 15 + 1, lb * 15 + 1, vt, pads2, la2 * 15 + 1);
      /* a mixed old chunk: no marker, one pad lit: it loads as saved, its dN_chan tokens are dropped, no fold */
      static const char mixed[] = "v=3;lane_a_chan=1;d1_on=1;d1_chan=5;d2_on=1;d2_chan=6;d1_lane_b=1;fph=0.5";
      e3->d(e3, effSetChunk, 0, sizeof mixed, (void *)mixed, 0);
      PADS(e3, pads); display(e3, PD(1, "value"), vt);
      float lm = e3->getP(e3, P("lane_b_chan"));
      CHECK(!strcmp(pads, "0100000000000000") && fabsf(lm - 1 / 15.0f) < 1e-4f && !strcmp(vt, "no lane"),
            "T3.7 mixed: an old chunk with one pad lit loads as saved (pads %s, want 0100000000000000; lane B ch %.0f, want 2), "
            "D2 with no pad: VALUE \"%s\" (want \"no lane\")", pads, lm * 15 + 1, vt); }
    e3->d(e3, effClose, 0, 0, 0, 0);
    setv(P("d1_lane_b"), 0); setv(P("d3_lane_d"), 0); setv(P("lane_b_chan"), 2); setv(P("lane_d_chan"), 4); setv(P_LANE_A, 1);

    /* a chunk of 0.1.0 (one destination) loads into destination 1, and folds (T3.7): D1 on lane A with its saved
     * channel 9, lanes B to D on channel 1 */
    { AEffect *e4 = open_plugin();
      static const char v1[] = "v=1;table=1;morph=25;rate=600;sync=1;depth=80;center=40;phase=90;format=1;cc=11;nrpn_msb=3;"
                               "nrpn_lsb=7;chan=9;max_rate=3;output=1;log=0;fph=0.25";
      e4->d(e4, effSetChunk, 0, sizeof v1, (void *)v1, 0);
      e4->pr(e4, 0, o2, 128);
      get_chunk(e4, buf2, sizeof buf2);
      static const char want1[] = "v=3;lanes_only=1;table=1;morph=25;rate=0;sync=1;phase=90;max_rate=3;output=1;log=0;trace=0;"
                                  "scan=0;scan_cycles=2;scan_range=100;scan_shape=0;rate_band=0;retrig=0;scan_on=0;scan_mode=0;"
                                  "lane_a_chan=9;lane_b_chan=1;lane_c_chan=1;lane_d_chan=1;freeze=0;scan_trig=0;quantize=1;"
                                  "reverse=0;skew=50;smooth=0;steps=1;rnd_mode=0;rnd_kind=0;rnd_amount=50;rnd_variance=100;"
                                  "rnd_steps=4;rnd_seed=0;qspan=0;scan_seed=0;repeats=1;trig_notes=0;trig_note=60;"
                                  "reset_quant=0;delay=0;fade=0;cycle_reset=0;reset_bars=2;delay_mode=0;"
                                  "level=100;vel_level=0;spread=0;d1_on=1;d1_format=1;d1_cc=11;d1_nrpn_msb=3;"
                                  "d1_nrpn_lsb=7;d1_depth=80;d1_center=40;d1_cc_lsb=0;d1_lane_a=1;d1_lane_b=0;d1_lane_c=0;"
                                  "d1_lane_d=0;d1_min=0;d1_max=100;d1_curve=3;d1_phase=0;d1_pos=0;d1_rate=4;d1_freeze=0;"
                                  "d1_bend=2;d1_mmode=0;d1_view=0;d1_quant=1;d1_qspan=0;d2_on=0;";
      CHECK(!strncmp(buf2, want1, strlen(want1)) &&
            fabs(atof(strstr(buf2, "fph=") + 4) - 0.25) < 1e-3,
            "a chunk of version 1 loads into destination 1 and folds onto lane A\n     %s", buf2);
      e4->d(e4, effClose, 0, 0, 0, 0); }

    /* Output windows (skin v2): one period of each destination's output after Depth and Center, 64 columns, an empty
     * column at the playhead, reported by the wrapper's trace thread at 30 ticks a second; Trace Live, Pause, Off; the
     * owner's last choice in swlt.prefs for new instances. Real time: the trace thread runs on the wall clock. */
    {
        int T0 = P("d1_t01"), TR = P("trace");
        CHECK(T0 == 92 && P("d4_t64") == T0 + 255, "the columns are params %d .. %d (want 92 .. 347, engine.c TRACE_FIRST)", T0, P("d4_t64"));
        struct timespec ms300 = {0, 300000000};
        /* Output Off: the windows do not depend on it, and the state chunks above left the plugin and the model apart */
        setv(P_SYNC, 1); setv(P_RATE, 600); setv(P_MORPH, 30); setv(P_OUTPUT, 0);   /* Free 0.01 Hz: the playhead stands */
        const double dep[NDEST] = {100, -50, 40, 100}, cen[NDEST] = {50, 30, 80, 0};
        for (int d = 0; d < NDEST; d++) { setv(PD(d, "depth"), dep[d]); setv(PD(d, "center"), cen[d]); }
        S.e->setP(S.e, TR, 0.0f);                                                  /* Live */
        run_seconds(0.5);
        nanosleep(&ms300, NULL); nanosleep(&ms300, NULL);
        long r_live = atomic_load(&t_reports);
        int head = (int)(S.ref.base_ph * 64) % 64, bad = 0, zeros = 0, zero_at_head = 0;   /* the time in the cycle */
        float col0[256];
        for (int d = 0; d < NDEST; d++)
            for (int c = 0; c < 64; c++) {
                float got = S.e->getP(S.e, T0 + 64 * d + c);
                col0[64 * d + c] = got;
                double out = lfo_scale(lfo_read(lfo_table(0), (c + 0.5) / 64, 0.3), dep[d] / 100.0, cen[d] / 100.0);
                int fr = 1 + (int)lround(out * 38);
                double want = lround(fr * 255.0 / 39) / 255.0;
                if (got == 0.0f) { zeros++; zero_at_head += c == head; }
                else if (fabs(got - want) > 1e-4) bad++;
            }
        CHECK(bad == 0 && zeros == NDEST && zero_at_head == NDEST,
              "Live: 4 windows of the shape after Depth and Center: %d wrong columns, %d empty (want 4, all at the playhead column %d: %d)",
              bad, zeros, head, zero_at_head);
        CHECK(r_live >= 256 && atomic_load(&t_bad) == 0, "Live: %ld column reports, %ld outside the columns or 0..1", r_live, atomic_load(&t_bad));
        /* a Depth change redraws its window in Live */
        setv(PD(1, "depth"), 100); run_seconds(0.05); nanosleep(&ms300, NULL);
        int moved = 0; for (int c = 0; c < 64; c++) moved += S.e->getP(S.e, T0 + 64 + c) != col0[64 + c];
        CHECK(moved > 32, "Live: Depth of destination 2 from -50 to 100 redraws %d of its 64 columns", moved);
        /* the LFO page window: the raw shape at Position 30%, no Depth or Center, no gap; the playhead (lp, the owner's
         * pick of the 0.4 demo: a pale bar and a white dash) at the playhead column only, on the line's frame; the value
         * meter (lpos) at the wave's value now */
        int LW = P("lw_01"), lbad = 0, lzero = 0;
        CHECK(LW == T0 + 256 && P("lw_64") == LW + 63, "the LFO window's columns are params %d .. %d (want 348 .. 411)", LW, P("lw_64"));
        int LP = P("lp_01"), POS = P("lpos"), RST = P("rst_lit");
        CHECK(LP == 437 && P("lp_64") == LP + 63 && POS == LP + 64 && RST == POS + 1,
              "the overlays are params %d, %d, %d (want 437, 501, 502: engine.c LP_FIRST)", LP, POS, RST);
        int hbad = 0;
        for (int c = 0; c < 64; c++) {
            double w = lfo_read(lfo_table(0), (c + 0.5) / 64, 0.3);
            int fr = 1 + (int)lround((0.5 + 0.5 * w) * 38);
            double want = lround(fr * 255.0 / 39) / 255.0;
            float got = S.e->getP(S.e, LW + c);
            if (got == 0.0f) lzero++;
            else lbad += fabs(got - want) > 1e-4;
            hbad += fabs(S.e->getP(S.e, LP + c) - (c == head ? want : 0.0)) > 1e-4;
        }
        CHECK(lbad == 0 && lzero == 0 && hbad == 0, "Live: the LFO window shows the raw shape at Position 30%% (%d wrong columns, "
              "%d empty: want 0) and the playhead at column %d only (%d wrong overlay values)", lbad, lzero, head, hbad);
        /* Phase moves the drawn wave, not the playhead: at 90 degrees column c shows the table at c / 64 + 1/4, in the
         * LFO window and in each destination window; the playhead stays at the time in the cycle */
        { setv(P_PHASE, 90); run_seconds(0.01); nanosleep(&ms300, NULL);
          int h2 = (int)(S.ref.base_ph * 64) % 64, pbad = 0, pzero = 0;
          for (int c = 0; c < 64; c++) {
              double x = (c + 0.5) / 64 + 0.25; if (x >= 1.0) x -= 1.0;
              double w = lfo_read(lfo_table(0), x, 0.3);
              int fr = 1 + (int)lround((0.5 + 0.5 * w) * 38);
              double want = lround(fr * 255.0 / 39) / 255.0;
              pbad += fabs(S.e->getP(S.e, LW + c) - want) > 1e-4;
              pbad += fabs(S.e->getP(S.e, LP + c) - (c == h2 ? want : 0.0)) > 1e-4;
              int fd = 1 + (int)lround(lfo_scale(w, dep[0] / 100.0, cen[0] / 100.0) * 38);
              float gd = S.e->getP(S.e, T0 + c);
              if (gd == 0.0f) pzero += c == h2 ? 1 : 100;
              else pbad += fabs(gd - lround(fd * 255.0 / 39) / 255.0) > 1e-4;
          }
          CHECK(pbad == 0 && pzero == 1, "Phase 90: the windows show the wave a quarter cycle on (%d wrong values), the playhead stays "
                "at the time in the cycle, column %d (%d: want 1)", pbad, h2, pzero);
          setv(P_PHASE, 0); run_seconds(0.01); nanosleep(&ms300, NULL); }
        /* Scan (the tile) and Scan Mode drive the scan; 0.3's one list still loads into them */
        { char b[32]; int ok = 1;
          setv(P("scan_on"), 1); setv(P("scan_mode"), 1); display(S.e, P("scan"), b); ok &= !strcmp(b, "Step");
          setv(P("scan_on"), 0); display(S.e, P("scan"), b); ok &= !strcmp(b, "Off");
          display(S.e, P("scan_mode"), b); ok &= !strcmp(b, "Step");          /* Off keeps the mode */
          setv(P("scan"), 1); display(S.e, P("scan_on"), b); ok &= !strcmp(b, "On");
          display(S.e, P("scan_mode"), b); ok &= !strcmp(b, "Smooth");
          setv(P("scan"), 0); display(S.e, P("scan_on"), b); ok &= !strcmp(b, "Off");
          CHECK(ok, "Scan On and Scan Mode give Scan; the 0.3 list sets them"); }
        /* the text readouts as cells (glyph frames of engine.c GLYPHS): each reads as its text, right-aligned */
        { static const char G[] = " 0123456789./!-:?abcdefghijklmnopqrstuvwxyzBNPR";
          int TX = P("d1_vc01"), CY = P("cy_01"), bad = 0, rbad = 0; char first[160] = "";
          CHECK(TX == 504 && P("d4_vc10") == TX + 39 && CY == TX + 40 && P("cy_16") == CY + 15,
                "the text cells are params %d .. %d (want 504 .. 559: engine.c TX_FIRST)", TX, P("cy_16"));
          for (int k = 0; k < NDEST + 1; k++) {
              int n = k < NDEST ? 10 : 16, p0 = k < NDEST ? TX + 10 * k : CY;
              char want[64], got[64] = "", padded[64];
              display(S.e, k < NDEST ? PD(k, "value") : P_CYCLE, want);
              for (int c = 0; c < n; c++) {
                  int g = (int)lround(S.e->getP(S.e, p0 + c) * (sizeof G - 2));
                  got[c] = g >= 0 && g < (int)sizeof G - 1 ? G[g] : '#';
              }
              got[n] = 0;
              snprintf(padded, sizeof padded, "%*s", n, want);
              if (strcmp(got, padded) && !bad++) snprintf(first, sizeof first, "\"%s\" (want \"%s\")", got, padded);
          }
          /* T3.13: what the trace thread reported at each cell's index (engine.c TX_FIRST) is the cell's value; a cell
           * never reported is blank (0). A wrong TX_FIRST sends each cell to another index. The compare runs at a
           * standstill: this thread runs no audio block here, so the engine's state (the values, the phase) and with it
           * every text stands still; only the trace thread runs, and once it has reported its latest tick the reports
           * equal the cells. A report can be one tick behind a read: up to 1 s for the two to agree. rep_val holds every
           * report of S.e from its first tick on (see host()), so a cell that was reported once and never changed
           * since is still there. */
          for (int tries = 0; tries < 10; tries++) {
              rbad = 0;
              for (int p = TX; p < TX + 4 * 10 + 16; p++) {
                  uint32_t b = atomic_load(&rep_val[p]); float r; memcpy(&r, &b, sizeof r);
                  rbad += fabsf(r - S.e->getP(S.e, p)) > 1e-4f;
              }
              if (!rbad) break;
              struct timespec ms100 = {0, 100000000}; nanosleep(&ms100, NULL);
          }
          CHECK(bad == 0 && rbad == 0 && atomic_load(&rep_main) == S.e, "the VALUE and CYCLE cells read as their texts: %d "
                "wrong %s; %d of the 56 cells reported at their index with another value (want 0); the reports are S.e's (%d)",
                bad, first, rbad, atomic_load(&rep_main) == S.e); }
        { float pm = S.e->getP(S.e, POS);
          double wpm = lround((1 + lround((0.5 + 0.5 * S.ref.wave) * 38)) * 255.0 / 39) / 255.0;
          CHECK(fabs(pm - wpm) < 1e-4, "the value meter shows %g for the wave %.4f now (want %g)", pm, S.ref.wave, wpm); }
        /* the Reset flash: lit for 0.25 s after a reset */
        { struct timespec ms100 = {0, 100000000};
          press_reset(); nanosleep(&ms100, NULL);
          float lit = S.e->getP(S.e, RST);
          nanosleep(&ms300, NULL);
          float unlit = S.e->getP(S.e, RST);
          CHECK(lit == 1.0f && unlit == 0.0f, "Reset flash: %g 0.1 s after a reset (want 1), %g 0.4 s after (want 0)", lit, unlit); }
        head = (int)(S.ref.base_ph * 64) % 64;
        /* a Smooth scan (Wrap, 2 cycles) on a 2 Hz LFO in about real time: the LFO window shows the shape at a Position
         * that moves, and the windows redraw at most 7.5 times a second (SCAN_REDRAW) */
        setv(P_RATE, 830); setv(P("scan"), 1); setv(P("scan_cycles"), 0); setv(P("scan_range"), 100); setv(P("scan_shape"), 1);
        setv(P_MORPH, 0);
        long r0 = atomic_load(&t_reports);
        struct timespec ts0, tn; clock_gettime(CLOCK_MONOTONIC, &ts0);
        double seen_pos[64]; int nseen = 0, unmatched = 0;
        for (int k = 0; k < 30; k++) {
            run_seconds(1.0 / 30); struct timespec t33 = {0, 33333333}; nanosleep(&t33, NULL);
            if (k % 3) continue;
            /* a stable picture: the trace thread rewrites the columns while it computes, so read until two reads agree */
            float cv[64], cv2[64]; int same = 0;
            for (int tries = 0; tries < 20 && !same; tries++) {
                for (int c = 0; c < 64; c++) cv[c] = S.e->getP(S.e, LW + c);
                struct timespec t5 = {0, 5000000}; nanosleep(&t5, NULL);
                for (int c = 0; c < 64; c++) cv2[c] = S.e->getP(S.e, LW + c);
                same = !memcmp(cv, cv2, sizeof cv);
            }
            double best = -1; int bestbad = 1 << 30;      /* the Position whose shape the window shows */
            for (int q = 0; q <= 20000; q++) {   /* a grid of 1/1000 missed 2.8% of real Positions (one column on a rounding edge) */
                int b = 0;
                for (int c = 0; c < 64 && b < bestbad; c++) {
                    int fr = 1 + (int)lround((0.5 + 0.5 * lfo_read(lfo_table(0), (c + 0.5) / 64, q / 20000.0)) * 38);
                    b += cv[c] != 0.0f && fabs(cv[c] - lround(fr * 255.0 / 39) / 255.0) > 1e-4;   /* 0: the playhead */
                }
                if (b < bestbad) { bestbad = b; best = q / 20000.0; }
            }
            if (bestbad > 0) unmatched++; else seen_pos[nseen++] = best;
        }
        clock_gettime(CLOCK_MONOTONIC, &tn);
        double wall = tn.tv_sec - ts0.tv_sec + (tn.tv_nsec - ts0.tv_nsec) * 1e-9;
        double rps = (atomic_load(&t_reports) - r0) / wall;
        int distinct = 0; for (int i = 0; i < nseen; i++) { int dup = 0; for (int j = 0; j < i; j++) dup |= fabs(seen_pos[i] - seen_pos[j]) < 0.02; distinct += !dup; }
        CHECK(unmatched == 0 && distinct >= 3 && rps < 7.5 * 320 + 4 * 2 * 30 + 100,
              "Smooth scan: the LFO window matches a table Position in %d of %d looks (%d distinct), %.0f reports a second (cap %.0f)",
              nseen, nseen + unmatched, distinct, rps, 7.5 * 320 + 4 * 2 * 30 + 100);
        setv(P("scan"), 0); setv(P_RATE, 600); setv(P_MORPH, 30); run_seconds(0.05); nanosleep(&ms300, NULL);
        /* Position moved 60 times a second (as an MPC modulation source or a fast Q-Link): at most 7.5 new shapes a
         * second (SHAPE_REDRAW), and after the moves stop the last Position shows */
        { long r5 = atomic_load(&t_reports);
          struct timespec a0, a1, t16 = {0, 16666667}; clock_gettime(CLOCK_MONOTONIC, &a0);
          for (int k = 0; k < 120; k++) { setv(P_MORPH, k % 2 ? 10 : 60 + k % 30); nanosleep(&t16, NULL); }
          clock_gettime(CLOCK_MONOTONIC, &a1);
          double rps5 = (atomic_load(&t_reports) - r5) / (a1.tv_sec - a0.tv_sec + (a1.tv_nsec - a0.tv_nsec) * 1e-9);
          setv(P_MORPH, 30); nanosleep(&ms300, NULL);
          int wrong = 0;
          for (int c = 0; c < 64; c++) {
              int fr = 1 + (int)lround((0.5 + 0.5 * lfo_read(lfo_table(0), (c + 0.5) / 64, 0.3)) * 38);
              float got = S.e->getP(S.e, LW + c);
              wrong += got != 0.0f && fabs(got - lround(fr * 255.0 / 39) / 255.0) > 1e-4;
          }
          CHECK(rps5 < 7.5 * 321 + 150 && wrong == 0,
                "Position moved 60 times a second: %.0f reports a second (cap %.0f), then %d wrong columns at the last Position",
                rps5, 7.5 * 321 + 150, wrong); }
        /* Pause: the picture stays, and the reports stop once it is out */
        S.e->setP(S.e, TR, 0.5f); nanosleep(&ms300, NULL);
        float before[256]; for (int i = 0; i < 256; i++) before[i] = S.e->getP(S.e, T0 + i);
        long r1 = atomic_load(&t_reports);
        setv(PD(0, "depth"), 20); run_seconds(0.2); nanosleep(&ms300, NULL); nanosleep(&ms300, NULL);
        int same = 0; for (int i = 0; i < 256; i++) same += S.e->getP(S.e, T0 + i) == before[i];
        CHECK(same == 256 && atomic_load(&t_reports) == r1, "Pause: %d of 256 columns unchanged after a Depth change, %ld reports (want 0)",
              same, atomic_load(&t_reports) - r1);
        /* Off: empty windows, then no reports. The engine takes a choice as the owner's only 2 s after the instance opened. */
        for (;;) { struct timespec n; clock_gettime(CLOCK_MONOTONIC, &n);
                   if (n.tv_sec - opened.tv_sec + (n.tv_nsec - opened.tv_nsec) * 1e-9 > 2.2) break; nanosleep(&ms300, NULL); }
        S.e->setP(S.e, TR, 1.0f); nanosleep(&ms300, NULL);
        int empty = 0; for (int i = 0; i < 256; i++) empty += S.e->getP(S.e, T0 + i) == 0.0f;
        long r2 = atomic_load(&t_reports); nanosleep(&ms300, NULL); nanosleep(&ms300, NULL);
        CHECK(empty == 256 && atomic_load(&t_reports) == r2, "Off: %d of 256 columns empty, then %ld reports (want 0)", empty, atomic_load(&t_reports) - r2);
        /* a reset wakes the reporter for the flash: on, off, then quiet again */
        { struct timespec ms100 = {0, 100000000};
          press_reset(); nanosleep(&ms100, NULL);
          float lit = S.e->getP(S.e, P("rst_lit"));
          nanosleep(&ms300, NULL); nanosleep(&ms300, NULL);
          long r3 = atomic_load(&t_reports); float unlit = S.e->getP(S.e, P("rst_lit"));
          nanosleep(&ms300, NULL);
          CHECK(lit == 1.0f && unlit == 0.0f && r3 - r2 == 2 && atomic_load(&t_reports) == r3,
                "Off: a reset lights the flash (%g, then %g), %ld reports (want 2), then %ld (want 0)", lit, unlit, r3 - r2,
                atomic_load(&t_reports) - r3); }
        char sc[8192]; get_chunk(S.e, sc, sizeof sc);
        CHECK(strstr(sc, ";trace=2;") != NULL, "the state chunk has trace=2");
        /* the owner's choice (more than 2 s after the instance opened) went to swlt.prefs; a new instance starts with it,
         * and a state chunk sets the instance but not the file */
        nanosleep(&ms300, NULL);
        char pf[64] = ""; FILE *f = fopen(PREF_NEW, "r"); if (f) { if (!fgets(pf, sizeof pf, f)) pf[0] = 0; fclose(f); }
        CHECK(!strcmp(pf, "trace=2\n"), "prefs/swlt.prefs has \"%.*s\" (want trace=2)", (int)strcspn(pf, "\n"), pf);
        { struct stat st;   /* 0.6.1: the write made the folder prefs/ and did not go to the old place at the root */
          CHECK(stat(PREF_FOLDER, &st) == 0 && S_ISDIR(st.st_mode) && stat(PREF_OLD, &st) != 0,
                "0.6.1: the write made the folder %s and wrote no %s (the place of 0.6.0)", PREF_FOLDER, PREF_OLD); }
        AEffect *e2 = open_plugin();
        float t2 = e2->getP(e2, TR);
        e2->d(e2, effSetChunk, 0, 13, "v=2;trace=0;", 0);
        float t3 = e2->getP(e2, TR);
        nanosleep(&ms300, NULL);
        pf[0] = 0; f = fopen(PREF_NEW, "r"); if (f) { if (!fgets(pf, sizeof pf, f)) pf[0] = 0; fclose(f); }
        CHECK(t2 == 1.0f && t3 == 0.0f && !strcmp(pf, "trace=2\n"),
              "a new instance starts at Trace %g (want 1, Off), a chunk sets %g (want 0), swlt.prefs stays \"%.*s\"", t2, t3,
              (int)strcspn(pf, "\n"), pf);
        e2->d(e2, effClose, 0, 0, 0, 0);
        /* 0.6.1: the old place (the root of the plugin folder, 0.6.0 and older) is read only when the new file is absent,
         * and a write goes only to the new place */
        f = fopen(PREF_OLD, "w"); if (f) { fputs("trace=1\n", f); fclose(f); }   /* Pause */
        AEffect *e3 = open_plugin(); float both = e3->getP(e3, TR); e3->d(e3, effClose, 0, 0, 0, 0);
        unlink(PREF_NEW);
        e3 = open_plugin(); float only_old = e3->getP(e3, TR); e3->d(e3, effClose, 0, 0, 0, 0);
        CHECK(both == 1.0f && only_old == 0.5f,
              "0.6.1: with both files a new instance starts at Trace %g (want 1, Off: the new file wins), with only the old "
              "file at %g (want 0.5, Pause: the old file is read)", both, only_old);
        S.e->setP(S.e, TR, 0.0f);
        nanosleep(&ms300, NULL);
        pf[0] = 0; f = fopen(PREF_NEW, "r"); if (f) { if (!fgets(pf, sizeof pf, f)) pf[0] = 0; fclose(f); }
        char po[64] = ""; f = fopen(PREF_OLD, "r"); if (f) { if (!fgets(po, sizeof po, f)) po[0] = 0; fclose(f); }
        CHECK(!strcmp(pf, "trace=0\n") && !strcmp(po, "trace=1\n"),
              "0.6.1: a choice of Live writes prefs/swlt.prefs \"%.*s\" (want trace=0) and leaves the old file \"%.*s\" "
              "(want trace=1)", (int)strcspn(pf, "\n"), pf, (int)strcspn(po, "\n"), po);
        unlink(PREF_OLD);
        setv(P_SYNC, 0); setv(P_MORPH, 0);
        for (int d = 0; d < NDEST; d++) { setv(PD(d, "depth"), 100); setv(PD(d, "center"), 50); }
    }

    /* an unknown state version keeps the settings */
    get_chunk(S.e, buf, sizeof buf);
    S.e->d(S.e, effSetChunk, 0, 12, "v=9;morph=1", 0);
    get_chunk(S.e, buf2, sizeof buf2);
    *strstr(buf, "fph=") = 0; *strstr(buf2, "fph=") = 0;
    CHECK(!strcmp(buf, buf2), "a chunk of an unknown version changes nothing");

    /* The page rule (engine.c): a new instance, as a project load makes it, with no read of MPC's main thread at first.
     * Tempo mode at "beat" and 120 BPM: 2 cycles a second, and the phase is the song position, so the test sets the
     * picture with the song position. Destinations 2 to 4 are on as 14-bit CC, NRPN and pitch bend for the MIDI
     * comparison. Real time: the display tick and the rule run on the wall clock. */
    {
        int LP = P("lp_01"), T0 = P("d1_t01"), POS = P("lpos"), CY = P("cy_01"), VC = P("d1_vc01");
        static snap_t A, B, C;
        mm_show(S.e, 0);                                /* the stand-in reads nothing */
        ti.flags = kTempoValid | kPpqValid | kPlaying; ti.ppqPos = 0;
        AEffect *e5 = open_plugin();
        e5->setP(e5, P("trace"), 0.0f);                 /* Live, whatever swlt.prefs says */
        for (int d = 1; d < NDEST; d++) { e5->setP(e5, PD(d, "on"), 1.0f); e5->setP(e5, PD(d, "format"), d / 3.0f); }
        e5->setP(e5, PD(3, "lane_b"), 1.0f);            /* D4 on lanes B (ch 2) and D (ch 4) */
        atomic_store(&rep_scr, 0); atomic_store(&rep_fx, e5);

        /* shown by default: the screen parameters move from the start */
        { float seen[32]; int distinct = 0;
          for (int k = 0; k < 24; k++) {                /* 0.8 s */
              rt_tick(e5);
              float v = e5->getP(e5, POS); int dup = 0;
              for (int j = 0; j < distinct; j++) dup |= seen[j] == v;
              if (!dup) seen[distinct++] = v;
          }
          CHECK(atomic_load(&rep_scr) >= 50 && distinct >= 5,
                "page, shown at the start: in the first 0.8 s of a new instance %ld reports of screen parameters (want 50 or more), "
                "the value meter takes %d values (want 5 or more)", atomic_load(&rep_scr), distinct); }

        /* hide: 2.2 s more of changes with no read of MPC 3 Main. Then 1.5 s in which the LFO runs on: every screen
         * parameter and every text holds, no report of them leaves, D1 Mod moves, and the MIDI goes out (compared below) */
        for (int k = 0; k < 66; k++) rt_tick(e5);
        snap(e5, &A);
        long r_hid = atomic_load(&rep_scr);
        int h0, h1, mods_h;
        midi_pass(e5, 45, &h0, &h1, &mods_h);
        snap(e5, &B);
        CHECK(snap_diff(&A, &B) == 0 && atomic_load(&rep_scr) == r_hid,
              "page, hidden after 3 s of changes with no read of MPC 3 Main: in 1.5 s more %d of the 585 screen parameters and 6 texts "
              "change, %ld reports of them (want 0 and 0); Cycle reads \"%s\", D1 Value \"%s\"",
              snap_diff(&A, &B), atomic_load(&rep_scr) - r_hid, B.txt[0], B.txt[2]);
        CHECK(mods_h >= 30, "page, hidden: D1 Mod changes from read to read (%d of 45 reads differ from the read before, want 30 or more)", mods_h);

        /* no wake: the names of all 599 from a thread with another name. (Until 0.5.4 also one name read of MPC 3 Main;
         * since 0.5.5 any read of MPC 3 Main wakes the page: page case P3b.) */
        { pthread_t ot;
          mm_show(e5, 0);
          int made = pthread_create(&ot, NULL, other_thread, e5) == 0;
          if (made) pthread_join(ot, NULL);
          for (int k = 0; k < 36; k++) rt_tick(e5);      /* 1.2 s */
          snap(e5, &C);
          CHECK(made && snap_diff(&A, &C) == 0 && atomic_load(&rep_scr) == r_hid,
                "page, no wake: after 599 name reads of a thread \"modrunner\" %d screen parameters and texts change, %ld reports "
                "(want 0 and 0)", snap_diff(&A, &C), atomic_load(&rep_scr) - r_hid); }

        /* wake: the transport stops at a song position whose playhead column is not the one that the still picture
         * shows. The picture stays. Then MPC 3 Main reads the names of all 599 parameters, and nothing else happens:
         * within 0.2 s the picture is the current one (the playhead, destination 1's window, the texts as cells). */
        {
          int held_head = -1;
          for (int c = 0; c < 64; c++) if (A.v[LP + c] != 0.0f) held_head = c;
          int target = (held_head + 21) % 64;
          /* 0.4.5: at a stop the LFO stands where play stopped, so the stop comes first and then a locate */
          ti.flags = kTempoValid | kPpqValid; e5->pr(e5, 0, o, 128);
          ti.ppqPos = 1000.0 + (target + 0.5) / 64.0;
          for (int b = 0; b < 2; b++) e5->pr(e5, 0, o, 128);
          struct timespec ms200 = {0, 200000000};
          nanosleep(&ms200, NULL);
          snap(e5, &C);
          int still = snap_diff(&A, &C) == 0 && atomic_load(&rep_scr) == r_hid;
          mm_do(MM_BURST);
          nanosleep(&ms200, NULL);
          int bad = 0, heads = 0;
          for (int c = 0; c < 64; c++) {
              double w = lfo_read(lfo_table(0), (c + 0.5) / 64, 0.0);
              double line = lround((1 + lround((0.5 + 0.5 * w) * 38)) * 255.0 / 39) / 255.0;
              double col = lround((1 + lround(lfo_scale(w, 1.0, 0.5) * 38)) * 255.0 / 39) / 255.0;
              float lp = e5->getP(e5, LP + c), dc = e5->getP(e5, T0 + c);
              heads += lp != 0.0f;
              bad += fabs(lp - (c == target ? line : 0.0)) > 1e-4;
              bad += fabs(dc - (c == target ? 0.0 : col)) > 1e-4;
          }
          char want[64], got[64], pad[64]; int tbad = 0;
          display(e5, P_CYCLE, want); cells_text(e5, CY, 16, got); snprintf(pad, sizeof pad, "%16s", want); tbad += strcmp(got, pad) != 0;
          display(e5, PD(0, "value"), buf); cells_text(e5, VC, 10, got); snprintf(pad, sizeof pad, "%10s", buf); tbad += strcmp(got, pad) != 0;
          CHECK(held_head >= 0 && still && bad == 0 && heads == 1 && tbad == 0 && strcmp(want, A.txt[0]) && atomic_load(&rep_scr) > r_hid,
                "page, wake: the picture stays at playhead column %d while hidden (%d), and 0.2 s after 599 name reads of MPC 3 Main it is "
                "the current one: playhead at column %d (%d wrong values, %d playheads), Cycle \"%s\" (was \"%s\"), %d text wrong in its cells, "
                "%ld reports", held_head, still, target, bad, heads, want, A.txt[0], tbad, atomic_load(&rep_scr) - r_hid); }

        /* the page shows (50 reads a second) and the transport plays: the screen parameters move again. Then the same
         * MIDI pass as the hidden one: the same events. */
        { mm_show(e5, 1);
          ti.flags = kTempoValid | kPpqValid | kPlaying;
          long r0 = atomic_load(&rep_scr);
          float seen[32]; int distinct = 0;
          for (int k = 0; k < 15; k++) {
              rt_tick(e5);
              float v = e5->getP(e5, POS); int dup = 0;
              for (int j = 0; j < distinct; j++) dup |= seen[j] == v;
              if (!dup) seen[distinct++] = v;
          }
          CHECK(atomic_load(&rep_scr) - r0 >= 50 && distinct >= 5,
                "page, shown again: in 0.5 s %ld reports of screen parameters (want 50 or more), the value meter takes %d values (want 5 or more)",
                atomic_load(&rep_scr) - r0, distinct);
          int s0, s1, mods_s, diff = 0, total;
          r0 = atomic_load(&rep_scr);
          midi_pass(e5, 45, &s0, &s1, &mods_s);
          long r_shown = atomic_load(&rep_scr) - r0;
          const ev_t *ev = fake_events(&total);
          if (h1 - h0 == s1 - s0)
              for (int i = 0; i < h1 - h0; i++) {
                  const ev_t *a = &ev[h0 + i], *b = &ev[s0 + i];
                  diff += a->type != b->type || a->ch != b->ch || a->param != b->param || a->value != b->value;
              }
          CHECK(h1 - h0 == s1 - s0 && h1 - h0 >= 300 && diff == 0 && r_shown >= 100 && total < (1 << 20),
                "page, hidden: the MIDI output is that of the same run with the page shown: %d and %d events of 4 destinations in 1.6 s "
                "(want the same, 300 or more), %d differ; the shown run had %ld reports of screen parameters", h1 - h0, s1 - s0, diff, r_shown); }

        /* a stopped LFO with the page shown: the transport stops, the picture stands still, and MPC 3 Main reads
         * nothing for 5 s. The state stays shown: when the transport plays again, the screen parameters move at once,
         * with no read. */
        { ti.flags = kTempoValid | kPpqValid;
          mm_show(e5, 0);
          for (int k = 0; k < 30; k++) rt_tick(e5);       /* 1 s: the last picture is out */
          long r1 = atomic_load(&rep_scr);
          for (int k = 0; k < 120; k++) rt_tick(e5);      /* 4 s and more */
          long r5 = atomic_load(&rep_scr);
          ti.flags = kTempoValid | kPpqValid | kPlaying;
          for (int k = 0; k < 15; k++) rt_tick(e5);
          CHECK(r5 == r1 && atomic_load(&rep_scr) - r5 >= 50,
                "page, a stopped LFO and no read for 5 s: %ld reports while it stands (want 0), then %ld reports of screen parameters in "
                "the first 0.5 s of play (want 50 or more: still shown)", r5 - r1, atomic_load(&rep_scr) - r5); }
        atomic_store(&rep_fx, NULL);
        mm_show(S.e, 0);
        e5->d(e5, effClose, 0, 0, 0, 0);

        /* Log On: one PAGE line for each change of the state, read at the end. The first instance: Output is Off, so no
         * SEND line joins the ones counted above. Shown (a burst), 2.4 s with no read (hidden), a burst (shown). */
        mm_do(MM_BURST); mm_show(S.e, 1);
        ti.ppqPos = 0;
        for (int k = 0; k < 9; k++) rt_tick(S.e);
        S.e->setP(S.e, P_LOG, 1.0f);
        for (int k = 0; k < 9; k++) rt_tick(S.e);
        mm_show(S.e, 0);
        for (int k = 0; k < 72; k++) rt_tick(S.e);
        mm_burst_whole(); mm_show(S.e, 1);
        for (int k = 0; k < 9; k++) rt_tick(S.e);
        S.e->setP(S.e, P_LOG, 0.0f);
        ti.flags = kTempoValid;
    }

    atomic_store(&mm_quit, 1); pthread_join(mm, NULL);   /* before the close: the stand-in reads S.e */
    S.e->d(S.e, effClose, 0, 0, 0, 0);              /* joins the log worker: the log is complete */

    { FILE *f = fopen("/tmp/swlt.log", "r"); char line[256]; int hdr = 0, alsa = 0, sends = 0, hb = 0, drops = 0, ts = 0, tg = 0;
      int la = 0, lb = 0, lother = 0, dash = 0;         /* SEND lines of D1 with lane=A, lane=B, another lane; any lane=- */
      char pages[16] = ""; int np = 0;                  /* the PAGE lines in order: h hidden, s shown */
      int wk_names = 0, wk_hid = 0;                     /* since 0.5.5: shown lines that end " wake=names", hidden lines with a wake= */
      while (f && fgets(line, sizeof line, f)) {
          if (!strncmp(line, "PAGE  ", 6) && np < 15) { pages[np++] = strstr(line, " hidden ") ? 'h' : strstr(line, " shown ") ? 's' : '?'; pages[np] = 0; }
          if (!strncmp(line, "PAGE  ", 6)) { wk_names += strstr(line, " shown ") && strstr(line, " wake=names\n"); wk_hid += strstr(line, " hidden ") && strstr(line, "wake="); }
          char want[64];
          snprintf(want, sizeof want, "S idx=%d v=0.250000", P_CC); ts += !strncmp(line, "TRACE ", 6) && strstr(line, want);
          snprintf(want, sizeof want, "G idx=%d v=0.500000", P_CC); tg += !strncmp(line, "TRACE ", 6) && strstr(line, want);
          hdr += !strncmp(line, "# swlt 0.6.1 ", 13); alsa += !strncmp(line, "ALSA  out port ", 15);
          dash += !strncmp(line, "SEND ", 5) && strstr(line, " lane=- ") != NULL;
          if (!strncmp(line, "SEND ", 5) && strstr(line, " d=1 fmt=")) {
              int a = strstr(line, " ch=1 lane=A ") != NULL, b = strstr(line, " ch=2 lane=B ") != NULL;
              sends++; la += a; lb += b; lother += !a && !b;
          }
          hb += !strncmp(line, "HB ", 3); drops += !strncmp(line, "DROPPED", 7);
      }
      if (f) fclose(f);
      CHECK(f && hdr == 1 && alsa == 1 && sends == log_sends + 2 * log_lane_sends && log_sends > 0 && log_errors == 0 && hb >= 1
            && drops == 0 && dash == 0,
            "log: header \"# swlt 0.5.9\" %d, ALSA line %d, D1's SEND lines %d (want %d, the sends while Log was On, one per "
            "channel), lines with lane=- %d (want 0), heartbeats %d, drops %d",
            hdr, alsa, sends, log_sends + 2 * log_lane_sends, dash, hb, drops);
      CHECK(la == log_sends + log_lane_sends && lb == log_lane_sends && log_lane_sends > 10 && lother == 0,
            "log, D1 on lane A, then on lanes A and B: %d lines \"ch=1 lane=A\" and %d \"ch=2 lane=B\" (want %d and %d: one per "
            "channel), %d others", la, lb, log_sends + log_lane_sends, log_lane_sends, lother);
      CHECK(!strcmp(pages, "hs"), "log: the PAGE lines are \"%s\" (want \"hs\": one hidden, then one shown)", pages);
      CHECK(wk_names == 1 && wk_hid == 0, "log (since 0.5.5): %d shown line(s) end \" wake=names\" (want 1: the burst woke it), %d hidden "
            "line(s) have a wake= (want 0)", wk_names, wk_hid);
#if defined(WRAP_TRACE) && WRAP_TRACE
      /* a trace build: the wrapper's own sets and reads of CC are in the ring too */
      CHECK(ts >= 1 && tg >= 1, "trace build: %d set lines and %d read lines (want at least 1 each)", ts, tg); }
#else
      CHECK(ts == 1 && tg == 1, "trace: %d set line and %d read line (want 1 and 1: a repeated read is kept once)", ts, tg); }
#endif

    /* After the log check, each with a log of its own (one instance at a time writes /tmp/swlt.log):
     * T3.2: a new instance sends D1 as 7-bit CC 1 on channel 1, lane A; D2 turned on sends on channel 2, lane B.
     * T3.12: a chunk as 0.4.2 writes it (all 16 pads 0, d1_chan=5 .. d4_chan=8, D1 to D4 on, no marker) folds: the pads
     * D1-A .. D4-D, lanes A to D on channels 5 to 8, each destination on its old channel with its lane, "fold=1" in the
     * log, and the next chunk has lanes_only=1 and no dN_chan. Its fail control: the same chunk without the dN_chan
     * tokens folds onto channel 1 on all four lanes, so the channels come from the tokens. */
    {   /* count the SEND lines of destination d on channel ch with lane ln, and the SEND lines of d with anything else */
#define LOGCOUNT(d, ch, ln, hit, other) do { FILE *lf = fopen("/tmp/swlt.log", "r"); char ll[256], w[48], dd[16]; \
        snprintf(w, sizeof w, " ch=%d lane=%c ", ch, ln); snprintf(dd, sizeof dd, " d=%d fmt=", d); hit = other = 0; \
        while (lf && fgets(ll, sizeof ll, lf)) if (!strncmp(ll, "SEND ", 5) && strstr(ll, dd)) { if (strstr(ll, w)) hit++; else other++; } \
        if (lf) fclose(lf); } while (0)
      ti.flags = kTempoValid | kPpqValid | kPlaying; ti.ppqPos = 0;
      unlink("/tmp/swlt.log");
      AEffect *e7 = open_plugin();
      e7->setP(e7, P_LOG, 1.0f);
      int from, total, wrong = 0, n1 = 0, n2 = 0;
      fake_events(&from);
      for (int b = 0; b < 345; b++) { e7->pr(e7, 0, o, 128); ti.ppqPos += 128 * ti.tempo / 60.0 / 44100.0; }
      e7->setP(e7, PD(1, "on"), 1.0f);
      for (int b = 0; b < 345; b++) { e7->pr(e7, 0, o, 128); ti.ppqPos += 128 * ti.tempo / 60.0 / 44100.0; }
      const ev_t *ev = fake_events(&total);
      for (int i = from; i < total; i++) {
          int a = ev[i].type == 10 && ev[i].param == 1 && ev[i].ch == 0, b2 = ev[i].type == 10 && ev[i].param == 2 && ev[i].ch == 1;
          n1 += a; n2 += b2; wrong += !a && !b2;
      }
      usleep(200 * 1000);
      e7->d(e7, effClose, 0, 0, 0, 0);
      int a1, o1, b1, o2;
      LOGCOUNT(1, 1, 'A', a1, o1); LOGCOUNT(2, 2, 'B', b1, o2);
      CHECK(n1 > 50 && n2 > 20 && wrong == 0 && a1 == n1 && o1 == 0 && b1 == n2 && o2 == 0,
            "T3.2 a new instance: D1 sends 7-bit CC 1 on ch 1 (%d events), D2 turned on CC 2 on ch 2 (%d), %d others (want 0); "
            "the log: %d D1 lines \"ch=1 lane=A\" and %d D2 lines \"ch=2 lane=B\" (want the same counts), %d and %d others",
            n1, n2, wrong, a1, b1, o1, o2);

      /* T3.12 */
      ti.flags = kTempoValid;
      unlink("/tmp/swlt.log");
      static const char c042[] =
          "v=3;table=0;morph=0;rate=600;sync=1;phase=0;max_rate=2;output=1;log=1;trace=0;scan=0;scan_cycles=2;"
          "scan_range=100;scan_shape=0;rate_band=0;retrig=0;scan_on=0;scan_mode=0;lane_a_chan=1;lane_b_chan=2;"
          "lane_c_chan=3;lane_d_chan=4;"
          "d1_on=1;d1_format=0;d1_cc=1;d1_nrpn_msb=0;d1_nrpn_lsb=0;d1_chan=5;d1_depth=100;d1_center=50;d1_cc_lsb=0;"
          "d1_lane_a=0;d1_lane_b=0;d1_lane_c=0;d1_lane_d=0;"
          "d2_on=1;d2_format=0;d2_cc=2;d2_nrpn_msb=0;d2_nrpn_lsb=0;d2_chan=6;d2_depth=100;d2_center=50;d2_cc_lsb=0;"
          "d2_lane_a=0;d2_lane_b=0;d2_lane_c=0;d2_lane_d=0;"
          "d3_on=1;d3_format=0;d3_cc=3;d3_nrpn_msb=0;d3_nrpn_lsb=0;d3_chan=7;d3_depth=100;d3_center=50;d3_cc_lsb=0;"
          "d3_lane_a=0;d3_lane_b=0;d3_lane_c=0;d3_lane_d=0;"
          "d4_on=1;d4_format=0;d4_cc=4;d4_nrpn_msb=0;d4_nrpn_lsb=0;d4_chan=8;d4_depth=100;d4_center=50;d4_cc_lsb=0;"
          "d4_lane_a=0;d4_lane_b=0;d4_lane_c=0;d4_lane_d=0;fph=0.25";
      AEffect *e6 = open_plugin();
      e6->d(e6, effSetChunk, 0, sizeof c042, (void *)c042, 0);
      char pads[20], c6[4096];
      PADS(e6, pads);
      int chok = 1;
      for (int l = 0; l < 4; l++) { char k[16]; snprintf(k, sizeof k, "lane_%c_chan", 'a' + l); chok &= fabsf(e6->getP(e6, P(k)) - (4 + l) / 15.0f) < 1e-4f; }
      int per[4] = {0}, bad6 = 0;
      fake_events(&from);
      for (int b = 0; b < 345; b++) e6->pr(e6, 0, o, 128);   /* Free 1 Hz, 50/s */
      ev = fake_events(&total);
      for (int i = from; i < total; i++) {
          int d = (int)ev[i].param - 1;
          if (ev[i].type == 10 && d >= 0 && d < 4 && ev[i].ch == 4 + d) per[d]++; else bad6++;
      }
      get_chunk(e6, c6, sizeof c6);
      int chunk_ok = !strncmp(c6, "v=3;lanes_only=1;", 17) && !strstr(c6, "d1_chan") && !strstr(c6, "d2_chan")
                     && !strstr(c6, "d3_chan") && !strstr(c6, "d4_chan");
      usleep(200 * 1000);                               /* the log worker opens the file within 50 ms of Log On */
      e6->d(e6, effClose, 0, 0, 0, 0);
      int lg[4], lo[4], folds = 0, dash = 0;
      for (int d = 0; d < 4; d++) LOGCOUNT(d + 1, 5 + d, 'A' + d, lg[d], lo[d]);
      { FILE *lf = fopen("/tmp/swlt.log", "r"); char ll[256];
        while (lf && fgets(ll, sizeof ll, lf)) { folds += !strncmp(ll, "PARAM ", 6) && strstr(ll, " fold=1"); dash += !strncmp(ll, "SEND ", 5) && strstr(ll, " lane=- "); }
        if (lf) fclose(lf); }
      int sends_ok = bad6 == 0;
      for (int d = 0; d < 4; d++) sends_ok &= per[d] > 20 && lg[d] == per[d] && lo[d] == 0;
      CHECK(!strcmp(pads, "1000010000100001") && chok && sends_ok && folds == 1 && dash == 0 && chunk_ok,
            "T3.12 a 0.4.2 chunk (no pad, d1_chan=5 .. d4_chan=8) folds: pads %s (want 1000010000100001), lanes on ch 5 to 8 (%d), "
            "events on ch 5 .. 8 %d %d %d %d and %d elsewhere, the log's lines \"ch=n+4 lane=A..D\" %d %d %d %d (want the same), "
            "fold=1 lines %d (want 1), lane=- %d (want 0), the next chunk has lanes_only=1 and no dN_chan (%d)",
            pads, chok, per[0], per[1], per[2], per[3], bad6, lg[0], lg[1], lg[2], lg[3], folds, dash, chunk_ok);
      /* its fail control: the chunk without the dN_chan tokens folds onto channel 1 */
      { char nochan[4096] = "";
        char tmp[4096]; snprintf(tmp, sizeof tmp, "%s", c042);
        for (char *t = strtok(tmp, ";"); t; t = strtok(NULL, ";"))
            if (!(t[0] == 'd' && !strncmp(t + 2, "_chan=", 6)) && strncmp(t, "log=", 4)) { strcat(nochan, t); strcat(nochan, ";"); }
        nochan[strlen(nochan) - 1] = 0;
        AEffect *e8 = open_plugin();
        e8->d(e8, effSetChunk, 0, (int)strlen(nochan) + 1, nochan, 0);
        PADS(e8, pads);
        int one = 1;
        for (int l = 0; l < 4; l++) { char k[16]; snprintf(k, sizeof k, "lane_%c_chan", 'a' + l); one &= e8->getP(e8, P(k)) == 0.0f; }
        e8->d(e8, effClose, 0, 0, 0, 0);
        CHECK(!strcmp(pads, "1000010000100001") && one && !strstr(nochan, "_chan=5"),
              "T3.12 fail control: the same chunk without its dN_chan tokens folds (pads %s) onto channel 1 on all four lanes (%d)",
              pads, one); }
#undef LOGCOUNT
    }

    /* Every option of every option list, through the host's setParameter (device 2026-12-05: Scan Cycles set to 0.4,
     * "8", read back 0, "2"; MPC's automation writes 0.4 and lost it the same way). A new instance, after the log check
     * above, since this turns Log on and off. For option i of n:
     * - on the option: setParameter(i/(n-1)) reads back i/(n-1) and shows option i.
     * - mid-bin, (i +- 0.4)/(n-1): a "follow_host" list (qlink_ticks -1) rounds to the nearest option, so it shows
     *   option i whatever the value before. The other lists settle() toward the way the value moves (a Q-Link or wheel
     *   nudge moves one option): from the far side (option i+1 for +0.4, i-1 for -0.4) the move ends on option i, and
     *   from option i itself the same value is a nudge to the next option in that direction. */
    { AEffect *eo = open_plugin();
      int lists = 0, nopt = 0, bad_on = 0, bad_far = 0, bad_near = 0, nfar = 0, nnear = 0;
      char d[256];
      for (int p = 0; p < NP; p++) {
          const int n = PARAMS[p].nopts, fh = PARAMS[p].qlink_ticks < 0;
          int live = 0;                                /* a read-only list ("live"): the engine sets it, not the host */
          for (int k = 0; k < PLUG_LIVE_COUNT; k++) live |= PLUG_LIVE[k] == p;
          if (n < 2 || live) continue;
          lists++;
          /* 0.5 stage 3: the last option ("Other") of the rows steps_keys and quant_keys is the value off the row; a set
           * to it changes nothing (engine.c row_keys_set). It has its own check (stage3_checks); here it is skipped as a
           * target, and a set of it from option j reads back option j. */
          const int qrow = PARAMS[p].key[0] == 'd' && (!strcmp(PARAMS[p].key + 2, "_qkeys") || !strcmp(PARAMS[p].key + 2, "_qkeys7"));
          const int oth = !strcmp(PARAMS[p].key, "steps_keys") || !strcmp(PARAMS[p].key, "quant_keys") || qrow ? n - 1 : -1;
          /* 0.5.7: the rows of a destination's Quantize (Other as above); SEMI takes a set on a Pitch Bend destination
           * only (elsewhere it stops at 16: its own check, quant_dest_checks), so its destination is Pitch Bend here */
          if (qrow) { char fk[16]; snprintf(fk, sizeof fk, "d%c_format", PARAMS[p].key[1]); gset(eo, fk, 3); }
          /* 0.4.7: the Scan controls take a set only while Scan is on (the lock has its own checks: scan_lock_checks) */
          if (!strcmp(PARAMS[p].key, "scan_mode") || !strcmp(PARAMS[p].key, "scan_cycles") || !strcmp(PARAMS[p].key, "scan_shape"))
              gset(eo, "scan_on", 1);
          /* 0.5.1: Random Kind takes a set only while Random Mode is not Off (its own checks: rnd_lock_checks) */
          if (!strcmp(PARAMS[p].key, "rnd_kind")) gset(eo, "rnd_mode", 1);
          for (int i = 0; i < n; i++) {
              const float want = (float)i / (n - 1);
              if (i == oth) {
                  eo->setP(eo, p, (float)(i - 1) / (n - 1)); eo->getP(eo, p);
                  eo->setP(eo, p, want); float v = eo->getP(eo, p);
                  if (fabsf(v - (float)(i - 1) / (n - 1)) > 1e-4f) { bad_on++; printf("     %s: a set of Other reads %.3f\n", PARAMS[p].key, v); }
                  continue;
              }
              nopt++;
              eo->setP(eo, p, want);
              float v = eo->getP(eo, p); display(eo, p, d);
              if (fabsf(v - want) > 1e-4f || strcmp(d, PARAMS[p].opts[i])) {
                  bad_on++;
                  printf("     %s option %d (\"%s\"): set %.3f, reads %.3f \"%s\"\n", PARAMS[p].key, i, PARAMS[p].opts[i], want, v, d);
              }
              for (int s = -1; s <= 1; s += 2) {           /* -0.4 and +0.4 of a step */
                  const float mid = (i + 0.4f * s) / (n - 1);
                  if (mid < 0 || mid > 1) continue;
                  /* from: every option for follow_host, else the far side (i + s). Each set is read back, as MPC does:
                   * a read applies a held set of parameter 0 (the kit's pend0). */
                  for (int j = fh ? 0 : i + s; fh ? j < n : j == i + s; j++) {
                      if (j < 0 || j >= n || j == oth) continue;
                      eo->setP(eo, p, (float)j / (n - 1)); eo->getP(eo, p);
                      eo->setP(eo, p, mid); eo->getP(eo, p); display(eo, p, d);
                      nfar++;
                      if (strcmp(d, PARAMS[p].opts[i])) {
                          bad_far++;
                          printf("     %s from option %d, set %.3f: shows \"%s\" (want option %d, \"%s\")\n",
                                 PARAMS[p].key, j, mid, d, i, PARAMS[p].opts[i]);
                      }
                  }
                  if (fh || PARAMS[p].qlink_ticks > 1 || i + s < 0 || i + s >= n || i + s == oth) continue;
                  /* settle(): from option i, a nudge to i + s. Via option i + s first: the kit drops a held set of
                   * parameter 0 that ends where it started, and settle() then reads no move from its last position. */
                  eo->setP(eo, p, (float)(i + s) / (n - 1)); eo->getP(eo, p);
                  eo->setP(eo, p, want); eo->getP(eo, p);
                  eo->setP(eo, p, mid); eo->getP(eo, p); display(eo, p, d);
                  nnear++;
                  if (strcmp(d, PARAMS[p].opts[i + s])) {
                      bad_near++;
                      printf("     %s from option %d, set %.3f: shows \"%s\" (want the nudge to option %d, \"%s\")\n",
                             PARAMS[p].key, i, mid, d, i + s, PARAMS[p].opts[i + s]);
                  }
              }
          }
      }
      eo->setP(eo, P("log"), 0.0f);
      eo->d(eo, effClose, 0, 0, 0, 0);
      CHECK(lists == 82 && bad_on == 0, "options: %d lists, %d options; %d do not read back what setParameter(i/(n-1)) set "
            "(want 82 lists: 21, the 16 Route pads, the 18 of 0.5 stage 1, the 4 views of stage 2, the 6 of stage 3, the "
            "12 of 0.5.7 and the 5 of 0.5.8 (the 8 derived ones are live); and 0; the option Other of the 14 rows reads back the option before)",
            lists, nopt, bad_on);
      CHECK(bad_far == 0 && nfar > 0, "options, mid-bin (+-0.4 of a step): %d of %d sets do not land on the option "
            "(follow_host: from every option; settle(): from the far side) (want 0)", bad_far, nfar);
      CHECK(bad_near == 0 && nnear > 0, "options, mid-bin from the option itself (settle()): %d of %d sets do not nudge "
            "one option that way (want 0)", bad_near, nnear); }

    stage1_checks();
    stop_hold_checks();
    stage2_checks();
    stage3_checks();
    scan_lock_checks();
    scan_report_checks();
    scan_seed_checks();
    rnd_lock_checks();
    minmax_stop_checks();
    quant_dest_checks();
    trig_checks();
    master_checks();

    /* The golden SEND list (the 0.5 stage 1 regression control, written from 0.4.3 before any engine change): a new
     * instance plays a fixed scenario, and every event it sends must equal plugin/swlt/sim_golden.txt line by line. The
     * list of this run goes to /tmp/sim_golden.txt (build.sh copies it to build/sim/). Fail controls: the same scenario
     * with D1 Depth 99 instead of 100, and with D1 Curve +25 (0.5 stage 1, the spec's control), must give another list. */
    { static char gold[1 << 20], now[1 << 20], ctl1[1 << 20], ctl2[1 << 20];
      int ng = 0, nn = golden_run(NULL, 0, now, sizeof now), nc = golden_run("d1_depth", 99, ctl1, sizeof ctl1);
      int nc2 = golden_run("d1_curve", 4, ctl2, sizeof ctl2);
      FILE *gf = fopen("/tmp/sim_golden.txt", "w");
      if (gf) { fputs(now, gf); fclose(gf); }
      const char *gp = getenv("SWLT_GOLDEN");
      FILE *rf = gp ? fopen(gp, "r") : NULL;
      if (rf) { ng = (int)fread(gold, 1, sizeof gold - 1, rf); gold[ng] = 0; fclose(rf); }
      int lines = 0, first = 0;
      for (const char *c = now; *c; c++) lines += *c == '\n';
      if (strcmp(gold, now)) { const char *a = gold, *b = now; while (*a && *a == *b) { if (*a == '\n') first++; a++; b++; } first++; }
      CHECK(ng > 0 && nn > 0 && !strcmp(gold, now) && lines > 2000,
            "golden: the SEND list of the 0.4.3 scenario (TEMPO and FREE, D1 7-bit, D2 14-bit, D3 NRPN, D4 bend, every new "
            "parameter at its default) equals %s: %d lines (want over 2000), first difference at line %d (want none)",
            gp ? gp : "(SWLT_GOLDEN not set)", lines, strcmp(gold, now) ? first : 0);
      CHECK(nc > 0 && strcmp(ctl1, now) != 0, "golden fail control: D1 Depth 99 gives another list (%d)", strcmp(ctl1, now) != 0);
      { int diff = 0; const char *a = now, *b = ctl2;      /* the lines that differ */
        while (*a && *b) { const char *ea = strchr(a, '\n'), *eb = strchr(b, '\n'); if (!ea || !eb) break;
                           diff += ea - a != eb - b || memcmp(a, b, (size_t)(ea - a)); a = ea + 1; b = eb + 1; }
        CHECK(nc2 > 0 && strcmp(ctl2, now) != 0 && diff > 100, "golden fail control: D1 Curve +25 gives another list (%d lines "
              "differ, want over 100)", diff); }
      /* 0.5 stage 3: Smooth 0 set by hand keeps the list, Smooth 40 changes it (the control). Random ADD with Seed 17
       * plays the same list twice; Seed 18 and Random Off give other lists (the controls). The lines buffers are reused. */
      golden_run("smooth", 0, ctl1, sizeof ctl1);
      int sm0 = !strcmp(ctl1, now);
      golden_run("smooth", 40, ctl1, sizeof ctl1);
      int sm40 = strcmp(ctl1, now) != 0;
      CHECK(sm0, "golden: Smooth 0 set by the host keeps the SEND list (%d)", sm0);
      CHECK(sm40, "golden fail control: Smooth 40 gives another list (%d)", sm40);
      golden_tw2 = "rnd_seed"; golden_tv2 = 17;
      golden_run("rnd_mode", 1, ctl1, sizeof ctl1);
      golden_run("rnd_mode", 1, ctl2, sizeof ctl2);
      int same = !strcmp(ctl1, ctl2), moved = strcmp(ctl1, now) != 0;
      golden_tv2 = 18;
      golden_run("rnd_mode", 1, ctl2, sizeof ctl2);
      int other = strcmp(ctl1, ctl2) != 0;
      golden_tw2 = NULL;
      CHECK(same && moved, "golden scenario with Random ADD, Seed 17: two plays give the same SEND list (%d), and not the "
            "list of Random Off (%d)", same, moved);
      CHECK(other, "Random fail control: Seed 18 gives another list (%d)", other);
      /* 0.5.8 T1: the keys of the TRIG tab set by the host to their defaults keep the list; Delay 2 beats does not */
      golden_tw2 = "fade"; golden_tv2 = 0;
      golden_run("delay", 0, ctl1, sizeof ctl1);
      int d0 = !strcmp(ctl1, now);
      golden_tw2 = "cycle_reset"; golden_tv2 = 0;
      golden_run("repeats", 1, ctl1, sizeof ctl1);
      int r1 = !strcmp(ctl1, now);
      golden_tw2 = NULL;
      golden_run("delay", 4, ctl1, sizeof ctl1);
      int d4 = strcmp(ctl1, now) != 0;
      CHECK(d0 && r1, "trig T1 golden: Delay 0 and Fade 0 (%d), Repeats 1 and Cycle Reset Off (%d) set by the host keep the "
            "SEND list", d0, r1);
      CHECK(d4, "trig T1 fail control: Delay 2 beats gives another list (%d)", d4);
      /* 0.5.9 M1: the keys of the MASTER tab set by the host to their defaults keep the list; Level 50 % and Spread 45 do
       * not */
      golden_tw2 = "vel_level"; golden_tv2 = 0;
      golden_run("level", 100, ctl1, sizeof ctl1);
      int m_def = !strcmp(ctl1, now);
      golden_tw2 = NULL;
      golden_run("spread", 0, ctl1, sizeof ctl1);
      m_def &= !strcmp(ctl1, now);
      golden_run("level", 50, ctl1, sizeof ctl1);
      int m_l = strcmp(ctl1, now) != 0;
      golden_run("spread", 45, ctl1, sizeof ctl1);
      int m_s = strcmp(ctl1, now) != 0;
      CHECK(m_def, "master M1 golden: Level 100 %%, Velocity to Level 0 %% and Spread 0 set by the host keep the SEND list (%d)",
            m_def);
      CHECK(m_l && m_s, "master M1 fail controls: Level 50 %% (%d) and Spread 45 (%d) give other lists", m_l, m_s); }
    /* the page cases (0.5.6: the read wake and the TRACE wake, no probe), last. Their logs go to /tmp/swlt.log; the
     * one of the checks above is put back after them, for build.sh (analyze_swlt.py reads it) */
    rename("/tmp/swlt.log", "/tmp/swlt.main.log");
    page_wake_checks();
    rename("/tmp/swlt.main.log", "/tmp/swlt.log");
    printf("%d checks, %d failed: %s\n", checks, fails, fails ? "FAILED" : "PASSED");
    return fails ? 1 : 0;
}
