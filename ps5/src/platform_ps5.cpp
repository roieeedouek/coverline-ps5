// PS5 back end: video out, controllers, audio out, via the console's own libraries.
// Prototypes and struct layouts follow the ps5-payload-dev SDL2 port and duaLib.
#include "audio.h"
#include "platform.h"
#include "render.h"
#include <immintrin.h>
#include <stdarg.h>
#include <sys/stat.h>
#include <unistd.h>

extern "C" {
struct VideoBuffer { void *data; u64 junk[3]; };
struct VideoAttribute { u8 junk[80]; };
int sceSystemServiceHideSplashScreen(void);
int sceSystemServiceLoadExec(const char *, const char **);
int sceKernelAllocateMainDirectMemory(size_t, size_t, int, intptr_t *);
int sceKernelMapDirectMemory(void **, size_t, int, int, intptr_t, size_t);
int sceKernelCreateEqueue(void **, const char *);
int sceKernelWaitEqueue(void *, void *, int, int *, unsigned *);
int sceVideoOutOpen(int, int, int, const void *);
int sceVideoOutAddFlipEvent(void *, int, void *);
int sceVideoOutSetFlipRate(int, int);
int sceVideoOutSubmitFlip(int, int, u32, int64_t);
void sceVideoOutSetBufferAttribute2(VideoAttribute *, u64, u32, u32, u32, u64, u32, u64);
int sceVideoOutRegisterBuffers2(int, int, int, VideoBuffer *, int, VideoAttribute *, int, void *);

int sceUserServiceInitialize(void *);
int sceUserServiceGetLoginUserIdList(int users[4]);

struct Stick { u8 x, y; };
struct PadTouch { u16 x, y; u8 finger, pad[3]; };
struct PadData {
    u32 buttons;
    Stick left, right;
    u8 l2, r2;
    u16 padding;
    float orientation[4];
    float motion_a[3], motion_b[3]; // acceleration and angular velocity; see sort_motion()
    u8 fingers, pad1[3];
    u32 pad2;
    PadTouch touch[2];
    u8 connected;
    u64 timestamp; // microseconds
    u8 ext[16];
    u8 count, unknown[15];
};
struct PadVibration { u8 large, small; };
struct PadColour { u8 r, g, b, a; };
struct TriggerCommand { int mode; u8 padding[4]; u8 data[48]; };
struct TriggerParam { u8 mask, padding[7]; TriggerCommand command[2]; }; // [0] L2, [1] R2
int scePadInit(void);
int scePadOpen(int user, int type, int index, const void *param);
int scePadGetHandle(int user, int type, int index);
int scePadClose(int handle);
int scePadRead(int handle, PadData *data, int count);
int scePadReadState(int handle, PadData *data);
int scePadSetMotionSensorState(int handle, int enable);
int scePadSetVibrationMode(int handle, int mode);
int scePadSetVibration(int handle, const PadVibration *);
int scePadSetLightBar(int handle, const PadColour *);
int scePadSetTriggerEffect(int handle, const TriggerParam *);

int sceAudioOutInit(void);
int sceAudioOutOpen(int user, int type, int index, u32 length, u32 rate, u32 format);
int sceAudioOutOutput(int handle, const void *samples);
}
static_assert(sizeof(PadData) == 120, "pad sample layout");
static_assert(sizeof(TriggerParam) == 120, "trigger effect layout");

#ifndef VERSION
#define VERSION "test"
#endif

// ---------------------------------------------------------------- log

static FILE *g_log;
static char g_data[64];
const char *data_path(const char *name) {
    static char path[128];
    snprintf(path, sizeof path, "%s%s", g_data, name);
    return path;
}
void log_line(const char *format, ...) {
    va_list a, b;
    va_start(a, format);
    va_copy(b, a);
    vprintf(format, a);
    printf("\n");
    if (g_log) { vfprintf(g_log, format, b); fputc('\n', g_log); fflush(g_log); }
    va_end(a);
    va_end(b);
}
#define CHECK(call) ([&] { int r_ = (int)(call); if (r_ < 0) log_line("FAILED 0x%08x: %s", (unsigned)r_, #call); return r_; }())

// ---------------------------------------------------------------- video

static struct {
    int handle;
    void *events;
    u32 *buffer[2];
    int index;
    int64_t frame;
    u32 column[OUT_W / 4], row[128];
} V;

// The console scans out a tiled surface: 512x128 pixel tiles with bank swizzling.
// The bit pattern and 8-row blit come from the SDL2 port's PS5_Tilemap (zlib licence).
static u32 tile_offset(u32 x, u32 y) {
    return (x & 1) | (x >> 1 & 1) << 1 | (y & 1) << 2 | (y >> 1 & 1) << 3 | (y >> 2 & 1) << 4 | (x >> 2 & 1) << 5 |
           ((x >> 3 ^ y >> 3) & 1) << 6 | ((x >> 4 ^ y >> 4) & 1) << 7 | ((x >> 6 ^ y >> 5) & 1) << 8 | ((x >> 5 ^ y >> 6) & 1) << 9 |
           (y >> 3 & 1) << 10 | (x >> 4 & 1) << 11 | (y >> 6 & 1) << 12 | (x >> 6 & 1) << 13 | (x >> 7 & 1) << 14 | (x >> 8 & 1) << 15;
}
constexpr u32 TILE = 512 * 128;

static void present(const u32 *pixels, int y0, int y1) {
    u32 *target = V.buffer[V.index];
    for (int y = y0; y < y1; y += 8) {
        u32 *d = target + (y / 128) * (128 * OUT_W);
        const u32 yo = V.row[y % 128], *s = pixels + y * OUT_W;
        for (int g = 0; g < OUT_W / 4; g++) {
            const u32 *p = s + g * 4;
            u32 *o = d + (V.column[g] ^ yo);
            for (int k = 0; k < 8; k += 2, p += 2 * OUT_W, o += 8)
                _mm256_stream_si256((__m256i *)o, _mm256_inserti128_si256(_mm256_castsi128_si256(_mm_loadu_si128((const __m128i *)p)), _mm_loadu_si128((const __m128i *)(p + OUT_W)), 1));
        }
    }
    _mm_sfence();
}

static bool video_open() {
    for (int x = 0; x < OUT_W; x += 4) V.column[x / 4] = (x / 512) * TILE + tile_offset(x % 512, 0);
    for (int y = 0; y < 128; y++) V.row[y] = tile_offset(0, y);
    if ((V.handle = CHECK(sceVideoOutOpen(0xff, 0, 0, nullptr))) < 0) return false;
    const size_t size = 0x4000000;
    intptr_t physical = 0;
    void *memory = nullptr;
    if (CHECK(sceKernelAllocateMainDirectMemory(size, 0x20000, 3, &physical)) < 0) return false;
    if (CHECK(sceKernelMapDirectMemory(&memory, size, 0x33, 0, physical, 0x20000)) < 0) return false;
    V.buffer[0] = (u32 *)memory;
    V.buffer[1] = (u32 *)((u8 *)memory + size / 2);
    if (CHECK(sceKernelCreateEqueue(&V.events, "flip queue")) < 0) return false;
    if (CHECK(sceVideoOutAddFlipEvent(V.events, V.handle, nullptr)) < 0) return false;
    CHECK(sceVideoOutSetFlipRate(V.handle, 0));
    VideoAttribute attribute = {};
    VideoBuffer buffers[2] = {{V.buffer[0], {}}, {V.buffer[1], {}}};
    sceVideoOutSetBufferAttribute2(&attribute, 0x8000000022000000UL, 0, OUT_W, OUT_H, 0, 0, 0);
    return CHECK(sceVideoOutRegisterBuffers2(V.handle, 0, 0, buffers, 2, &attribute, 0, nullptr)) >= 0;
}
static void video_flip() {
    if (sceVideoOutSubmitFlip(V.handle, V.index, 1, V.frame++) < 0) { usleep(16000); return; }
    u8 event[64];
    int count = 0;
    sceKernelWaitEqueue(V.events, event, 1, &count, nullptr);
    V.index ^= 1;
}

// ---------------------------------------------------------------- controllers

struct Pad {
    int user = -1, handle = -1;
    u64 last = 0;
    int votes = 0; // > 0: motion_a is acceleration
    int silent = 0;
    bool logged = false;
    PadVibration vibration = {0, 0};
    PadColour light = {0, 0, 0, 0};
    TriggerFx left, right;
    bool fresh = true;
    PadState state = {};
};
static Pad g_pad[PLAYERS];
constexpr int ALREADY_OPENED = (int)0x80920004;

static void pad_open(int slot, int user) {
    Pad &p = g_pad[slot];
    p = Pad();
    p.user = user;
    p.handle = scePadOpen(user, 0, 0, nullptr);
    if (p.handle == ALREADY_OPENED) p.handle = scePadGetHandle(user, 0, 0);
    log_line("player %d: user 0x%x, pad handle 0x%x", slot + 1, user, p.handle);
    if (p.handle < 0) return;
    CHECK(scePadSetMotionSensorState(p.handle, 1));
    CHECK(scePadSetVibrationMode(p.handle, 2));
}

/** Seats signed-in users. A seat is kept while its user stays signed in. */
static void pads_seat() {
    int users[4] = {-1, -1, -1, -1};
    if (sceUserServiceGetLoginUserIdList(users) < 0) return;
    for (int s = 0; s < PLAYERS; s++) {
        bool here = false;
        for (int u : users) here |= u != -1 && u == g_pad[s].user;
        if (!here && g_pad[s].user != -1) {
            log_line("player %d signed out", s + 1);
            if (g_pad[s].handle >= 0) scePadClose(g_pad[s].handle);
            g_pad[s] = Pad();
        }
    }
    for (int u : users) {
        bool seated = u == -1;
        for (Pad &p : g_pad) seated |= p.user == u;
        for (int s = 0; s < PLAYERS && !seated; s++) if (g_pad[s].user == -1) { pad_open(s, u); seated = true; }
    }
}

/**
 * Open-source headers disagree on which motion vector comes first, so decide from
 * the data: at rest one of them reads 1 g and the other reads nothing.
 */
static void sort_motion(Pad &p, const PadData &d, v3 &gyro, v3 &accel) {
    v3 a = {d.motion_a[0], d.motion_a[1], d.motion_a[2]}, b = {d.motion_b[0], d.motion_b[1], d.motion_b[2]};
    float la = len(a), lb = len(b);
    if (fabsf(la - 1) < 0.15f && lb < 0.3f) p.votes = min(p.votes + 1, 400);
    else if (fabsf(lb - 1) < 0.15f && la < 0.3f) p.votes = max(p.votes - 1, -400);
    bool a_first = p.votes >= 0;
    accel = a_first ? a : b;
    gyro = a_first ? b : a;
}

static void pad_read(int slot) {
    Pad &p = g_pad[slot];
    PadState &s = p.state;
    s.count = 0;
    if (p.handle < 0) { s.connected = false; return; }
    PadData d[64];
    int n = scePadRead(p.handle, d, 64);
    if (n <= 0) n = scePadReadState(p.handle, d) == 0 ? 1 : 0;
    if (!n) return;
    n = min(n, 64);
    if (n > 1 && d[0].timestamp > d[n - 1].timestamp) // want oldest first
        for (int i = 0; i < n / 2; i++) { PadData t = d[i]; d[i] = d[n - 1 - i]; d[n - 1 - i] = t; }
    const PadData &now = d[n - 1];
    s.connected = now.connected;
    if (!s.connected) { s.buttons = 0; s.l2 = s.r2 = s.sx = s.sy = 0; p.last = 0; p.fresh = true; return; }
    s.buttons = now.buttons;
    s.l2 = now.l2 / 255.f;
    s.r2 = now.r2 / 255.f;
    float lx = now.left.x / 127.5f - 1, ly = now.left.y / 127.5f - 1, rx = now.right.x / 127.5f - 1, ry = now.right.y / 127.5f - 1;
    bool use_right = rx * rx + ry * ry > lx * lx + ly * ly;
    s.sx = use_right ? rx : lx;
    s.sy = use_right ? ry : ly;
    for (int i = 0; i < n; i++) {
        if (!d[i].connected || d[i].timestamp <= p.last) continue;
        float dt = p.last ? (d[i].timestamp - p.last) * 1e-6f : 0;
        p.last = d[i].timestamp;
        MotionSample &m = s.samples[s.count];
        sort_motion(p, d[i], m.gyro, m.accel);
        m.dt = min(dt, 0.05f);
        if (m.dt > 0) s.count++;
        p.silent = len(m.accel) + len(m.gyro) < 1e-4f ? min(p.silent + 1, 1000) : 0;
    }
    s.motion = p.silent < 60;
    if (!p.logged && (p.votes > 60 || p.votes < -60 || p.silent > 120)) {
        p.logged = true;
        log_line("player %d motion: %s, %d samples this frame, a=(%.3f %.3f %.3f) b=(%.3f %.3f %.3f)", slot + 1,
                 p.silent > 120 ? "NO DATA" : p.votes > 0 ? "acceleration first" : "rotation first", s.count,
                 now.motion_a[0], now.motion_a[1], now.motion_a[2], now.motion_b[0], now.motion_b[1], now.motion_b[2]);
    }
}

static void fill(TriggerCommand &c, const TriggerFx &t) {
    static const int mode[4] = {0, 1, 2, 3}; // off, feedback, weapon, vibration
    bool off = t.mode == TRIG_OFF || (t.mode == TRIG_WEAPON ? !t.c : !t.b);
    c.mode = off ? 0 : mode[t.mode];
    if (off) return;
    c.data[0] = t.a;
    c.data[1] = t.b;
    c.data[2] = t.c;
}
static void pad_write(int slot, const PadOutput &o) {
    Pad &p = g_pad[slot];
    if (p.handle < 0 || !p.state.connected) return;
    static bool complained[3];
    auto report = [&](int which, const char *name, int r) { if (r < 0 && !complained[which]) { complained[which] = true; log_line("FAILED 0x%08x: %s", (unsigned)r, name); } };
    auto byte = [](float v) { return (u8)(clamp(v, 0.f, 1.f) * 255); };
    PadVibration v = {byte(o.strong), byte(o.weak)};
    if (p.fresh || v.large != p.vibration.large || v.small != p.vibration.small) { report(0, "scePadSetVibration", scePadSetVibration(p.handle, &v)); p.vibration = v; }
    PadColour c = {(u8)(byte(o.light.x) & 0xf8), (u8)(byte(o.light.y) & 0xf8), (u8)(byte(o.light.z) & 0xf8), 255};
    if (p.fresh || memcmp(&c, &p.light, 4)) { report(1, "scePadSetLightBar", scePadSetLightBar(p.handle, &c)); p.light = c; }
    if (p.fresh || !(o.left == p.left) || !(o.right == p.right)) {
        TriggerParam t = {};
        t.mask = 3;
        fill(t.command[0], o.left);
        fill(t.command[1], o.right);
        report(2, "scePadSetTriggerEffect", scePadSetTriggerEffect(p.handle, &t));
        p.left = o.left;
        p.right = o.right;
    }
    p.fresh = false;
}

// ---------------------------------------------------------------- audio

static void *audio_thread(void *) {
    constexpr int N = 256;
    int port = CHECK(sceAudioOutOpen(0xff, 0, 0, N, AUDIO_RATE, 1)); // main output, 16-bit stereo
    if (port < 0) return nullptr;
    static int16_t buffer[2][N * 2];
    for (int i = 0;; i ^= 1) {
        audio_mix(0, buffer[i], N);
        sceAudioOutOutput(port, buffer[i]); // blocks until the previous block is consumed
    }
}
/** Each player's own shots and reloads also come out of their controller. */
static void *speaker_thread(void *arg) {
    constexpr int N = 256;
    int slot = (int)(intptr_t)arg, user = -1, port = -1;
    static int16_t buffer[PLAYERS][2][N];
    for (int i = 0;; i ^= 1) {
        int now = g_pad[slot].user;
        if (now != user) {
            user = now;
            port = user == -1 ? -1 : CHECK(sceAudioOutOpen(user, 4, 0, N, AUDIO_RATE, 0)); // pad speaker, 16-bit mono
        }
        audio_mix(slot + 1, buffer[slot][i], N);
        if (port < 0 || sceAudioOutOutput(port, buffer[slot][i]) < 0) usleep(5000);
    }
}

// ---------------------------------------------------------------- main

#ifdef HOST_TEST
double sys_seconds();
bool host_running();
#else
static double sys_seconds() { return clock_ms() * 1e-3; }
static bool host_running() { return true; }
#endif

/** Picks where settings and the log live, and opens the log. */
static void open_data() {
#ifdef PS5_APP
    // An installed app can't write beside itself. ShadowMount maps /data into its sandbox.
    static const char *places[] = {"/data/coverline", "/temp0", "/download0"};
    mkdir(places[0], 0777);
    for (const char *place : places) {
        snprintf(g_data, sizeof g_data, "%s/", place);
        if ((g_log = fopen(data_path("coverline.log"), "w"))) return;
    }
#else
    g_log = fopen("coverline.log", "w"); // beside the game, unless a loader started us elsewhere
    if (!g_log && (!chdir("/data/homebrew/Coverline") || !chdir("/data"))) g_log = fopen("coverline.log", "w");
#endif
}
#ifdef PS5_APP
extern "C" void ps5_fp_ieee() { _mm_setcsr(0x1f80); } // called by app_crt.cpp
#endif

int main() {
    sceSystemServiceHideSplashScreen();
    open_data();
    log_line("Coverline: Pier 9, version " VERSION);
    if (!video_open()) { log_line("no video, giving up"); return 1; }

    long cores = sysconf(_SC_NPROCESSORS_ONLN);
    jobs_start(clamp((int)cores - 1, 2, 12)); // leave room for audio and the system
    log_line("%ld logical cores, %d render threads", cores, jobs_threads());
    render_init();
    audio_init();
    int r = sceUserServiceInitialize(nullptr);
    if (r < 0 && r != (int)0x80960003) log_line("FAILED 0x%08x: sceUserServiceInitialize", (unsigned)r); // ...3: already initialised
    CHECK(scePadInit());
    pads_seat();
    game_init();

    CHECK(sceAudioOutInit());
    thread_start(audio_thread, nullptr);
    for (int i = 0; i < PLAYERS; i++) thread_start(speaker_thread, (void *)(intptr_t)i);

    double last = sys_seconds();
    float slow = 0, sum = 0, worst = 0;
    for (int frame = 0; !game_wants_exit() && host_running(); frame++) {
        double now = sys_seconds();
        float dt = clamp((float)(now - last), 0.001f, 0.05f);
        last = now;
        if (frame % 60 == 0) pads_seat();
        PadState state[PLAYERS];
        PadOutput out[PLAYERS];
        for (int i = 0; i < PLAYERS; i++) { pad_read(i); state[i] = g_pad[i].state; }
        double begin = clock_ms();
        game_frame(dt, state, out, present);
        float took = (float)(clock_ms() - begin);
        for (int i = 0; i < PLAYERS; i++) pad_write(i, out[i]);
        video_flip();

        // Hold 60 fps: drop the 3D resolution a step if drawing keeps missing the frame.
        slow = took > 14.5f ? slow + 1 : max(0.f, slow - 0.2f);
        if (slow > 45 && render_quality() < 2) { render_quality(render_quality() + 1); slow = 0; log_line("3D resolution lowered to step %d", render_quality()); }
        sum += took;
        worst = max(worst, took);
        if (frame % 600 == 599) {
            log_line("frame %.1f ms average, %.1f worst (geometry %.1f, shadow %.1f, colour %.1f, resolve %.1f; %d triangles)", sum / 600, worst,
                     g_stats.geometry_ms, g_stats.shadow_ms, g_stats.colour_ms, g_stats.post_ms, g_stats.tris);
            sum = worst = 0;
        }
    }
    for (int i = 0; i < PLAYERS; i++) pad_write(i, PadOutput());
    log_line("bye");
#ifndef HOST_TEST
    sceSystemServiceLoadExec("exit", nullptr);
#endif
    return 0;
}
