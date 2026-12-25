#include "audio.h"
#include <pthread.h>

enum Wave : u8 { NOISE_LOW, NOISE_BAND, NOISE_HIGH, SINE, SAW, SQUARE, TRIANGLE };
struct Voice {
    bool on;
    Wave wave;
    int wait, age, length;
    float freq, sweep, gain, decay, q, cut, pan;
    float phase, low, band;
};
constexpr int VOICES = 72;
static struct {
    pthread_mutex_t lock;
    Voice v[3][VOICES];
    Mood mood;
    bool music;
    int step, until;
    u32 noise;
} A;

void audio_init() {
    memset(&A, 0, sizeof A);
    pthread_mutex_init(&A.lock, nullptr);
    A.music = true;
    A.noise = 0x9e3779b9;
}
void audio_mood(Mood m) { A.mood = m; }
void audio_music(bool on) { A.music = on; }

struct Note {
    Wave wave;
    float from, to, gain, time;
    float delay = 0, pan = 0, q = 0.7f, cut = 0;
};
static void add(int bus, const Note &n) { // lock held
    Voice *best = nullptr;
    for (Voice &v : A.v[bus]) {
        if (!v.on) { best = &v; break; }
        if (!best || v.length - v.age < best->length - best->age) best = &v;
    }
    float frames = n.time * AUDIO_RATE;
    *best = {};
    best->wave = n.wave;
    best->wait = (int)(n.delay * AUDIO_RATE);
    best->length = (int)frames;
    best->freq = n.from;
    best->sweep = powf(max(20.f, n.to) / n.from, 1 / frames);
    best->gain = n.gain;
    best->decay = powf(0.001f / max(n.gain, 0.002f), 1 / frames);
    best->q = 1 / max(n.q, 0.5f);
    best->cut = n.cut ? 1 - expf(-2 * PI * n.cut / AUDIO_RATE) : 0;
    best->pan = clamp(n.pan, -1.f, 1.f);
    best->on = true;
}
static void play(const Note &n, int bus = 0) {
    pthread_mutex_lock(&A.lock);
    add(bus, n);
    pthread_mutex_unlock(&A.lock);
}

static inline float voice_next(Voice &v) {
    float s;
    if (v.wave <= NOISE_HIGH) {
        A.noise = A.noise * 1664525u + 1013904223u;
        float in = (float)(int)A.noise * (1 / 2147483648.f);
        float f = min(1.2f, 2 * PI * v.freq / AUDIO_RATE);
        v.low += f * v.band;
        float high = in - v.low - v.q * v.band;
        v.band += f * high;
        v.low = clamp(v.low, -4.f, 4.f);
        v.band = clamp(v.band, -4.f, 4.f);
        s = v.wave == NOISE_LOW ? v.low : v.wave == NOISE_BAND ? v.band : high;
    } else {
        v.phase += v.freq / AUDIO_RATE;
        v.phase -= (int)v.phase;
        s = v.wave == SINE ? sinf(v.phase * 2 * PI) : v.wave == SAW ? v.phase * 2 - 1
          : v.wave == SQUARE ? (v.phase < 0.5f ? 1.f : -1.f) : fabsf(v.phase * 4 - 2) - 1;
        if (v.cut) { v.low += (s - v.low) * v.cut; s = v.low; }
    }
    s *= v.gain;
    v.gain *= v.decay;
    v.freq *= v.sweep;
    if (++v.age >= v.length) v.on = false;
    return s;
}

static float hz(int n) { return 440 * powf(2, (n - 69) / 12.f); }

static void sequence(int step) { // lock held
    const float M = 0.26f;
    static const int calm[8] = {40, 40, 43, 45, 40, 40, 36, 38}, boss[8] = {36, 36, 37, 37, 36, 36, 39, 38};
    static const int arp[8] = {0, 7, 12, 15, 12, 7, 10, 12};
    int s = step % 16, bar = step / 16 % 8, root = (A.mood == MOOD_BOSS ? boss : calm)[bar];
    bool fight = A.mood >= MOOD_FIGHT;
    if (A.mood != MOOD_MENU || bar >= 4) {
        if (s % 4 == 0) add(0, {SINE, 150, 42, M, 0.18f});
        if (s % 4 == 2) add(0, {NOISE_HIGH, 8000, 8000, 0.14f * M, 0.05f});
    }
    if (fight && (s == 4 || s == 12)) add(0, {NOISE_BAND, 1900, 1900, 0.8f * M, 0.16f});
    if (s == 0 || s == 3 || s == 6 || s == 8 || s == 11 || s == 14)
        add(0, {SAW, hz(root + (s == 11 ? 12 : 0)), hz(root + (s == 11 ? 12 : 0)), 0.55f * M, 0.17f, 0, 0, 0.7f, fight ? 900.f : 420.f});
    if (A.mood != MOOD_MOVE && s % 2 == 0) {
        float f = hz(root + 24 + arp[(s / 2 + bar) % 8]);
        add(0, {SQUARE, f, f, (fight ? 0.14f : 0.09f) * M, 0.12f, 0, s % 4 ? 0.3f : -0.3f, 0.7f, 2600});
    }
    if (s == 0 && bar % 2 == 0)
        {
        static const int chord[3] = {24, 31, 36};
        for (int n : chord) add(0, {SAW, hz(root + n), hz(root + n), 0.08f * M, 1.5f, 0, 0, 0.7f, 1300});
    }
}

void audio_mix(int bus, int16_t *out, int frames) {
    pthread_mutex_lock(&A.lock);
    for (int i = 0; i < frames; i++) {
        if (bus == 0 && --A.until <= 0) {
            A.until = (int)(AUDIO_RATE * 60.f / (A.mood == MOOD_BOSS ? 148 : 136) / 4);
            if (A.music) sequence(A.step);
            A.step++;
        }
        float l = 0, r = 0;
        for (Voice &v : A.v[bus]) {
            if (!v.on) continue;
            if (v.wait > 0) { v.wait--; continue; }
            float s = voice_next(v);
            l += s * min(1.f, 1 - v.pan);
            r += s * min(1.f, 1 + v.pan);
        }
        auto squash = [](float x) { return (int16_t)(32000 * (x / (1 + fabsf(x) * 0.6f)) * 0.95f); }; // soft limit
        auto safe = [&](float x) { return squash(clamp(x, -1.4f, 1.4f)); };
        if (bus == 0) { out[i * 2] = safe(l); out[i * 2 + 1] = safe(r); }
        else out[i] = safe((l + r) * 0.5f);
    }
    pthread_mutex_unlock(&A.lock);
}

void snd_shot(int w, int player) {
    float pan = player == 0 ? -0.15f : 0.15f;
    if (w == 2) {
        play({NOISE_LOW, 5000, 200, 1, 0.45f, 0, pan});
        play({SINE, 130, 35, 0.8f, 0.3f});
        play({NOISE_BAND, 1800, 1800, 0.35f, 0.06f, 0.26f, pan, 3});
        play({NOISE_BAND, 1300, 1300, 0.35f, 0.06f, 0.36f, pan, 3});
    } else {
        bool smg = w == 1;
        play({NOISE_LOW, smg ? 5200.f : 7000.f, 350, smg ? 0.45f : 0.75f, smg ? 0.12f : 0.24f, 0, pan});
        play({SINE, smg ? 220.f : 190.f, 45, smg ? 0.4f : 0.6f, 0.12f});
    }
    play({NOISE_BAND, 3200, 900, 0.8f, w == 1 ? 0.06f : 0.12f, 0, 0, 1.2f}, player + 1);
}
void snd_dry(int p) {
    play({NOISE_BAND, 2600, 2600, 0.4f, 0.04f, 0, 0, 6});
    play({NOISE_BAND, 2600, 2600, 0.9f, 0.05f, 0, 0, 4}, p + 1);
}
void snd_reload(int p) {
    for (int bus = 0; bus <= p + 1; bus += p + 1) {
        play({NOISE_BAND, 1500, 1500, 0.5f, 0.05f, 0, 0, 4}, bus);
        play({NOISE_BAND, 2400, 2400, 0.7f, 0.06f, 0.13f, 0, 4}, bus);
    }
}
void snd_ricochet(float pan) {
    play({NOISE_HIGH, 3500, 3500, 0.12f, 0.05f, 0, pan});
    if (rnd() < 0.4f) play({SINE, rnd(2600, 3500), 900, 0.05f, 0.25f, 0, pan});
}
void snd_thud(float pan, bool head) {
    play({NOISE_LOW, 1100, 200, 0.45f, 0.09f, 0, pan});
    if (head) play({TRIANGLE, 1250, 1900, 0.25f, 0.12f, 0, pan});
}
void snd_enemy_shot(float pan, bool n) {
    play({NOISE_LOW, n ? 4200.f : 2600.f, 250, n ? 0.5f : 0.22f, 0.18f, 0, pan});
    if (n) play({NOISE_BAND, 4200, 900, 0.4f, 0.2f, 0.1f, -pan, 5});
}
void snd_warn(float pan) { play({SQUARE, 1150, 1500, 0.09f, 0.14f, 0, pan}); }
void snd_explosion(float pan) {
    play({NOISE_LOW, 2600, 60, 1, 1, 0, pan});
    play({SINE, 95, 26, 0.8f, 0.7f, 0, pan});
}
void snd_hurt(int p) {
    play({NOISE_LOW, 900, 120, 0.8f, 0.25f});
    play({SAW, 210, 60, 0.3f, 0.4f, 0, 0, 0.7f, 900});
    play({SAW, 330, 90, 0.8f, 0.35f}, p + 1);
}
void snd_pickup() { for (int i = 0; i < 3; i++) play({TRIANGLE, i == 0 ? 660.f : i == 1 ? 880.f : 1320.f, i == 0 ? 660.f : i == 1 ? 880.f : 1320.f, 0.25f, 0.16f, i * 0.07f}); }
void snd_tick(bool high) { float f = high ? 1400 : 950; play({SQUARE, f, f, 0.08f, 0.05f}); }
void snd_go() { play({SAW, 523, 523, 0.16f, 0.22f, 0, 0, 0.7f, 3000}); play({SAW, 784, 784, 0.16f, 0.22f, 0.1f, 0, 0.7f, 3000}); }
