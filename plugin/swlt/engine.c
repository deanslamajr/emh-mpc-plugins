/* Super Wavetable LFO Turbo (EMH): a wavetable LFO for the MPC that sends MIDI through its own ALSA sequencer port.
 *
 * MPC drops the MIDI that a plugin sends through VST, so the plugin opens its own ALSA sequencer client with one
 * readable port, "Out". MPC lists it as a MIDI input ("Super Wavetable LFO Turbo Out"). A MIDI track with that input
 * passes the CC to its output, and MPC can record it (device test S1).
 *
 * The LFO itself is core/lfo_core.c. Once per host block (song_pos(), before render()) the plugin gives the core the
 * song position and the tempo. One wave feeds NDEST destinations (the DEST tab). Each destination has its own
 * format, number, Depth and Center, and sends its value when it changed, at most Max Rate times a second.
 *
 * The channel matrix (0.4.0, the Route sub-page of DEST): NLANE lanes A to D, each a MIDI channel of its own. A pad
 * per destination and lane: a destination sends on the channels of its pads that are on, in the order A to D, each
 * channel once. The lanes are the only routing (0.4.3, the owner's decision of 2026-12-06): a destination has no own
 * channel, and with no pad on it sends nothing. A new instance has D1 on lane A, D2 on B, D3 on C and D4 on D. One
 * value change sends its full message group on each channel in turn, all in the same block.
 *
 * Rules from the device tests:
 *   - 14-bit CC: the MSB goes with every LSB. With "MSB on change", a recorded take that starts mid-stream had no MSB.
 *   - NRPN: the full message (99, 98, 6, 38) every time, for the same reason.
 *   - MIDI input: the plugin reacts only to a note-on (velocity above 0), and only when Trigger Mode is not Free (a
 *     trigger, see below). Since 0.5.8 a note-off clears the note from the note set of FIRST NOTE. Its own track can hear its own port ("All Ports" input), and the plugin sends no notes, so it
 *     never reacts to its own output. The build keeps the kit's MIDI control off (vst.json "cc": false, "nrpn": false).
 *
 * The 0.5 engine (stage 1, 0.4.4, 2026-12-07). Each destination
 * runs a value chain of its own, once per block (dest_chain): it reads the table at its own phase (the LFO's cycle count
 * times its Rate ratio, plus Phase and its own Phase) and its own Position (the scan's Position plus its offset), then
 * Depth and Center, Curve, Min and Max (CLIP or SCALE), Quantize, HOLD and Freeze. "+ Dn Mod" is the value at the end of
 * the chain, before the MIDI format rounds it. Since 0.5.7 each destination has its own Quantize and Quantize Span (the
 * owner's decision of 2026-12-09); the global ones are retired settings that old projects load into all four. With every new parameter at its default the chain gives 0.4.3's value
 * bit for bit (sim_test's golden SEND list).
 * Triggers (the Reset param and, unless Trigger Mode is Free, a note-on) act at the start of the next block: TEMPO moves
 * the cycle start to that block's song position, FREE re-anchors the phase. Trigger Mode: Free (notes do nothing), Retrig,
 * Hold (a trigger latches each destination's value, the cycle runs on unseen), One-shot and Half (a trigger plays one
 * cycle, or half of one, of each destination's own cycle, which then rests at its end value; before the first trigger it
 * rests there too). A play start, a jump while playing and a locate while stopped put the cycle start back to 0, return
 * One-shot and Half to the rest, and latch in Hold. The log has a TRIG line for each trigger and a JUMP line for each jump
 * and locate. At a stop (0.4.5) TEMPO stands still at the position where play stopped, and a One-shot waits (song_pos).
 * The TRIG tab (0.5.8, stage 4): Repeats (the cycles of a One-shot), Trigger Notes (Each Note, First Note, One Note, with
 * a note set of the notes that are down), Reset Quantize (a trigger waits for the next 1/16, beat or bar while the
 * transport plays), Cycle Reset (Play Start, Every N Bars), and Delay, Fade and Delay Mode: a depth factor that counts
 * from each cycle start and acts like Depth after Curve (dest_chain). See "0.5.8" above transport_reset.
 * The MASTER tab (0.5.9, stage 5): Level and Velocity to Level scale the swing of all four destinations around their
 * Center, next to the depth factor of Delay and Fade; the velocity is that of the last note that acted as a trigger.
 * Spread adds (N - 1) x Spread degrees to destination N's phase. The page's meters show "+ D1 Mod" .. "+ D4 Mod".
 *
 * Threads: create() and destroy() run on the host's thread. midi(), song_pos(), render(), set_param() and get_param()
 * are serialised by the kit wrapper's per-instance lock and can run on the audio thread, so none of them allocates,
 * locks or does file I/O. CC leaves with snd_seq_event_output_direct on a non-blocking handle (one write() per event),
 * as in the probe. With Log On, records go into a single-producer ring that a worker thread writes to
 * <plugin folder>/swlt.log (or /tmp/swlt.log), for device tests.
 *
 * Output windows (skin v2, device tests 2026-11-22 and 2026-11-23): each destination page draws one period of that
 * destination's output (after Depth and Center) as 64 film-strip columns, the read-only params d1_t01 .. d4_t64, with an
 * empty column at the playhead. The kit wrapper's TRACE_THREAD (plugin/kit-patches/02-trace-thread.patch) asks
 * get_param("trace_tick") 30 times a second for all 256 columns and reports the ones that changed. Trace: Live (the
 * playhead moves and a setting change redraws), Pause (the picture stays), Off (the windows are empty). Pause and Off
 * stop the reports once the last picture is out.
 *
 * The LFO page (0.4): its window has the line (lw_NN) and the playhead over it (lp_NN: a pale bar and a white dash, the
 * owner's pick from the demo of six looks), a value meter at its right (lpos: the wave's value now) and a flash over
 * the RESET tile (rst_lit).
 *
 * Text readouts as pictures (0.4): the VALUE texts and CYCLE are character cells (dN_vc01 .., cy_01 ..), each a meter
 * whose frame is a glyph of GLYPHS (skin/make_skin.py draws the same list). A polled text readout made MPC rebuild the
 * page on screen at each change (device test, 0.4.0): 75% of a core on the LFO page. The cells go out with the columns.
 * The reporter reads params 92 .. 565 in one range: ".." marks the settings between (412 .. 436, 503, 560 .. 561).
 * Since 0.5.9 its last four are the outputs "dN_mod" (562 .. 565) for the MASTER page's meters, rounded to 0 .. 255
 * and reported only while the page shows, as the picture cells; a read of "dN_mod" still gives the exact value (Mod
 * Runner reads that). The meters move in every Trace mode. The Trace setting is saved in the project, and the last choice made
 * on a running instance goes to <plugin folder>/prefs/swlt.prefs, which a new instance reads (0.6.1: the folder "prefs" is
 * in the release zip's user_data, so the installer keeps it across an upgrade and an uninstall; a new instance reads the
 * old place <plugin folder>/swlt.prefs of 0.6.0 and older only when the new file has no value).
 *
 * A quiet screen (the owner's decision, 2026-12-01): 526 of the 599 parameters exist for the plugin's own page ("screen
 * parameters": the picture cells, the text readouts, the step and page keys and the retired "scan";
 * plugin/swlt/param_names.py has the list and gives them their warning names). While the page is not on the screen they stand still, so MPC's
 * MIDI Learn and a router's "heard" list hear nothing from them. MPC sends a plugin no "page shown" message. The kit
 * wrapper (plugin/kit-patches/07-page-signal.patch) tells the engine each time MPC's main thread reads a parameter's
 * name or value text, which it does only while the page shows (device test, 2026-12-01), and the display tick works out
 * shown or hidden from that: see "the page rule" below. Hidden: the picture cells and the texts "cycle" and "dN_value"
 * hold their last value, the reporter gets nothing to send (no meter either), and the tick does no picture work. The
 * outputs "dN_mod" (read by the host or a router), the MIDI output, the phase, the scan and every setting work as before. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include "engine.h"
#include "plugin_dir.h"
#include "lfo_core.h"
#include "rate_gate.h"

#define SR 44100.0
#define VERSION "0.6.1"                /* = vst.json "version" 610 (kit docs/PORTING.md); build.sh test checks it */
#define REPORT_CAP 64                  /* bits of eng_t.reported: the most REPORT_KEYS (0.4.7: 16 -> 64) */
#define NDEST 4                      /* destinations: fixed, because a VST2 parameter list is fixed */
#define NLANE 4                      /* lanes A to D of the Route sub-page: a MIDI channel each */
#define CLIENT_NAME "Super Wavetable LFO Turbo"
#define RING 4096                    /* log records; power of two */
#define TCOL 64                      /* output window: columns per destination */
#define TFRAMES 40                   /* frames of a column's film strip (skin/make_skin.py): 0 empty, 1..39 heights */
#define TRACE_HZ 30                  /* reporter ticks a second */
#define TRACE_FIRST 92               /* params.json: the index of d1_t01 (sim_test checks it); lw_01 .. lw_64 follow d4_t64 */
#define RESET_QUIET_S 0.4            /* Reset: events closer than this are one Q-Link turn, one reset */
#define SHAPE_REDRAW 4               /* Position and Table: a new shape at most every 4th tick (7.5 a second), see trace_compute */
#define PLAYHEAD_MAX_HZ 15.0         /* above this the playhead moves faster than the screen: it stops */
#define FLASH_S 0.25                 /* the RESET tile lights this long after a reset */
#define LP_FIRST 437                 /* params.json: lp_01, then lpos = LP_FIRST + 64, rst_lit */
#define OV_LAST (LP_FIRST + TCOL + 1)          /* rst_lit */
#define NCELL_V 10                   /* a VALUE text: cells dN_vc01 .. dN_vc10, right-aligned */
#define NCELL_C 16                   /* the CYCLE text: cells cy_01 .. cy_16, right-aligned */
#define TX_FIRST 504                 /* params.json: d1_vc01, then d2 .. d4, then cy_01 (sim_test checks) */
#define TX_N (NDEST * NCELL_V + NCELL_C)
#define TX_LAST (TX_FIRST + TX_N - 1)           /* cy_16 */
#define MT_FIRST 562                 /* params.json: d1_mod .. d4_mod, the MASTER page's meters (0.5.9, sim_test checks) */
#define MT_FRAMES 30                 /* the frames of a meter strip (skin/make_skin.py MT_FRAMES): 0 empty, 29 full */
#define TRACE_LAST (MT_FIRST + NDEST - 1)       /* d4_mod */
static const char GLYPHS[] = " 0123456789./!-:?abcdefghijklmnopqrstuvwxyzBNPR";   /* frame i: GLYPHS[i]; 0 blank */
#define NGLYPH ((int)sizeof GLYPHS - 1)
enum { OV_LP = 0, OV_POS = TCOL, OV_RST, OV_N };   /* the overlay bytes, in param order */
#define PREF_DIR "prefs"             /* 0.6.1: the folder of swlt.prefs in the plugin folder, the release zip's user_data
                                       (tools/release_zip.sh --user-data): the installer keeps it, not the folder's root */
#define PREF_AFTER_S 2.0             /* sets in the first seconds of an instance are a project load, not a choice */
enum { TR_LIVE = 0, TR_PAUSE, TR_OFF, TR_COUNT };
#define PIC_N ((NDEST + 1) * TCOL + OV_N + TX_N)   /* the picture cells: the columns, the overlays and the text cells */
_Static_assert(PIC_N == 442, "param_names.py counts 442 picture cells");
#define SHOW_N (PIC_N + NDEST)       /* what the page shows: the picture cells and the meters (0.5.9, see pic_copy) */

/* The page rule's numbers, all in this one place (see page_tick). 200 names and 1.5 s are the first values of the
 * device session's plan of 2026-12-01. None of them is tuned on the device yet. */
#define PAGE_WAKE_NAMES 200          /* hidden to shown: MPC's main thread read at least this many names ... */
#define PAGE_WAKE_WINDOW_S 1.0       /* ... within this time (the page that opens: MPC reads the names of all of them) */
#define PAGE_HIDE_S 1.5              /* shown to hidden: the picture changed for this long and MPC's main thread read nothing */
#define PAGE_CHANGE_GAP_S 0.25       /* ... where a pause between two changes counts up to this much */
#define PAGE_HIST 64                 /* display ticks that the name count goes back (20 to 30 ticks a second); a power of two */
/* Test builds only (build.sh test, the fail controls of sim_test's page cases): SWLT_NO_READ_WAKE takes out the wake
 * by any read of MPC's main thread, SWLT_NO_WRITE_WAKE the wake by a set of Trace or Reset. The device build defines
 * neither. */
/* what woke the page, for the PAGE line of the log */
enum { WAKE_NONE = 0, WAKE_NAMES, WAKE_READ, WAKE_WRITE };
static const char *const WAKE_NAME[] = {"-", "names", "read", "write"};

/* ---- ALSA sequencer through dlopen: the few calls and the event layout (stable ABI, 28 bytes) ---- */
typedef struct { unsigned char client, port; } sq_addr;
typedef struct {
    unsigned char type, flags, tag, queue;
    struct { unsigned int sec, nsec; } time;
    sq_addr source, dest;
    union {
        struct { unsigned char channel, unused[3]; unsigned int param; int value; } control;
        unsigned int raw32[3];
    } data;
} sq_event;
_Static_assert(sizeof(sq_event) == 28, "snd_seq_event_t layout");
enum { SQ_CONTROLLER = 10, SQ_PITCHBEND = 13 };
enum { SQ_OPEN_OUTPUT = 1, SQ_NONBLOCK = 1 };
enum { SQ_CAP_READ = 1, SQ_CAP_SUBS_READ = 1 << 5 };
enum { SQ_TYPE_MIDI_GENERIC = 1 << 1, SQ_TYPE_APPLICATION = 1 << 20 };
enum { SQ_ADDR_UNKNOWN = 253, SQ_ADDR_SUBSCRIBERS = 254, SQ_QUEUE_DIRECT = 253 };
typedef struct {
    void *lib;
    int (*open)(void **, const char *, int, int);
    int (*close)(void *);
    int (*set_client_name)(void *, const char *);
    int (*client_id)(void *);
    int (*create_simple_port)(void *, const char *, unsigned, unsigned);
    int (*event_output_direct)(void *, sq_event *);
} sq_api;

static int sq_load(sq_api *a) {
    a->lib = dlopen("libasound.so.2", RTLD_NOW | RTLD_LOCAL);
    if (!a->lib) return 0;
#define SYM(f) if (!(a->f = dlsym(a->lib, "snd_seq_" #f))) { dlclose(a->lib); a->lib = NULL; return 0; }
    SYM(open) SYM(close) SYM(set_client_name) SYM(client_id) SYM(create_simple_port) SYM(event_output_direct)
#undef SYM
    return 1;
}

/* Instance slots: the first instance is "Super Wavetable LFO Turbo", the next "... 2", and so on. A freed slot is used
 * again, so a reloaded project gets the same port names (MPC saves a track's MIDI input by name). */
static _Atomic unsigned g_slots;
static int slot_take(void) {
    unsigned s = atomic_load(&g_slots);
    for (;;) {
        int i = 0;
        while (i < 32 && (s >> i & 1u)) i++;
        if (i == 32) return 31;
        if (atomic_compare_exchange_weak(&g_slots, &s, s | 1u << i)) return i;
    }
}
static void slot_give(int i) { atomic_fetch_and(&g_slots, ~(1u << i)); }

/* ---- options (the order matches params.json) ---- */
enum { F_CC7 = 0, F_CC14, F_NRPN, F_PB, F_COUNT };
static const char *FMT_SHORT[F_COUNT] = {"7b", "14b", "NRPN", "PB"};
static const int RATE_HZ[] = {10, 25, 50, 100};        /* Max Rate: messages per second */
static const int SCAN_CYCLES[] = {2, 4, 8, 16, 32, 64};  /* Scan Cycles: LFO cycles for one scan of Position */
#define NOPT(a) (int)(sizeof a / sizeof a[0])

/* Rate: a band (Rate Range: Normal, Super Slow, Turbo Slow) and a knob, 0 .. RATE_MAX, across that band, read by the
 * Sync mode. The owner's design (2026-11-23): Normal holds the usual LFO speeds and is the default; the two slow bands
 * are one tap away.
 *   Tempo: TEMPO_N steps over all bands. 21 speeds from 1/65536 beat to 16x (16 cycles per beat), each as dotted (2
 *          cycles in the time of 3: slower), straight and triplet (3 in the time of 2: faster), in that order, slow to
 *          fast. "1/4" is a quarter of the speed of "beat": one cycle every 4 beats. Normal: 1/64 D .. 16x T (a cycle of
 *          up to 96 beats), Super Slow: 1/1024 D .. 1/128 T, Turbo Slow: 1/65536 D .. 1/2048 T.
 *   Free:  logarithmic over all bands, one decade per 100 units ("abs"): 0 = 1e-8 Hz (a cycle of 3.2 years), 800 = 1 Hz,
 *          900 = 10 Hz. Normal: 600 .. 900 (0.01 .. 10 Hz), Super Slow: 300 .. 600 (1e-5 .. 0.01 Hz: 28 h .. 100 s),
 *          Turbo Slow: 0 .. 300 (1e-8 .. 1e-5 Hz: 3.2 years .. 28 h). The knob covers its band's 300 units. */
#define RATE_MAX 900.0
#define TEMPO_SLOWEST (-16)                     /* 2^-16: 1/65536 */
#define TEMPO_N 63
#define TEMPO_BEAT 49                           /* the index of "beat" */
enum { BAND_NORMAL = 0, BAND_SUPER, BAND_TURBO, BAND_COUNT };
static const int BAND_T_LO[BAND_COUNT] = {30, 18, 0}, BAND_T_N[BAND_COUNT] = {33, 12, 18};   /* tempo steps */
static const double BAND_F_LO[BAND_COUNT] = {600, 300, 0};                                   /* Free, abs units */
static int tempo_index(int band, double v) {
    int n = BAND_T_N[band], i = (int)lround(v / RATE_MAX * (n - 1));
    return BAND_T_LO[band] + (i < 0 ? 0 : i >= n ? n - 1 : i);
}
static double free_abs(int band, double v) { return BAND_F_LO[band] + v / 3.0; }
/* one cycle every *num / *den beats */
static void tempo_cycle(int i, int *num, int *den) {
    int k = i / 3 + TEMPO_SLOWEST, v = i % 3;
    *num = k < 0 ? 1 << -k : 1;
    *den = k > 0 ? 1 << k : 1;
    if (v == 0) { *num *= 3; *den *= 2; }       /* dotted */
    if (v == 2) { *num *= 2; *den *= 3; }       /* triplet */
}
static int tempo_label(int i, char *b, int n) {
    int k = i / 3 + TEMPO_SLOWEST, v = i % 3;
    const char *suf = v == 0 ? " D" : v == 2 ? " T" : "";
    if (k < 0) return snprintf(b, n, "1/%d%s", 1 << -k, suf);
    if (k == 0) return snprintf(b, n, "beat%s", suf);
    return snprintf(b, n, "%dx%s", 1 << k, suf);
}
static double free_hz(double v) { return pow(10.0, v / 100.0 - 8.0); }

enum { R_SEND = 1, R_PLAY, R_STOP, R_PARAM, R_RESET, R_RESET_EV, R_PAGE, R_JUMP, R_TRIG, R_NOTE };
/* Trigger Mode (`retrig`, 0.5): Free and Retrig keep the values 0 and 1 of 0.4.3's Retrigger Off and On */
enum { TM_FREE = 0, TM_RETRIG, TM_HOLD, TM_SHOT, TM_HALF, TM_COUNT };
static const char *const TM_NAME[TM_COUNT] = {"free", "retrig", "hold", "oneshot", "half"};
/* the source of a trigger or a cycle start, for the TRIG line. 0.5.8: "bars", a line of Cycle Reset EVERY N BARS */
enum { TS_PARAM = 0, TS_NOTE, TS_PLAY, TS_JUMP, TS_LOCATE, TS_BARS, TS_COUNT };
static const char *const TS_NAME[TS_COUNT] = {"param", "note", "play", "jump", "locate", "bars"};
/* 0.5.8 (stage 4, the TRIG tab; the order of params.json). A bar is always 4 beats (the owner, E6). */
enum { TN_EACH = 0, TN_FIRST, TN_ONE };                         /* Trigger Notes */
enum { CR_OFF = 0, CR_PLAY, CR_BARS };                          /* Cycle Reset */
enum { DM_WAIT = 0, DM_RUN };                                   /* Delay Mode */
static const double RQ_STEP[] = {0.0, 0.25, 1.0, 4.0};          /* Reset Quantize Off, 1/16, Beat, Bar: the grid in beats */
static const int RESET_BARS[] = {1, 2, 4, 8, 16, 32, 64};       /* Bars: N of EVERY N BARS */
#define BAR_BEATS 4.0
/* Delay, and each side of Fade (the owner, E1): the parameter 0 .. DELAY_MAX. FREE: that many seconds, any value. TEMPO:
 * the range in 11 equal parts, each a step of DELAY_BEATS */
#define DELAY_MAX 10.0
static const double DELAY_BEATS[] = {0, 0.25, 0.5, 1, 2, 3, 4, 6, 8, 12, 16};
/* Rate ratio (dN_rate): p/q, the order of params.json; x1 is index 4 */
static const int RATIO_P[] = {1, 1, 1, 2, 1, 3, 2, 3, 4}, RATIO_Q[] = {4, 3, 2, 3, 1, 2, 1, 1, 1};
#define RATIO_X1 4
static const double CURVES[] = {-100, -50, -25, 0, 25, 50, 100};   /* Curve (dN_curve), the order of params.json */
#define CURVE_0 3
#define QUANT_OFF 1                  /* Quantize: 1 Off, 2 .. 16 levels, 17 SEMI */
#define QUANT_SEMI 17
#define SHOT_TAIL (1.0 / LFO_FRAME_LEN)   /* One-shot and Half rest at the value one table sample before the shot's end */
enum { RND_OFF = 0, RND_ADD, RND_REPLACE };   /* Random Mode (0.5 stage 3) */
#define SMOOTH_MAX_S 2.0             /* Smooth: the time constant is at most this (the owner, O10 (a)) */
typedef struct {
    uint8_t kind, fmt, cc, ch, nmsb, nlsb, dest, lsb;
    uint8_t lane;                    /* R_SEND: the lane, 1 .. NLANE for A to D */
    int value;
    uint64_t frames;
    double t, out, phase, ppq;
    double dph, dpos;                /* R_SEND: the destination's own phase and Position of the value (0.5) */
    char key[16];
} rec_t;

/* one destination: settings (under the wrapper lock) and its sender state */
typedef struct {
    int on, format, cc, nmsb, nlsb;
    int lsb;                            /* 14-bit CC: 0 = Auto (cc + 32), else the LSB controller + 1 */
    unsigned lanes;                     /* the Route pads: bit l = lane A + l is on. 0: the destination sends nothing */
    double depth, center;               /* percent */
    int have_last, last_v, cur_v;
    double cur_out;                  /* this destination's value of the current block, 0..1, before the format rounds it: "dN_mod" */
    uint64_t last_send_f;
    rate_gate_t gate;                   /* Max Rate: the schedule and the hard limit (core/rate_gate.h) */
    /* 0.5 stage 1: settings */
    double min, max;                    /* percent */
    int mmode;                          /* Min/Max mode: 0 CLIP, 1 SCALE */
    int curve;                          /* an index into CURVES */
    double phase_deg;                   /* 0 .. 360, added to the LFO's Phase */
    double pos;                         /* -100 .. 100 percent, added to the Position after the scan */
    int rate;                           /* an index into RATIO_P / RATIO_Q */
    int freeze;                         /* its own FREEZE pad */
    int bend;                           /* Bend Range in semitones, 1 .. 24 (Quantize SEMI) */
    /* 0.5.7: Quantize and Quantize Span of this destination ("dN_quant", "dN_qspan"), and the option of each of its two
     * rows of direct keys on the QUANT view ("dN_qkeys" with SEMI, "dN_qkeys7" without; see dq_to). SEMI acts only while
     * the Format is Pitch Bend: with another Format it stays stored and acts as Off. */
    int quant;                          /* QUANT_OFF, 2 .. 16 levels, QUANT_SEMI */
    int qspan;                          /* 0 Min-Max, 1 Full */
    int qkeys, qkeys7;                  /* the rows' options (the last of each: "Other", a value off the row) */
    /* 0.5 stage 2: the view of the Dest page (the header keys LEVEL, WAVE, OUT and since 0.5.7 QUANT), and the two keys
     * that the engine derives from it for the panels with two conditions (a when= line takes one, U 95). The user does
     * not set them. */
    int view;                           /* VIEW_LEVEL, VIEW_WAVE, VIEW_OUT, VIEW_QUANT ("dN_view", kept in the state chunk) */
    int outfmt;                         /* "dN_outfmt": 0, or view OUT: format + 1, or view QUANT: OUTFMT_QUANT + (Pitch Bend) */
    int curvepic;                       /* "dN_curvepic": 0, or view LEVEL: curve + 1, or view QUANT: CP_SPAN + the span
                                         * + 2 while SEMI is stored on a Format that is not Pitch Bend */
    /* 0.5 stage 1: state (audio thread) */
    int frozen;                         /* held by its own pad or the master Freeze */
    double frozen_v;                    /* the value it holds */
    int latched;                        /* Trigger Mode Hold: a trigger latched latch_v */
    double latch_v;
    double cur_ph, cur_pos;             /* the phase and Position of this block's table read (the SEND line's dph, pos) */
    double sm_y;                        /* 0.5 stage 3, Smooth: the slew's value (audio thread) */
    int sm_have;                        /* sm_y holds a value */
} dest_t;

typedef struct {
    lfo_t lfo;

    /* params (under the wrapper lock) */
    int table, sync, rate_i, output, log;
    double morph, rate_v, phase_deg;
    int rate_band;                   /* BAND_NORMAL, _SUPER, _TURBO: rate_v is the knob across this band */
    double reset_evt_s;              /* the time of the last Reset event (see set_param_now) */
    int scan, scan_ci, scan_shape;   /* Position scanning: LFO_SCAN_*, an index into SCAN_CYCLES, LFO_SCAN_BOUNCE/_WRAP */
    int scan_on, scan_mode;          /* the Scan tile (0 Off, 1 On) and Scan Mode (0 Smooth, 1 Step): scan follows them */
    double scan_range;               /* percent */
    int scan_seed;                   /* Scan Seed 0 .. 99: the order of Scan RANDOM's places (0.5.2, the owner) */
    int scan_pane;                   /* "scan_pane": derived, scan_on x 2 + (Scan Mode is Random), see derive_scan_pane */
    dest_t dest[NDEST];
    int lane_ch[NLANE];              /* the channel of each lane, 0 .. 15 (the Route sub-page) */

    /* sender (audio thread) */
    int sends, msgs, errs;
    int was_playing;
    double ppq, bpm;

    /* ALSA */
    sq_api sq;
    void *sq_out;
    int client, port, sq_err, slot;
    char client_name[48];

    /* log */
    rec_t ring[RING];
    _Atomic unsigned head, tail;
    _Atomic int dropped, a_log;
    _Atomic uint64_t a_frames;
    pthread_t thr;
    int thr_ok;
    _Atomic int quit;
    char logpath[640];
    uint64_t reported;   /* bit i: REPORT_KEYS[i] changed, mpc_engine_changed tells the host */
    uint64_t set_f[REPORT_CAP];  /* the frame of the last host set of REPORT_KEYS[i] */

    /* output windows (under the wrapper lock) */
    int trace;                       /* TR_LIVE, TR_PAUSE, TR_OFF */
    int trace_idle;                  /* Pause or Off, and the reporter has nothing left to send */
    uint8_t tcol[NDEST + 1][TCOL];   /* what the windows show: 0 = empty, else a frame step (see col_byte). Rows 0 .. 3:
                                      * the destinations (d1_t01 ..), row 4: the LFO page (lw_01 ..), in param order */
    uint8_t ov[OV_N];                /* the LFO page's overlays (OV_*), bytes as tcol */
    int retrig;                      /* Trigger Mode: TM_FREE .. TM_HALF (0.4.3: Retrigger Off and On) */
    int freeze;                      /* the master Freeze */
    int scan_trig;                   /* Scan On Trigger: 0 Restart, 1 Run On */
    int quantize;                    /* the retired global Quantize (0.5.7): the last value a host set or a chunk gave it */
    /* 0.5 stage 3 (the LFO tab): the shape of the time, the random line, Quantize Span, the rows of direct keys */
    int reverse, steps, skew_on;     /* Reverse 0/1; Steps 1 (Off) .. 32; skew_on: Skew is not 50 % */
    double skew, smooth;             /* percent */
    int rnd_mode, rnd_kind, rnd_steps, rnd_seed;   /* RND_*; 0 Stepped, 1 Smooth; 1 .. 16; 0 .. 99 */
    double rnd_amount, rnd_variance; /* percent */
    int qspan;                       /* the retired global Quantize Span (0.5.7): 0 Min-Max, 1 Full, as quantize */
    int steps_keys, quant_keys;      /* the rows of direct keys: the option of steps and of quantize (see row_to) */
    int block_frames;                /* the frames of the last host block (Smooth) */
    int64_t shown_cyc;               /* the cycle of the random line that the LFO window shows */
    int trig_src;                    /* a trigger for the next block: TS_* + 1, or 0 */
    uint8_t trig_st, trig_n;         /* 0.5.8: the status byte and the number of the note that set trig_src (TRIG line) */
    /* 0.5.8 (stage 4, the TRIG tab): the settings (under the wrapper lock) */
    int repeats;                     /* One-shot: the cycles of each destination's shot, 1 .. 16 */
    int trig_notes, trig_note;       /* TN_*; the note number of ONE NOTE, 0 .. 127 (any channel, the owner, E7) */
    int reset_quant;                 /* an index into RQ_STEP */
    double delay_v, fade_v;          /* the parameters Delay (0 .. DELAY_MAX) and Fade (-DELAY_MAX .. DELAY_MAX) */
    int cycle_reset, reset_bars;     /* CR_*; an index into RESET_BARS */
    int delay_mode;                  /* DM_WAIT, DM_RUN */
    /* 0.5.9 (stage 5, the MASTER tab): the settings (under the wrapper lock) and the velocity (the audio thread) */
    double level, vel_level;         /* Level and Velocity to Level, 0 .. 100 % */
    int spread;                      /* Spread, 0 .. 90 degrees: destination N adds (N - 1) x Spread to its phase */
    int vel;                         /* the velocity of the last note that acted as a trigger, 1 .. 127; 127 before any */
    uint8_t trig_vel, pend_vel;      /* the velocity of the note of trig_src, and of the waiting trigger (pend_line) */
    /* 0.5.8: the state (the audio thread) */
    uint64_t notes[2];               /* the note set: bit n = note n is held, whatever its channel */
    uint64_t notes_blk[2];           /* the notes that came on since the last block (a play start keeps them) */
    double pend_line;                /* Reset Quantize: the grid line that a trigger waits for, or -1 */
    int pend_src;                    /* its source (TS_*), and its note (status byte 0: none) */
    uint8_t pend_st, pend_n;
    double cs_f;                     /* the frame of the last cycle start: FREE counts Delay and Fade from it */
    int free_wait;                   /* FREE: a cycle start whose phase re-anchors after its Delay (WAIT), see free_step */
    double dfac;                     /* this block's depth factor of Delay and Fade, 0 .. 1 (1 at their defaults) */
    int armed;                       /* One-shot and Half: a trigger came since the last play start, jump or locate */
    int latch;                       /* Hold: the next sender() latches each destination's value */
    double cycle_start;              /* TEMPO: the song position where the cycle began (0 until a trigger) */
    double last_ppq, last_beats;     /* the last block's song position (-1: none yet) and the beats it covered */
    double stand_ppq;                /* the standing position: where play stopped (the last playing block's position
                                      * plus its beats), or a locate while stopped moved it; -1 before the first stop */
    int shape_age;                   /* trace ticks since the shape last changed (up to SHAPE_REDRAW) */
    double shown_pos;                /* the Position that the windows show, 0 .. 1 */
    int shown_table;                 /* the Table that the windows show */
    double shown_off;                /* the Phase offset that the windows show, 0 .. 1 */
    double flash_until;              /* the RESET tile is lit until this time (now_s) */
    uint8_t tx[TX_N];                /* the text cells, bytes as tcol (frame_byte of a GLYPHS index) */
    uint8_t mt[NDEST];               /* 0.5.9: the MASTER page's meters, "dN_mod" in 0 .. 255 (see trace_compute) */
    int in_state;                    /* set_state() is running: its sets are not the owner's choice */
    double created_s;
    _Atomic int pref_dirty;          /* the Trace value + 1, for the worker to write to prefpath */
    char prefpath[640];              /* <plugin folder>/PREF_DIR/swlt.prefs: the worker writes it, making PREF_DIR first */
    char prefold[640];               /* <plugin folder>/swlt.prefs, 0.6.0 and older: create() reads it, nothing writes it */

    /* the page rule (page_tick). The two counters come from MPC's main thread with no lock (mpc_engine_host_read); the
     * rest belongs to the display tick, under the wrapper lock. */
    _Atomic unsigned pg_reads;       /* reads of a name or a value text by MPC's main thread, since create */
    _Atomic unsigned pg_names;       /* of those, the reads of a name */
    _Atomic int pg_shown;            /* 1: the page shows (also at the start), 0: hidden, the screen parameters stand still */
    unsigned pg_seen;                /* pg_reads at the last tick */
    double pg_changed_s;             /* shown: for how long the picture has changed with no read (up to PAGE_HIDE_S) */
    double pg_change_t;              /* the time of the last tick that changed the picture with no read since, or 0 */
    struct { double t; unsigned names; } pg_hist[PAGE_HIST];   /* pg_names at the last ticks, a ring */
    unsigned pg_hist_n;              /* ticks written to pg_hist */
    _Atomic int pg_tap;              /* a host set of Trace or Reset (set_param's thread), for the next tick: wake */
    char held_value[NDEST][24];      /* the texts "dN_value" and "cycle" of the last shown tick: what a read gets while */
    char held_cycle[48];             /* the page is hidden */
} eng_t;

static double now_s(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

/* producer side, under the wrapper lock; never blocks; only while Log is On */
static void push(eng_t *e, rec_t *r) {
    if (!e->log) return;
    unsigned h = atomic_load_explicit(&e->head, memory_order_relaxed);
    unsigned t = atomic_load_explicit(&e->tail, memory_order_acquire);
    if (h - t >= RING) { atomic_fetch_add(&e->dropped, 1); return; }
    r->t = now_s();
    e->ring[h & (RING - 1)] = *r;
    atomic_store_explicit(&e->head, h + 1, memory_order_release);
}

static void write_rec(FILE *f, const rec_t *r) {
    switch (r->kind) {
    case R_SEND:
        fprintf(f, "SEND  t=%.3f f=%llu d=%d fmt=%s ch=%d lane=%c cc=%d nrpn=%d/%d v=%d out=%.6f ph=%.6f lsb=%d dph=%.6f pos=%.6f\n",
                r->t, (unsigned long long)r->frames, r->dest + 1, FMT_SHORT[r->fmt], r->ch + 1, r->lane ? 'A' + r->lane - 1 : '-',
                r->cc, r->nmsb, r->nlsb, r->value, r->out, r->phase, r->lsb, r->dph, r->dpos);
        break;
    case R_PLAY:  fprintf(f, "PLAY  t=%.3f f=%llu ppq=%.4f\n", r->t, (unsigned long long)r->frames, r->ppq); break;
    case R_STOP:  fprintf(f, "STOP  t=%.3f f=%llu ppq=%.4f stand=%.4f\n", r->t, (unsigned long long)r->frames, r->ppq,
                          r->out); break;
    case R_PARAM: fprintf(f, "PARAM t=%.3f %s=%d\n", r->t, r->key, r->value); break;
    case R_RESET: fprintf(f, "RESET t=%.3f f=%llu src=%s\n", r->t, (unsigned long long)r->frames, r->value ? "note" : "param"); break;
    case R_RESET_EV: fprintf(f, "RSTEV t=%.3f v=%.6f fire=%d\n", r->t, r->out, r->value); break;
    case R_PAGE:                     /* shown: " wake=names|read|write" at the end (since 0.5.5); hidden: as before */
        fprintf(f, "PAGE  t=%.3f %s names=%llu changed=%.2f", r->t, r->value ? "shown" : "hidden", (unsigned long long)r->frames,
                r->out);
        if (r->value) fprintf(f, " wake=%s", WAKE_NAME[r->fmt < 4 ? r->fmt : 0]);
        fputc('\n', f);
        break;
    case R_JUMP:  fprintf(f, "JUMP  t=%.3f f=%llu ppq=%.4f from=%.4f play=%d\n", r->t, (unsigned long long)r->frames, r->ppq,
                          r->out, r->ch); break;
    case R_TRIG:  fprintf(f, "TRIG  t=%.3f f=%llu src=%s mode=%s sync=%s ppq=%.4f start=%.4f", r->t,
                          (unsigned long long)r->frames, TS_NAME[r->value % TS_COUNT], TM_NAME[r->fmt % TM_COUNT],
                          r->lsb ? "free" : "tempo", r->ppq, r->out);
                  if (r->nmsb) fprintf(f, " st=0x%02X n=%d", r->nmsb, r->nlsb);   /* 0.5.8: the note of a note trigger */
                  fputc('\n', f);
                  break;
    case R_NOTE:  fprintf(f, "NOTE  t=%.3f f=%llu st=0x%02X n=%d v=%d\n", r->t, (unsigned long long)r->frames, r->ch, r->cc,
                          r->value); break;   /* 0.5.8: each note-on and note-off that reaches midi(), its raw status byte */
    default:      fprintf(f, "?%d\n", r->kind);
    }
}

static void utc_now(char *buf, size_t n) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    struct tm tm;
    gmtime_r(&ts.tv_sec, &tm);
    strftime(buf, n, "%Y-%m-%dT%H:%M:%SZ", &tm);
}

/* the log worker: opens the file at the first Log On, writes the records and a heartbeat (HB) once per second */
/* Raw host calls, for a diagnostic build only: vst.json "defines" {"WRAP_TRACE": 1} makes the kit wrapper call
 * wrap_trace() from setParameter (kind 0) and getParameter (kind 1). Several threads can call it, so the slots are
 * claimed with a fetch-add and published with a flag. A read is kept only when it differs from the last read of that
 * parameter. The worker of an instance with Log On writes them as TRACE lines. A normal build never calls it. */
#define TRING 8192
static struct { _Atomic int ready; int kind, idx; float v; double t; } tring[TRING];
static _Atomic unsigned thead;
static unsigned ttail;                    /* the worker's own; one instance drains at a time (tlock) */
static _Atomic int tlock;
static float tlast[256];
__attribute__((visibility("hidden"))) void wrap_trace(int kind, int idx, float value) {
    if (idx < 0 || idx >= 256) return;
    if (kind == 1) { if (tlast[idx] == value) return; tlast[idx] = value; }
    unsigned h = atomic_fetch_add(&thead, 1);
    if (atomic_load_explicit(&tring[h & (TRING - 1)].ready, memory_order_acquire)) return;   /* full: drop */
    tring[h & (TRING - 1)].kind = kind; tring[h & (TRING - 1)].idx = idx;
    tring[h & (TRING - 1)].v = value; tring[h & (TRING - 1)].t = now_s();
    atomic_store_explicit(&tring[h & (TRING - 1)].ready, 1, memory_order_release);
}
static void drain_trace(FILE *f) {
    int z = 0;
    if (!atomic_compare_exchange_strong(&tlock, &z, 1)) return;
    while (atomic_load_explicit(&tring[ttail & (TRING - 1)].ready, memory_order_acquire)) {
        int k = ttail & (TRING - 1);
        fprintf(f, "TRACE t=%.3f %s idx=%d v=%.6f\n", tring[k].t, tring[k].kind ? "G" : "S", tring[k].idx, tring[k].v);
        atomic_store_explicit(&tring[k].ready, 0, memory_order_release);
        ttail++;
    }
    atomic_store(&tlock, 0);
}

static void *worker(void *arg) {
    eng_t *e = arg;
    FILE *f = NULL;
    double next_hb = 0;
    int last_dropped = 0;
    for (;;) {
        int quit = atomic_load(&e->quit);
        if (!f && atomic_load(&e->a_log)) {
            f = fopen(e->logpath, "a");
            if (!f) { snprintf(e->logpath, sizeof e->logpath, "/tmp/swlt.log"); f = fopen(e->logpath, "a"); }
            if (f) {
                char u[32]; utc_now(u, sizeof u);
                fprintf(f, "# swlt %s instance %p pid %d utc=%s mono=%.3f\n", VERSION, (void *)e, (int)getpid(), u, now_s());
                if (e->sq_err) fprintf(f, "ALSA  not available (step %d): no port\n", e->sq_err);
                else fprintf(f, "ALSA  out port %d:%d \"%s\" \"Out\"\n", e->client, e->port, e->client_name);
            }
        }
        unsigned t = atomic_load_explicit(&e->tail, memory_order_relaxed);
        unsigned h = atomic_load_explicit(&e->head, memory_order_acquire);
        while (t != h) { if (f) write_rec(f, &e->ring[t & (RING - 1)]); t++; }
        atomic_store_explicit(&e->tail, t, memory_order_release);
        if (f && atomic_load(&e->a_log)) drain_trace(f);
        int d = atomic_load(&e->dropped);
        if (f && d != last_dropped) { fprintf(f, "DROPPED %d records (worker behind)\n", d - last_dropped); last_dropped = d; }
        double now = now_s();
        if (f && atomic_load(&e->a_log) && now >= next_hb) {
            struct timespec rt; clock_gettime(CLOCK_REALTIME, &rt);
            fprintf(f, "HB    t=%.3f rt=%.3f frames=%llu\n", now, rt.tv_sec + rt.tv_nsec * 1e-9,
                    (unsigned long long)atomic_load(&e->a_frames));
            next_hb = now + 1.0;
        }
        if (f) fflush(f);
        int pd = atomic_exchange(&e->pref_dirty, 0);
        if (pd > 0) {               /* the worker thread, never the audio thread: the folder first (it may exist) */
            char pdir[sizeof e->prefpath];
            snprintf(pdir, sizeof pdir, "%s", e->prefpath);
            char *sl = strrchr(pdir, '/');
            if (sl) { *sl = 0; mkdir(pdir, 0755); }
            FILE *p = fopen(e->prefpath, "w");
            if (p) { fprintf(p, "trace=%d\n", pd - 1); fclose(p); }
        }
        if (quit) break;
        struct timespec ts = {0, 50 * 1000 * 1000};
        nanosleep(&ts, NULL);
    }
    if (f) { fprintf(f, "# swlt instance %p closed\n", (void *)e); fclose(f); }
    return NULL;
}

/* create(): returns 0, or the step that failed */
static int sq_start(eng_t *e) {
    if (getenv("SWLT_NO_ALSA")) return 9;
    if (!sq_load(&e->sq)) return 1;
    if (e->sq.open(&e->sq_out, "default", SQ_OPEN_OUTPUT, SQ_NONBLOCK) < 0) { e->sq_out = NULL; return 2; }
    e->sq.set_client_name(e->sq_out, e->client_name);
    e->client = e->sq.client_id(e->sq_out);
    e->port = e->sq.create_simple_port(e->sq_out, "Out", SQ_CAP_READ | SQ_CAP_SUBS_READ, SQ_TYPE_MIDI_GENERIC | SQ_TYPE_APPLICATION);
    if (e->port < 0) return 3;
    return 0;
}

static void apply_lfo(eng_t *e) {
    lfo_set_table(&e->lfo, lfo_table(e->table));
    lfo_set_morph(&e->lfo, e->morph / 100.0);
    e->scan = !e->scan_on ? LFO_SCAN_OFF : e->scan_mode == 2 ? LFO_SCAN_RANDOM : e->scan_mode ? LFO_SCAN_STEP : LFO_SCAN_SMOOTH;
    lfo_set_scan_seed(&e->lfo, (unsigned)e->scan_seed);  /* Scan RANDOM's own seed (0.5.2; 0.5.0 used the Random Seed) */
    lfo_set_scan(&e->lfo, e->scan, SCAN_CYCLES[e->scan_ci], e->scan_range / 100.0, e->scan_shape);
    int num, den;
    tempo_cycle(tempo_index(e->rate_band, e->rate_v), &num, &den);
    lfo_set_tempo_cycle(&e->lfo, num, den);
    lfo_set_free_hz(&e->lfo, free_hz(free_abs(e->rate_band, e->rate_v)));
    lfo_set_sync(&e->lfo, e->sync);                     /* the core's own depth and center stay at full range */
    lfo_set_phase_offset(&e->lfo, e->phase_deg / 360.0);
    lfo_set_scan_run_on(&e->lfo, e->scan_trig);
}

/* the 0.5 settings of a destination at their params.json defaults */
enum { VIEW_LEVEL = 0, VIEW_WAVE, VIEW_OUT, VIEW_QUANT, VIEW_COUNT };   /* 0.5.7: QUANT (a saved 0 .. 2 is the same view) */
#define OUTFMT_QUANT (1 + F_COUNT)       /* dN_outfmt in view QUANT: "Quant", + 1 "Quant-Bend" (params.json) */
#define CP_SPAN (1 + NOPT(CURVES))       /* dN_curvepic in view QUANT: "Span-Min-Max", "Span-Full", then the two "Semi-Off-" */

/* The 0.5 keys of a destination at their defaults (a chunk of 0.4.3 has none of them). The view is Level. The derived
 * keys stay as the host last saw them: derive_view() sets them from the inputs and reports what changed. */
static void dest_defaults(dest_t *t) {
    t->min = 0; t->max = 100; t->mmode = 0; t->curve = CURVE_0; t->phase_deg = 0; t->pos = 0; t->rate = RATIO_X1;
    t->freeze = 0; t->bend = 2;
    t->view = VIEW_LEVEL;
}

/* The 0.5 stage 3 keys at their params.json defaults (the owner, O21): Skew 50 %, Smooth 0, Steps Off, Random Off with
 * Amount 50 %, Variance 100 %, Steps 4, Seed 0, Quantize Span Min-Max. The row keys follow Steps and Quantize (Off). */
static void stage3_defaults(eng_t *e) {
    e->reverse = 0; e->skew = 50; e->skew_on = 0; e->smooth = 0; e->steps = 1; e->steps_keys = 0;
    e->rnd_mode = RND_OFF; e->rnd_kind = 0; e->rnd_amount = 50; e->rnd_variance = 100; e->rnd_steps = 4; e->rnd_seed = 0;
    e->qspan = 0; e->quant_keys = 0;
}

/* The 0.5.8 keys (the TRIG tab) at their params.json defaults: Repeats 1, Each Note, note 60, Reset Quantize Off, Delay
 * and Fade off, Cycle Reset Off with Bars 4, Delay Mode Wait. With these the output is 0.5.7's, bit for bit. */
static void stage4_defaults(eng_t *e) {
    e->repeats = 1; e->trig_notes = TN_EACH; e->trig_note = 60; e->reset_quant = 0; e->delay_v = 0; e->fade_v = 0;
    e->cycle_reset = CR_OFF; e->reset_bars = 2; e->delay_mode = DM_WAIT;
}

/* The 0.5.9 keys (the MASTER tab) at their params.json defaults: Level 100 %, Velocity to Level 0 %, Spread 0. With
 * these the output is 0.5.8's, bit for bit (the golden SEND list). A project load (set_state) also forgets the
 * velocity of the last note: the factor is 1 until the next note trigger (the spec, M2). */
static void stage5_defaults(eng_t *e) {
    e->level = 100; e->vel_level = 0; e->spread = 0; e->vel = 127;
}

/* Level and Velocity to Level: the factor of the swing around Center, Level x (1 - V x (1 - vel / 127)). 1 at the
 * defaults, and before any note. */
static double level_factor(const eng_t *e) {
    return e->level / 100.0 * (1.0 - e->vel_level / 100.0 * (1.0 - e->vel / 127.0));
}

static void text_cells(eng_t *e, uint8_t *o);

static void *create(const char *data_dir) {
    (void)data_dir;
    lfo_tables_init();
    eng_t *e = calloc(1, sizeof *e);
    if (!e) return NULL;
    lfo_init(&e->lfo, SR);
    e->scan_ci = 2; e->scan_range = 100;   /* Scan Off, 8 cycles, 100% (params.json) */
    e->table = 0; e->morph = 0; e->rate_v = (TEMPO_BEAT - BAND_T_LO[0]) * RATE_MAX / (BAND_T_N[0] - 1); e->sync = LFO_SYNC_TEMPO;
    e->phase_deg = 0; e->rate_i = 2; e->output = 1;
    for (int d = 0; d < NDEST; d++)                     /* destination 1 is on: 7-bit CC 1. D1 on lane A .. D4 on lane D */
        e->dest[d] = (dest_t){.on = d == 0, .format = F_CC7, .cc = d + 1, .depth = 100, .center = 50, .lanes = 1u << d};
    for (int d = 0; d < NDEST; d++) dest_defaults(&e->dest[d]);
    for (int d = 0; d < NDEST; d++) { e->dest[d].outfmt = 0; e->dest[d].curvepic = CURVE_0 + 1; }   /* params.json defaults */
    for (int d = 0; d < NDEST; d++) e->dest[d].quant = QUANT_OFF;   /* 0.5.7: Quantize Off, Min-Max, both rows at "Off" */
    for (int l = 0; l < NLANE; l++) e->lane_ch[l] = l;  /* lanes A to D on channels 1 to 4 */
    e->quantize = QUANT_OFF; e->last_ppq = -1.0; e->stand_ppq = -1.0;
    stage3_defaults(e);
    stage4_defaults(e);
    stage5_defaults(e);
    e->pend_line = -1.0; e->dfac = 1.0;
    apply_lfo(e);
    e->shape_age = SHAPE_REDRAW; e->shown_table = -1;   /* the first trace tick takes the shape at once */
    e->slot = slot_take();
    if (e->slot == 0) snprintf(e->client_name, sizeof e->client_name, "%s", CLIENT_NAME);
    else snprintf(e->client_name, sizeof e->client_name, "%s %d", CLIENT_NAME, e->slot + 1);
    e->sq_err = sq_start(e);
    if (e->sq_err && e->sq_out) { e->sq.close(e->sq_out); e->sq_out = NULL; }
    char dir[512];
    if (mpc_plugin_dir(dir, sizeof dir)) {
        snprintf(e->logpath, sizeof e->logpath, "%s/swlt.log", dir);
    } else {
        snprintf(e->logpath, sizeof e->logpath, "/tmp/swlt.log");
        snprintf(dir, sizeof dir, "/tmp");
    }
    snprintf(e->prefpath, sizeof e->prefpath, "%s/" PREF_DIR "/swlt.prefs", dir);
    snprintf(e->prefold, sizeof e->prefold, "%s/swlt.prefs", dir);
    {   /* the owner's last Trace choice (create() runs on the host's thread, so file I/O is allowed here): the new place
         * first, then the old place of 0.6.0 and older, for a file copied there by hand */
        const char *from[2] = {e->prefpath, e->prefold};
        for (int k = 0; k < 2; k++) {
            FILE *p = fopen(from[k], "r");
            int t, ok = 0;
            if (p) { if (fscanf(p, "trace=%d", &t) == 1 && t >= 0 && t < TR_COUNT) { e->trace = t; ok = 1; } fclose(p); }
            if (ok) break;
        }
    }
    atomic_store(&e->pg_shown, 1);                      /* the page rule starts as shown */
    { uint8_t t[TX_N]; text_cells(e, t); }              /* fills the held texts, so a read of one is never empty */
    e->created_s = now_s();
    e->thr_ok = pthread_create(&e->thr, NULL, worker, e) == 0;
    return e;
}

static void destroy(void *inst) {
    eng_t *e = inst;
    if (!e) return;
    atomic_store(&e->quit, 1);
    if (e->thr_ok) pthread_join(e->thr, NULL);
    if (e->sq_out) e->sq.close(e->sq_out);
    if (e->sq.lib) dlclose(e->sq.lib);
    slot_give(e->slot);
    free(e);
}

/* ---- sending ---- */

static void msg(eng_t *e, int chan, int type, int param, int value) {
    sq_event ev = {.type = (unsigned char)type, .queue = SQ_QUEUE_DIRECT, .source = {0, (unsigned char)e->port},
                   .dest = {SQ_ADDR_SUBSCRIBERS, SQ_ADDR_UNKNOWN}};
    ev.data.control.channel = (unsigned char)chan;
    ev.data.control.param = (unsigned)param;
    ev.data.control.value = value;
    int rc = e->sq_out ? e->sq.event_output_direct(e->sq_out, &ev) : -ENODEV;
    if (rc < 0) e->errs++;
    e->msgs++;
}
static void cc(eng_t *e, int chan, int n, int v) { msg(e, chan, SQ_CONTROLLER, n, v); }

/* 14-bit CC: the LSB controller is the one the owner picked, or with Auto the MIDI standard pair cc + 32. Auto needs an
 * MSB of 0 to 31; above 31 the plugin sends 7-bit CC. */
static int lsb_cc(const dest_t *t) { return t->lsb > 0 ? t->lsb - 1 : t->cc + 32; }
static int eff_format(const dest_t *t) { return t->format == F_CC14 && t->lsb == 0 && t->cc > 31 ? F_CC7 : t->format; }

static int clampi(int x, int lo, int hi) { return x < lo ? lo : x > hi ? hi : x; }
static double clampd(double x, double lo, double hi) { return x < lo ? lo : x > hi ? hi : x; }

static int quantize(const dest_t *t, double out) {
    return eff_format(t) == F_CC7 ? (int)lround(out * 127.0) : (int)lround(out * 16383.0);
}

/* The channels of a destination: the channels of its lanes that are on, in the order A to D, a channel that is in two
 * lanes once (at its first lane). ch[] gets the channels (0 .. 15) and lane[] the lanes (1 .. NLANE). Returns how many:
 * 0 .. NLANE. 0: no pad on, the destination sends nothing (0.4.3: no own channel to fall back to). */
static int dest_chans(const eng_t *e, const dest_t *t, int *ch, uint8_t *lane) {
    int n = 0;
    unsigned seen = 0;                                  /* bit c: channel c is in ch[] */
    for (int l = 0; l < NLANE; l++) {
        if (!(t->lanes >> l & 1u) || (seen >> e->lane_ch[l] & 1u)) continue;
        seen |= 1u << e->lane_ch[l];
        ch[n] = e->lane_ch[l]; lane[n++] = (uint8_t)(l + 1);
    }
    return n;
}

/* One value change of destination d: its full message group on each of its channels in turn, one log record for each
 * channel. The sender state and the counter "sends" move once: "sends" counts value changes, "msgs" (msg) messages. */
static void emit(eng_t *e, int d, int v, double out) {
    dest_t *t = &e->dest[d];
    int chs[NLANE], f = eff_format(t);
    uint8_t lanes[NLANE];
    int nch = dest_chans(e, t, chs, lanes);
    for (int k = 0; k < nch; k++) {
        int c = chs[k];
        switch (f) {
        case F_CC7: cc(e, c, t->cc, v); break;
        case F_CC14: cc(e, c, t->cc, v >> 7); cc(e, c, lsb_cc(t), v & 127); break;
        case F_NRPN: cc(e, c, 99, t->nmsb); cc(e, c, 98, t->nlsb); cc(e, c, 6, v >> 7); cc(e, c, 38, v & 127); break;
        case F_PB: msg(e, c, SQ_PITCHBEND, 0, v - 8192); break;
        }
        rec_t r = {.kind = R_SEND, .fmt = (uint8_t)f, .cc = (uint8_t)t->cc, .ch = (uint8_t)c, .lane = lanes[k],
                   .lsb = (uint8_t)(f == F_CC14 ? lsb_cc(t) : 0),
                   .nmsb = (uint8_t)t->nmsb, .nlsb = (uint8_t)t->nlsb, .dest = (uint8_t)d, .value = v, .frames = e->lfo.frames,
                   .out = out, .phase = e->lfo.phase, .dph = t->cur_ph, .dpos = t->cur_pos};
        push(e, &r);
    }
    t->have_last = 1; t->last_v = v; t->last_send_f = e->lfo.frames;
    e->sends++;
}

/* 0.5 stage 3, the spec's steps 3 to 8 for a destination's time t (0 .. 1) in its own cycle cyc: Steps (sample and
 * hold at the step start), Reverse, Skew, the table read at Position pos, then Random (ADD: w + Amount x r, REPLACE:
 * w = r; r is the random line at the destination's own cycle and step, before Reverse and Skew). *read_t gets the time
 * that the table read used. With the stage 3 settings at their defaults it is the table read of 0.4.3, bit for bit. */
static double shape_wave(const eng_t *e, const lfo_table_t *tb, double t, int64_t cyc, double pos, double *read_t) {
    if (e->steps > 1) t = lfo_steps(t, e->steps);
    double tl = t;                                      /* the random line's time */
    if (e->reverse) t = lfo_frac(1.0 - t);
    if (e->skew_on) t = lfo_skew(t, e->skew / 100.0);
    if (read_t) *read_t = t;
    double w = lfo_read(tb, t, pos);
    if (e->rnd_mode != RND_OFF) {
        double r = lfo_rnd_line((unsigned)e->rnd_seed, cyc, tl, e->rnd_steps, e->rnd_kind, e->rnd_variance / 100.0);
        w = e->rnd_mode == RND_ADD ? w + e->rnd_amount / 100.0 * r : r;
    }
    return w;
}

/* The whole cycles of a destination with the ratio p/q, for the LFO's cycle count W + f, after its offset: floor(c x
 * p / q + off), exact in integers (rph is frac(c x p / q), lfo_ratio_phase). The random line's cycle number. */
static int64_t dest_cycle(int64_t W, double f, int p, int q, double rph, double off) {
    int64_t a = W * p + (int64_t)floor(f * p);
    int64_t base = a >= 0 ? a / q : -((-a + q - 1) / q);
    return base + (int64_t)floor(rph + off);
}

/* The value chain of one destination (0.5 stage 1, the build spec's section 3.2), 0 .. 1, for the LFO's cycle count
 * W + f since the cycle start (W whole cycles, f the phase before the offset), the Phase offset off_g (0 .. 1), the
 * Position pos_g after the scan, and the table tb:
 *   the destination's phase: frac(W + f) x its Rate ratio (exact, lfo_ratio_phase), plus off_g, its own Phase and
 *   (0.5.9) Spread: destination N adds (N - 1) x Spread degrees, in TEMPO and in FREE. In
 *   One-shot and Half (shot = 1) a destination whose own shot ended, or that has had no trigger, reads one table sample
 *   before its own end: Repeats (0.5.8) or 0.5 of its own cycles.
 *   its Position: pos_g plus its offset, held in 0 .. 1. Steps, Reverse, Skew, the table read and Random (shape_wave,
 *   stage 3), then Depth and Center, Curve, the depth factor fac of Delay and Fade (0.5.8: Center + fac x (the value
 *   minus Center), as Depth acts; 1 leaves the value as it is) times Level and Velocity to Level (0.5.9, level_factor:
 *   the sender passes dfac x that, the Dest windows Level alone), Min and Max, Smooth (stage 3: only when sm is given,
 *   the sender's slew),
 *   Quantize (N levels between Min and Max, or over 0 .. 1 with Quantize Span FULL; SEMI on a Pitch Bend destination
 *   only), each destination with its own Quantize and Quantize Span since 0.5.7.
 * With every 0.5 setting at its default each step gives back its input bit for bit: the 0.4.3 value. */
static double dest_chain(const eng_t *e, const dest_t *t, const lfo_table_t *tb, int64_t W, double f, double off_g,
                         double pos_g, int shot, double fac, double *ph_out, double *pos_out, double *sm) {
    int p = RATIO_P[t->rate], q = RATIO_Q[t->rate];
    double off = t->phase_deg == 0.0 ? off_g : off_g + t->phase_deg / 360.0;
#ifndef SWLT_NO_SPREAD          /* test builds only (build.sh test, a fail control of sim_test): Spread does nothing */
    if (e->spread && t > e->dest) off += (double)(t - e->dest) * e->spread / 360.0;   /* 0.5.9: Spread */
#endif
    double ph;
    int64_t cyc = 0;
    int rest = 0;
    if (shot) {
        double end = e->retrig == TM_HALF ? 0.5 : (double)e->repeats;   /* 0.5.8: One-shot plays Repeats of its cycles */
        double cd = ((double)W + f) * p / q;
        rest = !e->armed || cd >= end - SHOT_TAIL;
        if (rest) {
            ph = lfo_frac(end - SHOT_TAIL + off);
            if (e->rnd_mode != RND_OFF) cyc = (int64_t)floor(end - SHOT_TAIL + off);
        }
    }
    if (!rest) {
        double rph = lfo_ratio_phase(W, f, p, q);
        ph = lfo_frac(rph + off);
        if (e->rnd_mode != RND_OFF) cyc = dest_cycle(W, f, p, q, rph, off);
    }
    double pos = t->pos == 0.0 ? pos_g : clampd(pos_g + t->pos / 100.0, 0.0, 1.0);
    double rt;
    double w = shape_wave(e, tb, ph, cyc, pos, &rt);
    if (ph_out) { *ph_out = rt; *pos_out = pos; }
    double v = lfo_scale(w, t->depth / 100.0, t->center / 100.0);
    v = lfo_curve(v, CURVES[t->curve]);
    if (fac != 1.0) { double c = t->center / 100.0; v = c + fac * (v - c); }   /* 0.5.8: Delay and Fade */
    v = lfo_minmax(v, t->min / 100.0, t->max / 100.0, t->mmode);
    if (sm) {        /* Smooth: a one-pole slew, time = Smooth x 1/8 of the destination's cycle, at most 2 s (O10 (a)) */
        if (e->smooth > 0.0 && *sm >= 0.0) {
            double ps = lfo_period_seconds(&e->lfo, e->bpm > 0 ? e->bpm : e->lfo.last_bpm);
            double tau = e->smooth / 100.0 * (ps > 0.0 ? ps * q / p / 8.0 : SMOOTH_MAX_S);
            if (tau > SMOOTH_MAX_S) tau = SMOOTH_MAX_S;
            double dt = (e->block_frames > 0 ? e->block_frames : 128) / SR;
            if (tau > 0.0) v = *sm + (1.0 - exp(-dt / tau)) * (v - *sm);
        }
        *sm = v;
    }
    double lo = t->min / 100.0, hi = t->max / 100.0;    /* 0.4.9: Min stays below Max (minmax_stop, set_state) */
    /* 0.5.7: the destination's own Quantize and Quantize Span (before: the global ones, the same for all four). SEMI acts
     * only on a Pitch Bend destination; on another it is stored and acts as Off. */
#ifdef SWLT_QUANT_D1_ALL        /* test builds only (build.sh test, a fail control of sim_test): all read destination 1's */
    const dest_t *qd = &e->dest[0];
#else
    const dest_t *qd = t;
#endif
    if (qd->quant > QUANT_OFF && qd->quant < QUANT_SEMI)
        v = qd->qspan ? lfo_quant_full(v, qd->quant, lo, hi) : lfo_quant_levels(v, qd->quant, lo, hi);
    else if (qd->quant == QUANT_SEMI && t->format == F_PB) v = lfo_quant_semi(v, t->bend, lo, hi);
    return v;
}

/* Each destination runs its own value chain (dest_chain), then Hold and Freeze, and has its own Max Rate gate. They
 * send in the order 1 to NDEST. A send needs three things: the destination is on, MIDI Out is on, and at least one of
 * its pads is on. A held (frozen) destination sends nothing new: its value stands. The gate limits value changes, and
 * each value goes out on every channel of the destination. So the most messages in one second are NDEST x NLANE x Max
 * Rate x 4 (NRPN on four lanes): 6400 at 100/s. */
static void sender(eng_t *e) {
    int shot = e->retrig == TM_SHOT || e->retrig == TM_HALF;
#ifndef SWLT_LEVEL_OFF          /* test builds only (build.sh test, a fail control of sim_test): Level does nothing */
    double fac = e->dfac * level_factor(e);             /* 0.5.9: dfac at the defaults (x 1.0, bit for bit) */
#else
    double fac = e->dfac;
#endif
    for (int d = 0; d < NDEST; d++) {
        dest_t *t = &e->dest[d];
        if (!t->sm_have) { t->sm_y = -1.0; t->sm_have = 1; }   /* the first block: the slew starts at the value */
        double out = dest_chain(e, t, e->lfo.table, e->lfo.whole, e->lfo.base_ph, e->lfo.phase_offset, e->lfo.pos, shot,
                                fac, &t->cur_ph, &t->cur_pos, &t->sm_y);
        if (e->retrig != TM_HOLD) t->latched = 0;
        else if (e->latch) { t->latched = 1; t->latch_v = out; }
        if (t->latched) out = t->latch_v;
        /* Freeze: a destination is held while its own pad or the master is on. At the start of the hold it keeps the
         * value of that block; a destination that its own pad holds keeps it while the master turns on and off. */
        int hold = t->freeze || e->freeze;
        if (hold && !t->frozen) { t->frozen = 1; t->frozen_v = out; }
        else if (!hold && t->frozen) { t->frozen = 0; t->have_last = 0; }   /* the release sends at once */
        if (t->frozen) out = t->frozen_v;
        int v = quantize(t, out);
        t->cur_v = v;
        if (t->on) t->cur_out = out;   /* "dN_mod" follows the destination's On pad and holds its last value while off */
        if (!e->output || !t->on || !t->lanes) { t->have_last = 0; continue; }
        if (t->frozen && t->have_last) continue;
        if (t->have_last && v == t->last_v) continue;
        /* Max Rate gate (core/rate_gate.h): a schedule keeps the sends even and the mean rate at the setting (the
         * sender runs once per host block, 128 frames on MPC, so a send is up to one block late; gating on the frame
         * of the last send gave 86/s at 100/s). A hard limit on top: no window of 1 s holds more than Max Rate sends
         * of this destination (0.4.1; the schedule alone let 11 in at 10/s, device check F). */
        if (!rg_try(&t->gate, e->lfo.frames, RATE_HZ[e->rate_i], SR, !t->have_last)) continue;
        emit(e, d, v, out);
    }
    e->latch = 0;
}

/* st, n: the status byte and the number of the note of a note trigger (0.5.8, for device run S4), st 0 for none */
static void trig_log(eng_t *e, int src, uint8_t st, uint8_t n) {
    rec_t r = {.kind = R_TRIG, .value = src, .fmt = (uint8_t)e->retrig, .lsb = (uint8_t)(e->sync == LFO_SYNC_FREE),
               .frames = e->lfo.frames, .ppq = e->ppq, .out = e->cycle_start, .nmsb = st, .nlsb = n};
    push(e, &r);
}

/* ---- 0.5.8 (stage 4, the TRIG tab): cycle starts, Reset Quantize, Cycle Reset, Delay and Fade ----
 * A cycle start is a trigger that restarts the cycle (all modes but Hold), a play start, a jump or a locate, and a line
 * of Cycle Reset EVERY N BARS. TEMPO keeps it as a song position (cycle_start), FREE as a frame (cs_f). Delay and Fade
 * count from it, in beats of the song position (TEMPO) or in seconds (FREE). In TEMPO with Cycle Reset Off a play start
 * puts the cycle start at 0, as before, so the Delay counts from song position 0 then. */

/* Delay, or one side of Fade (the parameter's size), in the unit of the sync: TEMPO beats (11 steps), FREE seconds.
 * The first step (under DELAY_MAX / 11) is an Off band in both syncs: a value that TEMPO shows as Off must not act in
 * FREE. Above it FREE goes linearly from 0 s at the band's edge to DELAY_MAX (10) s at the end (the owner, option c,
 * 2026-12-11). An exact 0 just past the edge reads Off. Before (0.5.8 device, 2026-12-11) a Fade a little right of the
 * middle read OFF in TEMPO, and after Sync FREE it was a short Fade OUT that held every destination at Center until the
 * next cycle start (none while stopped). */
#define DELAY_OFF (DELAY_MAX / 11.0)
static double delay_amount(const eng_t *e, double v) {
    v = fabs(v);
    int k = (int)floor(v / DELAY_MAX * NOPT(DELAY_BEATS));
    if (k <= 0) return 0.0;
    if (e->sync == LFO_SYNC_FREE) {
        double s = (v - DELAY_OFF) / (DELAY_MAX - DELAY_OFF) * DELAY_MAX;
        return s > 0.0 ? s : 0.0;
    }
    return DELAY_BEATS[clampi(k, 0, NOPT(DELAY_BEATS) - 1)];
}

static double beats_frames(const eng_t *e, double beats) { return e->bpm > 0.0 ? beats * 60.0 / e->bpm * SR : 0.0; }

/* FREE: a cycle start at this block's frame less age_frames (a grid or bar line that the block already passed). The
 * phase re-anchors in free_step. */
static void free_start(eng_t *e, double age_frames) {
    e->cs_f = (double)e->lfo.frames - (age_frames > 0.0 ? age_frames : 0.0);
    e->free_wait = 1;
}

/* FREE: the re-anchor of a cycle start, once its Delay has run (Delay Mode WAIT; RUN or Delay 0: in the same block).
 * The phase is the time since the end of the Delay, in cycles: 0 for a trigger with no Delay, as before 0.5.8. */
static void free_step(eng_t *e) {
    if (!e->free_wait) return;
    if (e->sync != LFO_SYNC_FREE) { e->free_wait = 0; return; }
    double el = (double)e->lfo.frames - e->cs_f;
    double d = e->delay_mode == DM_WAIT ? delay_amount(e, e->delay_v) * SR : 0.0;
    if (el < d) return;
    double pf = e->lfo.free_s * SR;
    lfo_reset_phase(&e->lfo, pf > 0.0 ? (el - d) / pf : 0.0);
    e->free_wait = 0;
}

/* A cycle start at the song position p: TEMPO moves the cycle start there, FREE re-anchors as if at p (p at or before
 * this block's position; p < 0: now) */
static void cycle_start_at(eng_t *e, double p) {
    e->cs_f = (double)e->lfo.frames;
    if (e->sync == LFO_SYNC_TEMPO) {
        if (p >= 0.0) { e->cycle_start = p; lfo_set_cycle_start(&e->lfo, p); }
    } else
        free_start(e, p >= 0.0 && e->ppq > p ? beats_frames(e, e->ppq - p) : 0.0);
}

/* The depth factor of this block: 1 at the defaults (Delay 0, Fade off), else lfo_delay_factor of the time since the
 * cycle start. TEMPO with no song position keeps the last one. */
static void dfac_step(eng_t *e) {
    double d = delay_amount(e, e->delay_v), f = delay_amount(e, e->fade_v);
    if (e->fade_v < 0.0) f = -f;                        /* the left half fades in */
    if (d == 0.0 && f == 0.0) { e->dfac = 1.0; return; }
    double t;
    if (e->sync == LFO_SYNC_TEMPO) {
        if (e->ppq < 0.0) return;
        t = e->ppq - e->cycle_start;
    } else
        t = ((double)e->lfo.frames - e->cs_f) / SR;
    e->dfac = lfo_delay_factor(t, d, f);
}

/* A play start, a jump while playing or a locate while stopped: the cycle start goes back to 0, One-shot and Half go
 * back to their rest, and Hold latches (the owner's O8 (b)). A waiting Reset Quantize line is dropped (0.5.8). Cycle
 * Reset (0.5.8): PLAY START puts the cycle start at the position of the play start (or of the jump: each pass of a loop
 * starts the wave at its beginning), EVERY N BARS at the last line of N bars at or before it; in FREE both re-anchor the
 * phase there (not at a locate, which comes while stopped). */
static void transport_reset(eng_t *e, int src) {
    double cs = 0.0;
    if (e->ppq >= 0.0 && e->cycle_reset == CR_PLAY) cs = e->ppq;
    else if (e->ppq >= 0.0 && e->cycle_reset == CR_BARS) cs = lfo_grid_last(e->ppq, RESET_BARS[e->reset_bars] * BAR_BEATS);
    e->cycle_start = cs;
    lfo_set_cycle_start(&e->lfo, cs);
    if (e->sync == LFO_SYNC_TEMPO) e->cs_f = (double)e->lfo.frames;
    else if (e->cycle_reset != CR_OFF && src != TS_LOCATE) free_start(e, e->ppq > cs ? beats_frames(e, e->ppq - cs) : 0.0);
    e->armed = 0;
    e->pend_line = -1.0;
    if (e->retrig == TM_HOLD) e->latch = 1;
    trig_log(e, src, 0, 0);
}

/* Cycle Reset EVERY N BARS, while the transport plays: the block that reaches a line of N x 4 beats moves the cycle
 * start to the line. It does not arm or latch: a One-shot that a trigger armed plays again from the line. */
static void bars_step(eng_t *e) {
    if (e->cycle_reset != CR_BARS || e->ppq < 0.0 || e->last_ppq < 0.0) return;
    double len = RESET_BARS[e->reset_bars] * BAR_BEATS, line = lfo_grid_last(e->ppq, len);
    if (line <= lfo_grid_last(e->last_ppq, len)) return;
    cycle_start_at(e, line);
    for (int n = 0; n < NDEST; n++) e->dest[n].have_last = 0;
    trig_log(e, TS_BARS, 0, 0);
}

/* The RESET tile lights (it wakes the reporter, so the flash shows with Trace Pause or Off too) */
static void flash(eng_t *e) { e->flash_until = now_s() + FLASH_S; e->trace_idle = 0; }

/* A host set of Trace or Reset: a hidden page wakes at the next display tick (the page rule, page_tick). The sets of a
 * state chunk do not (in_state). set_param and the display tick can run on different threads: an atomic flag, which
 * page_tick takes. */
static void page_tap(eng_t *e) {
#ifndef SWLT_NO_WRITE_WAKE
    if (!e->in_state) atomic_store_explicit(&e->pg_tap, 1, memory_order_relaxed);
#else
    (void)e;
#endif
}

/* A trigger acts (the Reset param, or a note that Trigger Mode lets in), at the song position at: Hold latches each
 * destination's value and the cycle runs on. The other modes restart the cycle: TEMPO moves the cycle start to at, FREE
 * re-anchors the phase (with Delay Mode WAIT after the Delay, free_step). Every destination sends its next value at
 * once. */
static void trigger_act(eng_t *e, int src, uint8_t st, uint8_t n, uint8_t vel, double at) {
    if (src == TS_NOTE && vel > 0) e->vel = vel;        /* 0.5.9: Velocity to Level takes the note that acts */
    if (e->retrig == TM_HOLD) e->latch = 1;
    else {
        cycle_start_at(e, at);
        e->armed = 1;
        rec_t r = {.kind = R_RESET, .frames = e->lfo.frames, .value = src == TS_NOTE}; push(e, &r);
    }
    for (int d = 0; d < NDEST; d++) e->dest[d].have_last = 0;
    trig_log(e, src, st, n);
}

/* A trigger, at the start of the block that saw it. The RESET tile lights: for a note here, for the Reset param at once
 * in set_param_now (as 0.4.3 did). Reset Quantize (0.5.8): while the transport plays, the trigger waits for the next
 * line of the grid (1/16, a beat or a bar of 4 beats), in TEMPO and in FREE (the owner, E5); the old cycle runs until
 * the song position reaches it. While stopped, and with Off, it acts at once. */
static void trigger(eng_t *e, int src, uint8_t st, uint8_t n, uint8_t vel) {
    if (src != TS_PARAM) flash(e);
    double step = RQ_STEP[e->reset_quant];
    if (step > 0.0 && e->was_playing && e->ppq >= 0.0) {
        double line = lfo_grid_next(e->ppq, step);
        if (line > e->ppq + 1e-9) {
            e->pend_line = line; e->pend_src = src; e->pend_st = st; e->pend_n = n; e->pend_vel = vel;
            return;
        }
        trigger_act(e, src, st, n, vel, line);
        return;
    }
    trigger_act(e, src, st, n, vel, e->ppq);
}

/* Reset Quantize: the block that reaches the waiting line acts the trigger there */
static void pend_step(eng_t *e) {
    if (e->pend_line < 0.0 || e->ppq < e->pend_line - 1e-9) return;
    double line = e->pend_line;
    e->pend_line = -1.0;
    trigger_act(e, e->pend_src, e->pend_st, e->pend_n, e->pend_vel, line);
}

/* Once per host block, before render(), with the host's block length. The frame counter moves here, by the host's
 * frames: the kit wrapper renders in 128-frame pieces, so render() can run up to 127 frames ahead of the host.
 *
 * The stop (0.4.5): MPC reports song position 0 for every block while stopped, and the true position at the resume
 * (device run S1 of 0.4.4, check 8). In TEMPO the LFO must stand still at a stop, so while stopped the phase,
 * a trigger and the TRIG line use the standing position (stand_ppq) in place of the host's: the position where play
 * stopped, or where a locate while stopped (a host that reports one) moved it. Before the first stop since load there
 * is none, and the host's position counts as before. A host that gives no position (ppq < 0) keeps the old rule: the
 * core holds its last result. The transport events (lfo_song_event) and last_ppq still use the host's position. FREE
 * does not use the song position. */
static void song_pos(void *inst, double ppq, double bpm, int playing, int frames) {
    eng_t *e = inst;
    int ev = lfo_song_event(e->last_ppq, e->was_playing, e->last_beats, ppq, playing);
    if (ev == LFO_SONG_STOP) e->stand_ppq = e->last_ppq >= 0.0 ? e->last_ppq + e->last_beats : -1.0;
    else if (ev == LFO_SONG_LOCATE) e->stand_ppq = ppq;
    double pos = !playing && e->sync == LFO_SYNC_TEMPO && e->stand_ppq >= 0.0 && ppq >= 0.0 ? e->stand_ppq : ppq;
    e->ppq = pos; e->bpm = bpm;
    if (playing != e->was_playing) {
        rec_t r = {.kind = playing ? R_PLAY : R_STOP, .frames = e->lfo.frames, .ppq = ppq, .out = e->stand_ppq};
        push(e, &r);
        e->was_playing = playing;
    }
    if (ev == LFO_SONG_JUMP || ev == LFO_SONG_LOCATE) {
        rec_t r = {.kind = R_JUMP, .frames = e->lfo.frames, .ppq = ppq, .ch = (uint8_t)playing,
                   .out = ev == LFO_SONG_JUMP ? e->last_ppq + e->last_beats : e->last_ppq};
        push(e, &r);
    }
    if (ev == LFO_SONG_PLAY) {                          /* 0.5.8: the note set starts empty, but for this block's notes */
        e->notes[0] = e->notes_blk[0]; e->notes[1] = e->notes_blk[1];
    }
    if (ev == LFO_SONG_PLAY || ev == LFO_SONG_JUMP || ev == LFO_SONG_LOCATE)
        transport_reset(e, ev == LFO_SONG_PLAY ? TS_PLAY : ev == LFO_SONG_JUMP ? TS_JUMP : TS_LOCATE);
    else if (playing) bars_step(e);
    pend_step(e);
    if (e->trig_src) {
        int src = e->trig_src - 1;
        trigger(e, src, src == TS_NOTE ? e->trig_st : 0, e->trig_n, src == TS_NOTE ? e->trig_vel : 0);
        e->trig_src = 0;
    }
    free_step(e);
    /* 0.5.8, TEMPO and Delay Mode WAIT: the cycle begins at the end of the Delay (the phase from cycle start + Delay) */
    lfo_set_cycle_start(&e->lfo, e->cycle_start + (e->sync == LFO_SYNC_TEMPO && e->delay_mode == DM_WAIT
                                                   ? delay_amount(e, e->delay_v) : 0.0));
    dfac_step(e);
    lfo_host_t h = {.ppq = pos, .bpm = bpm, .playing = playing};
    lfo_update(&e->lfo, &h);
    e->block_frames = frames;
    sender(e);
    e->notes_blk[0] = e->notes_blk[1] = 0;
    e->last_ppq = ppq;
    e->last_beats = bpm > 0.0 && frames > 0 ? frames * bpm / 60.0 / SR : 0.0;
    if (frames > 0) lfo_advance(&e->lfo, (uint64_t)frames);
    atomic_store(&e->a_frames, e->lfo.frames);
}

static void render(void *inst, int16_t *out, int frames) {
    (void)inst;
    memset(out, 0, (size_t)frames * 4);
}

/* MIDI input: unless Trigger Mode is Free, a note-on (velocity above 0) that Trigger Notes lets in is a trigger, at the
 * start of the next block (trigger()). Nothing else: its own track can hear its own port, and the plugin sends no notes.
 * A note has no quiet window: each one triggers. 0.5.8: the note set holds the notes that are down, by number only. A
 * note-off (0x8n, or 0x9n with velocity 0) clears its note whatever its channel: MPC sends a note-on on channel 1 and its
 * note-off on the original channel (kit docs/NOTES.md). EACH NOTE: every note-on. FIRST NOTE: a note-on while no note is
 * down. ONE NOTE: a note-on of Trigger Note, on any channel (the owner, E7). With Log On each note-on and note-off goes
 * to the log as a NOTE line with its raw status byte (the record ring, as every record). */
static void midi(void *inst, const uint8_t *m, int len) {
    eng_t *e = inst;
    if (len < 3) return;
    int s = m[0] & 0xF0, n = m[1] & 127;
    int on = s == 0x90 && m[2] > 0, off = s == 0x80 || (s == 0x90 && m[2] == 0);
    if (!on && !off) return;
    { rec_t r = {.kind = R_NOTE, .frames = e->lfo.frames, .ch = m[0], .cc = (uint8_t)n, .value = m[2]}; push(e, &r); }
    uint64_t bit = 1ull << (n & 63);
#ifndef SWLT_NO_NOTE_OFF     /* test builds only (build.sh test, a fail control of sim_test): a note-off clears nothing */
    if (off) { e->notes[n >> 6] &= ~bit; e->notes_blk[n >> 6] &= ~bit; return; }
#else
    if (off) return;
#endif
    int held = (e->notes[0] | e->notes[1]) != 0;
    e->notes[n >> 6] |= bit; e->notes_blk[n >> 6] |= bit;
    if (e->retrig == TM_FREE) return;
    if ((e->trig_notes == TN_FIRST && held) || (e->trig_notes == TN_ONE && n != e->trig_note)) return;
    e->trig_src = TS_NOTE + 1; e->trig_st = m[0]; e->trig_n = (uint8_t)n; e->trig_vel = m[2] & 127;
}

/* ---- parameters ---- */

static void log_param(eng_t *e, const char *k, int v) {
    rec_t r = {.kind = R_PARAM, .value = v};
    snprintf(r.key, sizeof r.key, "%s", k);
    push(e, &r);
}


/* The state chunk: "v=3;lanes_only=1;key=value;...;fph=<the Free-mode phase>". A "v=1" chunk (0.1.0, one destination)
 * loads into destination 1. "v=1" and "v=2" (up to 0.3.0's bands) had one Rate knob over all speeds: it becomes a band
 * and a knob. The lanes (0.4.0) are keys of "v=3": a chunk without them loads with all pads off and lanes A to D on
 * channels 1 to 4. An older build ignores the keys it does not know.
 *
 * The fold (0.4.3, the owner's decision of 2026-12-06): the lanes are the only routing now, and the own channel of a
 * destination ("dN_chan", "chan" in "v=1") is gone. "lanes_only=1" marks a chunk of 0.4.3 or later. A chunk without the
 * marker and with no pad on comes from a build that sent on the own channels: then lane n takes destination n's saved
 * channel (1 if the chunk has none) and the pad of destination n on lane n lights, so the project sends as before. A
 * chunk with the marker, or an old one with a pad on, loads as saved, and its "dN_chan" tokens are ignored.
 *
 * Quantize per destination (0.5.7, the owner's decision of 2026-12-09): each destination saves "dN_quant" and "dN_qspan".
 * A chunk of 0.5.6 or older has only the global "quantize" and "qspan": with no "dN_quant" or "dN_qspan" in the chunk,
 * the global values load into all four destinations, so the project quantizes as before. The chunk still keeps the
 * global pair (the retired parameters' own values), and a chunk with the keys of each destination loads those. */
static const char *STATE_KEYS[] = {"table", "morph", "rate", "sync", "phase", "max_rate", "output", "log", "trace",
                                   "scan", "scan_cycles", "scan_range", "scan_shape", "rate_band", "retrig",
                                   "scan_on", "scan_mode", "lane_a_chan", "lane_b_chan", "lane_c_chan", "lane_d_chan",
                                   "freeze", "scan_trig", "quantize",
                                   "reverse", "skew", "smooth", "steps", "rnd_mode", "rnd_kind", "rnd_amount",   /* stage 3 */
                                   "rnd_variance", "rnd_steps", "rnd_seed", "qspan",
                                   "scan_seed",                                              /* 0.5.2 */
                                   "repeats", "trig_notes", "trig_note", "reset_quant", "delay", "fade",   /* 0.5.8 */
                                   "cycle_reset", "reset_bars", "delay_mode",
                                   "level", "vel_level", "spread"};                         /* 0.5.9 */
static const char *DEST_KEYS[] = {"on", "format", "cc", "nrpn_msb", "nrpn_lsb", "depth", "center", "cc_lsb",
                                  "lane_a", "lane_b", "lane_c", "lane_d",
                                  "min", "max", "curve", "phase", "pos", "rate", "freeze", "bend", "mmode",
                                  "view",    /* 0.5 stage 2: each Dest page keeps its view (the owner, O27 (a)) */
                                  "quant", "qspan"};                                      /* 0.5.7 */
static const char *V1_DEST_KEYS[] = {"format", "cc", "nrpn_msb", "nrpn_lsb", "depth", "center"};
static void set_param(void *inst, const char *k, const char *v);
static int get_param(void *inst, const char *k, char *b, int n);
static void derive_view(eng_t *e, int n);
static void minmax_mend(eng_t *e);
static void row_to(eng_t *e, int q, int v);
static void dq_to(eng_t *e, int n, int v);
static void dq_span_to(eng_t *e, int n, int s);

static void set_state(eng_t *e, const char *s) {
    char buf[8192], key[32];
    snprintf(buf, sizeof buf, "%s", s);
    int v1 = !strncmp(buf, "v=1;", 4), v2 = !strncmp(buf, "v=2;", 4);
    if (!v1 && !v2 && strncmp(buf, "v=3;", 4)) return;  /* an unknown version: keep the current settings */
    double old_rate = -1.0;                             /* v=1 and v=2: one Rate knob over all speeds (0.1, 0.2) */
    double fph = -1.0;
    int marker = 0, old_chan[NDEST] = {0};              /* "lanes_only", and the saved own channels (0 .. 15) */
    char *save = NULL;
    e->in_state = 1;
    for (int n = 0; n < NDEST; n++)                     /* the lanes of a chunk that has none: all pads off ... */
        if (e->dest[n].lanes) { e->dest[n].lanes = 0; e->dest[n].have_last = 0; }
    for (int l = 0; l < NLANE; l++) e->lane_ch[l] = l;  /* ... and lanes A to D on channels 1 to 4 */
    for (int n = 0; n < NDEST; n++) dest_defaults(&e->dest[n]);   /* the 0.5 keys: a chunk of 0.4.3 has none of them */
    e->freeze = 0; e->scan_trig = 0; e->scan_seed = 0;   /* a chunk of 0.5.1 or older has no Scan Seed: 0 */
    row_to(e, 0, 1); row_to(e, 1, QUANT_OFF);           /* Steps and Quantize Off, and their rows (reported if changed) */
    { int sk = e->steps_keys, qk = e->quant_keys, st = e->steps, qu = e->quantize;
      stage3_defaults(e); e->steps_keys = sk; e->quant_keys = qk; e->steps = st; e->quantize = qu; }
    for (int n = 0; n < NDEST; n++) { dq_to(e, n, QUANT_OFF); dq_span_to(e, n, 0); }   /* 0.5.7, reported if changed */
    stage4_defaults(e);                                 /* 0.5.8: a chunk of 0.5.7 or older has none of the TRIG keys */
    stage5_defaults(e);                                 /* 0.5.9: nor the MASTER keys; a load forgets the last velocity */
    int g_quant = -1, g_qspan = -1, own_q = 0;          /* 0.5.7: the global pair of the chunk, and "dN_quant"/"dN_qspan" seen */
    apply_lfo(e);
    for (char *tok = strtok_r(buf + 4, ";", &save); tok; tok = strtok_r(NULL, ";", &save)) {
        char *eq = strchr(tok, '=');
        if (!eq) continue;
        *eq = 0;
        if (!strcmp(tok, "fph")) { fph = atof(eq + 1); continue; }
        if (!strcmp(tok, "lanes_only")) { marker = atoi(eq + 1) != 0; continue; }
        if (v1 ? !strcmp(tok, "chan") : tok[0] == 'd' && tok[1] >= '1' && tok[1] < '1' + NDEST && !strcmp(tok + 2, "_chan")) {
            old_chan[v1 ? 0 : tok[1] - '1'] = clampi((int)lround(atof(eq + 1)), 1, 16) - 1;   /* no parameter now */
            continue;
        }
        if ((v1 || v2) && !strcmp(tok, "rate")) { old_rate = atof(eq + 1); continue; }
        if (!strcmp(tok, "quantize")) { g_quant = (int)lround(atof(eq + 1)); continue; }   /* 0.5.7: after the loop */
        if (!strcmp(tok, "qspan")) { g_qspan = atoi(eq + 1); continue; }
        if (tok[0] == 'd' && tok[1] >= '1' && tok[1] < '1' + NDEST && (!strcmp(tok + 2, "_quant") || !strcmp(tok + 2, "_qspan")))
            own_q = 1;
        int known = 0;
        for (int i = 0; i < NOPT(STATE_KEYS) && !known; i++) known = !strcmp(tok, STATE_KEYS[i]);
        if (v1) {
            for (int i = 0; i < NOPT(V1_DEST_KEYS) && !known; i++)
                if (!strcmp(tok, V1_DEST_KEYS[i])) { snprintf(key, sizeof key, "d1_%s", tok); tok = key; known = 1; }
        } else if (!known && tok[0] == 'd' && tok[1] >= '1' && tok[1] < '1' + NDEST && tok[2] == '_') {
            for (int i = 0; i < NOPT(DEST_KEYS) && !known; i++) known = !strcmp(tok + 3, DEST_KEYS[i]);
        }
        if (known) set_param(e, tok, eq + 1);
    }
    /* 0.5.7: the retired global pair keeps its own value; a chunk without the keys of each destination (0.5.6 or older)
     * gives it to all four */
    if (g_quant >= 0) row_to(e, 1, g_quant);
    if (g_qspan >= 0) e->qspan = clampi(g_qspan, 0, 1);
    if (!own_q)
        for (int n = 0; n < NDEST; n++) {
            if (g_quant >= 0) dq_to(e, n, e->quantize);
            if (g_qspan >= 0) dq_span_to(e, n, e->qspan);
        }
    for (int n = 0; n < NDEST; n++) derive_view(e, n);   /* the view keys after the load, reported if they changed */
    minmax_mend(e);                                     /* 0.4.9: a pair with Min at or above Max loads as Min < Max */
    int lit = 0;
    for (int n = 0; n < NDEST; n++) lit |= e->dest[n].lanes != 0;
    if (!marker && !lit) {                              /* the fold: each destination on its own lane, on its old channel */
        for (int n = 0; n < NDEST && n < NLANE; n++) {
            e->lane_ch[n] = old_chan[n];
            e->dest[n].lanes = 1u << n;
            e->dest[n].have_last = 0;
        }
        log_param(e, "fold", 1);
    }
    if (old_rate >= 0.0) {          /* the same speed in a band: Tempo had 45 steps from 1/1024 D, Free the same abs scale */
        double a = clampd(old_rate, 0, RATE_MAX);
        int b;
        if (e->sync == LFO_SYNC_TEMPO) {
            int idx = (int)lround(a / RATE_MAX * 44) + 3 * (-10 - TEMPO_SLOWEST);
            b = idx >= BAND_T_LO[BAND_NORMAL] ? BAND_NORMAL : idx >= BAND_T_LO[BAND_SUPER] ? BAND_SUPER : BAND_TURBO;
            e->rate_v = (idx - BAND_T_LO[b]) * RATE_MAX / (BAND_T_N[b] - 1);
        } else {
            b = a >= BAND_F_LO[BAND_NORMAL] ? BAND_NORMAL : a >= BAND_F_LO[BAND_SUPER] ? BAND_SUPER : BAND_TURBO;
            e->rate_v = (a - BAND_F_LO[b]) * 3.0;
        }
        e->rate_band = b;
        apply_lfo(e);
    }
    e->in_state = 0;
    if (fph >= 0.0 && fph < 1.0) lfo_reset_phase(&e->lfo, fph);   /* Free mode continues where it was saved */
}

static int get_state(eng_t *e, char *b, int n) {
    int len = snprintf(b, n, "v=3;lanes_only=1;");
    char v[32], key[32];
    for (int i = 0; i < NOPT(STATE_KEYS) && len < n; i++) {
        get_param(e, STATE_KEYS[i], v, sizeof v);
        len += snprintf(b + len, n - len, "%s=%s;", STATE_KEYS[i], v);
    }
    for (int d = 0; d < NDEST; d++)
        for (int i = 0; i < NOPT(DEST_KEYS) && len < n; i++) {
            snprintf(key, sizeof key, "d%d_%s", d + 1, DEST_KEYS[i]);
            get_param(e, key, v, sizeof v);
            len += snprintf(b + len, n - len, "%s=%s;", key, v);
        }
    if (len < n) len += snprintf(b + len, n - len, "fph=%.17g", e->lfo.base_ph);
    return len < n ? len : 0;
}

/* "d<n>_<name>": the destination, or NULL. *name is the part after the prefix. */
static dest_t *dest_key(eng_t *e, const char *k, const char **name) {
    if (k[0] != 'd' || k[1] < '1' || k[1] >= '1' + NDEST || k[2] != '_') return NULL;
    *name = k + 3;
    return &e->dest[k[1] - '1'];
}

/* Option lists that the host reads back. On the Live III a Q-Link sends MPC's own count in steps of 1/128 of the range,
 * and the kit steps one option for each event, so the engine runs ahead of MPC's count. MPC's page then draws the option
 * of its own count (D2, 2026-11-20). mpc_engine_changed reports the engine's value, so the host can follow it. */
static const char *const REPORT_KEYS[] = {"table", "sync", "max_rate", "output", "d1_on", "d2_on", "d3_on", "d4_on",
                                          "scan_on",
                                          "d1_outfmt", "d2_outfmt", "d3_outfmt", "d4_outfmt",
                                          "d1_curvepic", "d2_curvepic", "d3_curvepic", "d4_curvepic",
                                          "scan_mode", "scan_cycles", "scan_range", "scan_shape", "scan_seed",
                                          "d1_min", "d1_max", "d2_min", "d2_max", "d3_min", "d3_max", "d4_min", "d4_max",
                                          "steps", "steps_keys", "quantize", "quant_keys",
                                          "rnd_kind", "rnd_amount", "rnd_variance", "rnd_steps", "rnd_seed",
                                          "scan_pane",
                                          "d1_quant", "d1_qkeys", "d1_qkeys7", "d1_qspan", "d2_quant", "d2_qkeys", "d2_qkeys7",
                                          "d2_qspan", "d3_quant", "d3_qkeys", "d3_qkeys7", "d3_qspan", "d4_quant", "d4_qkeys",
                                          "d4_qkeys7", "d4_qspan"};
/* Format is not here: it has "follow_host" (the kit patch), so the engine's option is always the one MPC's count shows
 * (the owner's choice after D2 step 8, 2026-11-21). The last 8 (0.5 stage 2) are the derived view keys: the engine sets
 * them (derive_view), never the host, so each change is reported. REPORT_OUTFMT + n is "d<n+1>_outfmt". The last 4
 * (0.4.7) are the Scan controls that take no set while Scan is off (scan_locked): each ignored set is reported, so the
 * host reads the old value back. 0.5.2 adds Scan Seed to them. 0.4.7 widened the mask from 16 to REPORT_CAP bits (a uint64_t) for them and for stage
 * 3's direct keys. The last 8 (0.4.9) are Min and Max of each destination: a set that the stop changed (minmax_stop) is
 * reported, so the host's slider shows the value the engine keeps. REPORT_MINMAX + 2n is "d<n+1>_min", + 1 its Max.
 * The last 4 (0.5 stage 3, variant C of check 9) are Steps and Quantize, each followed by its row of direct keys: the
 * engine copies one into the other (row_to), and each change is reported. REPORT_ROW + 2q is the value (q 0 Steps,
 * 1 Quantize), + 1 its row. The last 5 (0.5.1) are the Random controls that take no set while Random Mode is Off, and
 * Amount in Replace too (rnd_locked): each ignored set is reported, as for Scan. REPORT_RND + 1 is "rnd_amount".
 * 0.5.2: Scan Seed joins the Scan block (NREPORT_SCAN 4 -> 5, locked as the others), and the last key, REPORT_PANE, is
 * the derived "scan_pane" (derive_scan_pane): the engine sets it, never the host, so each change is reported.
 * 0.5.3 (device run QL, the owner 2026-12-09: "report back, as Sync and On"): "scan_on" joins the first block
 * (REPORT_SCAN_ON, reported when a set changed it, as Sync; it is outside the Scan block, so it is never locked), and the
 * blocks after it move up by one (40 of REPORT_CAP 64). In the Scan block, REPORT_SCAN + 0, 1, 3 (Mode, Cycles, Shape)
 * are reported when a taken set changed them; + 2 (Range, a number) and + 4 (Seed, a number with step keys) are not.
 * 0.5.7 (Quantize per destination): the last block, REPORT_QD + NQD x n + QD_*, holds "d<n+1>_quant", its two rows
 * "_qkeys" and "_qkeys7", and "_qspan". Quantize is reported as the global Quantize was (each change, the row copies
 * too), and Quantize Span as Sync (a taken set that changed it): the same treatment as the global pair on the Steps
 * bank, so a short Q-Link turn of Q13 or Q14 lights the right key (the 0.5.3 lesson, device run QL). 56 of 64. */
enum { REPORT_SCAN_ON = 8, REPORT_OUTFMT = REPORT_SCAN_ON + 1, REPORT_CURVEPIC = REPORT_OUTFMT + NDEST,
       REPORT_SCAN = REPORT_CURVEPIC + NDEST, NREPORT_SCAN = 5, REPORT_MINMAX = REPORT_SCAN + NREPORT_SCAN,
       REPORT_ROW = REPORT_MINMAX + 2 * NDEST, REPORT_RND = REPORT_ROW + 4, NREPORT_RND = 5,
       REPORT_PANE = REPORT_RND + NREPORT_RND, REPORT_QD = REPORT_PANE + 1 };
enum { QD_QUANT = 0, QD_KEYS, QD_KEYS7, QD_SPAN, NQD };
_Static_assert(sizeof REPORT_KEYS / sizeof REPORT_KEYS[0] == REPORT_QD + NQD * NDEST,
               "REPORT_OUTFMT, REPORT_CURVEPIC, REPORT_SCAN, REPORT_MINMAX, REPORT_ROW, REPORT_RND, REPORT_PANE, REPORT_QD");
_Static_assert(sizeof REPORT_KEYS / sizeof REPORT_KEYS[0] <= REPORT_CAP, "set_f[] and the bit mask hold REPORT_CAP");

/* 0.5 stage 2: the derived view keys of destination n from its view, format and curve (spec 1.2). Each change is marked
 * for mpc_engine_changed, so MPC switches the when= panels on them without a tap (U 95, U 181), whatever set the input:
 * a tap, a Q-Link, automation or a state chunk. No allocation, lock or I/O: it runs where set_param runs. */
static void derive_view(eng_t *e, int n) {
    dest_t *t = &e->dest[n];
    /* 0.5.7, view QUANT: dN_outfmt shows the row with SEMI (Pitch Bend) or the one without, and their hints; dN_curvepic
     * shows the hint of the span, and the SEMI hint while SEMI is stored on a Format that is not Pitch Bend */
    int pb = t->format == F_PB;
    int of = t->view == VIEW_OUT ? t->format + 1 : t->view == VIEW_QUANT ? OUTFMT_QUANT + pb : 0;
    int cp = t->view == VIEW_LEVEL ? t->curve + 1
           : t->view == VIEW_QUANT ? CP_SPAN + t->qspan + 2 * (t->quant == QUANT_SEMI && !pb) : 0;
    if (of != t->outfmt) { t->outfmt = of; e->reported |= 1ull << (REPORT_OUTFMT + n); }
    if (cp != t->curvepic) { t->curvepic = cp; e->reported |= 1ull << (REPORT_CURVEPIC + n); }
}

/* 0.5.2: the derived key of the Scan sub-page's CYCLES / SEED panel, which has two conditions (Scan, and Scan Mode
 * Random): 0 Grey-Cycles, 1 Grey-Seed (Scan off), 2 Cycles, 3 Seed (Scan on). The skin shows the CYCLES keys or the SEED
 * stepper, live or grey, on when=scan_pane:<option>. Each change is reported, as for derive_view. No allocation, lock
 * or I/O: it runs where set_param runs. */
static void derive_scan_pane(eng_t *e) {
    int p = e->scan_on * 2 + (e->scan_mode == 2);
    if (p != e->scan_pane) { e->scan_pane = p; e->reported |= 1ull << REPORT_PANE; }
}

static void set_param_now(eng_t *e, const char *k, const char *v);

/* The report waits until the host stopped setting that control for 150 ms. A report makes the kit forget the direction of
 * the turn, and MPC keeps sending its own count, which lags the engine's option. So a report in the middle of a fast turn
 * made the next event read as a turn back: 14-BIT and NRPN flipped every 10 ms (D2 step 7, 2026-11-21, trace). */
#define REPORT_QUIET ((uint64_t)(0.150 * SR))

/* 0.4.7 (the owner, S2.2 item 10): while Scan is off, the Scan controls (the ones with a grey copy on the Scan sub-page:
 * Mode, Cycles, Range, Shape) take no set from the host: a tap, a Q-Link, automation. The set is ignored and reported, so
 * the host reads the old value back after REPORT_QUIET (as for the derived keys). A state chunk still sets them
 * (in_state), and so does any set while Scan is on. No allocation, lock or I/O: it runs where set_param runs. */
static int scan_locked(const eng_t *e, int r) {
    return r >= REPORT_SCAN && r < REPORT_SCAN + NREPORT_SCAN && !e->scan_on && !e->in_state;
}

/* 0.5.1 (the owner, 2026-12-09: grey Random controls lock like the Scan controls): while Random Mode is Off, Kind, Amount,
 * Variance, Steps and Seed take no set from the host (a tap, a step key: the kit sets its target, a Q-Link, automation);
 * in Replace, Amount (grey there) takes none. The set is ignored and reported, as in scan_locked. A state chunk still
 * sets them (in_state). Mode itself is not in REPORT_KEYS: it is never locked. No allocation, lock or I/O. */
static int rnd_locked(const eng_t *e, int r) {
    if (r < REPORT_RND || r >= REPORT_RND + NREPORT_RND || e->in_state) return 0;
    return e->rnd_mode == RND_OFF || (e->rnd_mode == RND_REPLACE && r == REPORT_RND + 1);
}

/* 0.4.9 (the owner, 2026-12-08: "the min slider should never be allowed to set a value greater than or equal to the max
 * slider, and vice versa"): a set of Min at or above Max stops one step (1 %) below Max, a set of Max at or below Min
 * stops one step above Min. It never moves the other one. This holds for every host set (a touch, a Q-Link, automation,
 * the commander): all come through set_param. A state chunk loads as saved (in_state) and set_state mends a pair
 * with Min at or above Max afterwards. Min 0 .. 100 and Min < Max keep Max above 0 and Min below 100, so the stop stays
 * in range; the clamp is for safety. */
#define MINMAX_STEP 1.0
static double minmax_stop(const eng_t *e, const dest_t *t, int is_max, double v) {
    if (e->in_state) return v;
    if (!is_max && v >= t->max) return clampd(t->max - MINMAX_STEP, 0, 100);
    if (is_max && v <= t->min) return clampd(t->min + MINMAX_STEP, 0, 100);
    return v;
}

/* After a state chunk (0.4.9): a destination with Min at or above Max (no saved project has one: the plugin is unreleased)
 * loads as Min = Max - 1 if Max is above 0, else Max = Min + 1 (and Min = 99 for the one pair that leaves equal: Min 100,
 * Max 0). The mended value is reported to the host. */
static void minmax_mend(eng_t *e) {
    for (int n = 0; n < NDEST; n++) {
        dest_t *t = &e->dest[n];
        if (t->min < t->max) continue;
        if (t->max > 0) { t->min = clampd(t->max - MINMAX_STEP, 0, 100); e->reported |= 1ull << (REPORT_MINMAX + 2 * n); }
        else { t->max = clampd(t->min + MINMAX_STEP, 0, 100); e->reported |= 1ull << (REPORT_MINMAX + 2 * n + 1); }
        if (t->min >= t->max) { t->min = t->max - MINMAX_STEP; e->reported |= 1ull << (REPORT_MINMAX + 2 * n); }
        log_param(e, "minmax_mend", n + 1);
    }
}

/* 0.5 stage 3 (variant C, check 9 passed on the device, the owner's O19): a row of direct keys for Steps (1 .. 32, 1 is
 * Off) and one for Quantize (1 Off, 2 .. 16, 17 SEMI). Each row is a hidden option list, steps_keys and quant_keys:
 * option i < the row's length sets the value ROW[i], and the last, "Other", is the row's state for a value off the
 * row. Every change of Steps or Quantize, from any source (a row key, the stepper, a Q-Link, automation, a chunk), goes
 * through row_to: it sets the row's option to match, and marks each changed key for mpc_engine_changed. No allocation,
 * lock or I/O: it runs where set_param runs. */
static const int STEPS_ROW[] = {1, 2, 3, 4, 6, 8, 12, 16, 24, 32};
static const int QUANT_ROW[] = {QUANT_OFF, 2, 3, 4, 8, 12, 16, QUANT_SEMI};
static const struct { const int *row; int n, hi; const char *key, *keys, *other; } ROWS[2] = {
    {STEPS_ROW, NOPT(STEPS_ROW), 32, "steps", "steps_keys", "steps_other"},
    {QUANT_ROW, NOPT(QUANT_ROW), QUANT_SEMI, "quantize", "quant_keys", "quant_other"}};
static int *row_val(eng_t *e, int q) { return q ? &e->quantize : &e->steps; }
static int *row_opt(eng_t *e, int q) { return q ? &e->quant_keys : &e->steps_keys; }
static void row_to(eng_t *e, int q, int v) {
    v = clampi(v, 1, ROWS[q].hi);
    int *val = row_val(e, q), *opt = row_opt(e, q);
    if (v != *val) { *val = v; e->reported |= 1ull << (REPORT_ROW + 2 * q); log_param(e, ROWS[q].key, v); }
    int o = ROWS[q].n;
    for (int i = 0; i < ROWS[q].n; i++) if (ROWS[q].row[i] == v) { o = i; break; }
    if (o != *opt) { *opt = o; e->reported |= 1ull << (REPORT_ROW + 2 * q + 1); log_param(e, ROWS[q].keys, o); }
}
/* a host set of a row: an option of the row sets the value. "Other" sets nothing; when the value is on the row, the true
 * option is reported, so the host reads it back after REPORT_QUIET */
static void row_keys_set(eng_t *e, int q, int o) {
    o = clampi(o, 0, ROWS[q].n);
    if (o < ROWS[q].n) { row_to(e, q, ROWS[q].row[o]); return; }
    if (*row_opt(e, q) != ROWS[q].n) e->reported |= 1ull << (REPORT_ROW + 2 * q + 1);
    log_param(e, ROWS[q].other, *row_opt(e, q));       /* a tap on the off-row key: the option kept */
}

/* 0.5.7: Quantize per destination. The QUANT view of Dest n has two rows of direct keys, as the Steps page had for the
 * global Quantize: "dN_qkeys" (Off 2 3 4 8 12 16 SEMI, then Other) for a Pitch Bend destination and "dN_qkeys7" (Off 2 3 4
 * 8 12 16, then Other) for the others. A row's option count must equal its parameter's (the kit), so each row is its
 * own hidden option list. Every change of dN_quant, from any source, goes through dq_to: it sets both rows to match and
 * marks each changed key for mpc_engine_changed. No allocation, lock or I/O: it runs where set_param runs. */
static const int QROW7[] = {QUANT_OFF, 2, 3, 4, 8, 12, 16};
#define QD_BIT(n, k) (1ull << (REPORT_QD + NQD * (n) + (k)))
static void dq_to(eng_t *e, int n, int v) {
    dest_t *t = &e->dest[n];
    v = clampi(v, QUANT_OFF, QUANT_SEMI);
    if (v != t->quant) { t->quant = v; e->reported |= QD_BIT(n, QD_QUANT); log_param(e, REPORT_KEYS[REPORT_QD + NQD * n], v); }
    int o = NOPT(QUANT_ROW), o7 = NOPT(QROW7);
    for (int i = 0; i < NOPT(QUANT_ROW); i++) if (QUANT_ROW[i] == v) { o = i; break; }
    for (int i = 0; i < NOPT(QROW7); i++) if (QROW7[i] == v) { o7 = i; break; }
    if (o != t->qkeys) { t->qkeys = o; e->reported |= QD_BIT(n, QD_KEYS); }
    if (o7 != t->qkeys7) { t->qkeys7 = o7; e->reported |= QD_BIT(n, QD_KEYS7); }
    derive_view(e, n);                                  /* the SEMI hint of view QUANT */
}
static void dq_span_to(eng_t *e, int n, int s) {
    dest_t *t = &e->dest[n];
    s = clampi(s, 0, 1);
    if (s != t->qspan) { t->qspan = s; e->reported |= QD_BIT(n, QD_SPAN); log_param(e, REPORT_KEYS[REPORT_QD + NQD * n + QD_SPAN], s); }
    derive_view(e, n);                                  /* the span's hint of view QUANT */
}
/* A host set (a tap, a step key, a Q-Link, automation, the commander) of key k (QD_*) of destination n. A set that the
 * engine keeps as another value is reported, so the host reads back the kept one after REPORT_QUIET:
 *   - SEMI (from Quantize or the row with SEMI) on a destination whose Format is not Pitch Bend stops at 16: its key is
 *     hidden there and the stepper's hint says "2 to 16", so a Q-Link turn or the + key past 16 does not turn the
 *     quantizing off. A state chunk (in_state) and a set of the retired global Quantize store SEMI as before.
 *   - "Other", the off-row key of a row, sets nothing (as row_keys_set).
 * Quantize Span is reported when the set changed it (as Sync): the kit's settle() moves it one option ahead of MPC's
 * count on the first Q-Link event. */
static void dq_set(eng_t *e, int n, int k, const char *v) {
    dest_t *t = &e->dest[n];
    if (k == QD_SPAN) { dq_span_to(e, n, atoi(v)); return; }
    int want, *opt = k == QD_KEYS ? &t->qkeys : &t->qkeys7, nrow = k == QD_KEYS ? NOPT(QUANT_ROW) : NOPT(QROW7);
    if (k == QD_QUANT) want = clampi((int)lround(atof(v)), QUANT_OFF, QUANT_SEMI);
    else {
        int o = clampi(atoi(v), 0, nrow);
        if (o == nrow) {                                /* Other: the option kept, reported if the value is on the row */
            if (*opt != nrow) e->reported |= QD_BIT(n, k);
            log_param(e, REPORT_KEYS[REPORT_QD + NQD * n + k], *opt);
            return;
        }
        want = k == QD_KEYS ? QUANT_ROW[o] : QROW7[o];
    }
    int keep = want == QUANT_SEMI && t->format != F_PB && !e->in_state ? 16 : want;
    dq_to(e, n, keep);
    if (keep != want) e->reported |= QD_BIT(n, k);
}
/* a host set of the retired global Quantize (old automation, the commander): every destination takes it (lead decision
 * of 2026-12-09), SEMI too */
static void dq_all(eng_t *e, int v) { for (int n = 0; n < NDEST; n++) dq_to(e, n, v); }

static void set_param(void *inst, const char *k, const char *v) {
    eng_t *e = inst;
    int r = -1;
    for (int i = 0; i < NOPT(REPORT_KEYS) && r < 0; i++) if (!strcmp(k, REPORT_KEYS[i])) r = i;
    if (r >= 0 && (scan_locked(e, r) || rnd_locked(e, r))) { e->reported |= 1ull << r; e->set_f[r] = e->lfo.frames; return; }
    if (r >= REPORT_QD) {              /* 0.5.7: Quantize, its rows or Quantize Span of a destination */
        dq_set(e, (r - REPORT_QD) / NQD, (r - REPORT_QD) % NQD, v);
        e->set_f[r] = e->lfo.frames;
        return;
    }
    if (r >= REPORT_RND) r = -1;       /* a Random control that takes the set: no report, as before 0.5.1; scan_pane:
                                        * read-only (set_param_now ignores it) */
    if (r >= REPORT_ROW) {             /* Steps, Quantize, or a key of their rows */
        int q = (r - REPORT_ROW) / 2;
        if ((r - REPORT_ROW) & 1) row_keys_set(e, q, atoi(v));
        else row_to(e, q, (int)lround(atof(v)));
        /* 0.5.7: the retired global Quantize (or a key of its hidden row other than Other) writes all four destinations */
        if (q == 1 && (!((r - REPORT_ROW) & 1) || clampi(atoi(v), 0, ROWS[1].n) < ROWS[1].n)) dq_all(e, e->quantize);
        e->set_f[r] = e->lfo.frames;
        return;
    }
    if (r >= REPORT_MINMAX) {          /* Min or Max: reported when the stop kept another value than the host set */
        const dest_t *t = &e->dest[(r - REPORT_MINMAX) / 2];
        int is_max = (r - REPORT_MINMAX) & 1;
        set_param_now(e, k, v);
        if ((is_max ? t->max : t->min) != clampd(atof(v), 0, 100)) e->reported |= 1ull << r;
        e->set_f[r] = e->lfo.frames;
        return;
    }
    /* 0.5.3: a Scan Mode, Cycles or Shape set that is taken (Scan on) goes on to the report below, as Sync: the kit's
     * settle() moves the engine one option on the first Q-Link event, ahead of MPC's own count, and MPC lit the key of
     * its count until a report told it the engine's option (device run QL: wrong-lit 6 of 6 per list on 0.5.2). Range
     * and Seed take the set with no report, as before. */
    if (r == REPORT_SCAN + 2 || r == REPORT_SCAN + 4) r = -1;
    char before[32] = "", after[32] = "";
    if (r >= 0) get_param(e, k, before, sizeof before);
    set_param_now(e, k, v);
    if (r >= 0) {
        get_param(e, k, after, sizeof after);
        if (strcmp(before, after)) e->reported |= 1ull << r;
        e->set_f[r] = e->lfo.frames;
    }
}

__attribute__((visibility("hidden"))) int mpc_engine_changed(void *inst, char *key, int len) {
    eng_t *e = inst;
    for (int i = 0; i < NOPT(REPORT_KEYS); i++)
        if ((e->reported & (1ull << i)) && e->lfo.frames - e->set_f[i] >= REPORT_QUIET) {
            e->reported &= ~(1ull << i);
            snprintf(key, len, "%s", REPORT_KEYS[i]);
            return (int)strlen(key);
        }
    return 0;
}

/* "lane_a" .. "lane_d" followed by rest: the lane 0 .. NLANE-1, or -1 */
static int lane_key(const char *k, const char *rest) {
    return !strncmp(k, "lane_", 5) && k[5] >= 'a' && k[5] < 'a' + NLANE && !strcmp(k + 6, rest) ? k[5] - 'a' : -1;
}

static void set_param_now(eng_t *e, const char *k, const char *v) {
    int i = atoi(v);
    double d = atof(v);
    int fresh = 0;                                      /* the next value goes out at once */
    const char *dk;
    dest_t *t = dest_key(e, k, &dk);
    if (t) {
        /* MPC repeats the same value many times in a Q-Link sweep. Only a real change sends again. */
        int was[7] = {t->on, t->format, t->cc, t->nmsb, t->nlsb, t->lsb, (int)t->lanes};
        int l = lane_key(dk, "");
        if (l >= 0) t->lanes = clampi(i, 0, 1) ? t->lanes | 1u << l : t->lanes & ~(1u << l);   /* a Route pad */
        else if (!strcmp(dk, "on")) t->on = clampi(i, 0, 1);
        else if (!strcmp(dk, "format")) t->format = clampi(i, 0, F_COUNT - 1);
        else if (!strcmp(dk, "cc")) t->cc = clampi((int)lround(d), 0, 119);
        else if (!strcmp(dk, "nrpn_msb")) t->nmsb = clampi((int)lround(d), 0, 127);
        else if (!strcmp(dk, "nrpn_lsb")) t->nlsb = clampi((int)lround(d), 0, 127);
        else if (!strcmp(dk, "cc_lsb")) t->lsb = clampi((int)lround(d), 0, 128);
        else if (!strcmp(dk, "depth")) { t->depth = clampd(d, -100, 100); log_param(e, k, (int)lround(d)); return; }
        else if (!strcmp(dk, "center")) { t->center = clampd(d, 0, 100); log_param(e, k, (int)lround(d)); return; }
        else if (!strcmp(dk, "go")) { log_param(e, k, (int)lround(d)); return; }   /* a row key: the skin shows Dest n */
        else if (!strcmp(dk, "view")) {                 /* 0.5 stage 2: a header key LEVEL, WAVE, OUT (0.5.7: QUANT) */
            t->view = clampi(i, 0, VIEW_COUNT - 1);
            derive_view(e, (int)(t - e->dest));
            log_param(e, k, t->view);
            return;
        }
        else if (!strcmp(dk, "min") || !strcmp(dk, "max") || !strcmp(dk, "curve") || !strcmp(dk, "phase")
                 || !strcmp(dk, "pos") || !strcmp(dk, "rate") || !strcmp(dk, "freeze") || !strcmp(dk, "bend")
                 || !strcmp(dk, "mmode")) {        /* 0.5: the value chain reads them at the next block */
            if (!strcmp(dk, "min")) d = t->min = minmax_stop(e, t, 0, clampd(d, 0, 100));     /* the log shows the kept value */
            else if (!strcmp(dk, "max")) d = t->max = minmax_stop(e, t, 1, clampd(d, 0, 100));
            else if (!strcmp(dk, "curve")) t->curve = clampi(i, 0, NOPT(CURVES) - 1);
            else if (!strcmp(dk, "phase")) t->phase_deg = clampd(d, 0, 360);
            else if (!strcmp(dk, "pos")) t->pos = clampd(d, -100, 100);
            else if (!strcmp(dk, "rate")) t->rate = clampi(i, 0, NOPT(RATIO_P) - 1);
            else if (!strcmp(dk, "freeze")) t->freeze = clampi(i, 0, 1);
            else if (!strcmp(dk, "bend")) t->bend = clampi((int)lround(d), 1, 24);
            else t->mmode = clampi(i, 0, 1);
            derive_view(e, (int)(t - e->dest));        /* Curve: the curve picture */
            log_param(e, k, (int)lround(d));
            return;
        }
        else return;                                    /* the read-only keys: texts, columns, "mod" */
        int now[7] = {t->on, t->format, t->cc, t->nmsb, t->nlsb, t->lsb, (int)t->lanes};
        if (memcmp(was, now, sizeof was)) t->have_last = 0;
        derive_view(e, (int)(t - e->dest));            /* Format: the number fields of view OUT */
        log_param(e, k, (int)lround(d));
        return;
    }
    int l = lane_key(k, "_chan");
    if (l >= 0) {                                       /* a lane's channel: its destinations send at once on the new one */
        int c = clampi((int)lround(d), 1, 16) - 1;
        if (c != e->lane_ch[l]) {
            e->lane_ch[l] = c;
            for (int n = 0; n < NDEST; n++) if (e->dest[n].lanes >> l & 1u) e->dest[n].have_last = 0;
        }
        log_param(e, k, c + 1);
        return;
    }
    if (!strcmp(k, "route_go") || !strcmp(k, "lfo_go") || !strcmp(k, "trig_go")) { log_param(e, k, (int)lround(d)); return; }   /* page keys */
    if (!strcmp(k, "table")) { e->table = clampi(i, 0, lfo_table_count() - 1); }
    else if (!strcmp(k, "morph")) { e->morph = clampd(d, 0, 100); }
    else if (!strcmp(k, "scan")) {             /* 0.3's one list (Off, Smooth, Step): old projects and state chunks */
        int sc = clampi(i, 0, LFO_SCAN_STEP);
        e->scan_on = sc != LFO_SCAN_OFF;
        if (sc != LFO_SCAN_OFF) e->scan_mode = sc == LFO_SCAN_STEP;
    }
    else if (!strcmp(k, "scan_on")) { e->scan_on = clampi(i, 0, 1); }
    else if (!strcmp(k, "scan_mode")) { e->scan_mode = clampi(i, 0, 2); }   /* Smooth, Step, Random (stage 3) */
    else if (!strcmp(k, "scan_cycles")) { e->scan_ci = clampi(i, 0, NOPT(SCAN_CYCLES) - 1); }
    else if (!strcmp(k, "scan_range")) { e->scan_range = clampd(d, 0, 100); }
    else if (!strcmp(k, "scan_shape")) { e->scan_shape = clampi(i, 0, LFO_SCAN_SHAPE_COUNT - 1); }
    else if (!strcmp(k, "rate")) { e->rate_v = clampd(d, 0, RATE_MAX); }
    else if (!strcmp(k, "rate_band")) { e->rate_band = clampi(i, 0, BAND_COUNT - 1); }   /* the knob keeps its place */
    else if (!strcmp(k, "sync")) { e->sync = clampi(i, 0, LFO_SYNC_COUNT - 1); }
    else if (!strcmp(k, "phase")) { e->phase_deg = clampd(d, 0, 360); }
    else if (!strcmp(k, "max_rate")) { e->rate_i = clampi(i, 0, NOPT(RATE_HZ) - 1); }
    else if (!strcmp(k, "output")) { e->output = clampi(i, 0, 1); fresh = 1; }
    else if (!strcmp(k, "log")) { e->log = clampi(i, 0, 1); atomic_store(&e->a_log, e->log); }
    else if (!strcmp(k, "trace")) {
        int t = clampi(i, 0, TR_COUNT - 1);
        if (t != e->trace && !e->in_state && now_s() - e->created_s >= PREF_AFTER_S) atomic_store(&e->pref_dirty, t + 1);
        e->trace = t; e->trace_idle = 0;
        page_tap(e);
        log_param(e, k, t);
        return;
    }
    else if (!strcmp(k, "trace_stat")) {     /* from the reporter: "<sent> <wanted> <sum_us> <max_us> <late>" */
        int sent = 0, wanted = 0;
        if (sscanf(v, "%d %d", &sent, &wanted) == 2 && e->trace != TR_LIVE && wanted == 0 && !e->ov[OV_RST]) e->trace_idle = 1;
        return;
    }
    else if (!strcmp(k, "reset")) {
        /* A tap sends 1. A Q-Link turn sends small values (0.0078 a tick, from wherever the knob stands), which never
         * reached a whole number: the Q-Link did nothing (the owner, 2026-11-23). Now any value above 0 is a press, and
         * a run of events closer than RESET_QUIET_S apart (one turn) fires once, at its start. */
        double now = now_s();
        page_tap(e);
        int fire = d > 0.0 && now - e->reset_evt_s > RESET_QUIET_S;
        if (d > 0.0) e->reset_evt_s = now;
        { rec_t ev = {.kind = R_RESET_EV, .out = d, .value = fire}; push(e, &ev); }   /* every raw event, for the Q-Link probe */
        if (fire) { e->trig_src = TS_PARAM + 1; flash(e); }   /* the trigger acts at the start of the next block */
        return;
    }
    else if (!strcmp(k, "retrig")) {                   /* Trigger Mode: a new mode starts from its rest (no shot, no latch) */
        int m = clampi(i, 0, TM_COUNT - 1);
        if (m != e->retrig) { e->retrig = m; e->armed = 0; }
        log_param(e, k, e->retrig);
        return;
    }
    else if (!strcmp(k, "freeze")) { e->freeze = clampi(i, 0, 1); log_param(e, k, e->freeze); return; }
    else if (!strcmp(k, "quantize")) { row_to(e, 1, (int)lround(d)); dq_all(e, e->quantize); return; }   /* retired */
    else if (!strcmp(k, "steps")) { row_to(e, 0, (int)lround(d)); return; }
    else if (!strcmp(k, "reverse")) { e->reverse = clampi(i, 0, 1); }                       /* 0.5 stage 3 */
    else if (!strcmp(k, "skew")) { e->skew = clampd(d, 0, 100); e->skew_on = e->skew != 50.0; }
    else if (!strcmp(k, "smooth")) { e->smooth = clampd(d, 0, 100); }
    else if (!strcmp(k, "rnd_mode")) { e->rnd_mode = clampi(i, RND_OFF, RND_REPLACE); }
    else if (!strcmp(k, "rnd_kind")) { e->rnd_kind = clampi(i, 0, 1); }
    else if (!strcmp(k, "rnd_amount")) { e->rnd_amount = clampd(d, 0, 100); }
    else if (!strcmp(k, "rnd_variance")) { e->rnd_variance = clampd(d, 0, 100); }
    else if (!strcmp(k, "rnd_steps")) { e->rnd_steps = clampi((int)lround(d), 1, 16); }
    else if (!strcmp(k, "rnd_seed")) { e->rnd_seed = clampi((int)lround(d), 0, 99); }   /* the random line only (0.5.2) */
    else if (!strcmp(k, "scan_seed")) { e->scan_seed = clampi((int)lround(d), 0, 99); }   /* Scan RANDOM (0.5.2) */
    else if (!strcmp(k, "qspan")) {                    /* retired (0.5.7): a host set writes all four destinations */
        e->qspan = clampi(i, 0, 1);
        for (int n = 0; n < NDEST; n++) dq_span_to(e, n, e->qspan);
    }
    else if (!strcmp(k, "scan_trig")) { e->scan_trig = clampi(i, 0, 1); }
    else if (!strcmp(k, "repeats")) { e->repeats = clampi((int)lround(d), 1, 16); }          /* 0.5.8, the TRIG tab */
    else if (!strcmp(k, "trig_notes")) { e->trig_notes = clampi(i, TN_EACH, TN_ONE); }
    else if (!strcmp(k, "trig_note")) { e->trig_note = clampi((int)lround(d), 0, 127); }
    else if (!strcmp(k, "reset_quant")) { e->reset_quant = clampi(i, 0, NOPT(RQ_STEP) - 1); }
    else if (!strcmp(k, "delay")) { e->delay_v = clampd(d, 0, DELAY_MAX); }
    else if (!strcmp(k, "fade")) { e->fade_v = clampd(d, -DELAY_MAX, DELAY_MAX); }
    else if (!strcmp(k, "cycle_reset")) { e->cycle_reset = clampi(i, CR_OFF, CR_BARS); }
    else if (!strcmp(k, "reset_bars")) { e->reset_bars = clampi(i, 0, NOPT(RESET_BARS) - 1); }
    else if (!strcmp(k, "delay_mode")) { e->delay_mode = clampi(i, DM_WAIT, DM_RUN); }
    else if (!strcmp(k, "level")) { e->level = clampd(d, 0, 100); }                          /* 0.5.9, the MASTER tab */
    else if (!strcmp(k, "vel_level")) { e->vel_level = clampd(d, 0, 100); }
    else if (!strcmp(k, "spread")) { e->spread = clampi((int)lround(d), 0, 90); }
    else if (!strcmp(k, "state")) { set_state(e, v); return; }
    else return;
    if (fresh) for (int n = 0; n < NDEST; n++) e->dest[n].have_last = 0;
    derive_scan_pane(e);                                /* 0.5.2: Scan, Scan Mode or the retired "scan" moved it */
    apply_lfo(e);
    log_param(e, k, (int)lround(d));
}

static int fmt_dur(char *b, int n, double s) {
    if (s < 60.0) return snprintf(b, n, "%.1fs", s);
    long t = (long)s;
    if (s < 3600.0) return snprintf(b, n, "%ldm%02lds", t / 60, t % 60);
    if (s < 86400.0) return snprintf(b, n, "%ldh%02ldm", t / 3600, t % 3600 / 60);
    return snprintf(b, n, "%ldd%02ldh", t / 86400, t % 86400 / 3600);
}

/* A duration in words for the wide Rate tile (the owner, 2026-11-23): "5.0 seconds", "6 minutes 40 seconds",
 * "27 hours 46 minutes", "3 years 62 days 9 hours". A year is 365 days. Parts that are 0 drop out, except the first. */
static int fmt_dur_words(char *b, int n, double s) {
    if (s < 60.0) return snprintf(b, n, "%.1f seconds", s);
    static const struct { long sec; const char *one, *many; } U[] = {
        {365L * 86400, "year", "years"}, {86400, "day", "days"}, {3600, "hour", "hours"}, {60, "minute", "minutes"},
        {1, "second", "seconds"}};
    long t = (long)llround(s);
    int first = 0;
    while (U[first].sec > t) first++;
    int last = first + (first == 0 ? 2 : 1);      /* years: down to hours; otherwise two units */
    int len = 0;
    for (int u = first; u <= last && u < 5 && len < n; u++) {
        long v = t / U[u].sec;
        t -= v * U[u].sec;
        if (v == 0 && u != first) continue;
        len += snprintf(b + len, n - len, "%s%ld %s", len ? " " : "", v, v == 1 ? U[u].one : U[u].many);
    }
    return len;
}

/* the Rate knob's text, in words (the tile is wide since 0.4): Tempo "1/4 dotted", "beat", "16x triplet"; Free the
 * rate in hertz with 3 digits down to 0.1 Hz ("0.199 hertz", the owner's pick), below that with a metric prefix (milli,
 * micro, nano: 1e-8 Hz is "10.0 nanohertz"), and under 1 Hz the cycle length too, for example "2.78 millihertz = 6
 * minutes" */
/* 0.5.8: the text of Delay or of Fade (v, the parameter): off, or the prefix and the time in the unit of the sync,
 * TEMPO "1/4 beat", "1 beat", "2 beats", FREE "0.65 s" (the spec's E1; the Off band, then 0 to 10 s: delay_amount) */
static int delay_text(const eng_t *e, double v, const char *off, const char *pre, char *b, int n) {
    double a = delay_amount(e, v);
    if (a <= 0.0) return snprintf(b, n, "%s", off);
    if (e->sync == LFO_SYNC_FREE) return snprintf(b, n, "%s%.2f s", pre, a);
    if (a < 1.0) return snprintf(b, n, "%s1/%d beat", pre, (int)lround(1.0 / a));
    return snprintf(b, n, "%s%g %s", pre, a, a == 1.0 ? "beat" : "beats");
}

static int rate_text(const eng_t *e, char *b, int n) {
    if (e->sync == LFO_SYNC_TEMPO) {
        char t[32];
        int k = tempo_label(tempo_index(e->rate_band, e->rate_v), t, sizeof t);
        if (k > 2 && t[k - 2] == ' ' && (t[k - 1] == 'D' || t[k - 1] == 'T'))
            return snprintf(b, n, "%.*s %s", k - 2, t, t[k - 1] == 'D' ? "dotted" : "triplet");
        return snprintf(b, n, "%s", t);
    }
    double hz = free_hz(free_abs(e->rate_band, e->rate_v));
    static const struct { double f; const char *name; } P[] = {
        {1.0, "hertz"}, {1e-3, "millihertz"}, {1e-6, "microhertz"}, {1e-9, "nanohertz"}};
    int p = 0;
    while (p < 3 && hz < P[p].f * (p == 0 ? 0.09995 : 0.9995)) p++;
    double v = hz / P[p].f;
    int dec = v >= 99.95 ? 0 : v >= 9.995 ? 1 : v >= 0.9995 ? 2 : 3;
    int len = snprintf(b, n, "%.*f %s", dec, v, P[p].name);
    if (hz < 1.0 && len < n) {
        char c[48];
        fmt_dur_words(c, sizeof c, 1.0 / hz);
        len += snprintf(b + len, n - len, " = %s", c);
    }
    return len;
}

/* A column value 0 .. 1 as a frame of the strip: 1 .. TFRAMES-1, so the bottom of the range still shows a bar
 * (frame 0 is the empty column). The byte is the frame's own position, so every report moves the bar. */
static int col_frame(double v) { return 1 + (int)lround(clampd(v, 0, 1) * (TFRAMES - 2)); }
static uint8_t frame_byte(int f, int frames) { return (uint8_t)lround(f * 255.0 / (frames - 1)); }
static uint8_t col_byte(double v) { return frame_byte(col_frame(v), TFRAMES); }

/* A text into n right-aligned cells; a character outside GLYPHS shows as "?", a text longer than n loses its end */
static void put_cells(uint8_t *o, int n, const char *s) {
    int len = (int)strlen(s);
    if (len > n) len = n;
    for (int i = 0; i < n; i++) {
        int g = 0;
        if (i >= n - len) {
            const char *p = strchr(GLYPHS, s[i - (n - len)]);
            g = p ? (int)(p - GLYPHS) : (int)(strchr(GLYPHS, '?') - GLYPHS);
        }
        o[i] = frame_byte(g, NGLYPH);
    }
}

/* The readout texts, from the engine's state now: a destination's VALUE ("dN_value") and CYCLE ("cycle"). The skin
 * clips a readout at about 19 characters. VALUE: "off" (the destination or MIDI Out is off), "no lane" (no pad on, so
 * it sends nothing: the owner's decision of 2026-12-06), else the format and the value. */
static int value_text(const eng_t *e, const dest_t *t, char *b, int n) {
    if (!e->output || !t->on) return snprintf(b, n, "off");
    if (!t->lanes) return snprintf(b, n, "no lane");
    int f = eff_format(t);
    return snprintf(b, n, "%s%s %d", FMT_SHORT[f], f != t->format ? "!" : "", t->cur_v);
}
static int cycle_text(const eng_t *e, char *b, int n) {
    if (e->sync == LFO_SYNC_TEMPO && e->ppq < 0.0) return snprintf(b, n, "no song pos");
    double ps = lfo_period_seconds(&e->lfo, e->bpm > 0 ? e->bpm : e->lfo.last_bpm);
    if (ps <= 0.0) return snprintf(b, n, "needs tempo");
    char a[32], c[32];
    fmt_dur(a, sizeof a, e->lfo.base_ph * ps);
    fmt_dur(c, sizeof c, ps);
    return snprintf(b, n, "%s / %s", a, c);
}

/* The readout texts as cells. The texts themselves stay in held_value and held_cycle: a read of "dN_value" or "cycle"
 * gets them while the page is hidden (get_param), so a hidden text is the one that its cells show. */
static void text_cells(eng_t *e, uint8_t *o) {
    for (int d = 0; d < NDEST; d++) {
        value_text(e, &e->dest[d], e->held_value[d], sizeof e->held_value[d]);
        put_cells(o + d * NCELL_V, NCELL_V, e->held_value[d]);
    }
    cycle_text(e, e->held_cycle, sizeof e->held_cycle);
    put_cells(o + NDEST * NCELL_V, NCELL_C, e->held_cycle);
}

/* One tick of the output windows. Live: each destination's period from the current settings, read at the middle of
 * each column, with the empty column at the playhead; the LFO page's line, its playhead and the value meter. Pause:
 * unchanged. Off: all empty. The Reset flash and the text cells follow the engine in all three. */
/* The MASTER page's meters (0.5.9): "dN_mod" on the MT_FRAMES frames of the meter strip, as a byte that MPC shows as that
 * frame (frame = round(byte / 255 x (MT_FRAMES - 1))). So a report always moves a frame: no redraw for a change that
 * the meter cannot show (the redrawn area drives MPC's cost, device test of 0.4.9). */
static void meters(const eng_t *e, uint8_t *o) {
    for (int d = 0; d < NDEST; d++) {
        long f = lround(clampd(e->dest[d].cur_out, 0.0, 1.0) * (MT_FRAMES - 1));
        o[d] = (uint8_t)lround(f * 255.0 / (MT_FRAMES - 1));
    }
}

static void trace_compute(eng_t *e) {
    e->ov[OV_RST] = now_s() < e->flash_until ? 255 : 0;
    text_cells(e, e->tx);
    meters(e, e->mt);           /* 0.5.9: the meters follow "dN_mod" in every Trace mode, while the page shows */
    if (e->trace == TR_PAUSE) return;
    if (e->trace == TR_OFF) { memset(e->tcol, 0, sizeof e->tcol); memset(e->ov, 0, OV_RST); return; }
    /* Position, Table and Phase: a change shows at once after a rest, and then at most every SHAPE_REDRAW-th tick (TRACE_HZ /
     * SHAPE_REDRAW times a second), because each new shape can move all 320 columns. A scan, an MPC modulation source or
     * a fast Q-Link turn moves them all the time. The playhead still moves on every tick. */
    double want_pos = e->morph / 100.0, want_off = e->lfo.phase_offset;
    if (e->scan != LFO_SCAN_OFF && e->scan_range > 0.0 && e->lfo.have_out) want_pos = e->lfo.pos;
    int64_t want_cyc = e->rnd_mode != RND_OFF ? e->lfo.whole : 0;   /* stage 3: the random line of the cycle that plays */
    if (e->shape_age < SHAPE_REDRAW) e->shape_age++;
    if ((want_pos != e->shown_pos || e->table != e->shown_table || want_off != e->shown_off || want_cyc != e->shown_cyc)
        && e->shape_age >= SHAPE_REDRAW) {
        e->shown_pos = want_pos; e->shown_table = e->table; e->shown_off = want_off; e->shown_cyc = want_cyc; e->shape_age = 0;
    }
    const lfo_table_t *tb = lfo_table(e->shown_table);
    double lvl = e->level / 100.0;   /* 0.5.9: the Dest windows show Level (not the velocity, which moves with each note) */
    double ps = lfo_period_seconds(&e->lfo, e->bpm > 0 ? e->bpm : e->lfo.last_bpm);
    /* Phase moves the drawn wave, not the playhead (the owner, 2026-11-23): column c shows the table at c / TCOL + the
     * offset, and the playhead stands at the time in the cycle (base_ph, before the offset). So the column under the
     * playhead still shows the value that goes out now. */
    int head = ps > 0.0 && 1.0 / ps <= PLAYHEAD_MAX_HZ && e->lfo.have_out ? (int)(e->lfo.base_ph * TCOL) % TCOL : -1;
    /* Each destination window draws its own value chain over one LFO cycle (0.5): its Rate ratio shows as that many of
     * its own cycles (x2: two), at the LFO's current whole cycle, so x1/2 shows the half that plays now. The period, not
     * a shot, a latch or a hold. */
    for (int c = 0; c < TCOL; c++) {
        double x = (c + 0.5) / TCOL + e->shown_off;
        /* stage 3: the LFO window draws the shaped wave (Steps, Reverse, Skew, Random), as the destinations read it */
        double w = tb ? shape_wave(e, tb, x >= 1.0 ? x - 1.0 : x, e->shown_cyc + (x >= 1.0), e->shown_pos, NULL) : 0.0;
        for (int d = 0; d < NDEST; d++)
            e->tcol[d][c] = c == head ? 0 : col_byte(dest_chain(e, &e->dest[d], tb, e->lfo.whole, (c + 0.5) / TCOL,
                                                                e->shown_off, e->shown_pos, 0, lvl, NULL, NULL, NULL));
        uint8_t f = col_byte(0.5 + 0.5 * w);              /* the LFO page: the shape (no Depth), and the playhead over it */
        e->tcol[NDEST][c] = f;
        e->ov[OV_LP + c] = c == head ? f : 0;
    }
    /* the value meter: the wave now, on the line's scale; empty when the playhead stops (too fast for the screen) */
    double wn = e->lfo.table ? shape_wave(e, e->lfo.table, e->lfo.phase, (int64_t)floor(e->lfo.cyc), e->lfo.pos, NULL) : 0.0;
    e->ov[OV_POS] = head >= 0 ? col_byte(0.5 + 0.5 * clampd(wn, -1.0, 1.0)) : 0;
}

/* ---- the page rule: is the plugin's page on the screen? ----
 *
 * What the device shows (device test, 2026-12-01): MPC's main thread reads the name and the value text of a parameter
 * only after the plugin reported a change of it, and only if the view on the screen shows that parameter. It reads
 * about 50 a second there. In the second in which the page opens (or its layout changes) it reads the names of all
 * 599 parameters. With the plugin page not shown it reads nothing. Another thread of MPC reads all values and texts
 * all the time: the wrapper does not pass those on.
 *
 * Run TR (device, 2026-12-09) on 0.5.4: with Trace Off or Pause, only text cells change. The cycle text
 * shows only on SETUP and the value texts only on the Dest pages, so the LFO tab hid while it showed, and so did a Dest
 * page whose own value text changed less often than about every 1.5 s. Only a name burst woke the page: a tab switch
 * and a tap on TRACE LIVE did not. Run TR2 (2026-12-09, device) on 0.5.5: a switch of tab makes MPC's main thread read
 * the names of the new view's parameters, 111 for the Dest 1 page, fewer than PAGE_WAKE_NAMES ("shown names=111
 * wake=read"); a tap on LIVE woke at once (wake=write); a closed page (MAIN mode) got no read in 16 s.
 *
 * Nothing is reported while the page is closed (the owner's rule, 2026-12-09): MIDI Learn is the main way to use swlt,
 * and MPC's LEARN adds each parameter that changes as one more target. 0.5.5 had a probe (one normal tick each second
 * while hidden), which reported the screen while closed. 0.5.6 takes it out and keeps the read wake and the write
 * wake.
 *
 * The rule, one state for each instance, shown at the start:
 *   shown to hidden: the picture changed for PAGE_HIDE_S and MPC's main thread read nothing in that time. Any read of
 *                    a name or a text starts the time again. Only a tick that changes the picture adds to the time,
 *                    because MPC reads only after a reported change: a picture that stands still (a stopped LFO) says
 *                    nothing about the page, and the state stays.
 *   hidden:          the picture and the texts stand still, the tick computes nothing and reports nothing.
 *   hidden to shown, the first of:
 *                    names: MPC's main thread read at least PAGE_WAKE_NAMES names within PAGE_WAKE_WINDOW_S (the page
 *                    opens or its layout changes);
 *                    write: the host set Trace or Reset (a tap on TRACE or RESET: they are only on the plugin page);
 *                    read:  MPC's main thread read any name or text since the hide (run TR2: a switch of tab reads
 *                    the new view's names). A read for another reason (another plugin that asks through the main
 *                    thread) wakes the page too; it hides again after PAGE_HIDE_S of changes.
 *                    The wake tick draws the current picture, also in Pause and Off.
 *
 * The known gap: a page that shows only parts that change slower than about every PAGE_HIDE_S, while a part that it
 * does not show changes on every tick, hides, and its picture stands still until the next read (a tap, a switch of
 * tab) or a set of Trace or Reset. The case seen on the device (run TR, T9): a Dest page in Trace Off or Pause whose
 * own value text changes less often than about every 1.5 s (the cycle text changes on every tick, and only SETUP shows
 * it). The LFO tab in Off or Pause hides too, but it shows nothing that changes there, so its picture is right.
 *
 * mpc_engine_host_read runs on MPC's main thread without the wrapper lock: two atomic adds. A set of Trace or Reset
 * sets an atomic flag (page_tap). Everything else is in the display tick (get_param "trace_tick": the wrapper's trace
 * thread, 20 to 30 times a second, under the wrapper lock), which reads the two counters and takes the flag. The audio
 * thread takes no part. Time is CLOCK_MONOTONIC at the tick.
 *
 * Not known: a dialog over the page, the Q-Link overlay, and a change of track while a plugin page stays open. */
__attribute__((visibility("hidden"))) void mpc_engine_host_read(void *inst, int opcode, int index) {
    eng_t *e = inst;
    (void)index;
    if (opcode == 8) atomic_fetch_add_explicit(&e->pg_names, 1, memory_order_relaxed);   /* effGetParamName */
    atomic_fetch_add_explicit(&e->pg_reads, 1, memory_order_relaxed);
}

/* a state change, for the log (push: only with Log On; the worker thread writes the line). wake: WAKE_* for shown.
 * Hidden: the reads up to now are the base of the read wake. */
static void page_set(eng_t *e, int shown, unsigned names, int wake) {
    atomic_store(&e->pg_shown, shown);
    rec_t r = {.kind = R_PAGE, .value = shown, .frames = names, .out = e->pg_changed_s, .fmt = (uint8_t)wake};
    push(e, &r);
    e->pg_changed_s = 0; e->pg_change_t = 0;
    if (!shown) e->pg_seen = atomic_load_explicit(&e->pg_reads, memory_order_relaxed);
}

/* The start of a display tick: takes the reads since the last tick. Returns 1 if the page shows. */
static int page_tick(eng_t *e, double now) {
    unsigned reads = atomic_load_explicit(&e->pg_reads, memory_order_relaxed);
    unsigned names = atomic_load_explicit(&e->pg_names, memory_order_relaxed);
    /* The names of the last PAGE_WAKE_WINDOW_S: the count now against the count at the newest tick that is at least
     * that old. An empty slot has time 0 and count 0, the values at create. If every slot is newer (ticks faster than
     * PAGE_HIST in the window), the oldest slot stands in, which counts less, never more. */
    unsigned base = e->pg_hist[e->pg_hist_n & (PAGE_HIST - 1)].names;
    for (unsigned k = 1; k <= PAGE_HIST; k++) {
        unsigned i = (e->pg_hist_n - k) & (PAGE_HIST - 1);
        if (e->pg_hist[i].t <= now - PAGE_WAKE_WINDOW_S) { base = e->pg_hist[i].names; break; }
    }
    e->pg_hist[e->pg_hist_n & (PAGE_HIST - 1)].t = now;
    e->pg_hist[e->pg_hist_n++ & (PAGE_HIST - 1)].names = names;
    int tap = atomic_exchange_explicit(&e->pg_tap, 0, memory_order_relaxed);   /* taken also while shown */
    if (!atomic_load_explicit(&e->pg_shown, memory_order_relaxed)) {
#ifndef SWLT_NO_READ_WAKE
        int read = reads != e->pg_seen;
#else
        int read = 0;
#endif
        int wake = names - base >= PAGE_WAKE_NAMES ? WAKE_NAMES : tap ? WAKE_WRITE : read ? WAKE_READ : WAKE_NONE;
        if (wake == WAKE_NONE) return 0;
        page_set(e, 1, names - base, wake);
        e->pg_seen = reads;
        e->shape_age = SHAPE_REDRAW; e->trace_idle = 0;   /* this tick draws the current picture, also in Pause and Off */
        return 1;
    }
    if (reads != e->pg_seen) { e->pg_seen = reads; e->pg_changed_s = 0; e->pg_change_t = 0; }   /* the page shows */
    return 1;
}

/* A shown tick changed the picture, and the reporter gets it. With no read since the change before it, the time
 * between the two adds up, at most PAGE_CHANGE_GAP_S for each, and PAGE_HIDE_S of it hides the screen. This tick's
 * picture still goes out, so the host has the picture that stays. */
static void page_changed(eng_t *e, double now) {
    if (e->pg_change_t > 0.0) {
        double gap = now - e->pg_change_t;
        e->pg_changed_s += gap < PAGE_CHANGE_GAP_S ? gap : PAGE_CHANGE_GAP_S;
    }
    e->pg_change_t = now;
    if (e->pg_changed_s >= PAGE_HIDE_S) page_set(e, 0, 0, WAKE_NONE);
}

/* the picture cells, in one piece */
static void pic_copy(const eng_t *e, uint8_t *o) {
    memcpy(o, e->tcol, sizeof e->tcol);
    memcpy(o + sizeof e->tcol, e->ov, sizeof e->ov);
    memcpy(o + sizeof e->tcol + sizeof e->ov, e->tx, sizeof e->tx);
    memcpy(o + PIC_N, e->mt, sizeof e->mt);             /* 0.5.9: the meters, after the picture cells */
}
_Static_assert(sizeof ((eng_t *)0)->tcol + sizeof ((eng_t *)0)->ov + sizeof ((eng_t *)0)->tx == PIC_N, "pic_copy");
_Static_assert(sizeof ((eng_t *)0)->mt == SHOW_N - PIC_N, "pic_copy: the meters");

static int get_param(void *inst, const char *k, char *b, int n) {
    eng_t *e = inst;
    const char *dk;
    const dest_t *t = dest_key(e, k, &dk);
    if (t) {
        if (!strcmp(dk, "on")) return snprintf(b, n, "%d", t->on);
        if (!strcmp(dk, "format")) return snprintf(b, n, "%d", t->format);
        if (!strcmp(dk, "cc")) return snprintf(b, n, "%d", t->cc);
        if (!strcmp(dk, "nrpn_msb")) return snprintf(b, n, "%d", t->nmsb);
        if (!strcmp(dk, "nrpn_lsb")) return snprintf(b, n, "%d", t->nlsb);
        if (!strcmp(dk, "cc_lsb")) return snprintf(b, n, "%d", t->lsb);
        if (!strcmp(dk, "cc_lsb_display")) {   /* the LSB readout: "Auto 33", or "none" when Auto has no pair */
            if (t->lsb > 0) return snprintf(b, n, "%d", t->lsb - 1);
            return t->cc > 31 ? snprintf(b, n, "none") : snprintf(b, n, "Auto %d", t->cc + 32);
        }
        int l = lane_key(dk, "");
        if (l >= 0) return snprintf(b, n, "%u", t->lanes >> l & 1u);                /* a Route pad */
        if (!strcmp(dk, "go")) return snprintf(b, n, "0");
        if (!strcmp(dk, "depth")) return snprintf(b, n, "%g", t->depth);
        if (!strcmp(dk, "center")) return snprintf(b, n, "%g", t->center);
        if (!strcmp(dk, "min")) return snprintf(b, n, "%g", t->min);
        if (!strcmp(dk, "max")) return snprintf(b, n, "%g", t->max);
        if (!strcmp(dk, "curve")) return snprintf(b, n, "%d", t->curve);
        if (!strcmp(dk, "phase")) return snprintf(b, n, "%g", t->phase_deg);
        if (!strcmp(dk, "pos")) return snprintf(b, n, "%g", t->pos);
        if (!strcmp(dk, "rate")) return snprintf(b, n, "%d", t->rate);
        if (!strcmp(dk, "freeze")) return snprintf(b, n, "%d", t->freeze);
        if (!strcmp(dk, "bend")) return snprintf(b, n, "%d", t->bend);
        if (!strcmp(dk, "mmode")) return snprintf(b, n, "%d", t->mmode);
        if (!strcmp(dk, "view")) return snprintf(b, n, "%d", t->view);
        if (!strcmp(dk, "quant")) return snprintf(b, n, "%d", t->quant);                  /* 0.5.7 */
        if (!strcmp(dk, "quant_display"))       /* 1 "Off", 2 .. 16 the levels, 17 "SEMI" (stored, also off Pitch Bend) */
            return t->quant <= QUANT_OFF ? snprintf(b, n, "Off") : t->quant >= QUANT_SEMI ? snprintf(b, n, "SEMI")
                                                                  : snprintf(b, n, "%d", t->quant);
        if (!strcmp(dk, "qspan")) return snprintf(b, n, "%d", t->qspan);
        if (!strcmp(dk, "qkeys")) return snprintf(b, n, "%d", t->qkeys);
        if (!strcmp(dk, "qkeys7")) return snprintf(b, n, "%d", t->qkeys7);
        if (!strcmp(dk, "outfmt")) return snprintf(b, n, "%d", t->outfmt);
        if (!strcmp(dk, "curvepic")) return snprintf(b, n, "%d", t->curvepic);
        if (dk[0] == 'v' && dk[1] == 'c') {                    /* a VALUE text cell, vc01 .. vc10 */
            int c = atoi(dk + 2) - 1;
            if (c < 0 || c >= NCELL_V) return 0;
            return snprintf(b, n, "%.6f", e->tx[(t - e->dest) * NCELL_V + c] / 255.0);
        }
        if (dk[0] == 't' && dk[1] >= '0' && dk[1] <= '9') {   /* an output window column, t01 .. t64 */
            int c = atoi(dk + 1) - 1;
            if (c < 0 || c >= TCOL) return 0;
            return snprintf(b, n, "%.6f", e->tcol[t - e->dest][c] / 255.0);
        }
        /* The destination's value as a number, for a router that reads it (Mod Runner 1985). The owner's decision of
         * 2026-11-26: it follows the destination's On pad (off: it holds its last value, as a target of the MIDI path
         * does), and it does not follow MIDI Out (key "output"), which is the switch of the MIDI port only. One value for each host block. */
        if (!strcmp(dk, "mod")) return snprintf(b, n, "%.6f", t->cur_out < 0 ? 0.0 : t->cur_out > 1 ? 1.0 : t->cur_out);
        if (!strcmp(dk, "value"))           /* a readout; hidden: the text of the last shown tick (see text_cells) */
            return atomic_load_explicit(&e->pg_shown, memory_order_relaxed) ? value_text(e, t, b, n)
                                                                            : snprintf(b, n, "%s", e->held_value[t - e->dest]);
        return 0;
    }
    int l = lane_key(k, "_chan");
    if (l >= 0) return snprintf(b, n, "%d", e->lane_ch[l] + 1);
    if (!strcmp(k, "route_go") || !strcmp(k, "lfo_go") || !strcmp(k, "trig_go")) return snprintf(b, n, "0");
    if (!strcmp(k, "steps")) return snprintf(b, n, "%d", e->steps);                         /* 0.5 stage 3 */
    if (!strcmp(k, "steps_display")) return e->steps <= 1 ? snprintf(b, n, "Off") : snprintf(b, n, "%d", e->steps);
    if (!strcmp(k, "steps_keys")) return snprintf(b, n, "%d", e->steps_keys);
    if (!strcmp(k, "quant_keys")) return snprintf(b, n, "%d", e->quant_keys);
    if (!strcmp(k, "reverse")) return snprintf(b, n, "%d", e->reverse);
    if (!strcmp(k, "skew")) return snprintf(b, n, "%g", e->skew);
    if (!strcmp(k, "smooth")) return snprintf(b, n, "%g", e->smooth);
    if (!strcmp(k, "rnd_mode")) return snprintf(b, n, "%d", e->rnd_mode);
    if (!strcmp(k, "rnd_kind")) return snprintf(b, n, "%d", e->rnd_kind);
    if (!strcmp(k, "rnd_amount")) return snprintf(b, n, "%g", e->rnd_amount);
    if (!strcmp(k, "rnd_variance")) return snprintf(b, n, "%g", e->rnd_variance);
    if (!strcmp(k, "rnd_steps")) return snprintf(b, n, "%d", e->rnd_steps);
    if (!strcmp(k, "rnd_seed")) return snprintf(b, n, "%d", e->rnd_seed);
    if (!strcmp(k, "qspan")) return snprintf(b, n, "%d", e->qspan);
    if (!strcmp(k, "table")) return snprintf(b, n, "%d", e->table);
    if (!strcmp(k, "morph")) return snprintf(b, n, "%g", e->morph);
    if (!strcmp(k, "scan")) return snprintf(b, n, "%d", e->scan > LFO_SCAN_STEP ? LFO_SCAN_STEP : e->scan);   /* retired list */
    if (!strcmp(k, "scan_on")) return snprintf(b, n, "%d", e->scan_on);
    if (!strcmp(k, "scan_mode")) return snprintf(b, n, "%d", e->scan_mode);
    if (!strcmp(k, "scan_cycles")) return snprintf(b, n, "%d", e->scan_ci);
    if (!strcmp(k, "scan_range")) return snprintf(b, n, "%g", e->scan_range);
    if (!strcmp(k, "scan_shape")) return snprintf(b, n, "%d", e->scan_shape);
    if (!strcmp(k, "scan_seed")) return snprintf(b, n, "%d", e->scan_seed);
    if (!strcmp(k, "scan_pane")) return snprintf(b, n, "%d", e->scan_pane);
    if (!strcmp(k, "repeats")) return snprintf(b, n, "%d", e->repeats);                    /* 0.5.8, the TRIG tab */
    if (!strcmp(k, "trig_notes")) return snprintf(b, n, "%d", e->trig_notes);
    if (!strcmp(k, "trig_note")) return snprintf(b, n, "%d", e->trig_note);
    if (!strcmp(k, "reset_quant")) return snprintf(b, n, "%d", e->reset_quant);
    if (!strcmp(k, "delay")) return snprintf(b, n, "%g", e->delay_v);
    if (!strcmp(k, "delay_display")) return delay_text(e, e->delay_v, "Off", "", b, n);
    if (!strcmp(k, "fade")) return snprintf(b, n, "%g", e->fade_v);
    if (!strcmp(k, "fade_display")) return delay_text(e, e->fade_v, "OFF", e->fade_v < 0.0 ? "IN " : "OUT ", b, n);
    if (!strcmp(k, "cycle_reset")) return snprintf(b, n, "%d", e->cycle_reset);
    if (!strcmp(k, "reset_bars")) return snprintf(b, n, "%d", e->reset_bars);
    if (!strcmp(k, "delay_mode")) return snprintf(b, n, "%d", e->delay_mode);
    if (!strcmp(k, "level")) return snprintf(b, n, "%g", e->level);                        /* 0.5.9, the MASTER tab */
    if (!strcmp(k, "vel_level")) return snprintf(b, n, "%g", e->vel_level);
    if (!strcmp(k, "spread")) return snprintf(b, n, "%d", e->spread);
    if (k[0] == 'l' && k[1] == 'w' && k[2] == '_') {    /* an LFO page window column, lw_01 .. lw_64 */
        int c = atoi(k + 3) - 1;
        if (c < 0 || c >= TCOL) return 0;
        return snprintf(b, n, "%.6f", e->tcol[NDEST][c] / 255.0);
    }
    if (k[0] == 'l' && k[1] == 'p' && k[2] == '_') {    /* the playhead overlay, lp_01 .. lp_64 */
        int c = atoi(k + 3) - 1;
        if (c < 0 || c >= TCOL) return 0;
        return snprintf(b, n, "%.6f", e->ov[OV_LP + c] / 255.0);
    }
    if (k[0] == 'c' && k[1] == 'y' && k[2] == '_') {    /* a CYCLE text cell, cy_01 .. cy_16 */
        int c = atoi(k + 3) - 1;
        if (c < 0 || c >= NCELL_C) return 0;
        return snprintf(b, n, "%.6f", e->tx[NDEST * NCELL_V + c] / 255.0);
    }
    if (!strcmp(k, "lpos")) return snprintf(b, n, "%.6f", e->ov[OV_POS] / 255.0);
    if (!strcmp(k, "rst_lit")) return snprintf(b, n, "%.6f", e->ov[OV_RST] / 255.0);
    if (!strcmp(k, "retrig")) return snprintf(b, n, "%d", e->retrig);
    if (!strcmp(k, "freeze")) return snprintf(b, n, "%d", e->freeze);
    if (!strcmp(k, "scan_trig")) return snprintf(b, n, "%d", e->scan_trig);
    if (!strcmp(k, "quantize")) return snprintf(b, n, "%d", e->quantize);
    if (!strcmp(k, "quantize_display"))      /* 1 "Off", 2 .. 16 the levels, 17 "SEMI" */
        return e->quantize <= QUANT_OFF ? snprintf(b, n, "Off") : e->quantize >= QUANT_SEMI ? snprintf(b, n, "SEMI")
                                                                : snprintf(b, n, "%d", e->quantize);
    if (!strcmp(k, "rate")) return snprintf(b, n, "%g", e->rate_v);
    if (!strcmp(k, "rate_band")) return snprintf(b, n, "%d", e->rate_band);
    if (!strcmp(k, "rate_display")) return rate_text(e, b, n);
    if (!strcmp(k, "sync")) return snprintf(b, n, "%d", e->sync);
    if (!strcmp(k, "phase")) return snprintf(b, n, "%g", e->phase_deg);
    if (!strcmp(k, "max_rate")) return snprintf(b, n, "%d", e->rate_i);
    if (!strcmp(k, "output")) return snprintf(b, n, "%d", e->output);
    if (!strcmp(k, "log")) return snprintf(b, n, "%d", e->log);
    if (!strcmp(k, "trace")) return snprintf(b, n, "%d", e->trace);
    if (!strcmp(k, "trace_tick")) {          /* the reporter: "<tick_us> <budget> <first> <n> <hex>" (see the top) */
        double now = now_s();
        /* the page is hidden: the picture and the texts stay as they are, nothing is computed and nothing reported */
#ifdef SWLT_SIM_TICK_GATE   /* test builds only (sim_test): while the stand-in host reads a burst of names it holds the
                             * gate, and the tick skips, so no tick sees part of a burst. trylock: the burst's name
                             * reads take the wrapper's lock, which this tick holds, so a wait here could deadlock */
        extern pthread_mutex_t swlt_sim_tick_gate;
        int shown_now;
        if (pthread_mutex_trylock(&swlt_sim_tick_gate) == 0) {
            shown_now = page_tick(e, now);
            pthread_mutex_unlock(&swlt_sim_tick_gate);
        } else {
            shown_now = atomic_load_explicit(&e->pg_shown, memory_order_relaxed);
        }
        if (!shown_now) return snprintf(b, n, "0 0 0 0");
#else
        if (!page_tick(e, now)) return snprintf(b, n, "0 0 0 0");
#endif
        if (e->trace_idle) {                 /* Pause or Off and nothing left to send: wake only when a text or a meter
                                              * changed */
            uint8_t t[TX_N], m[NDEST];
            text_cells(e, t);
            meters(e, m);
            if (!memcmp(t, e->tx, TX_N) && !memcmp(m, e->mt, NDEST)) return snprintf(b, n, "0 0 0 0");
            e->trace_idle = 0;
        }
        uint8_t was[SHOW_N], is[SHOW_N];
        pic_copy(e, was);
        trace_compute(e);
        pic_copy(e, is);
        if (memcmp(was, is, SHOW_N)) page_changed(e, now);
        /* params TRACE_FIRST .. TRACE_LAST: the columns (tcol), ".." for each setting between, the overlays (ov), "..",
         * the text cells (tx), ".." for Scan On and Scan Mode, the meters (mt: d1_mod .. d4_mod, 0.5.9) */
        enum { NT = (NDEST + 1) * TCOL, NSKIP = LP_FIRST - TRACE_FIRST - NT, NSKIP2 = TX_FIRST - OV_LAST - 1,
               NSKIP3 = MT_FIRST - TX_LAST - 1, NC = TRACE_LAST - TRACE_FIRST + 1 };
        _Static_assert(NSKIP >= 0 && NSKIP2 >= 0 && NSKIP3 >= 0 && NT + NSKIP + OV_N + NSKIP2 + TX_N + NSKIP3 + NDEST == NC,
                       "the trace range");
        int w = snprintf(b, n, "%d %d %d %d ", 1000000 / TRACE_HZ, NC, TRACE_FIRST, NC);
        if (w < 0 || w + 2 * NC + 1 > n) return snprintf(b, n, "0 0 0 0");
        static const char hx[] = "0123456789abcdef";
        const uint8_t *c = &e->tcol[0][0];
        char *o = b + w;
        for (int i = 0; i < NT; i++) { *o++ = hx[c[i] >> 4]; *o++ = hx[c[i] & 15]; }
        for (int i = 0; i < NSKIP; i++) { *o++ = '.'; *o++ = '.'; }
        for (int i = 0; i < OV_N; i++) { *o++ = hx[e->ov[i] >> 4]; *o++ = hx[e->ov[i] & 15]; }
        for (int i = 0; i < NSKIP2; i++) { *o++ = '.'; *o++ = '.'; }
        for (int i = 0; i < TX_N; i++) { *o++ = hx[e->tx[i] >> 4]; *o++ = hx[e->tx[i] & 15]; }
        for (int i = 0; i < NSKIP3; i++) { *o++ = '.'; *o++ = '.'; }
        for (int i = 0; i < NDEST; i++) { *o++ = hx[e->mt[i] >> 4]; *o++ = hx[e->mt[i] & 15]; }
        *o = 0;
        return (int)(o - b);
    }
    if (!strcmp(k, "reset")) return snprintf(b, n, "0");
    if (!strcmp(k, "state")) return get_state(e, b, n);
    if (!strcmp(k, "cycle"))                 /* hidden: the text of the last shown tick (see text_cells) */
        return atomic_load_explicit(&e->pg_shown, memory_order_relaxed) ? cycle_text(e, b, n) : snprintf(b, n, "%s", e->held_cycle);
    if (!strcmp(k, "port")) {
        if (e->sq_err) return snprintf(b, n, "no ALSA (%d)", e->sq_err);
        return snprintf(b, n, "out %d:%d #%d", e->client, e->port, e->slot + 1);
    }
    return 0;
}

static const mpc_engine_t ENGINE = { create, destroy, midi, set_param, get_param, render, NULL, song_pos };
const mpc_engine_t *mpc_engine(void) { return &ENGINE; }
