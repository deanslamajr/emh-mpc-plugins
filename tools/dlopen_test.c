/* Load a BUILT plugin the way MPC does: dlopen into a process whose threads already run, then call its entry point
 * (offline, Linux; the device build is aarch64, so run it on linux/arm64). The other offline tests link the wrapper
 * into the test program, so they cannot see a load failure. On 2026-12-01 Mod Runner did not load on the device: an
 * initial-exec thread-local variable (kit patch 07) put its 32 KB TLS block in the static TLS reserve, which is too
 * small for that, and dlopen failed. tools/check_static_tls.py checks the file for that; this test loads it.
 *
 * Steps: 4 threads start and wait; dlopen(RTLD_NOW); VSTPluginMain; effOpen; a thread named "MPC 3 Main" and one
 * named "dlopen-other" each read every parameter's name and value text (opcodes 8 and 7, the kit's PAGE_SIGNAL path);
 * effClose; dlclose. Prints "ok" or "FAIL" lines; exit 1 on a failure.
 *   gcc -O1 -std=gnu11 tools/dlopen_test.c -ldl -lpthread -o dlopen_test && ./dlopen_test build/aarch64/<plugin>.so */
#include <dlfcn.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/prctl.h>

typedef struct AEffect AEffect;
typedef intptr_t (*cb)(AEffect *, int32_t, int32_t, intptr_t, void *, float);
struct AEffect { int32_t magic; intptr_t (*d)(AEffect *, int32_t, int32_t, intptr_t, void *, float);
    void *p; void (*setP)(AEffect *, int32_t, float); float (*getP)(AEffect *, int32_t);
    int32_t np, npar, ni, no, flags; intptr_t r1, r2; int32_t a, b, c; float io; void *obj, *user; int32_t uid, ver;
    void (*pr)(AEffect *, float **, float **, int32_t); void *pdr; char f[56]; };

static int fails;
#define CHECK(c, ...) do { printf("%s dlopen: ", (c) ? "ok  " : "FAIL"); printf(__VA_ARGS__); printf("\n"); \
                           if (!(c)) fails++; } while (0)

static intptr_t host(AEffect *e, int32_t op, int32_t i, intptr_t v, void *p, float o) {
    (void)e; (void)i; (void)v; (void)p; (void)o;
    return op == 1 ? 2400 : 0;   /* audioMasterVersion; everything else (also getTime) 0 */
}

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static int done;
static void *idle(void *arg) {   /* threads that exist before the load, as in MPC */
    (void)arg;
    pthread_mutex_lock(&mu);
    while (!done) pthread_cond_wait(&cv, &mu);
    pthread_mutex_unlock(&mu);
    return NULL;
}

typedef struct { AEffect *e; const char *name; int read; } reader_t;
static void *reader(void *arg) {   /* names itself first: the wrapper asks a thread for its name at its first call */
    reader_t *r = arg;
    prctl(PR_SET_NAME, (unsigned long)r->name, 0, 0, 0);
    char buf[256];
    for (int i = 0; i < r->e->npar; i++) {
        memset(buf, 0, sizeof buf); r->e->d(r->e, 8, i, 0, buf, 0); r->read++;   /* effGetParamName */
        memset(buf, 0, sizeof buf); r->e->d(r->e, 7, i, 0, buf, 0); r->read++;   /* effGetParamDisplay */
    }
    return NULL;
}

int main(int argc, char **argv) {
    if (argc != 2) { fprintf(stderr, "usage: %s <plugin.so>\n", argv[0]); return 2; }
    pthread_t th[4];
    for (int i = 0; i < 4; i++) pthread_create(&th[i], NULL, idle, NULL);
    void *h = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    CHECK(h != NULL, "dlopen(RTLD_NOW) with 4 threads running: %s", h ? argv[1] : dlerror());
    if (h) {
        AEffect *(*entry)(cb) = (AEffect *(*)(cb))dlsym(h, "VSTPluginMain");
        CHECK(entry != NULL, "the entry point VSTPluginMain is exported");
        AEffect *e = entry ? entry(host) : NULL;
        CHECK(e && e->magic == 0x56737450, "VSTPluginMain returns an effect ('VstP'), %d parameters", e ? e->npar : -1);
        if (e && e->magic == 0x56737450) {
            e->d(e, 0, 0, 0, NULL, 0);   /* effOpen */
            reader_t r[2] = {{e, "MPC 3 Main", 0}, {e, "dlopen-other", 0}};
            pthread_t rt[2];
            for (int i = 0; i < 2; i++) pthread_create(&rt[i], NULL, reader, &r[i]);
            for (int i = 0; i < 2; i++) pthread_join(rt[i], NULL);
            CHECK(r[0].read == 2 * e->npar && r[1].read == 2 * e->npar,
                  "\"MPC 3 Main\" and another thread read the names and value texts of all %d parameters", e->npar);
            e->d(e, 1, 0, 0, NULL, 0);   /* effClose */
        }
        dlclose(h);
    }
    pthread_mutex_lock(&mu); done = 1; pthread_cond_broadcast(&cv); pthread_mutex_unlock(&mu);
    for (int i = 0; i < 4; i++) pthread_join(th[i], NULL);
    printf("%s\n", fails ? "dlopen test FAILED" : "dlopen test PASSED");
    return fails ? 1 : 0;
}
