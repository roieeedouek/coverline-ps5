#include "audio.h"
#include "platform.h"
#include "render.h"
#include "stage.h"
#include <pthread.h>

enum Shape : u8 { NOISE_LOW, NOISE_BAND, NOISE_HIGH, SINE, SAW, SQUARE, TRIANGLE, SAMPLE };
struct Voice {
    bool on, world, loop, fresh;
    Shape wave;
    int wait, age, length;
    // synthesised
    float freq, sweep, decay, q, phase, low, band;
    // recorded
    const int16_t *data;
    double at;
    float step;
    // both
    float gain, cut, state;  // cut: one-pole low-pass, 1 = open
    v3 p;                    // world position, or fixed speaker gains below
    float speaker[AUDIO_CH], now[AUDIO_CH];
    float bass, wet, reach;
};
constexpr int VOICES = 110, LINES = 8, LINE = 16384;
struct Clip3 { Sound s[6]; int n; };

static struct {
    pthread_mutex_t lock;
    Voice v[VOICES], pad[PLAYERS][12];
    xf ear;
    float indoors, room;
    Mood mood;
    bool music, swap;
    int step, until;
    u32 noise, dice;
    int rotor, sea; // voice indices
    float line[LINES][LINE], damp[LINES], hum;
    int head, gull;
    float level, lfe;
    Clip3 pistol, rifle, ak, shotgun, heavy, boom, metal, casing, thud, hit, gulls;
    Sound reload, reload_rifle, pump, change;
} A;

static const float ANGLE[AUDIO_CH] = {-30, 30, 0, 0, -145, 145, -100, 100}; // degrees, clockwise from ahead
static const u8 RING[7] = {CH_C, CH_R, CH_SR, CH_BR, CH_BL, CH_SL, CH_L};

static Clip3 load(const char *name, int n) {
    Clip3 c = {};
    for (c.n = 0; c.n < n; c.n++) { char s[24]; snprintf(s, sizeof s, "%s%d", name, c.n); c.s[c.n] = sound(s); }
    return c;
}
static float dice(float a, float b) { A.dice = A.dice * 1664525u + 1013904223u; return a + (A.dice >> 8) * (b - a) / 16777216.f; }
static const Sound &any(const Clip3 &c) { return c.s[(int)dice(0, c.n - 0.001f)]; }
static float cutoff(float hz) { return hz >= 20000 ? 1 : 1 - expf(-2 * PI * hz / AUDIO_RATE); }

void audio_init() {
    memset((void *)&A, 0, sizeof A);
    pthread_mutex_init(&A.lock, nullptr);
    A.music = true;
    A.noise = 0x9e3779b9;
    A.dice = 77;
    A.ear = identity();
    A.level = 1;
    A.rotor = A.sea = -1;
    A.gull = 5 * AUDIO_RATE;
    A.pistol = load("pistol", 2);
    A.rifle = load("rifle", 2);
    A.ak = load("ak", 3);
    A.shotgun = load("shotgun", 3);
    A.heavy = load("heavy", 2);
    A.metal = load("metal", 6);
    A.casing = load("casing", 3);
    A.thud = load("thud", 2);
    A.hit = load("hit", 4);
    A.gulls = load("gull", 6);
    A.boom.s[0] = sound("boom");
    A.boom.n = 1;
    A.reload = sound("reload");
    A.reload_rifle = sound("reload_rifle");
    A.pump = sound("pump");
    A.change = sound("switch");
}
void audio_mood(Mood m) { A.mood = m; }
void audio_music(bool on) { A.music = on; }
void audio_swap_rears(bool on) { A.swap = on; }
void audio_listener(const xf &ear, float indoors) {
    pthread_mutex_lock(&A.lock);
    A.ear = ear;
    A.indoors = indoors;
    pthread_mutex_unlock(&A.lock);
}

// ================================================================ starting voices (lock held)

struct Guard { Guard() { pthread_mutex_lock(&A.lock); } ~Guard() { pthread_mutex_unlock(&A.lock); } };

template <int N> static Voice &take(Voice (&list)[N]) {
    Voice *best = nullptr;
    for (Voice &v : list) {
        if (!v.on) { best = &v; break; }
        if (v.loop) continue;
        if (!best || v.length - v.age < best->length - best->age) best = &v;
    }
    memset((void *)best, 0, sizeof *best);
    best->on = best->fresh = true;
    best->cut = 1;
    return *best;
}
static void begin(Voice &v, const Sound &s, float gain, float pitch, float delay) {
    v.wave = SAMPLE;
    v.data = s.data;
    v.length = s.samples - 2;
    v.step = pitch;
    v.gain = gain;
    v.wait = (int)(delay * AUDIO_RATE);
}
struct How { float gain = 1, pitch = 1, reach = 5, wet = 0.35f, bass = 0, delay = 0, hz = 20000; bool plain = false; };
/** A recording somewhere in the world: later and duller with distance, muffled behind walls. */
static void at_place(const Sound &s, v3 p, const How &h) {
    Voice &v = take(A.v);
    v3 d = p - A.ear.p;
    float l = len(d), hz = h.hz;
    if (!h.plain && l > 1.5f && stage_trace(A.ear.p, d * (1 / l), 0.5f, l) < l - 1.2f) hz = min(hz, 1400.f);
    begin(v, s, h.gain, h.pitch, h.delay + l / 343);
    v.world = true;
    v.p = p;
    v.reach = h.reach;
    v.wet = h.wet;
    v.bass = h.bass;
    v.cut = cutoff(min(hz, 17000 * expf(-l / 55) + 900));
}
/** A recording from fixed speakers. */
static void at_ear(const Sound &s, float l, float c, float r, const How &h, float around = 0) {
    Voice &v = take(A.v);
    begin(v, s, h.gain, h.pitch, h.delay);
    v.speaker[CH_L] = l; v.speaker[CH_C] = c; v.speaker[CH_R] = r;
    v.speaker[CH_SL] = l * around; v.speaker[CH_SR] = r * around;
    v.bass = h.bass;
    v.wet = h.wet;
    v.cut = cutoff(h.hz);
}
/** Distant slaps off the containers, from all round. */
static void slaps(const Sound &s, float gain, float pitch) {
    if (A.indoors > 0.5f) return;
    for (int i = 0; i < 4; i++) {
        float a = dice(0, 2 * PI);
        at_place(s, A.ear.p + v3{sinf(a), 0.1f, cosf(a)} * 12, {gain * dice(0.5f, 1), pitch * 0.96f, 12, 0.7f, 0, dice(0.09f, 0.42f), dice(700, 1900), true});
    }
}
static void on_pad(int player, const Sound &s, float gain, float pitch = 1, float delay = 0) { begin(take(A.pad[player]), s, gain, pitch, delay); }

struct Note {
    Shape wave;
    float from, to, gain, time;
    float delay = 0, pan = 0, q = 0.7f, cut = 0, wet = 0, around = 0, attack = 0;
};
static void tone(Voice &v, const Note &n) {
    float frames = n.time * AUDIO_RATE;
    v.wave = n.wave;
    v.wait = (int)(n.delay * AUDIO_RATE);
    v.length = (int)frames;
    v.freq = n.from;
    v.sweep = powf(max(20.f, n.to) / n.from, 1 / frames);
    v.gain = n.gain;
    v.decay = powf(0.001f / max(n.gain, 0.002f), 1 / frames);
    v.q = 1 / max(n.q, 0.5f);
    v.cut = n.cut ? cutoff(n.cut) : 1;
    v.wet = n.wet;
    float l = 0.7f * min(1.f, 1 - n.pan), r = 0.7f * min(1.f, 1 + n.pan);
    v.speaker[CH_L] = l; v.speaker[CH_R] = r;
    v.speaker[CH_SL] = v.speaker[CH_BL] = l * n.around;
    v.speaker[CH_SR] = v.speaker[CH_BR] = r * n.around;
}
static void play(const Note &n) { tone(take(A.v), n); }

// ================================================================ score

static float hz(int n) { return 440 * powf(2, (n - 69) / 12.f); }
static void drum(const Sound &s, float gain, float pitch, float hz_, float pan = 0, float around = 0.25f, float wet = 0.3f, float bass = 0) {
    at_ear(s, 0.75f * min(1.f, 1 - pan), 0, 0.75f * min(1.f, 1 + pan), {gain, pitch, 1, wet, bass, 0, hz_}, around);
}
/** Low strings, war drums and scrap metal. Sixteenth notes, eight-bar pattern. */
static void sequence(int step) {
    static const int calm[8] = {38, 38, 41, 43, 38, 38, 34, 36}, boss[8] = {36, 36, 37, 37, 36, 36, 39, 38};
    static const int figure[16] = {0, 0, 12, 0, 0, 7, 0, 0, 3, 0, 12, 0, 0, 2, 0, 0};
    int s = step % 16, bar = step / 16 % 8, root = (A.mood == MOOD_BOSS ? boss : calm)[bar];
    bool fight = A.mood >= MOOD_FIGHT;
    // Drone: two detuned saws, wide.
    if (s == 0) {
        float f = hz(root - 12), t = A.mood == MOOD_MENU ? 3.4f : 2.3f;
        play({SAW, f, f, 0.10f, t, 0, -0.5f, 0.7f, 240, 0.4f, 0.7f});
        play({SAW, f * 1.006f, f * 1.006f, 0.10f, t, 0, 0.5f, 0.7f, 240, 0.4f, 0.7f});
        static const int chord[3] = {24, 31, 34};
        if (bar % 2 == 0) for (int n : chord) play({SAW, hz(root + n - 12), hz(root + n - 12), 0.022f, 3.2f, 0, n == 31 ? 0.6f : n == 34 ? -0.6f : 0.f, 0.7f, 900, 0.8f, 1});
    }
    if (A.mood == MOOD_MENU) { if (s == 0 && bar % 4 == 0) drum(A.boom.s[0], 0.20f, 0.6f, 500, 0, 0.5f, 0.8f, 0.3f); return; }
    // Ostinato
    if (fight || s % 2 == 0) {
        float f = hz(root + figure[s]);
        play({SAW, f, f, fight ? 0.085f : 0.06f, 0.16f, 0, s % 4 ? 0.35f : -0.35f, 0.7f, fight ? 1100.f : 520.f, 0.25f, 0.2f});
    }
    // War drums
    static const float big[16] = {1, 0, 0, 0, 0, 0, 0.7f, 0, 0.9f, 0, 0, 0.5f, 0, 0, 0.6f, 0};
    static const float all[16] = {1, 0, 0.35f, 0.5f, 0.8f, 0, 0.45f, 0.35f, 1, 0, 0.35f, 0.7f, 0.8f, 0.3f, 0.6f, 0.5f};
    float hit = (fight ? all : big)[s];
    if (hit > 0) drum(A.heavy.s[s & 1], 0.17f * hit, s % 8 ? 0.55f : 0.42f, 650, s % 4 == 2 ? 0.5f : s % 4 == 3 ? -0.5f : 0.f, 0.35f, 0.5f, 0.12f);
    if (fight && (s == 4 || s == 12)) drum(A.metal.s[bar % 6], 0.10f, 0.6f, 5000, bar % 2 ? 0.4f : -0.4f, 0.5f, 0.6f);
    if (fight && s % 2 == 0) play({NOISE_HIGH, 8000, 8000, 0.016f, 0.045f, 0, s % 4 ? 0.3f : -0.3f});
    if (s == 0 && bar % 4 == 0) drum(A.boom.s[0], 0.22f, 0.7f, 700, 0, 0.6f, 0.9f, 0.4f);
}

// ================================================================ mixing

static inline float voice_next(Voice &v) {
    float s;
    if (v.wave == SAMPLE) {
        int i = (int)v.at;
        float f = (float)(v.at - i);
        s = lerp(v.data[i], v.data[i + 1], f) * (1 / 32768.f);
        v.at += v.step;
        if (v.at >= v.length) { if (v.loop) v.at -= v.length; else v.on = false; }
        v.age = (int)v.at;
        s *= v.gain;
    } else {
        if (v.wave <= NOISE_HIGH) {
            A.noise = A.noise * 1664525u + 1013904223u;
            float in = (float)(int)A.noise * (1 / 2147483648.f), f = min(1.2f, 2 * PI * v.freq / AUDIO_RATE);
            v.low = clamp(v.low + f * v.band, -4.f, 4.f);
            float high = in - v.low - v.q * v.band;
            v.band = clamp(v.band + f * high, -4.f, 4.f);
            s = v.wave == NOISE_LOW ? v.low : v.wave == NOISE_BAND ? v.band : high;
        } else {
            v.phase += v.freq / AUDIO_RATE;
            v.phase -= (int)v.phase;
            s = v.wave == SINE ? sinf(v.phase * 2 * PI) : v.wave == SAW ? v.phase * 2 - 1
              : v.wave == SQUARE ? (v.phase < 0.5f ? 1.f : -1.f) : fabsf(v.phase * 4 - 2) - 1;
        }
        s *= v.gain * min(1.f, v.age * (1 / 96.f));
        v.gain *= v.decay;
        v.freq *= v.sweep;
        if (++v.age >= v.length) v.on = false;
    }
    if (v.cut < 1) { v.state += (s - v.state) * v.cut; s = v.state; }
    return s;
}
/** Speaker gains for a world position: constant power between the two nearest speakers. */
static void pan(const Voice &v, float *g) {
    v3 d = v.p - A.ear.p;
    float x = dot(d, A.ear.x), z = -dot(d, A.ear.z), l = len(d);
    float deg = atan2f(x, z) / RAD, loud = v.reach / max(v.reach, powf(l, 1.15f));
    if (deg < 0) deg += 360;
    for (int c = 0; c < AUDIO_CH; c++) g[c] = 0;
    for (int i = 0; i < 7; i++) {
        float a = ANGLE[RING[i]], b = ANGLE[RING[(i + 1) % 7]];
        if (a < 0) a += 360;
        if (b <= 0) b += 360;
        if (deg < a || deg > b) continue;
        float t = (deg - a) / (b - a) * PI / 2;
        g[RING[i]] = cosf(t) * loud;
        g[RING[(i + 1) % 7]] = sinf(t) * loud;
        break;
    }
    float close = clamp(1.4f - l * 0.7f, 0.f, 1.f); // on top of us: everywhere
    for (int c = 0; c < AUDIO_CH; c++) if (c != CH_LFE) g[c] = lerp(g[c], 0.38f, close);
}

static void ambience() {
    if (A.sea < 0) {
        for (int k = 0; k < 2; k++) {
            Voice &v = take(A.v);
            begin(v, sound(k ? "sea1" : "sea0"), 0.10f, k ? 0.97f : 1, 0);
            v.loop = true;
            v.cut = cutoff(3800);
            v.speaker[k ? CH_R : CH_L] = 0.6f;
            v.speaker[k ? CH_SR : CH_SL] = 0.9f;
            v.speaker[k ? CH_BL : CH_BR] = 0.9f;
            A.sea = &v - A.v;
        }
    }
    if ((A.gull -= 256) < 0) {
        A.gull = (int)(dice(5, 16) * AUDIO_RATE);
        float a = dice(0, 2 * PI);
        at_place(any(A.gulls), A.ear.p + v3{sinf(a) * 26, 14, cosf(a) * 26}, {0.28f, dice(0.92f, 1.06f), 14, 0.6f, 0, 0, 6000, true});
    }
}

/** Eight delay lines feeding each other; six come out of six speakers, so the echo surrounds you. */
static void reverb(const float *send, float (*bus)[AUDIO_CH], int n) {
    static const int out_len[LINES] = {5231, 6121, 7193, 8317, 9439, 10729, 12101, 13807}, in_len[LINES] = {1427, 1783, 2137, 2459, 2837, 3259, 3671, 4157};
    static const u8 to[LINES] = {CH_L, CH_BR, CH_SL, CH_R, CH_SR, CH_BL, CH_SL, CH_SR};
    A.room = lerp(A.room, A.indoors, 0.03f);
    bool in = A.room > 0.5f;
    float keep = in ? 0.80f : 0.52f, damp = in ? 0.42f : 0.22f, wet = in ? 0.55f : 0.42f;
    for (int i = 0; i < n; i++) {
        float x[LINES], sum = 0;
        for (int k = 0; k < LINES; k++) {
            float s = A.line[k][(A.head - (in ? in_len : out_len)[k]) & (LINE - 1)];
            A.damp[k] += (s - A.damp[k]) * damp;
            x[k] = A.damp[k] * keep;
            sum += x[k];
        }
        for (int k = 0; k < LINES; k++) {
            A.line[k][A.head] = send[i] * 0.5f + x[k] - sum * (2.f / LINES) + 1e-18f; // Householder
            bus[i][to[k]] += x[k] * wet;
        }
        A.head = (A.head + 1) & (LINE - 1);
    }
}

void audio_mix(float *out, int frames, int channels) {
    constexpr int N = 256;
    static float bus[N][AUDIO_CH], send[N], low[N];
    for (; frames > 0; frames -= N, out += N * channels) {
        int n = min(frames, N);
        memset(bus, 0, sizeof bus);
        memset(send, 0, sizeof send);
        memset(low, 0, sizeof low);
        {
            Guard g;
            ambience();
            A.until -= n;
            if (A.until <= 0) {
                A.until += (int)(AUDIO_RATE * 60.f / (A.mood == MOOD_BOSS ? 144 : A.mood == MOOD_MENU ? 84 : 126) / 4);
                if (A.music) sequence(A.step);
                A.step++;
            }
            for (Voice &v : A.v) {
                if (!v.on) continue;
                if (v.wait >= n) { v.wait -= n; continue; }
                float goal[AUDIO_CH];
                if (v.world) pan(v, goal); else memcpy(goal, v.speaker, sizeof goal);
                if (v.fresh) { memcpy(v.now, goal, sizeof goal); v.fresh = false; }
                float loud = 0;
                for (float g_ : goal) loud = max(loud, g_);
                int i = v.wait;
                v.wait = 0;
                for (; i < n && v.on; i++) {
                    float s = voice_next(v);
                    for (int c = 0; c < AUDIO_CH; c++) { v.now[c] += (goal[c] - v.now[c]) * 0.004f; bus[i][c] += s * v.now[c]; }
                    send[i] += s * v.wet * (0.35f + 0.65f * loud);
                    low[i] += s * v.bass * loud;
                }
            }
            reverb(send, bus, n);
        }
        for (int i = 0; i < n; i++) {
            A.lfe += (low[i] - A.lfe) * cutoff(110);
            A.hum += (A.lfe - A.hum) * cutoff(110);
            bus[i][CH_LFE] = A.hum * 2.2f;
            float peak = 0;
            for (float s : bus[i]) peak = max(peak, fabsf(s));
            float want = peak > 0.9f ? 0.9f / peak : 1;
            A.level = want < A.level ? want : A.level + (want - A.level) * 0.00004f; // instant attack, slow release
            float *o = out + i * channels, *b = bus[i];
            for (int c = 0; c < AUDIO_CH; c++) b[c] *= A.level;
            if (channels == AUDIO_CH) {
                if (A.swap) for (int c = 0; c < 2; c++) { float t = b[CH_BL + c]; b[CH_BL + c] = b[CH_SL + c]; b[CH_SL + c] = t; }
                memcpy(o, b, sizeof(float) * AUDIO_CH);
            } else {
                float mid = b[CH_C] * 0.7f + b[CH_LFE] * 0.5f;
                o[0] = clamp((b[CH_L] + mid + (b[CH_SL] + b[CH_BL]) * 0.6f) * 0.7f, -1.f, 1.f);
                o[1] = clamp((b[CH_R] + mid + (b[CH_SR] + b[CH_BR]) * 0.6f) * 0.7f, -1.f, 1.f);
            }
        }
    }
}
void audio_speaker(int player, int16_t *out, int frames) {
    Guard g;
    for (int i = 0; i < frames; i++) {
        float s = 0;
        for (Voice &v : A.pad[player]) {
            if (!v.on) continue;
            if (v.wait > 0) { v.wait--; continue; }
            s += voice_next(v);
        }
        out[i] = (int16_t)(clamp(s / (1 + fabsf(s) * 0.4f), -1.f, 1.f) * 32000);
    }
}

// ================================================================ the game's sounds

void audio_rotor(v3 p, float gain, float pitch) {
    Guard g;
    if (A.rotor < 0) {
        if (gain <= 0) return;
        Voice &v = take(A.v);
        begin(v, sound("rotor"), 0, 1, 0);
        v.loop = v.world = true;
        v.reach = 24;
        v.bass = 0.5f;
        v.wet = 0.2f;
        A.rotor = &v - A.v;
    }
    Voice &v = A.v[A.rotor];
    v.p = p;
    v.gain = gain;
    v.step = pitch;
    v.cut = cutoff(12000 * expf(-len(p - A.ear.p) / 70) + 700);
    if (gain <= 0) { v.on = v.loop = false; A.rotor = -1; }
}
void snd_shot(int w, int player, float side) {
    Guard g;
    float l = 0.62f - side * 0.25f, r = 0.62f + side * 0.25f, p = dice(0.97f, 1.03f);
    if (w == 2) {
        const Sound &s = any(A.shotgun);
        at_ear(s, l, 0.5f, r, {0.85f, p, 1, 0.55f, 0.8f}, 0.25f);
        at_ear(A.pump, l, 0.4f, r, {0.35f, 1, 1, 0.1f, 0, 0.32f});
        slaps(s, 0.16f, p);
        on_pad(player, A.pump, 0.9f, 1, 0.32f);
        on_pad(player, s, 0.55f);
    } else {
        const Sound &s = any(w ? A.rifle : A.pistol);
        at_ear(s, l, 0.5f, r, {w ? 0.55f : 0.7f, p, 1, 0.45f, w ? 0.35f : 0.5f}, 0.2f);
        slaps(s, w ? 0.07f : 0.12f, p);
        on_pad(player, s, 0.5f, 1.05f);
    }
}
void snd_dry(int p) { Guard g; at_ear(A.change, 0.4f, 0.4f, 0.4f, {0.35f, 1.6f, 1, 0.05f}); on_pad(p, A.change, 0.8f, 1.6f); }
void snd_reload(int p, int w) {
    Guard g;
    const Sound &s = w == 2 ? A.pump : w ? A.reload_rifle : A.reload;
    at_ear(s, 0.5f, 0.4f, 0.5f, {0.4f, 1.15f, 1, 0.08f});
    on_pad(p, s, 0.9f, 1.15f);
}
void snd_switch(int p) { Guard g; at_ear(A.change, 0.5f, 0.4f, 0.5f, {0.45f, 1, 1, 0.08f}); on_pad(p, A.change, 0.9f); }
void snd_casing(v3 p) { Guard g; at_place(any(A.casing), p, {0.10f, dice(0.95f, 1.25f), 1.5f, 0.15f}); }
void snd_ricochet(v3 p) { Guard g; at_place(any(A.metal), p, {0.30f, dice(0.85f, 1.3f), 6, 0.4f}); }
void snd_thud(v3 p, bool head) {
    Guard g;
    at_place(any(A.hit), p, {head ? 0.75f : 0.6f, dice(0.9f, 1.1f), 9, 0.2f, 0.1f});
    if (head) play({TRIANGLE, 1250, 1900, 0.05f, 0.10f});
}
void snd_fall(v3 p) { Guard g; at_place(any(A.thud), p, {0.5f, dice(0.6f, 0.75f), 6, 0.3f, 0.2f, 0, 1800}); }
void snd_enemy_shot(v3 p, int kind, bool close) {
    Guard g;
    const Sound &s = any(kind ? A.heavy : A.ak);
    at_place(s, p, {0.62f, dice(0.94f, 1.04f), 9, 0.6f, 0.15f});
    if (!close) return;
    // The crack of the round itself, passing from the muzzle to behind the player.
    v3 d = unit(A.ear.p - p), past = A.ear.p + d * 2.5f + A.ear.x * dice(-1.4f, 1.4f);
    float when = 0.2f;
    at_place(any(A.metal), past, {0.22f, dice(1.7f, 2.2f), 4, 0.3f, 0, when, 9000, true});
    play({NOISE_BAND, 5200, 900, 0.22f, 0.16f, when, dice(-0.6f, 0.6f), 3, 0, 0.2f, 1});
}
void snd_warn(v3 p) {
    Guard g;
    at_place(A.change, p, {0.55f, 1.35f, 16, 0.1f, 0, 0, 20000, true});
    play({SINE, 1150, 1500, 0.045f, 0.13f});
}
void snd_explosion(v3 p, float size) {
    Guard g;
    float k = clamp(size, 0.4f, 2.f), pitch = dice(0.9f, 1.05f) / sqrtf(k);
    at_place(A.boom.s[0], p, {min(1.f, 0.8f * k), pitch, 16 * k, 0.7f, 1.3f});
    at_place(any(A.heavy), p, {0.4f, 0.5f, 14, 0.5f, 0.6f});
    for (int i = 0; i < 5; i++) at_place(any(A.metal), p + v3{dice(-6, 6), 0, dice(-6, 6)}, {0.18f, dice(0.6f, 1.2f), 6, 0.4f, 0, dice(0.35f, 1.5f)}); // debris coming down
    slaps(A.boom.s[0], 0.16f, pitch * 0.9f);
}
void snd_step(v3 p, float gain) { Guard g; at_place(any(A.thud), p, {gain, dice(1.1f, 1.5f), 4, 0.12f, 0, 0, 1500}); }
void snd_hurt(int p) {
    Guard g;
    at_ear(any(A.hit), 0.8f, 0.8f, 0.8f, {0.9f, 0.7f, 1, 0.2f, 0.9f}, 0.8f);
    play({SINE, 70, 38, 0.5f, 0.5f});
    play({SINE, 3400, 3300, 0.03f, 1.6f, 0, 0, 0.7f, 0, 0, 0.8f}); // ringing ears
    on_pad(p, any(A.hit), 1, 0.8f);
}
void snd_pickup() { Guard g; for (int i = 0; i < 3; i++) { float f = i == 0 ? 660 : i == 1 ? 880 : 1320; play({TRIANGLE, f, f, 0.09f, 0.18f, i * 0.07f, 0, 0.7f, 0, 0.4f, 0.4f}); } }
void snd_tick(bool high) { Guard g; float f = high ? 1400 : 950; play({SINE, f, f, 0.12f, 0.05f}); }
void snd_go() { Guard g; at_ear(A.boom.s[0], 0.6f, 0.3f, 0.6f, {0.35f, 1.1f, 1, 0.7f, 0.6f, 0, 2500}, 0.6f); }
void snd_speaker(int c) {
    Guard g;
    Voice &v = take(A.v);
    begin(v, A.pistol.s[0], 0.7f, 1, 0);
    v.speaker[c] = 1;
}
