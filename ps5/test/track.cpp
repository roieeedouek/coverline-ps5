// Made-up people in front of a made-up phone: does the game understand what they do?
#include "../src/track.h"
#include "../src/platform.h"
#include <functional>
#include <pthread.h>
#include <stdarg.h>
void take_positions(char *s); // as the phone sends it
static double g_ms = 1e6;
double clock_ms() { return g_ms; }
void log_line(const char *, ...) {}
const char *data_path(const char *) { return "/dev/null"; }
const char *asset_path(const char *) { return "/dev/null"; }
bool thread_start(void *(*)(void *), void *) { return false; }
static int g_bad;
static void check(bool ok, const char *what, float v = 0) { printf("%s %s (%.3f)\n", ok ? "ok  " : "FAIL", what, v); g_bad += !ok; }
static float noise(float a) { return a * (rand() / (float)RAND_MAX * 2 - 1); }
/** Runs secs seconds at 60 frames, with the phone sending rate samples a second, 70 ms late. */
static void run(float secs, int players, float rate, std::function<int(float, v3 *)> people, std::function<void(float)> each = {}) {
    float next = 0;
    for (float t = 0; t < secs; t += 1 / 60.f) {
        g_ms += 1000 / 60.;
        if (t >= next) { v3 p[4]; next += 1 / rate; int n = people(max(0.f, t - 0.07f), p); for (int i = 0; i < n; i++) p[i] = p[i] + v3{noise(0.004f), noise(0.004f), noise(0.03f)}; char s[300]; int k = snprintf(s, sizeof s, "70"); for (int i = 0; i < n; i++) k += snprintf(s + k, sizeof s - k, " %.4f %.4f %.4f", p[i].x, p[i].y, p[i].z); take_positions(s); }
        track_update(1 / 60.f, players);
        if (each) each(t);
    }
}
int main() {
    auto still = [](float, v3 *p) { p[0] = {0.1f, 0.7f, 2.5f}; return 1; };
    for (float rate : {12.f, 30.f, 60.f}) {
        printf("-- %.0f samples a second\n", rate);
        run(3, 1, rate, still);
        check(body(0).seen, "seen");
        float shake = 0;
        run(3, 1, rate, still, [&](float) { shake = max(shake, len(v3{body(0).head.x, body(0).head.y, 0})); });
        check(shake < 0.012f, "steady when still", shake);
        float err = 0;
        run(4, 1, rate, [](float t, v3 *p) { p[0] = {0.1f - 0.25f * sinf(t * 2), 0.7f, 2.5f}; return 1; }, [&](float t) { if (t > 0.5f) err = max(err, fabsf(body(0).head.x - 0.25f * sinf(t * 2))); });
        check(err < 0.09f, "leaning follows (picture left = my right)", err);
        run(1, 1, rate, still);
        float most = 0, jog = 0;
        run(1, 1, rate, [](float t, v3 *p) { p[0] = {0.1f, 0.7f - 0.4f * smooth(min(1.f, t * 3)), 2.5f}; return 1; }, [&](float) { most = max(most, body(0).duck); });
        check(most > 0.95f, "duck", most);
        run(1, 1, rate, still);
        check(body(0).duck < 0.05f, "up again", body(0).duck);
        most = 0;
        run(1, 1, rate, [](float t, v3 *p) { p[0] = {0.1f - 0.35f * smooth(min(1.f, t * 2.5f)), 0.7f, 2.5f}; return 1; }, [&](float) { most = max(most, body(0).slide); });
        check(most > 0.6f, "side step", most);
        run(1.5f, 1, rate, still);
        run(3, 1, rate, [](float t, v3 *p) { p[0] = {0.1f, 0.7f + 0.035f * sinf(t * 2 * PI * 2.6f), 2.5f}; return 1; }, [&](float t) { if (t > 2) jog = max(jog, body(0).jog); });
        check(jog > 0.8f, "jogging", jog);
        jog = 0;
        run(3, 1, rate, still, [&](float t) { if (t > 1.5f) jog = max(jog, body(0).jog); });
        check(jog < 0.05f, "no jogging when still", jog);
    }
    printf("-- others\n");
    run(2, 1, 30, [](float t, v3 *p) { p[0] = {0.1f, 0.7f, 2.5f}; p[1] = {-0.9f, 0.6f, 1.9f}; return 2; });
    check(fabsf(body(0).head.x) < 0.05f, "a passer-by is ignored", body(0).head.x);
    run(1.5f, 1, 30, [](float, v3 *) { return 0; });
    check(!body(0).seen && len(body(0).head) < 0.02f, "gone when out of view", len(body(0).head));
    auto pair = [](float, v3 *p) { p[0] = {-0.5f, 0.6f, 2.5f}; p[1] = {0.5f, 0.7f, 2.4f}; return 2; };
    run(3, 2, 30, pair); track_recentre();
    run(1, 2, 30, pair);
    check(body(0).seen && body(1).seen, "two seen");
    float a = 0, b = 0;
    run(1, 2, 30, [](float t, v3 *p) { p[1] = {-0.5f, 0.6f, 2.5f}; p[0] = {0.5f, 0.7f - 0.4f * smooth(min(1.f, t * 3)), 2.4f}; return 2; });
    a = body(0).duck, b = body(1).duck;
    check(a > 0.95f && b < 0.05f, "the one on the picture's right is player 1", b);
    run(1, 2, 30, pair);
    run(1.5f, 2, 30, [](float, v3 *p) { p[0] = {-0.45f, 0.6f, 2.5f}; return 1; });
    check(!body(0).seen && body(1).seen, "one hidden: the other keeps their place", body(1).head.x);
    track_recentre();
    run(0.5f, 2, 30, pair);
    auto four = [](float, v3 *p) { for (int i = 0; i < 4; i++) p[i] = {1.05f - 0.7f * i, 0.6f + 0.05f * i, 2.6f}; return 4; };
    run(3, 4, 30, four);
    track_recentre();
    run(1, 4, 30, four);
    check(body(0).seen && body(1).seen && body(2).seen && body(3).seen, "four seen");
    run(1, 4, 30, [](float t, v3 *p) { // sent in any order; the third from the left ducks
        for (int i = 0; i < 4; i++) p[(i * 3 + 1) % 4] = {1.05f - 0.7f * i, 0.6f + 0.05f * i - (i == 2 ? 0.4f * smooth(min(1.f, t * 3)) : 0), 2.6f};
        return 4; });
    check(body(2).duck > 0.95f && body(0).duck + body(1).duck + body(3).duck < 0.05f, "only the third ducks", body(2).duck);
    run(1, 4, 30, four);
    run(1.5f, 4, 30, [](float, v3 *p) { p[0] = {1.05f, 0.6f, 2.6f}; p[1] = {-0.35f, 0.7f, 2.6f}; p[2] = {-1.05f, 0.75f, 2.6f}; return 3; });
    check(body(0).seen && !body(1).seen && body(2).seen && body(3).seen && fabsf(body(2).head.x) < 0.05f, "second hidden: the rest keep their places", body(2).head.x);
    run(3, 3, 30, [](float, v3 *p) { for (int i = 0; i < 4; i++) p[i] = {1.05f - 0.7f * i, 0.6f, i == 1 ? 4.2f : 2.6f}; return 4; });
    check(body(0).seen && body(1).seen && body(2).seen && fabsf(body(1).head.x) < 0.05f, "three play, one watches from behind", body(1).head.x);
    auto moved = [](float, v3 *p) { for (int i = 0; i < 3; i++) p[i] = {(i ? 0.75f : 1.05f) - 0.7f * i, 0.6f, 2.6f}; return 3; };
    auto three = [](float, v3 *p) { for (int i = 0; i < 3; i++) p[i] = {1.05f - 0.7f * i, 0.6f, 2.6f}; return 3; };
    run(1, 1, 30, three); // the count changes: everyone is found afresh
    run(3, 3, 30, three);
    run(1.5f, 3, 30, moved);
    track_recentre(1);
    run(0.5f, 3, 30, moved);
    check(fabsf(body(1).head.x) < 0.05f && body(2).head.x > 0.2f, "re-centring one leaves the others", body(2).head.x);
    run(1, 1, 30, three);
    run(4.5f, 4, 11, [](float t, v3 *p) { // nobody stands still, and now and then someone is missed
        int n = 0, miss = (int)(t * 11) % 5;
        for (int i = 0; i < 4; i++) if (i != miss) p[n++] = {1.05f - 0.7f * i + 0.1f * sinf(t * 5 + i), 0.6f, 2.6f};
        return n; });
    check(body(0).seen && body(1).seen && body(2).seen && body(3).seen, "four who never stand still");
    float widest = 0;
    for (int i = 0; i < 4; i++) widest = max(widest, fabsf(body(i).head.x));
    check(widest < 0.25f, "their middle is about right", widest);
    printf(g_bad ? "%d FAILED\n" : "all ok\n", g_bad);
    return g_bad != 0;
}
