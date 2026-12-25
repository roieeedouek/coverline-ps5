// Stand-in for the console's libraries, so the real PS5 build of the game (video
// tiling, pad decoding, trigger packets, audio threads and all) runs on a PC.
// Two simulated DualSenses are held like guns by bots that play the mission.
//
//   coverline-test <solo|coop|dropin|reckless|unplug|stick> <easy|normal|hard> [frames-dir [every-n-frames]]
#include "../src/aim.h"
#include "../src/platform.h"
#include "../src/render.h"
#include "../src/audio.h"
#include "probe_api.h"
#include <unistd.h>

// ---- scenario
static const char *g_mode;
static const char *g_dir;
static int g_every = 0;
bool g_skip_render;
static int g_frame;
static int g_problems;
#define EXPECT(c, ...) do { if (!(c)) { if (g_problems++ < 12) { printf("PROBLEM (frame %d): ", g_frame); printf(__VA_ARGS__); printf("\n"); } } } while (0)
static bool mode(const char *m) { return !strcmp(g_mode, m); }

double sys_seconds() { return g_frame / 60.0; }

// ---- simulated hands
constexpr float HALF_W = 20 * RAD, HALF_H = 12 * RAD;
static struct Rig {
    quat grip, pose;
    float heading;
    v3 bias;
    bool swapped; // reports rotation before acceleration, like the other reading of the headers
    float x = 0.5f, y = 0.5f, settle = 0;
    bool pulled = false;
    float l2 = 0, r2 = 0, hold = 0;
    Want want = {};
    u64 clock = 1000000;
} g_rig[2];

static float wobble(float t, float s) { return (sinf(t * 25 + s) + sinf(t * 41 + s * 2)) * 0.0015f; }
static quat pose_at(const Rig &r, float x, float y) {
    float yaw = atanf((x - 0.5f) * 2 * tanf(HALF_W)), pitch = atanf((0.5f - y) * 2 * tanf(HALF_H));
    return from_rotvec({0, r.heading - yaw, 0}) * from_rotvec({pitch, 0, 0}) * r.grip;
}
static bool plugged(int i) {
    if (i == 0) return true;
    if (mode("solo")) return false;
    if (mode("dropin")) return g_frame > 60 * 40;
    if (mode("unplug")) return g_frame < 60 * 45;
    return true;
}

extern "C" {
struct VideoBuffer { void *data; u64 junk[3]; };
struct Stick { u8 x, y; };
struct PadTouch { u16 x, y; u8 finger, pad[3]; };
struct PadData {
    u32 buttons; Stick left, right; u8 l2, r2; u16 padding; float orientation[4]; float motion_a[3], motion_b[3];
    u8 fingers, pad1[3]; u32 pad2; PadTouch touch[2]; u8 connected; u64 timestamp; u8 ext[16]; u8 count, unknown[15];
};

int sceUserServiceInitialize(void *) { return (int)0x80960003; }
int sceUserServiceGetLoginUserIdList(int u[4]) { u[0] = -1; u[1] = 0x1001; u[2] = mode("solo") ? -1 : 0x1002; u[3] = -1; return 0; }
int scePadInit() { return 0; }
int scePadOpen(int user, int type, int index, const void *) { EXPECT(type == 0 && index == 0, "pad type"); return user == 0x1001 ? (int)0x80920004 : 0x502; }
int scePadGetHandle(int user, int, int) { return user - 0x1001 + 0x501; }
int scePadClose(int) { return 0; }
int scePadSetMotionSensorState(int, int) { return 0; }
int scePadSetVibrationMode(int, int) { return 0; }
int scePadReadState(int, PadData *) { return -1; }

int scePadRead(int handle, PadData *d, int) {
    int i = handle - 0x501;
    EXPECT(i == 0 || i == 1, "bad pad handle %x", handle);
    Rig &r = g_rig[i];
    memset((void *)d, 0, 4 * sizeof *d);
    if (!plugged(i)) return 1;
    bot(i, mode("reckless"), r.want);
    Probe s = probe();
    bool stick = mode("stick") && i == 0;

    // Move the hand toward the wanted point like a person: quick, then settling.
    float tx = r.want.x, ty = r.want.y;
    Stick left = {128, 128};
    u32 buttons = 0;
    if (stick) {
        if (s.calibrating == 0) buttons = g_frame % 20 < 3 ? (u32)BTN_TRIANGLE : 0;
        float ex = tx - s.p[0].x, ey = ty - s.p[0].y;
        auto axis = [](float e) { return (u8)clamp(127.5f + e * 900, 0.f, 255.f); };
        left = {axis(ex), axis(ey)};
        r.settle = !s.p[0].joined || fabsf(ex) + fabsf(ey) < 0.03f ? r.settle + 1 / 60.f : 0;
    } else {
        // Aim by eye once calibrated: correct the hand by the error seen on screen.
        if (s.p[i].joined && s.calibrating != i) { tx = clamp(r.x + tx - s.p[i].x, -0.5f, 1.5f); ty = clamp(r.y + ty - s.p[i].y, -0.5f, 1.5f); }
        r.settle = fabsf(tx - r.x) + fabsf(ty - r.y) < 0.012f ? r.settle + 1 / 60.f : 0;
    }
    static const bool trace = getenv("TRACE");
    if (trace && g_frame % 60 == 0) printf("t %d P%d want %.2f %.2f  aim %.2f %.2f  hand %.2f %.2f\n", g_frame / 60, i + 1, r.want.x, r.want.y, s.p[i].x, s.p[i].y, r.x, r.y);
    // Squeeze: about 60 ms down, 60 ms up.
    r.hold -= 1 / 60.f;
    if (r.want.fire && r.hold <= 0 && r.settle > (s.calibrating == i ? 0.35f + 0.6f * (g_frame / 60 % 2) : 0.03f)) r.hold = r.want.automatic && s.calibrating < 0 ? 0.3f : 0.14f;
    float squeeze = clamp((r.hold > 0.07f ? 1 : 0) * 1.f, 0.f, 1.f);
    bool left_handed = i == 1; // player 2 shoots with L2 and pedals with R2
    float &gun = left_handed ? r.l2 : r.r2, &pedal = left_handed ? r.r2 : r.l2;
    gun += clamp(squeeze - gun, -0.4f, 0.4f);
    pedal = r.want.pedal ? 1 : 0;

    float x0 = r.x, y0 = r.y;
    float k = 0.28f;
    if (!stick) { r.x += (tx - r.x) * k; r.y += (ty - r.y) * k; }
    float t = g_frame / 60.f;
    for (int n = 0; n < 4; n++) {
        PadData &p = d[n];
        float u = (n + 1) / 4.f, tt = t + u / 60;
        quat next = pose_at(r, x0 + (r.x - x0) * u + wobble(tt, i), y0 + (r.y - y0) * u + wobble(tt, i + 3));
        quat q = conj(r.pose) * next;
        if (q.w < 0) q = {-q.x, -q.y, -q.z, -q.w};
        v3 v = {q.x, q.y, q.z};
        float l = len(v);
        v3 gyro = v * (l < 1e-9f ? 0 : 2 * atan2f(l, q.w) / l * 240) + r.bias;
        v3 accel = rotate(conj(next), {0, 1, 0});
        r.pose = next;
        r.clock += 4167;
        p.connected = 1;
        p.timestamp = r.clock;
        p.buttons = buttons;
        p.left = left;
        p.right = {128, 128};
        p.l2 = (u8)(r.l2 * 255);
        p.r2 = (u8)(r.r2 * 255);
        v3 a = r.swapped ? gyro : accel, b = r.swapped ? accel : gyro;
        memcpy(p.motion_a, &a, 12);
        memcpy(p.motion_b, &b, 12);
    }
    return 4;
}

struct PadVibration { u8 large, small; };
struct PadColour { u8 r, g, b, a; };
struct TriggerCommand { int mode; u8 padding[4]; u8 data[48]; };
struct TriggerParam { u8 mask, padding[7]; TriggerCommand command[2]; };
static int g_rumbles[2], g_lights[2], g_trigger_modes[2][2][4];
static PadVibration g_motor[2];
int scePadSetVibration(int h, const PadVibration *v) { int i = h - 0x501; g_rumbles[i]++; g_motor[i] = *v; return 0; }
int scePadSetLightBar(int h, const PadColour *) { g_lights[h - 0x501]++; return 0; }
int scePadSetTriggerEffect(int h, const TriggerParam *p) {
    EXPECT(p->mask == 3, "trigger mask");
    for (int t = 0; t < 2; t++) {
        const TriggerCommand &c = p->command[t];
        const u8 *d = c.data;
        EXPECT(c.mode >= 0 && c.mode <= 3, "trigger mode %d", c.mode);
        if (c.mode == 1) EXPECT(d[0] <= 9 && d[1] >= 1 && d[1] <= 8, "resistance %d %d", d[0], d[1]);
        if (c.mode == 2) EXPECT(d[0] >= 2 && d[0] <= 7 && d[1] > d[0] && d[1] <= 8 && d[2] >= 1 && d[2] <= 8, "weapon %d %d %d", d[0], d[1], d[2]);
        if (c.mode == 3) EXPECT(d[0] <= 9 && d[1] >= 1 && d[1] <= 8 && d[2] >= 1, "vibration %d %d %d", d[0], d[1], d[2]);
        g_trigger_modes[h - 0x501][t][c.mode & 3]++;
    }
    return 0;
}

// ---- video
int sceSystemServiceHideSplashScreen() { return 0; }
int sceSystemServiceLoadExec(const char *, const char **) { return 0; }
int sceKernelAllocateMainDirectMemory(size_t n, size_t align, int, intptr_t *p) { *p = (intptr_t)aligned_alloc(align, n); return 0; }
int sceKernelMapDirectMemory(void **v, size_t n, int, int, intptr_t p, size_t) { *v = (void *)p; memset(*v, 0, n); return 0; }
int sceKernelCreateEqueue(void **q, const char *) { *q = nullptr; return 0; }
int sceKernelWaitEqueue(void *, void *, int, int *n, unsigned *) { *n = 1; return 0; }
int sceVideoOutOpen(int, int, int, const void *) { return 1; }
int sceVideoOutAddFlipEvent(void *, int, void *) { return 0; }
int sceVideoOutSetFlipRate(int, int) { return 0; }
void sceVideoOutSetBufferAttribute2(void *, u64, u32, u32, u32 w, u32 h, u64, u32, u64) { (void)w; (void)h; }
static u32 *g_buffer[2];
int sceVideoOutRegisterBuffers2(int, int, int, VideoBuffer *b, int n, void *, int, void *) { EXPECT(n == 2, "buffers"); g_buffer[0] = (u32 *)b[0].data; g_buffer[1] = (u32 *)b[1].data; return 0; }

static u32 offset(u32 x, u32 y) {
    auto bit = [](u32 v, int from, int to) { return (v >> from & 1) << to; };
    return bit(x, 0, 0) | bit(x, 1, 1) | bit(y, 0, 2) | bit(y, 1, 3) | bit(y, 2, 4) | bit(x, 2, 5) | bit(x ^ y, 3, 6) | bit(x ^ y, 4, 7) |
           bit(x ^ y << 1, 6, 8) | bit(x << 1 ^ y, 6, 9) | bit(y, 3, 10) | bit(x, 4, 11) | bit(y, 6, 12) | bit(x, 6, 13) | bit(x, 7, 14) | bit(x, 8, 15);
}
static void dump(const u32 *tiled, const char *path) {
    FILE *f = fopen(path, "wb");
    static u8 rgb_[1920 * 1080 * 3];
    for (int y = 0, o = 0; y < 1080; y++) for (int x = 0; x < 1920; x++) {
        u32 p = tiled[(x / 512) * 65536 + (y / 128) * 128 * 1920 + offset(x % 512, y % 128)];
        rgb_[o++] = p; rgb_[o++] = p >> 8; rgb_[o++] = p >> 16;
    }
    fprintf(f, "P6 1920 1080 255\n");
    fwrite(rgb_, 1, sizeof rgb_, f);
    fclose(f);
}
int sceVideoOutSubmitFlip(int, int index, u32, int64_t) {
    if (!g_skip_render && g_dir) { char s[300]; snprintf(s, sizeof s, "%s/%06d.ppm", g_dir, g_frame); dump(g_buffer[index], s); }
    return 0;
}

// ---- audio
static double g_energy[3];
static long g_samples[3], g_clipped;
int sceAudioOutInit() { return 0; }
int sceAudioOutOpen(int user, int type, int, u32 len, u32 rate, u32 fmt) {
    EXPECT(len % 256 == 0 && rate == 48000, "audio format");
    EXPECT(type == 0 ? user == 0xff && fmt == 1 : type == 4 && fmt == 0, "audio port");
    return type == 0 ? 1 : 2 + (user - 0x1001);
}
static FILE *g_wav;
int sceAudioOutOutput(int h, const void *p) {
    const int16_t *s = (const int16_t *)p;
    int n = h == 1 ? 512 : 256;
    for (int i = 0; i < n; i++) { g_energy[h - 1] += s[i] * s[i]; if (abs(s[i]) >= 32767) g_clipped++; }
    g_samples[h - 1] += n;
    if (h == 1 && g_wav) fwrite(p, 2, n, g_wav);
    usleep(5333);
    return 0;
}
}

// ---- progress
static double g_began;
static int g_joined_at, g_downs, g_revives, g_over, g_quiet;
bool host_running() {
    static Probe was;
    static bool first = true;
    if (first) { first = false; g_began = clock_ms(); was = probe(); }
    g_frame++;
    g_skip_render = !(g_every && g_frame % g_every == 0);
    Probe s = probe();
    for (int i = 0; i < 2; i++) {
        EXPECT(isfinite(s.p[i].x) && isfinite(s.p[i].y), "aim is not a number");
        if (s.p[i].joined && !was.p[i].joined) printf("%6.1fs P%d joined\n", sys_seconds(), i + 1), g_joined_at = g_frame;
        if (!s.p[i].joined && was.p[i].joined) printf("%6.1fs P%d left\n", sys_seconds(), i + 1);
        if (s.p[i].down && !was.p[i].down) g_downs++, printf("%6.1fs P%d down\n", sys_seconds(), i + 1);
        if (!s.p[i].down && was.p[i].down && s.phase == 2) g_revives++, printf("%6.1fs P%d revived\n", sys_seconds(), i + 1);
    }
    if (s.phase != was.phase || s.stop != was.stop) {
        static const char *names[] = {"attract", "moving", "fight", "clear", "over", "won"};
        printf("%6.1fs %-7s stop %d  clock %4.1f  lives %d/%d  score %d/%d\n", sys_seconds(), names[s.phase], s.stop + 1, s.clock, s.p[0].lives, s.p[1].lives, s.p[0].score, s.p[1].score);
        if (s.phase == 4) g_over++;
    }
    was = s;
    if (s.phase == 5) g_quiet++;
    bool done = g_quiet > 120 || g_over > 4, stuck = g_frame > 60 * 900;
    EXPECT(!stuck, "mission never finished");
    if (!done && !stuck) return true;
    for (int i = 0; i < 2; i++) if (s.p[i].joined) {
        printf("P%d: %d points, %d/%d hits, %d headshots, %d assists; %d rumbles, %d light changes, L2 modes %d/%d/%d/%d, R2 modes %d/%d/%d/%d\n", i + 1, s.p[i].score, s.p[i].hits, s.p[i].shots,
               s.p[i].heads, s.p[i].assists, g_rumbles[i], g_lights[i], g_trigger_modes[i][0][0], g_trigger_modes[i][0][1], g_trigger_modes[i][0][2], g_trigger_modes[i][0][3],
               g_trigger_modes[i][1][0], g_trigger_modes[i][1][1], g_trigger_modes[i][1][2], g_trigger_modes[i][1][3]);
        EXPECT(s.phase == 4 || (!g_motor[i].large && !g_motor[i].small), "motors left running");
        EXPECT(s.p[i].hits > 0, "P%d never hit anything", i + 1);
    }
    for (int i = 0; i < 3; i++) printf("audio %d: rms %.0f  ", i, g_samples[i] ? sqrt(g_energy[i] / g_samples[i]) : 0);
    printf("clipped %.4f%%\n", 100.0 * g_clipped / max(1L, g_samples[0]));
    printf("%s: %d downs, %d revives, %d game overs, %d continues, %d frames in %.1f s, %d problems\n", s.phase == 5 ? "WON" : "LOST", g_downs, g_revives, g_over, s.continues, g_frame,
           (clock_ms() - g_began) / 1000, g_problems);
    fflush(stdout);
    _exit(g_problems != 0 || (s.phase != 5 && !mode("reckless")));
}

__attribute__((constructor)) static void setup(int argc, char **argv) {
    if (argc < 3) { printf("usage: %s mode difficulty [frames-dir [every]]\n", argv[0]); _exit(2); }
    g_mode = argv[1];
    if (argc > 3) { g_dir = *argv[3] == '-' ? nullptr : realpath(argv[3], nullptr); g_every = argc > 4 ? atoi(argv[4]) : 60; }
    char tmp[] = "/tmp/coverline-XXXXXX";
    if (!mkdtemp(tmp) || chdir(tmp)) _exit(2);
    if (FILE *f = fopen("coverline.cfg", "w")) { fprintf(f, "1 %d 2 2 1 0 1 0\n", !strcmp(argv[2], "easy") ? 0 : !strcmp(argv[2], "hard") ? 2 : 1); fclose(f); }
    if (getenv("PCM")) g_wav = fopen(getenv("PCM"), "wb");
    g_rig[0].grip = from_rotvec({30 * RAD, 0, 0});
    g_rig[0].heading = 1.1f;
    g_rig[0].bias = {0.01f, -0.008f, 0.005f};
    g_rig[1].grip = from_rotvec({40 * RAD, 0, 0}) * from_rotvec({0, 0, 90 * RAD});
    g_rig[1].heading = -0.7f;
    g_rig[1].bias = {-0.012f, 0.006f, 0.01f};
    g_rig[1].swapped = true;
    for (Rig &r : g_rig) r.pose = pose_at(r, 0.5f, 0.5f);
}
