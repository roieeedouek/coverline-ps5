// Runs only the phone tracking: phone <seconds> [players] prints what the game would get, 30 times a second.
#include "../src/track.h"
#include "../src/platform.h"
#include <pthread.h>
#include <stdarg.h>
#include <time.h>
#include <unistd.h>
double clock_ms() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec * 1e-6; }
void log_line(const char *f, ...) { va_list a; va_start(a, f); vfprintf(stderr, f, a); va_end(a); fputc('\n', stderr); }
const char *data_path(const char *n) { static char p[300]; snprintf(p, 300, "/tmp/%s", n); return p; }
const char *asset_path(const char *n) { static char p[300]; snprintf(p, 300, "build/%s", n); return p; }
bool thread_start(void *(*run)(void *), void *arg) { pthread_t t; if (pthread_create(&t, nullptr, run, arg)) return false; pthread_detach(t); return true; }
int main(int n, char **a) {
    track_start();
    const int players = n > 2 ? atoi(a[2]) : 1;
    double t0 = clock_ms(), end = t0 + (n > 1 ? atof(a[1]) : 30) * 1000;
    setvbuf(stdout, nullptr, _IOLBF, 0);
    while (clock_ms() < end) {
        track_update(1 / 60.f, players);
        static int k;
        if (k++ % 2 == 0 && track_linked()) for (int i = 0; i < players; i++) {
            const Body &b = body(i);
            printf("%.3f P%d %d %.3f %.3f %.3f %.2f %.2f %.2f\n", clock_ms() / 1000, i + 1, b.seen, b.head.x, b.head.y, b.head.z, b.duck, b.jog, b.slide);
        }
        usleep(16000);
    }
}
