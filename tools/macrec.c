/* macrec: record audio from a CoreAudio input on the Mac (for example the MPC's USB audio) to a WAV file, with the
 * real time of each buffer. The audio observer of session A: tools/analyze_audio.py compares the recording with the
 * values in swlt.log. The real times use the same clock as tools/maclog (the Mac's wall clock), so a recording, a Mac
 * MIDI log and swlt.log (through its HB lines) line up.
 *
 * Build: clang -O2 -o build/macrec tools/macrec.c -framework AudioToolbox -framework CoreAudio -framework CoreFoundation
 * Run:   build/macrec --list                                  the input devices, their channels and sample rates
 *        build/macrec <out.wav> <device name part> [--ch 1,2] [--seconds N]      (stop with Ctrl-C, or after N s)
 *        build/macrec --selftest <out.wav>                    a 1 s test tone through the same writer, no device
 * Files: <out.wav>, 16-bit PCM with the chosen channels (default 1,2), and <out.wav>.txt with these lines:
 *        # macrec device="<name>" uid="<uid>" sr=<Hz> device_channels=<n> channels=1,2 rt=<start>
 *        BUF rt=<epoch seconds of the buffer's first frame> frame=<index of that frame> n=<frames>
 *        # macrec stopped rt=<epoch> frames=<n> clipped=<samples> clock_drift_ms=<host clock against the wall clock>
 *        rt comes from the buffer's host time stamp (when CoreAudio gives one), mapped to the wall clock at the start.
 * Nothing here talks to the MPC: it reads what the Mac's audio input receives. */
#include <AudioToolbox/AudioToolbox.h>
#include <CoreAudio/CoreAudio.h>
#include <mach/mach_time.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <unistd.h>

#define NBUF 8
#define BUF_FRAMES 1024
#define MAXCH 64

static FILE *wav, *side;
static int chans[MAXCH], nch, dev_ch;
static long long frames_written, clipped;
static double host_to_s, wall_minus_host;
static volatile sig_atomic_t stop;

static double wall_now(void) { struct timeval tv; gettimeofday(&tv, NULL); return tv.tv_sec + tv.tv_usec * 1e-6; }
static double host_now(void) { return mach_absolute_time() * host_to_s; }
static void on_signal(int s) { (void)s; stop = 1; }

static void put16(FILE *f, unsigned v) { fputc(v & 255, f); fputc(v >> 8 & 255, f); }
static void put32(FILE *f, unsigned v) { put16(f, v & 0xFFFF); put16(f, v >> 16); }
static void wav_header(FILE *f, int sr, int ch, unsigned data_bytes) {
    fseek(f, 0, SEEK_SET);
    fwrite("RIFF", 1, 4, f); put32(f, 36 + data_bytes); fwrite("WAVEfmt ", 1, 8, f);
    put32(f, 16); put16(f, 1); put16(f, ch); put32(f, sr); put32(f, sr * ch * 2); put16(f, ch * 2); put16(f, 16);
    fwrite("data", 1, 4, f); put32(f, data_bytes);
    fseek(f, 0, SEEK_END);
}

/* writes n frames of interleaved float samples with `stride` channels per frame; keeps the chosen channels */
static void write_frames(const float *x, int n, int stride, double rt) {
    fprintf(side, "BUF rt=%.6f frame=%lld n=%d\n", rt, frames_written, n);
    for (int i = 0; i < n; i++)
        for (int c = 0; c < nch; c++) {
            float v = x[(size_t)i * stride + chans[c]] * 32767.0f;
            if (v > 32767.0f) { v = 32767.0f; clipped++; }
            if (v < -32768.0f) { v = -32768.0f; clipped++; }
            short s = (short)lrintf(v);
            fwrite(&s, 2, 1, wav);
        }
    frames_written += n;
}

static void input_cb(void *ud, AudioQueueRef q, AudioQueueBufferRef b, const AudioTimeStamp *ts, UInt32 npk,
                     const AudioStreamPacketDescription *pd) {
    (void)ud; (void)npk; (void)pd;
    int n = (int)(b->mAudioDataByteSize / (sizeof(float) * dev_ch));
    double rt = (ts && (ts->mFlags & kAudioTimeStampHostTimeValid)) ? ts->mHostTime * host_to_s + wall_minus_host : wall_now();
    if (n > 0 && !stop) write_frames(b->mAudioData, n, dev_ch, rt);
    if (!stop) AudioQueueEnqueueBuffer(q, b, 0, NULL);
}

static int prop_string(AudioObjectID id, AudioObjectPropertySelector sel, char *out, int len) {
    AudioObjectPropertyAddress a = {sel, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    CFStringRef s = NULL; UInt32 sz = sizeof s;
    out[0] = 0;
    if (AudioObjectGetPropertyData(id, &a, 0, NULL, &sz, &s) || !s) return 0;
    CFStringGetCString(s, out, len, kCFStringEncodingUTF8);
    CFRelease(s);
    return 1;
}
static int input_channels(AudioObjectID id) {
    AudioObjectPropertyAddress a = {kAudioDevicePropertyStreamConfiguration, kAudioObjectPropertyScopeInput, kAudioObjectPropertyElementMain};
    UInt32 sz = 0;
    if (AudioObjectGetPropertyDataSize(id, &a, 0, NULL, &sz) || !sz) return 0;
    AudioBufferList *bl = malloc(sz);
    int n = 0;
    if (bl && !AudioObjectGetPropertyData(id, &a, 0, NULL, &sz, bl))
        for (UInt32 i = 0; i < bl->mNumberBuffers; i++) n += (int)bl->mBuffers[i].mNumberChannels;
    free(bl);
    return n;
}
static double nominal_rate(AudioObjectID id) {
    AudioObjectPropertyAddress a = {kAudioDevicePropertyNominalSampleRate, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    Float64 r = 0; UInt32 sz = sizeof r;
    AudioObjectGetPropertyData(id, &a, 0, NULL, &sz, &r);
    return r;
}
static void channel_name(AudioObjectID id, int ch, char *out, int len) {
    AudioObjectPropertyAddress a = {kAudioObjectPropertyElementName, kAudioObjectPropertyScopeInput, (AudioObjectPropertyElement)ch};
    CFStringRef s = NULL; UInt32 sz = sizeof s;
    out[0] = 0;
    if (!AudioObjectGetPropertyData(id, &a, 0, NULL, &sz, &s) && s) { CFStringGetCString(s, out, len, kCFStringEncodingUTF8); CFRelease(s); }
}
static int devices(AudioObjectID *ids, int max) {
    AudioObjectPropertyAddress a = {kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    UInt32 sz = 0;
    if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &a, 0, NULL, &sz)) return 0;
    int n = (int)(sz / sizeof(AudioObjectID));
    if (n > max) n = max;
    sz = (UInt32)(n * sizeof(AudioObjectID));
    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, 0, NULL, &sz, ids)) return 0;
    return n;
}

static int list(void) {
    AudioObjectID ids[64];
    int n = devices(ids, 64);
    for (int i = 0; i < n; i++) {
        int ch = input_channels(ids[i]);
        if (!ch) continue;
        char name[256], uid[256], cn[128];
        prop_string(ids[i], kAudioObjectPropertyName, name, sizeof name);
        prop_string(ids[i], kAudioDevicePropertyDeviceUID, uid, sizeof uid);
        printf("\"%s\" uid=\"%s\" inputs=%d sr=%.0f\n", name, uid, ch, nominal_rate(ids[i]));
        for (int c = 1; c <= ch; c++) {
            channel_name(ids[i], c, cn, sizeof cn);
            if (cn[0]) printf("  input %d: %s\n", c, cn);
        }
    }
    return 0;
}

static int open_files(const char *path) {
    char sp[1024];
    snprintf(sp, sizeof sp, "%s.txt", path);
    wav = fopen(path, "wb");
    side = fopen(sp, "w");
    if (!wav || !side) { perror(wav ? sp : path); return 0; }
    return 1;
}
static void close_files(int sr) {
    wav_header(wav, sr, nch, (unsigned)(frames_written * nch * 2));
    fclose(wav);
    double drift = (wall_now() - host_now() - wall_minus_host) * 1000.0;
    fprintf(side, "# macrec stopped rt=%.6f frames=%lld clipped=%lld clock_drift_ms=%.3f\n", wall_now(), frames_written, clipped, drift);
    fclose(side);
}

static int parse_ch(const char *s) {
    nch = 0;
    for (const char *p = s; *p && nch < MAXCH;) {
        int c = atoi(p);
        if (c < 1) return 0;
        chans[nch++] = c - 1;
        p = strchr(p, ',');
        if (!p) break;
        p++;
    }
    return nch;
}

int main(int argc, char **argv) {
    mach_timebase_info_data_t tb; mach_timebase_info(&tb);
    host_to_s = (double)tb.numer / tb.denom * 1e-9;
    wall_minus_host = wall_now() - host_now();
    if (argc >= 2 && !strcmp(argv[1], "--list")) return list();
    if (argc >= 3 && !strcmp(argv[1], "--selftest")) {
        /* 1 s of a 1 kHz sine on channel 1 and its inverse on channel 2, in 10 buffers, through write_frames() */
        if (!open_files(argv[2])) return 1;
        nch = 2; chans[0] = 0; chans[1] = 1; dev_ch = 2;
        fprintf(side, "# macrec device=\"selftest\" uid=\"selftest\" sr=44100 device_channels=2 channels=1,2 rt=%.6f\n", wall_now());
        wav_header(wav, 44100, nch, 0);
        static float buf[4410 * 2];
        double t0 = wall_now();
        for (int k = 0; k < 10; k++) {
            for (int i = 0; i < 4410; i++) {
                double t = (k * 4410 + i) / 44100.0;
                buf[2 * i] = (float)(0.5 * sin(2 * M_PI * 1000 * t));
                buf[2 * i + 1] = -buf[2 * i];
            }
            write_frames(buf, 4410, 2, t0 + k * 0.1);
        }
        close_files(44100);
        return 0;
    }
    if (argc < 3) {
        fprintf(stderr, "usage: %s --list | <out.wav> <device name part> [--ch 1,2] [--seconds N] | --selftest <out.wav>\n", argv[0]);
        return 2;
    }
    const char *path = argv[1], *want = argv[2];
    double seconds = 0;
    parse_ch("1,2");
    for (int i = 3; i + 1 < argc; i += 2) {
        if (!strcmp(argv[i], "--ch") && !parse_ch(argv[i + 1])) { fprintf(stderr, "bad --ch %s\n", argv[i + 1]); return 2; }
        if (!strcmp(argv[i], "--seconds")) seconds = atof(argv[i + 1]);
    }
    AudioObjectID ids[64], dev = 0;
    int n = devices(ids, 64);
    char name[256] = "", uid[256] = "";
    for (int i = 0; i < n && !dev; i++) {
        prop_string(ids[i], kAudioObjectPropertyName, name, sizeof name);
        if (strstr(name, want) && input_channels(ids[i]) > 0) { dev = ids[i]; prop_string(dev, kAudioDevicePropertyDeviceUID, uid, sizeof uid); }
    }
    if (!dev) { fprintf(stderr, "no input device matches \"%s\" (see --list)\n", want); return 1; }
    dev_ch = input_channels(dev);
    for (int c = 0; c < nch; c++) if (chans[c] >= dev_ch) { fprintf(stderr, "channel %d: the device has %d inputs\n", chans[c] + 1, dev_ch); return 1; }
    int sr = (int)lround(nominal_rate(dev));
    AudioStreamBasicDescription fmt = {0};
    fmt.mSampleRate = sr; fmt.mFormatID = kAudioFormatLinearPCM;
    fmt.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
    fmt.mChannelsPerFrame = (UInt32)dev_ch; fmt.mBitsPerChannel = 32; fmt.mFramesPerPacket = 1;
    fmt.mBytesPerFrame = fmt.mBytesPerPacket = (UInt32)(4 * dev_ch);
    AudioQueueRef q;
    OSStatus st = AudioQueueNewInput(&fmt, input_cb, NULL, CFRunLoopGetCurrent(), kCFRunLoopCommonModes, 0, &q);
    if (st) { fprintf(stderr, "AudioQueueNewInput failed: %d\n", (int)st); return 1; }
    CFStringRef cuid = CFStringCreateWithCString(NULL, uid, kCFStringEncodingUTF8);
    st = AudioQueueSetProperty(q, kAudioQueueProperty_CurrentDevice, &cuid, sizeof cuid);
    CFRelease(cuid);
    if (st) { fprintf(stderr, "cannot select the device: %d\n", (int)st); return 1; }
    if (!open_files(path)) return 1;
    char cl[256] = ""; int cp = 0;
    for (int c = 0; c < nch; c++) cp += snprintf(cl + cp, sizeof cl - cp, "%s%d", c ? "," : "", chans[c] + 1);
    fprintf(side, "# macrec device=\"%s\" uid=\"%s\" sr=%d device_channels=%d channels=%s rt=%.6f\n", name, uid, sr, dev_ch, cl, wall_now());
    wav_header(wav, sr, nch, 0);
    for (int i = 0; i < NBUF; i++) {
        AudioQueueBufferRef b;
        AudioQueueAllocateBuffer(q, (UInt32)(BUF_FRAMES * 4 * dev_ch), &b);
        AudioQueueEnqueueBuffer(q, b, 0, NULL);
    }
    signal(SIGINT, on_signal); signal(SIGTERM, on_signal);
    st = AudioQueueStart(q, NULL);
    if (st) { fprintf(stderr, "AudioQueueStart failed: %d (on macOS, the terminal needs microphone access)\n", (int)st); return 1; }
    printf("recording \"%s\", %d Hz, inputs %s of %d -> %s\n", name, sr, cl, dev_ch, path);
    double t_end = seconds > 0 ? wall_now() + seconds : 0;
    while (!stop && (!t_end || wall_now() < t_end)) CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.2, false);
    stop = 1;
    AudioQueueStop(q, true);
    AudioQueueDispose(q, true);
    close_files(sr);
    printf("%lld frames (%.1f s), %lld clipped samples\n", frames_written, (double)frames_written / sr, clipped);
    return 0;
}
