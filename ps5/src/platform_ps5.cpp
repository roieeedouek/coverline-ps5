// PS5 back end: controllers, audio out and the main loop, via the console's own libraries.
// The picture goes out through Vulkan; see render.cpp.
// Prototypes and struct layouts follow the ps5-payload-dev SDL2 port and duaLib.
#include "audio.h"
#include "platform.h"
#include "render.h"
#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <sys/stat.h>
#include <unistd.h>

extern "C" {
int sceSystemServiceHideSplashScreen(void);
int sceSystemServiceLoadExec(const char *, const char **);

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
    s.fingers = min<int>(now.fingers, 2);
    s.tx = now.touch[0].x / 1920.f;
    s.ty = now.touch[0].y / 1080.f;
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
    int channels = AUDIO_CH, port = sceAudioOutOpen(0xff, 0, 0, N, AUDIO_RATE, 5); // main output, 7.1, float
    if (port < 0) {
        log_line("no 7.1 output (0x%08x), using stereo", (unsigned)port);
        channels = 2;
        port = CHECK(sceAudioOutOpen(0xff, 0, 0, N, AUDIO_RATE, 4));
    } else log_line("7.1 sound output open");
    if (port < 0) return nullptr;
    static float buffer[2][N * AUDIO_CH];
    for (int i = 0;; i ^= 1) {
        audio_mix(buffer[i], N, channels);
        if (sceAudioOutOutput(port, buffer[i]) < 0) usleep(5000); // else blocks until the previous block is consumed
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
        audio_speaker(slot, buffer[slot][i], N);
        if (port < 0 || sceAudioOutOutput(port, buffer[slot][i]) < 0) usleep(5000);
    }
}
bool thread_start(void *(*run)(void *), void *arg) {
    pthread_t t;
    if (pthread_create(&t, nullptr, run, arg)) { log_line("FAILED: thread"); return false; }
    pthread_detach(t);
    return true;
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
#ifdef HOST_TEST
    g_log = fopen("coverline.log", "w");
#else
    // An installed app can't write beside itself. ShadowMount maps /data into its sandbox.
    static const char *places[] = {"/data/coverline", "/temp0", "/download0"};
    mkdir(places[0], 0777);
    for (const char *place : places) {
        snprintf(g_data, sizeof g_data, "%s/", place);
        if ((g_log = fopen(data_path("coverline.log"), "w"))) return;
    }
#endif
}
const char *asset_path(const char *name) {
    static char path[2][256];
    static int turn;
    char *p = path[turn ^= 1];
#ifdef HOST_TEST
    const char *root = getenv("ASSETS");
    snprintf(p, sizeof path[0], "%s/%s", root ? root : "build", name);
#else
    snprintf(p, sizeof path[0], "/app0/%s", name);
#endif
    return p;
}

/** An app that returns or calls exit() is reported as crashed: ask the system to close it. */
[[noreturn]] static void leave() {
#ifdef HOST_TEST
    _exit(0);
#else
    if (g_log) fclose(g_log);
    g_log = nullptr;
    sceSystemServiceLoadExec("exit", nullptr);
    for (;;) usleep(1000000);
#endif
}
#ifndef HOST_TEST
extern "C" {
void catchReturnFromMain(int) { leave(); }
// The graphics driver's debugging helpers import these, but no module gives them to an app.
__attribute__((visibility("hidden"))) int __wrap_mkstemp(char *) { errno = ENOSYS; return -1; }
__attribute__((visibility("hidden"))) ssize_t __wrap_readlink(const char *, char *, size_t) { errno = ENOSYS; return -1; }
}
#endif

int main() {
    open_data();
    log_line("Coverline: Pier 9, version " VERSION);
    double t0 = clock_ms();
#ifdef HOST_TEST
    int w = getenv("W") ? atoi(getenv("W")) : 960, h = w * 9 / 16;
#else
    int w = 3840, h = 2160;
#endif
    if (!assets_open(asset_path("coverline.pak")) || !render_init(w, h, 0.6f)) { log_line("no picture, giving up"); leave(); }
    audio_init();
    int r = sceUserServiceInitialize(nullptr);
    if (r < 0 && r != (int)0x80960003) log_line("FAILED 0x%08x: sceUserServiceInitialize", (unsigned)r); // ...3: already initialised
    CHECK(scePadInit());
    pads_seat();
    game_init();
    sceSystemServiceHideSplashScreen();
    log_line("ready after %.1f s", (clock_ms() - t0) / 1000);

    CHECK(sceAudioOutInit());
    thread_start(audio_thread, nullptr);
    for (int i = 0; i < PLAYERS; i++) thread_start(speaker_thread, (void *)(intptr_t)i);

    double last = sys_seconds();
    float slow = 0, quick = 0, sum = 0, gpu = 0, cpu = 0, worst = 0;
    for (int frame = 0; !game_wants_exit() && host_running(); frame++) {
        double now = sys_seconds();
        float raw = (float)(now - last), dt = clamp(raw, 0.001f, 0.05f);
        last = now;
        if (frame % 60 == 0) pads_seat();
        PadState state[PLAYERS];
        PadOutput out[PLAYERS];
        for (int i = 0; i < PLAYERS; i++) { pad_read(i); state[i] = g_pad[i].state; }
        double begin = clock_ms();
        game_frame(dt, state, out);
        cpu += (float)(clock_ms() - begin);
        for (int i = 0; i < PLAYERS; i++) pad_write(i, out[i]);

        // Hold 60 fps: change the 3D resolution a step when drawing keeps missing the
        // frame, or has been far inside it for a long while.
        float g = g_stats.gpu_ms;
        slow = g > 15.2f ? slow + 1 : max(0.f, slow - 0.3f);
        quick = g > 0 && g < 9.5f ? quick + 1 : 0;
#ifndef HOST_TEST
        float scale = render_scale();
        if (slow > 40 && scale > 0.36f) { render_scale(scale - 0.08f); slow = 0; quick = -1800; }
        else if (quick > 900 && scale < 0.75f) { render_scale(scale + 0.08f); quick = 0; }
#endif
        sum += raw * 1000;
        gpu += g;
        worst = max(worst, raw * 1000);
        if (frame % 600 == 599) {
            const float *p = g_stats.pass_ms;
            log_line("frame %.1f ms, worst %.1f; CPU %.1f, GPU %.1f (shadows %.1f, models %.1f, occlusion %.1f, light %.1f, sprites %.1f, upscale %.1f, bloom %.1f, finish %.1f); %d draws, %d triangles",
                     sum / 600, worst, cpu / 600, gpu / 600, p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7], g_stats.draws, g_stats.tris);
            sum = gpu = cpu = worst = 0;
        }
    }
    for (int i = 0; i < PLAYERS; i++) pad_write(i, PadOutput());
    log_line("bye");
    leave();
}
