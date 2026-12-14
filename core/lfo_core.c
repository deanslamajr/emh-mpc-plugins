/* The LFO engine: see lfo_core.h. */
#include "lfo_core.h"
#include <math.h>
#include <pthread.h>
#include <stddef.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ---- built-in tables ---- */

#define NF_BASIC 4
#define NF_PULSE 6
#define NF_STEPS 7
#define NF_RANDOM 8
#define NF_ENV 7
#define NF_CURVES 9
#define NF_RHYTHM 6
#define NF_HARM 8
#define NF_FOLD 8
#define NF_BOUNCE 8
#define NF_NOISE 6
#define NF_SH 8
#define NF_DRIFT 8
#define NF_CHAOS 8
#define NF_LORENZ 8
#define NF_GLITCH 8
#define NF_8BIT 6
#define NF_ARP 6
#define NF_TAPE 6
#define NF_WOBBLE 6
#define NF_SWING 6
#define NF_FUNK 8
#define NF_RATCHET 6
#define NF_FM 8
#define NF_SYNC 8
#define NF_HEART 5
#define NF_TOTAL (NF_BASIC + NF_PULSE + NF_STEPS + NF_RANDOM + NF_ENV + NF_CURVES + NF_RHYTHM + NF_HARM + NF_FOLD + \
                  NF_BOUNCE + NF_NOISE + NF_SH + NF_DRIFT + NF_CHAOS + NF_LORENZ + NF_GLITCH + NF_8BIT + NF_ARP + \
                  NF_TAPE + NF_WOBBLE + NF_SWING + NF_FUNK + NF_RATCHET + NF_FM + NF_SYNC + NF_HEART)
#define N_TABLES 26

static float g_data[NF_TOTAL * LFO_FRAME_LEN];   /* written once by build_tables(), read-only after */
static lfo_table_t g_tables[N_TABLES];
static int g_ntables;
static pthread_once_t g_once = PTHREAD_ONCE_INIT;

/* x in 0 .. 1. Every shape starts at 0 or rises in the first half, so a morph between them stays in phase. */
static double sh_sine(double x) { return sin(2.0 * M_PI * x); }
static double sh_tri(double x) { return x < 0.25 ? 4.0 * x : x < 0.75 ? 2.0 - 4.0 * x : 4.0 * x - 4.0; }
static double sh_saw(double x) { return x < 0.5 ? 2.0 * x : 2.0 * x - 2.0; }
static double sh_pulse(double x, double w) { return x < w ? 1.0 : -1.0; }
static double sh_steps(double x, int n) {            /* a rising staircase of n levels from -1 to 1 */
    int k = (int)(x * n);
    if (k >= n) k = n - 1;
    return -1.0 + 2.0 * (double)k / (double)(n - 1);
}
static double env_curve(double t) { return (1.0 - exp(-4.0 * t)) / (1.0 - exp(-4.0)); }
static double sh_env(double x, double a) {            /* rise over 0 .. a, fall over a .. 1, from -1 to 1 and back */
    double e = x < a ? env_curve(x / a) : 1.0 - env_curve((x - a) / (1.0 - a));
    return -1.0 + 2.0 * e;
}

static uint32_t xs32(uint32_t *s) { uint32_t x = *s; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return *s = x; }
static double rnd01(uint32_t *s) { return xs32(s) / 4294967296.0; }
static double rnd11(uint32_t *s) { return 2.0 * rnd01(s) - 1.0; }

/* ---- the tables after Envelope (index 5 on) ----
 * Each generator fills one frame of doubles in g_v; put() scales and stores it. Everything is deterministic: fixed seeds,
 * and the chaos tables use only plain multiplies (Chaos) or a short integration (Lorenz), so no platform drifts far. */

enum { NORM_NONE, NORM_PEAK, NORM_RANGE };          /* as is / peak |v| = 1 / min .. max to -1 .. 1 */
static double g_v[LFO_FRAME_LEN];
static double g_sin[LFO_FRAME_LEN];                 /* sin(2 pi n / L): exact harmonics k at sample i via (k i) mod L */

static void put(float *fr, int norm) {
    const int L = LFO_FRAME_LEN;
    double lo = g_v[0], hi = g_v[0];
    for (int i = 1; i < L; i++) { lo = fmin(lo, g_v[i]); hi = fmax(hi, g_v[i]); }
    double pk = fmax(fabs(lo), fabs(hi));
    for (int i = 0; i < L; i++) {
        double v = g_v[i];
        if (norm == NORM_PEAK && pk > 0.0) v /= pk;
        else if (norm == NORM_RANGE && hi > lo) v = -1.0 + 2.0 * (v - lo) / (hi - lo);
        fr[i] = (float)(v < -1.0 ? -1.0 : v > 1.0 ? 1.0 : v);
    }
}

/* g_v = sum over k = 1 .. H of amp[k] sin(2 pi k x + ph[k]); periodic by construction */
#define MAX_H 128
static void fourier(int H, const double *amp, const double *ph) {
    const int L = LFO_FRAME_LEN;
    double cs[MAX_H + 1], sn[MAX_H + 1];
    for (int k = 1; k <= H; k++) { cs[k] = amp[k] * cos(ph[k]); sn[k] = amp[k] * sin(ph[k]); }
    for (int i = 0; i < L; i++) {
        double v = 0.0;
        for (int k = 1; k <= H; k++) {
            int n = (int)(((long)k * i) % L);
            v += cs[k] * g_sin[n] + sn[k] * g_sin[(n + L / 4) % L];
        }
        g_v[i] = v;
    }
}

/* index of the step that x (0 .. 1) falls in, of n */
static int step_of(double x, int n) { int k = (int)(x * n); return k >= n ? n - 1 : k; }

static void gen_curves(float *d) {                  /* -1 to 1 over the cycle, log (k < 0) .. straight .. exp (k > 0) */
    static const double K[NF_CURVES] = {-8, -5, -3, -1.5, 0, 1.5, 3, 5, 8};
    for (int f = 0; f < NF_CURVES; f++) {
        for (int i = 0; i < LFO_FRAME_LEN; i++) {
            double x = (double)i / LFO_FRAME_LEN;
            double y = K[f] == 0.0 ? x : expm1(K[f] * x) / expm1(K[f]);
            g_v[i] = -1.0 + 2.0 * y;
        }
        put(d + f * LFO_FRAME_LEN, NORM_NONE);
    }
}

static void gen_rhythm(float *d) {                  /* Euclidean k of 16, k = 2 .. 7; a hit is a half-step gate */
    for (int f = 0; f < NF_RHYTHM; f++) {
        int k = f + 2;
        for (int i = 0; i < LFO_FRAME_LEN; i++) {
            double p = (double)i / LFO_FRAME_LEN * 16.0;
            int s = step_of((double)i / LFO_FRAME_LEN, 16);
            g_v[i] = (s * k) % 16 < k && p - s < 0.5 ? 1.0 : -1.0;
        }
        put(d + f * LFO_FRAME_LEN, NORM_NONE);
    }
}

static void gen_harmonics(float *d) {               /* frame n: harmonics 1 .. n at 1/k */
    double amp[NF_HARM + 1] = {0}, ph[NF_HARM + 1] = {0};
    for (int f = 0; f < NF_HARM; f++) {
        amp[f + 1] = 1.0 / (f + 1);
        fourier(f + 1, amp, ph);
        put(d + f * LFO_FRAME_LEN, NORM_PEAK);
    }
}

static void gen_fold(float *d) {                    /* g sin through a triangle folder; g = 1 is the plain sine */
    static const double G[NF_FOLD] = {1.0, 1.4, 1.9, 2.5, 3.2, 4.0, 5.0, 6.2};
    for (int f = 0; f < NF_FOLD; f++) {
        for (int i = 0; i < LFO_FRAME_LEN; i++) {
            double u = (G[f] * g_sin[i] + 1.0) / 4.0;
            g_v[i] = 1.0 - 4.0 * fabs(u - floor(u) - 0.5);
        }
        put(d + f * LFO_FRAME_LEN, NORM_NONE);
    }
}

static void gen_bounce(float *d) {                  /* n hops, restitution e: hop j lasts e^j and reaches e^2j */
    const double e = 0.85;
    for (int f = 0; f < NF_BOUNCE; f++) {
        int n = f + 1;
        double total = 0.0;
        for (int j = 0; j < n; j++) total += pow(e, j);
        for (int i = 0; i < LFO_FRAME_LEN; i++) {
            double t = (double)i / LFO_FRAME_LEN * total, start = 0.0, v = -1.0;
            for (int j = 0; j < n; j++) {
                double len = pow(e, j);
                if (t < start + len || j == n - 1) { v = -1.0 + 2.0 * pow(e, 2 * j) * fabs(sin(M_PI * (t - start) / len)); break; }
                start += len;
            }
            g_v[i] = v;
        }
        put(d + f * LFO_FRAME_LEN, NORM_NONE);
    }
}

/* 128 harmonics with shared random phases and magnitudes; the colour sets the slope, amplitude k^a */
static void gen_noise(float *d) {
    static const double A[NF_NOISE] = {1.0, 0.5, 0.0, -0.5, -1.0, -1.5};   /* violet, blue, white, pink, brown, deep */
    double mag[MAX_H + 1], ph[MAX_H + 1], amp[MAX_H + 1];
    uint32_t s = 0x9015e5u;
    for (int k = 1; k <= MAX_H; k++) { ph[k] = 2.0 * M_PI * rnd01(&s); mag[k] = 0.4 + 1.2 * rnd01(&s); }
    for (int f = 0; f < NF_NOISE; f++) {
        for (int k = 1; k <= MAX_H; k++) amp[k] = mag[k] * pow((double)k, A[f]);
        fourier(MAX_H, amp, ph);
        put(d + f * LFO_FRAME_LEN, NORM_PEAK);
    }
}

static void gen_sh(float *d) {                      /* 4, 8, 16, 32 held random steps, two seeds each */
    for (int f = 0; f < NF_SH; f++) {
        int n = 4 << (f / 2);
        uint32_t s = 0x5a4d0001u + 0x9e3779b9u * (uint32_t)f;
        double val[32];
        for (int j = 0; j < n; j++) val[j] = rnd11(&s);
        for (int i = 0; i < LFO_FRAME_LEN; i++) g_v[i] = val[step_of((double)i / LFO_FRAME_LEN, n)];
        put(d + f * LFO_FRAME_LEN, NORM_RANGE);
    }
}

/* a smooth periodic random walk: shared phases, more harmonics and a flatter slope each frame */
static void gen_drift(float *d) {
    static const int H[NF_DRIFT] = {2, 3, 5, 8, 12, 20, 32, 64};
    static const double P[NF_DRIFT] = {2.0, 1.8, 1.6, 1.4, 1.2, 1.0, 0.9, 0.8};
    double mag[MAX_H + 1], ph[MAX_H + 1], amp[MAX_H + 1];
    uint32_t s = 0xd71f7u;
    for (int k = 1; k <= MAX_H; k++) { ph[k] = 2.0 * M_PI * rnd01(&s); mag[k] = 0.5 + rnd01(&s); }
    for (int f = 0; f < NF_DRIFT; f++) {
        for (int k = 1; k <= H[f]; k++) amp[k] = mag[k] * pow((double)k, -P[f]);
        fourier(H[f], amp, ph);
        put(d + f * LFO_FRAME_LEN, NORM_RANGE);
    }
}

/* the logistic map, 16 held steps after a burn-in; r from period 4 through the period-5 and period-3 windows to 4.
 * Only multiplies and a subtraction, no a * b + c, so no fused multiply-add can change the orbit on another CPU. */
static void gen_chaos(float *d) {
    static const double R[NF_CHAOS] = {3.50, 3.56, 3.62, 3.70, 3.74, 3.83, 3.92, 4.00};
    for (int f = 0; f < NF_CHAOS; f++) {
        double x = 0.31, val[16];
        for (int j = 0; j < 1000; j++) x = R[f] * x * (1.0 - x);
        for (int j = 0; j < 16; j++) { val[j] = x; x = R[f] * x * (1.0 - x); }
        for (int i = 0; i < LFO_FRAME_LEN; i++) g_v[i] = -1.0 + 2.0 * val[step_of((double)i / LFO_FRAME_LEN, 16)];
        put(d + f * LFO_FRAME_LEN, NORM_NONE);
    }
}

/* x of the Lorenz attractor, consecutive slices of LZ_T time units; each slice runs LZ_C samples on and is crossfaded
 * (raised cosine) into its start, so the end meets the start in value and slope. The integration is short (about 25
 * time units), so rounding differences between CPUs stay far below float precision. */
#define LZ_C 384
static double g_lz[NF_LORENZ * LFO_FRAME_LEN + LZ_C];
static void lz_deriv(const double *p, double *o) {
    o[0] = 10.0 * (p[1] - p[0]);
    o[1] = p[0] * (28.0 - p[2]) - p[1];
    o[2] = p[0] * p[1] - 8.0 / 3.0 * p[2];
}
static void lz_step(double *p, double h) {          /* RK4 */
    double k1[3], k2[3], k3[3], k4[3], q[3];
    lz_deriv(p, k1);
    for (int j = 0; j < 3; j++) q[j] = p[j] + 0.5 * h * k1[j];
    lz_deriv(q, k2);
    for (int j = 0; j < 3; j++) q[j] = p[j] + 0.5 * h * k2[j];
    lz_deriv(q, k3);
    for (int j = 0; j < 3; j++) q[j] = p[j] + h * k3[j];
    lz_deriv(q, k4);
    for (int j = 0; j < 3; j++) p[j] += h / 6.0 * (k1[j] + 2.0 * k2[j] + 2.0 * k3[j] + k4[j]);
}
static void gen_lorenz(float *d) {
    const int L = LFO_FRAME_LEN;
    const double T = 2.5, h = T / L;
    double p[3] = {1.0, 1.0, 1.0};
    for (int j = 0; j < 5000; j++) lz_step(p, 0.001);             /* burn-in: 5 time units onto the attractor */
    for (int i = 0; i < NF_LORENZ * L + LZ_C; i++) { g_lz[i] = p[0]; lz_step(p, h); }
    for (int f = 0; f < NF_LORENZ; f++) {
        const double *s = g_lz + f * L;
        for (int i = 0; i < L; i++) {
            if (i < LZ_C) {
                double w = 0.5 - 0.5 * cos(M_PI * i / LZ_C);
                g_v[i] = w * s[i] + (1.0 - w) * s[i + L];
            } else g_v[i] = s[i];
        }
        put(d + f * L, NORM_RANGE);   /* a slice often stays in one lobe: scale it to the full range */
    }
}

/* flat holds with a slow sway, broken by short bursts: a stutter of random steps, or a single jump */
static void gen_glitch(float *d) {
    static const int NB[NF_GLITCH] = {1, 2, 3, 4, 5, 6, 8, 10};
    for (int f = 0; f < NF_GLITCH; f++) {
        uint32_t s = 0x611c4u + 7919u * (uint32_t)f;
        int nb = NB[f];
        double slot = 1.0 / nb, b0[10], b1[10], hold[10], sub[10][8];
        int nsub[10];
        double sway_ph = 2.0 * M_PI * rnd01(&s);
        for (int j = 0; j < nb; j++) {
            double len = slot * (0.08 + 0.12 * rnd01(&s));
            if (len > 0.06) len = 0.06;
            b0[j] = slot * j + slot * (0.2 + 0.4 * rnd01(&s));
            b1[j] = b0[j] + len;
            hold[j] = 0.45 * rnd11(&s);
            nsub[j] = xs32(&s) % 4 == 0 ? 1 : 3 + (int)(xs32(&s) % 5);
            double sign = rnd01(&s) < 0.5 ? -1.0 : 1.0;
            for (int m = 0; m < nsub[j]; m++, sign = -sign) sub[j][m] = sign * (0.55 + 0.45 * rnd01(&s));
        }
        for (int i = 0; i < LFO_FRAME_LEN; i++) {
            double x = (double)i / LFO_FRAME_LEN;
            int j = nb - 1;                          /* the hold after burst j runs to burst j + 1, wrapping */
            for (int q = 0; q < nb; q++) if (x >= b0[q]) j = q;
            double v;
            if (x >= b0[j] && x < b1[j]) v = sub[j][step_of((x - b0[j]) / (b1[j] - b0[j]), nsub[j])];
            else v = hold[j] + 0.12 * sin(2.0 * M_PI * x + sway_ph);
            g_v[i] = v;
        }
        put(d + f * LFO_FRAME_LEN, NORM_NONE);
    }
}

static void gen_8bit(float *d) {                    /* sine, triangle, saw at 16 levels, then at 8 */
    for (int f = 0; f < NF_8BIT; f++) {
        int n = f < 3 ? 16 : 8;
        for (int i = 0; i < LFO_FRAME_LEN; i++) {
            double x = (double)i / LFO_FRAME_LEN;
            double v = f % 3 == 0 ? g_sin[i] : f % 3 == 1 ? sh_tri(x) : sh_saw(x);
            int k = (int)floor((v + 1.0) / 2.0 * n + 1e-9);  /* 1e-9: sin(pi) = 1e-16 must not depend on the libm */
            if (k > n - 1) k = n - 1;
            g_v[i] = -1.0 + 2.0 * k / (n - 1);
        }
        put(d + f * LFO_FRAME_LEN, NORM_NONE);
    }
}

/* 16 steps of semitones; -12 .. 12 maps to -1 .. 1, so the root is the center */
static void gen_arp(float *d) {
    static const signed char P[NF_ARP][16] = {
        {0, 4, 7, 12, 0, 4, 7, 12, 0, 4, 7, 12, 0, 4, 7, 12},     /* major up */
        {0, 3, 7, 12, 0, 3, 7, 12, 0, 3, 7, 12, 0, 3, 7, 12},     /* minor up */
        {0, 3, 7, 10, 12, 10, 7, 3, 0, 3, 7, 10, 12, 10, 7, 3},   /* up-down, minor 7th */
        {0, 12, 0, 12, 0, 12, 0, 12, -12, 0, -12, 0, 0, 12, 0, 12}, /* octaves */
        {0, 5, 7, 12, 0, 5, 7, 12, 0, 2, 7, 12, 0, 2, 7, 12},     /* sus4, then sus2 */
        {0},                                                      /* a fixed random walk on the minor pentatonic */
    };
    static const signed char PENTA[11] = {-12, -9, -7, -5, -2, 0, 3, 5, 7, 10, 12};
    for (int f = 0; f < NF_ARP; f++) {
        int semi[16];
        if (f == NF_ARP - 1) {
            uint32_t s = 0xa4b1u;
            int at = 5;
            for (int j = 0; j < 16; j++) {
                semi[j] = PENTA[at];
                at += (int)(xs32(&s) % 7) - 3;
                if (at < 0) at = -at;
                if (at > 10) at = 20 - at;
            }
        } else for (int j = 0; j < 16; j++) semi[j] = P[f][j];
        for (int i = 0; i < LFO_FRAME_LEN; i++) g_v[i] = semi[step_of((double)i / LFO_FRAME_LEN, 16)] / 12.0;
        put(d + f * LFO_FRAME_LEN, NORM_NONE);
    }
}

/* wow (harmonics 1 .. 5, more of the upper ones each frame) plus flutter (harmonics 18 .. 40); the peak rises with the
 * frame, so the morph is the amount: mild at 0.25, seasick at 1 */
static void gen_tape(float *d) {
    static const double PEAK[NF_TAPE] = {0.25, 0.4, 0.55, 0.7, 0.85, 1.0};
    double ph[41], mag[41], amp[41];
    uint32_t s = 0x7a9eu;
    for (int k = 1; k <= 40; k++) { ph[k] = 2.0 * M_PI * rnd01(&s); mag[k] = 0.5 + rnd01(&s); }
    ph[1] = 0.0;                                     /* the main wobble starts at 0 and rises */
    for (int f = 0; f < NF_TAPE; f++) {
        double sick = (double)f / (NF_TAPE - 1);
        for (int k = 1; k <= 40; k++) amp[k] = 0.0;
        amp[1] = 1.0;
        amp[2] = 0.15 + 0.45 * sick;
        amp[3] = 0.08 + 0.4 * sick;
        amp[4] = 0.3 * sick;
        amp[5] = 0.25 * sick;
        for (int k = 18; k <= 40; k++) amp[k] = (0.012 + 0.025 * sick) * mag[k];
        fourier(40, amp, ph);
        double pk = 0.0;
        for (int i = 0; i < LFO_FRAME_LEN; i++) pk = fmax(pk, fabs(g_v[i]));
        for (int i = 0; i < LFO_FRAME_LEN; i++) g_v[i] *= PEAK[f] / pk;
        put(d + f * LFO_FRAME_LEN, NORM_NONE);
    }
}

/* n wobs per cycle; each opens fast and closes slower (sin^2 of a skewed time); accents set the height */
static void gen_wobble(float *d) {
    static const int N[NF_WOBBLE] = {1, 2, 3, 4, 6, 8};
    static const double ACC[NF_WOBBLE][8] = {
        {1}, {1, 0.6}, {1, 0.6, 0.75}, {1, 0.55, 0.8, 0.55},
        {1, 0.5, 0.5, 0.85, 0.5, 0.65}, {1, 0.45, 0.7, 0.45, 0.9, 0.45, 0.7, 0.6},
    };
    for (int f = 0; f < NF_WOBBLE; f++) {
        int n = N[f];
        for (int i = 0; i < LFO_FRAME_LEN; i++) {
            double p = (double)i / LFO_FRAME_LEN * n;
            int j = step_of((double)i / LFO_FRAME_LEN, n);
            double sw = sin(M_PI * pow(p - j, 0.6));
            g_v[i] = -1.0 + 2.0 * ACC[f][j] * sw * sw;
        }
        put(d + f * LFO_FRAME_LEN, NORM_NONE);
    }
}

/* 8 gates per cycle in 4 pairs; the off-beat of each pair moves from 50 % to 75 % of the pair, and is softer */
static void gen_swing(float *d) {
    static const double SW[NF_SWING] = {0.50, 0.55, 0.60, 0.65, 0.70, 0.75};
    const double gate = 0.045;
    for (int f = 0; f < NF_SWING; f++) {
        for (int i = 0; i < LFO_FRAME_LEN; i++) {
            double x = (double)i / LFO_FRAME_LEN, u = x * 4.0 - step_of(x, 4), v = -1.0;   /* u: 0 .. 1 in the pair */
            if (u < gate * 4.0) v = 1.0;
            else if (u >= SW[f] && u < SW[f] + gate * 4.0) v = 0.3;
            g_v[i] = v;
        }
        put(d + f * LFO_FRAME_LEN, NORM_NONE);
    }
}

/* 16-step patterns: A accent, x normal, g ghost, . rest; each note is a gate of 60 % of a step; sparse to busy */
static void gen_funk(float *d) {
    static const char *P[NF_FUNK] = {
        "A..x..A...x..g..", "A..A..x.g.A.x.g.", "A..gx.gA.gx.Ag.x", "A.gx.gA.g.xg.Ag.",
        "x.gA.g.xA.g.x.Ag", "A.x.gA.x.gA.xg.x", "AgxgAgx.gxAgxg.A", "AgxAgxAgxAgxAgAx",
    };
    for (int f = 0; f < NF_FUNK; f++) {
        for (int i = 0; i < LFO_FRAME_LEN; i++) {
            double x = (double)i / LFO_FRAME_LEN;
            int s = step_of(x, 16);
            char c = P[f][s];
            double v = -1.0;
            if (x * 16.0 - s < 0.6) v = c == 'A' ? 1.0 : c == 'x' ? 0.35 : c == 'g' ? -0.45 : -1.0;
            g_v[i] = v;
        }
        put(d + f * LFO_FRAME_LEN, NORM_NONE);
    }
}

/* n repeats per cycle of an exponential fall from a peak to -1; each repeat a little lower */
static void gen_ratchet(float *d) {
    static const int N[NF_RATCHET] = {1, 2, 3, 4, 6, 8};
    for (int f = 0; f < NF_RATCHET; f++) {
        int n = N[f];
        for (int i = 0; i < LFO_FRAME_LEN; i++) {
            double p = (double)i / LFO_FRAME_LEN * n;
            int j = step_of((double)i / LFO_FRAME_LEN, n);
            double h = n > 1 ? 1.0 - 0.35 * j / (n - 1) : 1.0;
            double e = (exp(-4.0 * (p - j)) - exp(-4.0)) / (1.0 - exp(-4.0));
            g_v[i] = -1.0 + 2.0 * h * e;
        }
        put(d + f * LFO_FRAME_LEN, NORM_NONE);
    }
}

static void gen_fm(float *d) {                      /* sin(2 pi x + I sin(2 pi 2 x)), I = 0 .. 5 */
    for (int f = 0; f < NF_FM; f++) {
        double I = 5.0 * f / (NF_FM - 1);
        for (int i = 0; i < LFO_FRAME_LEN; i++) {
            double x = (double)i / LFO_FRAME_LEN;
            g_v[i] = sin(2.0 * M_PI * x + I * g_sin[(2 * i) % LFO_FRAME_LEN]);
        }
        put(d + f * LFO_FRAME_LEN, NORM_NONE);
    }
}

static void gen_sync(float *d) {                    /* a saw reset each cycle, running at r = 1 .. 4 times the rate */
    for (int f = 0; f < NF_SYNC; f++) {
        double r = 1.0 + 3.0 * f / (NF_SYNC - 1);
        for (int i = 0; i < LFO_FRAME_LEN; i++) {
            double u = r * i / LFO_FRAME_LEN;
            g_v[i] = sh_saw(u - floor(u));
        }
        put(d + f * LFO_FRAME_LEN, NORM_NONE);
    }
}

/* an ECG trace: P, Q, R, S, T as Gaussians in each beat; one fixed scale for every frame (from the 1-beat frame) */
static double ecg(double u) {
    static const double C[5] = {0.10, 0.20, 0.23, 0.26, 0.45}, W[5] = {0.025, 0.008, 0.010, 0.010, 0.040},
                        A[5] = {0.12, -0.14, 1.0, -0.28, 0.30};
    double v = 0.0;
    for (int j = 0; j < 5; j++) {
        double du = u - C[j];
        du -= floor(du + 0.5);                       /* wrapped to -0.5 .. 0.5, so each beat is periodic */
        v += A[j] * exp(-0.5 * du * du / (W[j] * W[j]));
    }
    return v;
}
static void gen_heart(float *d) {
    static const int N[NF_HEART] = {1, 2, 3, 4, 6};
    double lo = 0.0, hi = 0.0;
    for (int i = 0; i < 8 * LFO_FRAME_LEN; i++) { double v = ecg((double)i / (8 * LFO_FRAME_LEN)); lo = fmin(lo, v); hi = fmax(hi, v); }
    for (int f = 0; f < NF_HEART; f++) {
        for (int i = 0; i < LFO_FRAME_LEN; i++) {
            double u = (double)i / LFO_FRAME_LEN * N[f];
            g_v[i] = -1.0 + 2.0 * (ecg(u - floor(u)) - lo) / (hi - lo);
        }
        put(d + f * LFO_FRAME_LEN, NORM_NONE);
    }
}

static const struct { const char *name; int nf; void (*gen)(float *); } NEW_TABLES[] = {
    {"Curves", NF_CURVES, gen_curves},   {"Rhythm", NF_RHYTHM, gen_rhythm}, {"Harmonics", NF_HARM, gen_harmonics},
    {"Fold", NF_FOLD, gen_fold},         {"Bounce", NF_BOUNCE, gen_bounce}, {"Noise", NF_NOISE, gen_noise},
    {"S&H", NF_SH, gen_sh},              {"Drift", NF_DRIFT, gen_drift},    {"Chaos", NF_CHAOS, gen_chaos},
    {"Lorenz", NF_LORENZ, gen_lorenz},   {"Glitch", NF_GLITCH, gen_glitch}, {"8-Bit", NF_8BIT, gen_8bit},
    {"Arp", NF_ARP, gen_arp},            {"Tape", NF_TAPE, gen_tape},       {"Wobble", NF_WOBBLE, gen_wobble},
    {"Swing", NF_SWING, gen_swing},      {"Funk", NF_FUNK, gen_funk},       {"Ratchet", NF_RATCHET, gen_ratchet},
    {"FM", NF_FM, gen_fm},               {"Sync", NF_SYNC, gen_sync},       {"Heartbeat", NF_HEART, gen_heart},
};

static void build_tables(void) {
    float *d = g_data;
    int t = 0;
    const int L = LFO_FRAME_LEN;

    g_tables[t++] = (lfo_table_t){"Basic", NF_BASIC, d};
    for (int i = 0; i < L; i++) {
        double x = (double)i / L;
        d[i] = (float)sh_sine(x);
        d[L + i] = (float)sh_tri(x);
        d[2 * L + i] = (float)sh_saw(x);
        d[3 * L + i] = (float)sh_pulse(x, 0.5);
    }
    d += NF_BASIC * L;

    static const double W[NF_PULSE] = {0.5, 0.4, 0.3, 0.2, 0.1, 0.05};
    g_tables[t++] = (lfo_table_t){"Pulse", NF_PULSE, d};
    for (int f = 0; f < NF_PULSE; f++)
        for (int i = 0; i < L; i++) d[f * L + i] = (float)sh_pulse((double)i / L, W[f]);
    d += NF_PULSE * L;

    static const int N[NF_STEPS] = {2, 3, 4, 6, 8, 12, 16};
    g_tables[t++] = (lfo_table_t){"Steps", NF_STEPS, d};
    for (int f = 0; f < NF_STEPS; f++)
        for (int i = 0; i < L; i++) d[f * L + i] = (float)sh_steps((double)i / L, N[f]);
    d += NF_STEPS * L;

    /* smooth random: 8 harmonics with random phases and 1/k amplitudes, scaled to a peak of 1; a fixed seed */
    g_tables[t++] = (lfo_table_t){"Random", NF_RANDOM, d};
    uint32_t seed = 0x5eed1f0u;
    for (int f = 0; f < NF_RANDOM; f++) {
        double ph[8];
        for (int k = 0; k < 8; k++) ph[k] = 2.0 * M_PI * (xs32(&seed) / 4294967296.0);
        double peak = 0.0;
        for (int i = 0; i < L; i++) {
            double x = (double)i / L, v = 0.0;
            for (int k = 0; k < 8; k++) v += sin(2.0 * M_PI * (k + 1) * x + ph[k]) / (k + 1);
            d[f * L + i] = (float)v;
            if (fabs(v) > peak) peak = fabs(v);
        }
        for (int i = 0; i < L; i++) d[f * L + i] = (float)(d[f * L + i] / peak);
    }
    d += NF_RANDOM * L;

    static const double A[NF_ENV] = {0.02, 0.1, 0.25, 0.5, 0.75, 0.9, 0.98};
    g_tables[t++] = (lfo_table_t){"Envelope", NF_ENV, d};
    for (int f = 0; f < NF_ENV; f++)
        for (int i = 0; i < L; i++) d[f * L + i] = (float)sh_env((double)i / L, A[f]);
    d += NF_ENV * L;

    for (int i = 0; i < L; i++) g_sin[i] = sin(2.0 * M_PI * i / L);
    for (size_t k = 0; k < sizeof NEW_TABLES / sizeof NEW_TABLES[0]; k++) {
        g_tables[t++] = (lfo_table_t){NEW_TABLES[k].name, NEW_TABLES[k].nf, d};
        NEW_TABLES[k].gen(d);
        d += NEW_TABLES[k].nf * L;
    }

    g_ntables = t;
}

int lfo_tables_init(void) { pthread_once(&g_once, build_tables); return g_ntables; }
int lfo_table_count(void) { return g_ntables; }
const lfo_table_t *lfo_table(int i) { return i >= 0 && i < g_ntables ? &g_tables[i] : NULL; }

/* ---- reading ---- */

double lfo_frac(double x) {
    double f = x - floor(x);
    return f >= 1.0 ? 0.0 : f;      /* x just below an integer can round up to 1.0 */
}

static double read_frame(const float *fr, double phase) {
    double pos = phase * LFO_FRAME_LEN;
    int i0 = (int)pos;
    double f = pos - i0;
    if (i0 >= LFO_FRAME_LEN) { i0 = 0; f = 0.0; }
    int i1 = i0 + 1 == LFO_FRAME_LEN ? 0 : i0 + 1;
    return fr[i0] + (fr[i1] - fr[i0]) * f;
}

double lfo_read(const lfo_table_t *t, double phase, double morph) {
    if (!t || t->nframes < 1) return 0.0;
    phase = lfo_frac(phase);
    if (morph < 0.0) morph = 0.0;
    if (morph > 1.0) morph = 1.0;
    double m = morph * (t->nframes - 1);
    int k0 = (int)m;
    if (k0 > t->nframes - 1) k0 = t->nframes - 1;
    double fm = m - k0;
    double a = read_frame(t->data + (size_t)k0 * LFO_FRAME_LEN, phase);
    if (fm <= 0.0 || k0 + 1 >= t->nframes) return a;
    double b = read_frame(t->data + (size_t)(k0 + 1) * LFO_FRAME_LEN, phase);
    return a + (b - a) * fm;
}

/* ---- the LFO ---- */

static double clamp(double x, double lo, double hi) { return x < lo ? lo : x > hi ? hi : x; }

void lfo_init(lfo_t *l, double sr) {
    *l = (lfo_t){0};
    l->sr = sr;
    l->sync = LFO_SYNC_FREE;
    l->free_s = 1.0;
    l->tc_num = 1; l->tc_den = 1;
    l->depth = 1.0;
    l->center = 0.5;
    l->sync_out = -1;
    l->out = 0.5;
}

void lfo_set_sync(lfo_t *l, int sync) {
    if (sync < 0 || sync >= LFO_SYNC_COUNT || sync == l->sync) return;
    l->sync = sync;
    l->anchor_pf = 0.0;             /* Free mode anchors at the current phase on its next update */
}
void lfo_set_free_period(lfo_t *l, double s) { if (s > 0.0) l->free_s = s; }
void lfo_set_free_hz(lfo_t *l, double hz) { if (hz > 0.0) l->free_s = 1.0 / hz; }
void lfo_set_tempo_cycle(lfo_t *l, int num, int den) { if (num > 0 && den > 0) { l->tc_num = num; l->tc_den = den; } }
void lfo_set_phase_offset(lfo_t *l, double off) { l->phase_offset = lfo_frac(off); }
void lfo_set_morph(lfo_t *l, double m) { l->morph = clamp(m, 0.0, 1.0); }
void lfo_set_scan(lfo_t *l, int mode, int cycles, double range, int shape) {
    l->scan_mode = mode >= 0 && mode < LFO_SCAN_COUNT ? mode : LFO_SCAN_OFF;
    l->scan_cycles = cycles >= 1 ? cycles : 1;
    l->scan_range = clamp(range, 0.0, 1.0);
    l->scan_shape = shape == LFO_SCAN_WRAP ? LFO_SCAN_WRAP : LFO_SCAN_BOUNCE;
}

double lfo_scan_pos(double morph, double cyc, int mode, int cycles, double range, int shape) {
    return lfo_scan_pos_seed(morph, cyc, mode, cycles, range, shape, 0);
}
double lfo_scan_pos_seed(double morph, double cyc, int mode, int cycles, double range, int shape, unsigned seed) {
    morph = clamp(morph, 0.0, 1.0);
    if (mode == LFO_SCAN_OFF || range <= 0.0 || cycles < 1) return morph;
    double s;
    if (mode == LFO_SCAN_SMOOTH) {
        double p = lfo_frac(cyc / cycles);
        s = shape == LFO_SCAN_WRAP ? p : p < 0.5 ? 2.0 * p : 2.0 - 2.0 * p;
    } else if (mode == LFO_SCAN_RANDOM) {
        s = lfo_rnd01(seed, (int64_t)floor(cyc));       /* a new Position each cycle (0.5 stage 3) */
    } else {
        double k = fmod(floor(cyc), (double)cycles);  /* the step of this cycle, 0 .. cycles - 1 */
        if (k < 0.0) k += cycles;
        if (shape == LFO_SCAN_WRAP) s = cycles > 1 ? k / (cycles - 1) : 0.0;
        else { double p = k / cycles; s = p < 0.5 ? 2.0 * p : 2.0 - 2.0 * p; }
    }
    double x = morph + clamp(range, 0.0, 1.0) * s;
    if (x > 1.0) x = shape == LFO_SCAN_WRAP ? x - 1.0 : 2.0 - x;
    return clamp(x, 0.0, 1.0);
}
void lfo_set_scan_seed(lfo_t *l, unsigned seed) { l->scan_seed = seed; }
double lfo_scale(double wave, double depth, double center) { return clamp(center + 0.5 * depth * wave, 0.0, 1.0); }
void lfo_set_depth(lfo_t *l, double d) { l->depth = clamp(d, -1.0, 1.0); }
void lfo_set_center(lfo_t *l, double c) { l->center = clamp(c, 0.0, 1.0); }
void lfo_set_table(lfo_t *l, const lfo_table_t *t) { l->table = t; }
void lfo_reset_phase(lfo_t *l, double ph) { l->reset_pending = 1; l->reset_ph = lfo_frac(ph); }
void lfo_set_scan_run_on(lfo_t *l, int on) { l->scan_run_on = on != 0; }
void lfo_set_cycle_start(lfo_t *l, double beats) { l->cyc_start = beats; }

double lfo_period_seconds(const lfo_t *l, double bpm) {
    if (l->sync == LFO_SYNC_FREE) return l->free_s;
    if (bpm <= 0.0) return 0.0;
    return (double)l->tc_num / l->tc_den * 60.0 / bpm;
}

/* fmod is exact, so the only rounding is the last division: the error does not grow with the frame count */
static double free_phase(const lfo_t *l) {
    return lfo_frac(l->anchor_ph + fmod((double)(l->frames - l->anchor_f), l->anchor_pf) / l->anchor_pf);
}

/* the cycle count: only the integer part matters (the scan's step), the phase comes from free_phase() */
static double free_cycles(const lfo_t *l) {
    return l->anchor_cyc + (double)(l->frames - l->anchor_f) / l->anchor_pf;
}

/* the Run On chain's cycle count (Free mode) */
static double run_cycles(const lfo_t *l) {
    return l->run_cyc0 + (double)(l->frames - l->run_f) / l->run_pf;
}

/* returns 1 and sets *base, *cyc and *run, or 0 to hold */
static int base_phase(lfo_t *l, const lfo_host_t *h, double *base, double *cyc, double *run) {
    switch (l->sync) {
    case LFO_SYNC_FREE: {
        double pf = l->free_s * l->sr;
        /* the Run On chain anchors with the main chain and follows a new rate, but a reset does not move it. Anchored
         * at the same frame with the same count, the two give the same numbers until the first reset. */
        if (l->run_pf <= 0.0 || l->anchor_pf <= 0.0) {
            l->run_f = l->frames; l->run_cyc0 = l->have_out ? l->run_base : 0.0; l->run_pf = pf;
        } else if (pf != l->run_pf) {
            l->run_cyc0 = run_cycles(l); l->run_f = l->frames; l->run_pf = pf;
        }
        if (l->reset_pending) {                     /* a reset also restarts the scan */
            l->anchor_f = l->frames; l->anchor_ph = l->reset_ph; l->anchor_cyc = l->reset_ph; l->anchor_pf = pf;
            l->reset_pending = 0;
        } else if (l->anchor_pf <= 0.0) {
            l->anchor_f = l->frames; l->anchor_ph = l->have_out ? l->base_ph : 0.0;
            l->anchor_cyc = l->have_out ? l->base_cyc : 0.0; l->anchor_pf = pf;
        } else if (pf != l->anchor_pf) {            /* a new rate: keep the phase and the cycle count where they are */
            l->anchor_cyc = free_cycles(l); l->anchor_ph = free_phase(l); l->anchor_f = l->frames; l->anchor_pf = pf;
        }
        *base = free_phase(l);
        *cyc = free_cycles(l);
        *run = run_cycles(l);
        return 1;
    }
    case LFO_SYNC_TEMPO: {
        l->reset_pending = 0;
        if (!h || h->ppq < 0.0) return 0;
        /* cycles = (ppq - cycle start) * den / num; fmod is exact, so a long song position adds no error. The cycle
         * start is 0 until a trigger, and then x is the song position itself. */
        double x = h->ppq - l->cyc_start;
        *base = lfo_frac(fmod(x * l->tc_den, (double)l->tc_num) / l->tc_num);
        *cyc = x * l->tc_den / l->tc_num;
        *run = h->ppq * l->tc_den / l->tc_num;
        return 1;
    }
    }
    return 0;
}

double lfo_update(lfo_t *l, const lfo_host_t *h) {
    double base, cyc, run;
    if (base_phase(l, h, &base, &cyc, &run)) {
        l->base_ph = base; l->base_cyc = cyc; l->run_base = run; l->have_out = 1; l->sync_out = l->sync;
    }
    if (h && h->bpm > 0.0) l->last_bpm = h->bpm;
    /* when held, the phase stays and the shape settings still apply */
    double x = l->base_ph + l->phase_offset;
    l->phase = lfo_frac(x);
    /* the cycles heard: whole cycles from base_cyc (base_cyc - base_ph is an integer, up to rounding), plus the wrap
     * that the offset adds, plus the phase. Its integer part steps exactly where the phase wraps. */
    double whole = floor(l->base_cyc - l->base_ph + 0.5) + floor(x);
    if (x - floor(x) >= 1.0 || (l->phase == 0.0 && x - floor(x) > 0.5)) whole += 1.0;  /* lfo_frac rounded up */
    l->cyc = whole + l->phase;
    l->whole = (int64_t)floor(l->base_cyc - l->base_ph + 0.5);
    l->run_cyc = l->cyc + (l->run_base - l->base_cyc);  /* + 0 exactly until a trigger moves one clock */
    l->pos = lfo_scan_pos_seed(l->morph, l->scan_run_on ? l->run_cyc : l->cyc, l->scan_mode, l->scan_cycles,
                               l->scan_range, l->scan_shape, l->scan_seed);
    l->wave = lfo_read(l->table, l->phase, l->pos);
    l->out = lfo_scale(l->wave, l->depth, l->center);
    return l->out;
}

void lfo_advance(lfo_t *l, uint64_t n) { l->frames += n; }

/* ---- the per destination value chain (0.5) ---- */

double lfo_ratio_phase(int64_t W, double f, int p, int q) {
    if (p < 1) p = 1;
    if (q < 1) q = 1;
    int64_t m = W % q;
    if (m < 0) m += q;
    return lfo_frac(((double)m * p + f * p) / q);
}

double lfo_curve(double v, double curve) {
    double k = 8.0 * curve / 100.0;
    if (k == 0.0) return v;
    return clamp(expm1(k * clamp(v, 0.0, 1.0)) / expm1(k), 0.0, 1.0);
}

double lfo_minmax(double v, double mn, double mx, int scale) {
    double lo = mn < mx ? mn : mx, hi = mn < mx ? mx : mn;
    return scale ? lo + clamp(v, 0.0, 1.0) * (hi - lo) : clamp(v, lo, hi);
}

double lfo_quant_levels(double v, int n, double lo, double hi) {
    if (n < 2) return v;
    if (hi <= lo) return lo;
    double s = (hi - lo) / (n - 1);
    return clamp(lo + round((clamp(v, lo, hi) - lo) / s) * s, lo, hi);
}

double lfo_quant_semi(double v, int r, double lo, double hi) {
    if (r < 1) r = 1;
    double n2 = 2.0 * r;
    double k = round((clamp(v, 0.0, 1.0) - 0.5) * n2);
    double kmin = ceil((lo - 0.5) * n2 - 1e-9), kmax = floor((hi - 0.5) * n2 + 1e-9);
    if (kmin < -r) kmin = -r;
    if (kmax > r) kmax = r;
    if (kmin > kmax) return clamp(clamp(0.5 + k / n2, 0.0, 1.0), lo, hi);   /* no grid level inside (spec 3.3) */
    k = k < kmin ? kmin : k > kmax ? kmax : k;
    return clamp(0.5 + k / n2, 0.0, 1.0);
}

double lfo_quant_full(double v, int n, double lo, double hi) {
    if (n < 2) return v;
    double m = n - 1;
    double k = round(clamp(v, 0.0, 1.0) * m);
    double kmin = ceil(lo * m - 1e-9), kmax = floor(hi * m + 1e-9);
    if (kmin > kmax) return clamp(k / m, lo, hi);       /* no level inside: the nearest, held in lo .. hi */
    k = k < kmin ? kmin : k > kmax ? kmax : k;
    return k / m;
}

/* ---- 0.5 stage 3: the shape of the time and the random line ---- */

double lfo_steps(double t, int n) {
    if (n < 2) return t;
    double k = floor(t * n);
    if (k >= n) k = n - 1;
    if (k < 0) k = 0;
    return k / n;
}

double lfo_skew(double t, double s) {
    if (s == 0.5) return t;
    if (t < s) return 0.5 * t / s;                      /* s > t >= 0 here, so s > 0 */
    return s >= 1.0 ? 0.5 : 0.5 + 0.5 * (t - s) / (1.0 - s);
}

static uint64_t mix64(uint64_t z) {
    z += 0x9E3779B97F4A7C15ull;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}
uint64_t lfo_hash3(uint64_t a, uint64_t b, uint64_t c) { return mix64(mix64(mix64(a) ^ b) ^ c); }

/* the two uses of the seed draw from different hashes: the scan (salt 2) and the random line (salt 1) */
#define SALT_LINE 1ull
#define SALT_SCAN 2ull
static double u01(uint64_t h) { return (double)(h >> 11) * (1.0 / 9007199254740992.0); }   /* 53 bits: 0 .. 1 */
double lfo_rnd01(unsigned seed, int64_t cyc) { return u01(lfo_hash3(SALT_SCAN << 32 | seed, (uint64_t)cyc, 0)); }
static double line_step(unsigned seed, int64_t cyc, int k) {
    return 2.0 * u01(lfo_hash3(SALT_LINE << 32 | seed, (uint64_t)cyc, (uint64_t)k)) - 1.0;
}

double lfo_rnd_line(unsigned seed, int64_t cyc, double t, int steps, int smooth, double variance) {
    if (steps < 1) steps = 1;
    variance = clamp(variance, 0.0, 1.0);
    double x = clamp(t, 0.0, 1.0) * steps;
    int k = (int)x;
    if (k >= steps) k = steps - 1;
    double a = variance * line_step(seed, cyc, k);
    if (!smooth) return a;
    double b = variance * (k + 1 < steps ? line_step(seed, cyc, k + 1) : line_step(seed, cyc + 1, 0));
    return a + (b - a) * 0.5 * (1.0 - cos(M_PI * (x - k)));
}

int lfo_song_event(double last_ppq, int last_playing, double last_beats, double ppq, int playing) {
    if (playing && !last_playing) return LFO_SONG_PLAY;
    if (!playing && last_playing) return LFO_SONG_STOP;
    if (ppq < 0.0 || last_ppq < 0.0) return LFO_SONG_NONE;
    if (playing) return fabs(ppq - (last_ppq + last_beats)) > LFO_JUMP_BEATS ? LFO_SONG_JUMP : LFO_SONG_NONE;
    return fabs(ppq - last_ppq) > 1e-6 ? LFO_SONG_LOCATE : LFO_SONG_NONE;
}

/* ---- 0.5.8 (stage 4, the TRIG tab) ---- */

double lfo_grid_next(double ppq, double step) {
    if (step <= 0.0) return ppq;
    return ceil((ppq - 1e-9) / step) * step;
}

double lfo_grid_last(double ppq, double step) {
    if (step <= 0.0) return ppq;
    return floor((ppq + 1e-9) / step) * step;
}

double lfo_delay_factor(double t, double delay, double fade) {
    if (delay <= 0.0 && fade == 0.0) return 1.0;
    if (t < 0.0) t = 0.0;
    if (delay > 0.0 && t < delay) return 0.0;
    if (fade == 0.0) return 1.0;
    double u = t - (delay > 0.0 ? delay : 0.0), f = fabs(fade);
    double r = u >= f ? 1.0 : u / f;
    return fade < 0.0 ? r : 1.0 - r;
}
