/* The LFO engine of Super Wavetable LFO Turbo: phase, sync modes (Tempo, Free) and wavetable read. Plain C, no SDK,
 * no ALSA, so the same code runs in the plugin and in the offline tests (core/test_core.c).
 *
 * Phase: never a running sum. Each sync mode computes the phase from an absolute position:
 *   Tempo  the host's song position (ppqPos, in beats) minus the cycle start, with one cycle every num/den beats. The
 *          cycle start is 0 until a trigger moves it (0.5, lfo_set_cycle_start). The same song position and cycle start
 *          always give the same phase, so the phase follows seek and loop.
 *   Free   the 64-bit frame counter since the anchor, in double precision: frac(anchor_ph + (frames - anchor_f) / P),
 *          with a period in seconds (the inverse of the rate in Hz). A rate change re-anchors at the current phase, so
 *          the output does not jump. Free mode does not use the tempo.
 *
 * Threads: an lfo_t belongs to one thread at a time (in the plugin, the kit wrapper's per-instance lock). No function here
 * allocates, locks or does I/O, except lfo_tables_init(), which builds the shared built-in tables once. */
#pragma once
#include <stdint.h>

#define LFO_FRAME_LEN 2048          /* samples in one wavetable frame, the Serum and Vital size */
#define LFO_MAX_FRAMES 256

enum { LFO_SYNC_TEMPO = 0, LFO_SYNC_FREE, LFO_SYNC_COUNT };

typedef struct {
    const char *name;
    int nframes;                    /* 1 .. LFO_MAX_FRAMES */
    const float *data;              /* nframes * LFO_FRAME_LEN samples, each in -1 .. 1 */
} lfo_table_t;

/* What the host says at the start of a block. */
typedef struct {
    double ppq;                     /* song position in beats; < 0 when the host gave none */
    double bpm;                     /* tempo; <= 0 when the host gave none */
    int playing;
} lfo_host_t;

enum { LFO_SCAN_OFF = 0, LFO_SCAN_SMOOTH, LFO_SCAN_STEP, LFO_SCAN_RANDOM, LFO_SCAN_COUNT };   /* RANDOM: 0.5 stage 3 */
enum { LFO_SCAN_BOUNCE = 0, LFO_SCAN_WRAP, LFO_SCAN_SHAPE_COUNT };
/* What the transport did between two blocks (lfo_song_event) */
enum { LFO_SONG_NONE = 0, LFO_SONG_PLAY, LFO_SONG_STOP, LFO_SONG_JUMP, LFO_SONG_LOCATE };
#define LFO_JUMP_BEATS 1.0          /* a jump while playing: the song position moved more than this from where it should be */

typedef struct {
    double sr;

    /* settings */
    int sync;
    double free_s;                  /* Free mode: the period in seconds, > 0 */
    int tc_num, tc_den;             /* Tempo mode: one cycle every tc_num / tc_den beats */
    double phase_offset;            /* 0 .. 1, added to the phase */
    double morph;                   /* 0 .. 1 across the frames of the table: the Position setting */
    int scan_mode;                  /* LFO_SCAN_OFF, _SMOOTH, _STEP, _RANDOM */
    unsigned scan_seed;             /* RANDOM: the Scan Seed (0.5.2; 0.5.0 gave it the Random Seed) */
    int scan_cycles;                /* cycles of the LFO for one scan, >= 1 */
    double scan_range;              /* 0 .. 1: how far the scan moves Position up */
    int scan_shape;                 /* LFO_SCAN_BOUNCE, _WRAP */
    int scan_run_on;                /* 0 Restart: the scan counts the cycles since the cycle start (a trigger restarts it).
                                     * 1 Run On: it counts the cycles of the clock that a trigger does not move */
    double cyc_start;               /* Tempo mode: the cycle start, in beats of the song position */
    double depth;                   /* -1 .. 1; negative inverts */
    double center;                  /* 0 .. 1 */
    const lfo_table_t *table;

    /* Free mode */
    uint64_t frames;                /* frames since lfo_init */
    uint64_t anchor_f;
    double anchor_ph;
    double anchor_cyc;              /* the cycle count at the anchor; its fraction is anchor_ph */
    double anchor_pf;               /* the period in frames that the anchor uses; 0 = not anchored */
    int reset_pending;              /* lfo_reset_phase() was called: anchor at reset_ph on the next update */
    double reset_ph;
    uint64_t run_f;                 /* Free mode, the Run On chain: anchored as the main chain, but a reset does not move it */
    double run_cyc0, run_pf;        /* its cycle count at run_f, and its period in frames; run_pf 0 = not anchored */

    /* the last result */
    int have_out;
    int sync_out;                   /* the sync mode of the last result */
    double base_ph;                 /* the phase before the offset */
    double base_cyc;                /* cycles since the clock's start (song position 0, or the Free anchor chain) */
    double cyc;                     /* the cycle count after the offset: its integer part counts the cycles heard */
    int64_t whole;                  /* the whole cycles since the cycle start: base_cyc = whole + base_ph */
    double run_base;                /* the cycles of the clock that a trigger does not move: Tempo from song position 0,
                                     * Free the Run On chain */
    double run_cyc;                 /* the same after the offset: cyc + (run_base - base_cyc). Equal to cyc until a trigger */
    double pos;                     /* the Position that this result read: morph moved by the scan, 0 .. 1 */
    double phase;                   /* the phase after the offset, 0 .. 1 */
    double wave;                    /* the table value, -1 .. 1 */
    double out;                     /* the output, 0 .. 1 */
    double last_bpm;
} lfo_t;

/* Builds the built-in tables. Call once from a normal thread before any lfo_t reads a table (it is idempotent and
 * thread-safe). Returns the number of tables. */
int lfo_tables_init(void);
const lfo_table_t *lfo_table(int i);    /* NULL when i is out of range or the tables are not built */
int lfo_table_count(void);

void lfo_init(lfo_t *l, double sr);
void lfo_set_sync(lfo_t *l, int sync);
void lfo_set_free_period(lfo_t *l, double seconds);    /* ignored when seconds <= 0 */
void lfo_set_free_hz(lfo_t *l, double hz);             /* the same, as a rate: period = 1 / hz */
void lfo_set_tempo_cycle(lfo_t *l, int num, int den);  /* one cycle every num/den beats; ignored when either is <= 0 */
void lfo_set_phase_offset(lfo_t *l, double off);
void lfo_set_morph(lfo_t *l, double morph);
/* Position scanning. Smooth: Position moves all the time, one scan every `cycles` cycles. Step: Position moves once at
 * the start of each cycle, so each cycle plays one frame, `cycles` steps a scan. The scan comes from the same absolute
 * clock as the phase (the song position, or the Free frame counter), so the same position gives the same result. */
void lfo_set_scan(lfo_t *l, int mode, int cycles, double range, int shape);
/* Scan On Trigger: 0 Restart (a trigger restarts the scan, as before 0.5), 1 Run On */
void lfo_set_scan_run_on(lfo_t *l, int on);
/* Tempo mode: the song position, in beats, where the current cycle began. 0 until a trigger. Free mode ignores it. */
void lfo_set_cycle_start(lfo_t *l, double beats);
/* The Position for a cycle count (after the offset): morph moved up by range x the scan, then folded back (Bounce) or
 * wrapped (Wrap) into 0 .. 1. */
double lfo_scan_pos(double morph, double cyc, int mode, int cycles, double range, int shape);
/* The same with a seed, for RANDOM (0.5 stage 3): each cycle (the integer part of cyc) moves Position up by range x u,
 * u from 0 to 1 from lfo_rnd01(seed, the cycle). Cycles does not matter in RANDOM. lfo_scan_pos is this with seed 0. */
double lfo_scan_pos_seed(double morph, double cyc, int mode, int cycles, double range, int shape, unsigned seed);
void lfo_set_scan_seed(lfo_t *l, unsigned seed);
void lfo_set_depth(lfo_t *l, double depth);
void lfo_set_center(lfo_t *l, double center);
void lfo_set_table(lfo_t *l, const lfo_table_t *t);
/* Free mode: the phase before the offset becomes `ph` at the current frame. Tempo mode ignores it. */
void lfo_reset_phase(lfo_t *l, double ph);

/* Computes the output at the current frame from the host state, and returns it (0 .. 1). The result stays in
 * l->phase, l->wave and l->out. Tempo mode with no song position holds the last result. */
double lfo_update(lfo_t *l, const lfo_host_t *h);
/* Moves the frame counter on by n frames (call after each block). */
void lfo_advance(lfo_t *l, uint64_t n);

/* The period in seconds; in Tempo mode at the tempo bpm, or 0 when bpm <= 0. */
double lfo_period_seconds(const lfo_t *l, double bpm);
/* The table value at a phase and a morph position, -1 .. 1 (bilinear: within the frame and between the two frames). */
double lfo_read(const lfo_table_t *t, double phase, double morph);
double lfo_frac(double x);
/* The output for a table value: center + depth x wave / 2, held in 0 .. 1. depth is -1 .. 1, center is 0 .. 1. */
double lfo_scale(double wave, double depth, double center);

/* ---- the per destination value chain (0.5): pure functions, no state ---- */
/* The phase of a destination that runs p/q times as fast as the LFO, for the LFO's cycle count c = W + f (W whole cycles
 * as an integer, f the fraction 0 .. 1): frac(c x p / q). The whole cycles enter as W mod q, so it is exact for any W;
 * p and q are 1 .. 4. */
double lfo_ratio_phase(int64_t W, double f, int p, int q);
/* Curve: y = expm1(k v) / expm1(k), k = 8 x curve / 100 (the law of the Curves table), on a value 0 .. 1. curve is
 * -100 .. 100; 0 gives v back unchanged. Maps 0 to 0 and 1 to 1, and is monotonic. */
double lfo_curve(double v, double curve);
/* Min and Max (0 .. 1): lo is the lower and hi the higher of the two. CLIP (scale 0): clamp v to lo .. hi. SCALE
 * (scale 1): lo + v x (hi - lo). swlt keeps Min below Max since 0.4.9; the order rule stays, so any input is safe. */
double lfo_minmax(double v, double mn, double mx, int scale);
/* Quantize to n levels (n >= 2) that lie from lo to hi (lo <= hi), the first at lo and the last at hi. lo = hi gives lo. */
double lfo_quant_levels(double v, int n, double lo, double hi);
/* Quantize to semitones for a bend range of r semitones: the grid 0.5 + k / (2r), k whole, 2r + 1 levels over 0 .. 1.
 * A grid level outside lo .. hi moves to the nearest grid level inside; with no grid level inside, the nearest grid
 * level held in lo .. hi (0.5 stage 3, spec 3.3; until 0.4.9 the grid level nearest to the middle of lo .. hi). */
double lfo_quant_semi(double v, int r, double lo, double hi);
/* What the transport did from the last block (last_ppq, last_playing, and last_beats: the beats that block covered)
 * to this one: LFO_SONG_PLAY (a play start), _STOP, _JUMP (playing, and the position is more than LFO_JUMP_BEATS
 * from the expected one: a loop jump or a locate while playing), _LOCATE (stopped, and the position changed) or _NONE.
 * A position below 0 (none) gives _NONE, except for play and stop. */
/* ---- 0.5 stage 3: the shape of the time and the random line: pure functions, no state ---- */
/* Steps: floor(t x n) / n for n >= 2 (each step holds the value at its start); n < 2 gives t. t is 0 .. 1. */
double lfo_steps(double t, int n);
/* Skew: the piecewise linear warp that maps [0, s] to [0, 0.5] and [s, 1] to [0.5, 1]; s 0.5 gives t bit for bit. */
double lfo_skew(double t, double s);
/* A hash of (a, b, c), splitmix64 steps: the same input gives the same output on every run and machine. */
uint64_t lfo_hash3(uint64_t a, uint64_t b, uint64_t c);
/* 0 .. 1 from the hash of the seed and a cycle number (the scan's RANDOM) */
double lfo_rnd01(unsigned seed, int64_t cyc);
/* The random line (Random, spec 3.3) at time t (0 .. 1) of cycle cyc: steps values per cycle, the value of step k is
 * variance x u, u from -1 to 1 from the hash of (seed, cyc, k). So two steps differ by at most variance x 2, and
 * variance 0 gives a constant 0. smooth 0: each step holds its value; smooth 1: a cosine from the step's value to the
 * next step's (the next cycle's step 0 after the last). No state: the value depends on the arguments only. */
double lfo_rnd_line(unsigned seed, int64_t cyc, double t, int steps, int smooth, double variance);
/* Quantize to n levels (n >= 2) over 0 .. 1 (Quantize Span FULL): the levels k / (n - 1). v takes the nearest level
 * that lies in lo .. hi; with no level inside, the nearest level held in lo .. hi. */
double lfo_quant_full(double v, int n, double lo, double hi);
int lfo_song_event(double last_ppq, int last_playing, double last_beats, double ppq, int playing);
/* ---- 0.5.8 (stage 4, the TRIG tab): pure functions, no state ---- */
/* The grid: the first line k x step (k whole) at or after the song position ppq. A position less than 1e-9 beat past a
 * line counts as on it. step > 0, in beats. */
double lfo_grid_next(double ppq, double step);
/* The last line k x step at or before ppq (the same tolerance): the line that a song position is in. */
double lfo_grid_last(double ppq, double step);
/* Delay and Fade: the depth factor 0 .. 1 at the time t since the cycle start (beats or seconds, t < 0 counts as 0).
 * delay >= 0: the factor is 0 before it. fade < 0 fades in over -fade after the delay (linear 0 to 1, then 1); fade > 0
 * fades out over fade after the delay (linear 1 to 0, then 0); fade 0: 1 after the delay. delay 0 and fade 0 give 1. */
double lfo_delay_factor(double t, double delay, double fade);
