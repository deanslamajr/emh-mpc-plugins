/* Test stand-in for libasound.so.2: the six snd_seq calls the plugin loads. It keeps every sent event and every client
 * name in memory. The test reaches them with dlopen("libasound.so.2") (the same handle the plugin got) and the
 * fake_* functions below. */
#include <stdlib.h>
#include <string.h>
typedef struct {
    unsigned char type, flags, tag, queue; unsigned int sec, nsec; unsigned char sc, sp, dc, dp;
    unsigned char ch, u1, u2, u3; unsigned int param; int value;
} ev_t;
_Static_assert(sizeof(ev_t) == 28, "snd_seq_event_t layout");
#define MAXE (1 << 20)
static ev_t evs[MAXE];
static int nev, clients = 128;
static char names[64][64];
static int nnames;
int snd_seq_open(void **h, const char *name, int streams, int mode) { (void)name; (void)streams; (void)mode; *h = malloc(8); return 0; }
int snd_seq_close(void *h) { free(h); return 0; }
int snd_seq_set_client_name(void *h, const char *n) {
    (void)h;
    if (nnames < 64) { strncpy(names[nnames], n, 63); nnames++; }
    return 0;
}
int snd_seq_client_id(void *h) { (void)h; return clients++; }
int snd_seq_create_simple_port(void *h, const char *n, unsigned c, unsigned t) { (void)h; (void)n; (void)c; (void)t; return 0; }
int snd_seq_event_output_direct(void *h, ev_t *e) { (void)h; if (nev < MAXE) evs[nev++] = *e; return 28; }
const ev_t *fake_events(int *n) { *n = nev; return evs; }
const char *fake_client_name(int i) { return i >= 0 && i < nnames ? names[i] : NULL; }
int fake_client_count(void) { return nnames; }
