#include "track.h"
#include "platform.h"
extern "C" {
#include "vendor/qrcodegen.h"
}
#include <arpa/inet.h>
#include <bearssl.h>
#include <ctype.h>
#include <errno.h>
#include <immintrin.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <pthread.h>
#include <signal.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

double clock_ms();
constexpr int PORT = 8443;

// ================================================================ from positions to moves

struct Person {
    v3 mean; // where they have been on average
    float known; // seconds in view
    bool seen, based;
    v3 p, v;         // filtered position and velocity: their right, up, back
    v3 base;         // where they stand when centred
    double when;     // seconds
    float quiet, tall; // time spent still, and standing taller than the base
    float swing, jog;
    int bounce;      // last direction of the vertical motion
    double turned;   // when it last changed
    float turn_y;
    int beats;
};
static struct {
    pthread_mutex_t lock;
    Person who[PEOPLE];
    Body out[PEOPLE];
    double heard;
    int players;
    u32 centre; // seats to centre, one bit each
    char url[64];
    u8 qr[64 * 64];
    int qr_size;
} T = {PTHREAD_MUTEX_INITIALIZER, {}, {}, -99, 1, 0, {}, {}, 0};

__attribute__((weak)) double track_clock() { return clock_ms() * 1e-3; } // the tests bring their own
static double seconds() { return track_clock(); }

/** One-euro filter: steady when still, quick when moving. */
static void filter(Person &m, v3 to, double when) {
    float dt = clamp((float)(when - m.when), 1 / 120.f, 0.25f);
    if (!m.seen || when - m.when > 0.6) { m.p = to; m.v = {0, 0, 0}; m.when = when; return; }
    auto rate = [&](float hz) { float r = 2 * PI * hz * dt; return r / (1 + r); };
    v3 raw = (to - m.p) * (1 / dt);
    m.v = mix(m.v, raw, rate(3.0f));
    float *p = &m.p.x;
    const float *t = &to.x, *v = &m.v.x;
    static const float calm[3] = {1.1f, 1.1f, 0.5f}, eager[3] = {9, 9, 4}; // distance is the noisiest
    for (int i = 0; i < 3; i++) p[i] += (t[i] - p[i]) * rate(calm[i] + eager[i] * fabsf(v[i]));
    m.when = when;
}
/** Running on the spot: the head bobs two to four times a second. */
static void feel_steps(Person &m) {
    if (m.p.y > m.turn_y && m.bounce > 0) m.turn_y = m.p.y;
    if (m.p.y < m.turn_y && m.bounce < 0) m.turn_y = m.p.y;
    if (!m.bounce) { m.bounce = 1; m.turn_y = m.p.y; }
    if ((m.p.y - m.turn_y) * m.bounce > -0.014f) { if (m.when - m.turned > 0.55) m.beats = 0; return; }
    double gap = m.when - m.turned;
    m.beats = gap > 0.08 && gap < 0.45 ? min(m.beats + 1, 8) : 0;
    m.turned = m.when;
    m.bounce = -m.bounce;
    m.turn_y = m.p.y;
}
void track_sample(const v3 *heads, int count, double when) {
    pthread_mutex_lock(&T.lock);
    T.heard = seconds();
    v3 at[8];
    int n = 0;
    // The phone faces the players, so its right is their left.
    for (int i = 0; i < count && n < (int)countof(at); i++) if (heads[i].z > 0.2f && heads[i].z < 8 && isfinite(heads[i].x + heads[i].y)) at[n++] = {-heads[i].x, heads[i].y, heads[i].z};
    for (int i = 1; i < n; i++) for (int k = i; k && at[k].x < at[k - 1].x; k--) { v3 t = at[k]; at[k] = at[k - 1]; at[k - 1] = t; } // left to right
    int to[PEOPLE] = {-1, -1, -1, -1};
    const int seats = T.players;
    if (seats == 1) { // whoever was playing, else the nearest
        float best = 1e9f;
        for (int i = 0; i < n; i++) { float d = T.who[0].seen ? len(at[i] - T.who[0].p) : at[i].z; if (d < best) { best = d; to[0] = i; } }
        if (T.who[0].seen && best > 1.2f) to[0] = -1;
    } else {
        while (n > seats) { // onlookers: leave out whoever is furthest from the TV
            int back = 0;
            for (int i = 1; i < n; i++) if (at[i].z > at[back].z) back = i;
            for (int i = back; i < n - 1; i++) at[i] = at[i + 1];
            n--;
        }
        // Someone may be hidden. Keep the order, and choose the seats that fit best.
        float best = 1e9f;
        for (int mask = 0; mask < 1 << seats; mask++) {
            if (__builtin_popcount(mask) != n) continue;
            float off = 0;
            for (int k = 0, i = 0; k < seats; k++) if (mask >> k & 1) {
                const Person &m = T.who[k];
                off += fabsf(at[i++].x - (m.seen ? m.p.x : m.based ? m.base.x : (k - (seats - 1) * 0.5f) * 0.7f));
            }
            if (off >= best) continue;
            best = off;
            for (int k = 0, i = 0; k < seats; k++) to[k] = mask >> k & 1 ? i++ : -1;
        }
    }
    for (int k = 0; k < PEOPLE; k++) {
        Person &m = T.who[k];
        if (to[k] < 0) { if (when - m.when > 0.5) m.seen = false; continue; }
        float gap = m.seen ? clamp((float)(when - m.when), 0.f, 0.25f) : 0;
        filter(m, at[to[k]], when);
        m.seen = true;
        feel_steps(m);
        if (!m.based) { // first sight: once they hold still for a moment, that's the middle
            m.quiet = len(v3{m.v.x, m.v.y, 0}) < 0.25f ? m.quiet + gap : 0; // not the distance: it always jitters
            m.base = m.quiet ? mix(m.base, m.p, min(1.f, gap * 5)) : m.p;
            m.known += gap;
            m.mean = mix(m.mean, m.p, clamp(gap / max(m.known, 0.05f), 0.f, 1.f));
            if (m.quiet > 0.8f) m.based = true;
            else if (m.known > 3) { m.base = m.mean; m.based = true; } // never still: the average will do
        } else if (m.p.y > m.base.y + 0.07f && fabsf(m.v.y) < 0.15f) { // was crouched when centred
            if ((m.tall += gap) > 1) { m.base.y = m.p.y; m.tall = 0; }
        } else m.tall = 0;
    }
    pthread_mutex_unlock(&T.lock);
}
void track_update(float dt, int players) {
    pthread_mutex_lock(&T.lock);
    double now = seconds();
    bool live = now - T.heard < 1.5;
    players = clamp(players, 1, PEOPLE);
    if (players != T.players) { T.players = players; for (Person &m : T.who) m = {}; } // seats move: find everyone afresh
    for (int k = 0; k < PEOPLE; k++) {
        Person &m = T.who[k];
        Body &b = T.out[k];
        if ((T.centre >> k & 1) && m.seen) { m.base = m.p; m.based = true; }
        b.seen = live && m.seen && m.based && now - m.when < 0.9;
        if (!b.seen) { b.head = b.head * expf(-4 * dt); b.duck = b.jog = b.slide = 0; continue; }
        // Look a little ahead, to make up for the camera and the network.
        // Not while standing still, where it would only magnify the noise.
        float ahead = clamp((float)(now - m.when) + 0.02f, 0.f, 0.09f);
        auto lead = [&](float v, float idle) { return v * ahead * smooth(clamp((fabsf(v) - idle) / 0.25f, 0.f, 1.f)); };
        v3 p = m.p + v3{lead(m.v.x, 0.1f), lead(m.v.y, 0.1f), lead(m.v.z, 0.4f)};
        b.head = p - m.base;
        b.duck = clamp((-b.head.y - 0.10f) / 0.22f, 0.f, 1.f);
        b.slide = m.v.x;
        b.jog = ease(b.jog, m.beats >= 4 && now - m.turned < 0.6 ? 1 : 0, 5, dt);
    }
    T.centre = 0;
    pthread_mutex_unlock(&T.lock);
}
const Body &body(int i) { return T.out[i]; }
bool track_linked() { return seconds() - T.heard < 1.5; }
void track_recentre(int seat) { T.centre |= seat < 0 ? ~0u : 1u << seat; }
const char *track_url() { return T.url[0] ? T.url : nullptr; }
const u8 *track_qr(int &size) { size = T.qr_size; return size ? T.qr : nullptr; }

// ================================================================ certificate

// Browsers only give a page the camera over HTTPS. The game makes its own key and
// certificate the first time, on the console, so no secret ships with it.
struct Identity { char magic[8]; u32 ip; u8 key[32]; int size; u8 der[700]; };
static Identity g_id;
static u8 g_random[32];

static void seed(br_hmac_drbg_context &r) {
    unsigned long long noise[8];
    for (auto &n : noise) for (int i = 0; i < 100 && !_rdrand64_step(&n); i++) {}
    br_hmac_drbg_init(&r, &br_sha256_vtable, noise, sizeof noise);
    double t = clock_ms();
    br_hmac_drbg_update(&r, &t, sizeof t);
    br_hmac_drbg_update(&r, g_random, sizeof g_random);
}
/** DER, built back to front: each piece is written before what's already there. */
struct Der {
    u8 b[700];
    int at = sizeof b;
    void raw(const void *p, int n) { at -= n; memcpy(b + at, p, n); }
    void byte(u8 v) { raw(&v, 1); }
    int mark() const { return at; }
    void wrap(u8 tag, int from) {
        int n = from - at;
        if (n < 128) byte(n);
        else if (n < 256) { byte(n); byte(0x81); }
        else { byte(n & 255); byte(n >> 8); byte(0x82); }
        byte(tag);
    }
    void string(u8 tag, const char *s) { int m = at; raw(s, strlen(s)); wrap(tag, m); }
};
static bool make_identity(u32 ip) {
    br_hmac_drbg_context rng;
    seed(rng);
    const br_ec_impl *ec = br_ec_get_default();
    br_ec_private_key sk;
    br_ec_public_key pk;
    u8 key[BR_EC_KBUF_PRIV_MAX_SIZE], pub[BR_EC_KBUF_PUB_MAX_SIZE];
    if (br_ec_keygen(&rng.vtable, ec, &sk, key, BR_EC_secp256r1) != 32 || !br_ec_compute_pub(ec, &pk, pub, &sk)) return false;
    static const u8 ecdsa_sha256[] = {0x30, 10, 6, 8, 0x2a, 0x86, 0x48, 0xce, 0x3d, 4, 3, 2};
    static const u8 ec_p256[] = {0x30, 19, 6, 7, 0x2a, 0x86, 0x48, 0xce, 0x3d, 2, 1, 6, 8, 0x2a, 0x86, 0x48, 0xce, 0x3d, 3, 1, 7};
    static const u8 server_use[] = {0x30, 0x13, 6, 3, 0x55, 0x1d, 0x25, 4, 0x0c, 0x30, 10, 6, 8, 0x2b, 6, 1, 5, 5, 7, 3, 1};
    static const u8 not_ca[] = {0x30, 12, 6, 3, 0x55, 0x1d, 0x13, 1, 1, 0xff, 4, 2, 0x30, 0};
    static const u8 version3[] = {0xa0, 3, 2, 1, 2};
    Der d;
    int whole = d.mark(), m, k;
    // extensions, last first
    m = d.mark();
    int ext = m;
    d.raw(&ip, 4); d.wrap(0x87, ext); d.wrap(0x30, ext); d.wrap(4, ext); // the address the phone will visit
    static const u8 san[] = {6, 3, 0x55, 0x1d, 0x11};
    d.raw(san, sizeof san); d.wrap(0x30, ext);
    d.raw(server_use, sizeof server_use);
    d.raw(not_ca, sizeof not_ca);
    d.wrap(0x30, m); d.wrap(0xa3, m);
    m = d.mark();
    d.raw(pk.q, pk.qlen); d.byte(0); d.wrap(3, m);
    d.raw(ec_p256, sizeof ec_p256); d.wrap(0x30, m);
    auto name = [&] { int a = d.mark(); d.string(0x0c, "Coverline on your PS5"); static const u8 cn[] = {6, 3, 0x55, 4, 3}; d.raw(cn, 5); d.wrap(0x30, a); d.wrap(0x31, a); d.wrap(0x30, a); };
    name();
    m = d.mark();
    time_t now = time(nullptr);
    for (int i = 1; i >= 0; i--) {
        time_t t = i ? now + 700 * 86400L : now - 2 * 86400L;
        struct tm g;
        gmtime_r(&t, &g);
        char s[32];
        snprintf(s, sizeof s, "%02d%02d%02d%02d%02d%02dZ", g.tm_year % 100, g.tm_mon + 1, g.tm_mday, g.tm_hour, g.tm_min, g.tm_sec);
        d.string(0x17, s);
    }
    d.wrap(0x30, m);
    name();
    d.raw(ecdsa_sha256, sizeof ecdsa_sha256);
    u8 serial[9];
    br_hmac_drbg_generate(&rng, serial, sizeof serial);
    serial[0] = 0x4a;
    m = d.mark(); d.raw(serial, sizeof serial); d.wrap(2, m);
    d.raw(version3, sizeof version3);
    d.wrap(0x30, whole);
    // sign what's there, then wrap both
    br_sha256_context h;
    u8 hash[32], sig[80];
    br_sha256_init(&h);
    br_sha256_update(&h, d.b + d.at, whole - d.at);
    br_sha256_out(&h, hash);
    size_t n = br_ecdsa_sign_asn1_get_default()(ec, &br_sha256_vtable, hash, &sk, sig);
    if (!n) return false;
    Der c;
    whole = k = c.mark();
    c.raw(sig, (int)n); c.byte(0); c.wrap(3, k);
    c.raw(ecdsa_sha256, sizeof ecdsa_sha256);
    c.raw(d.b + d.at, (int)sizeof d.b - d.at);
    c.wrap(0x30, whole);
    g_id = {};
    memcpy(g_id.magic, "CVLKEY01", 8);
    g_id.ip = ip;
    memcpy(g_id.key, sk.x, 32);
    g_id.size = (int)sizeof c.b - c.at;
    memcpy(g_id.der, c.b + c.at, g_id.size);
    if (FILE *f = fopen(data_path("phone.key"), "wb")) { fwrite(&g_id, sizeof g_id, 1, f); fclose(f); }
    log_line("phone camera: made a new certificate");
    return true;
}
static bool identity(u32 ip) {
    if (FILE *f = fopen(data_path("phone.key"), "rb")) {
        bool ok = fread(&g_id, sizeof g_id, 1, f) == 1 && !memcmp(g_id.magic, "CVLKEY01", 8) && g_id.ip == ip && g_id.size > 0 && g_id.size <= (int)sizeof g_id.der;
        fclose(f);
        if (ok) return true;
    }
    return make_identity(ip);
}

// ================================================================ web server

static const struct { const char *path, *file, *type; } FILES[] = {
    {"/", "web/index.html", "text/html; charset=utf-8"},
    {"/vision_bundle.mjs", "web/vision_bundle.mjs", "text/javascript"},
    {"/vision_wasm_internal.js", "web/vision_wasm_internal.js", "text/javascript"},
    {"/vision_wasm_internal.wasm", "web/vision_wasm_internal.wasm", "application/wasm"},
    {"/pose.task", "web/pose_landmarker_lite.task", "application/octet-stream"},
};
struct Link {
    int fd;
    br_ssl_server_context sc;
    br_sslio_context io;
    u8 buffer[BR_SSL_BUFSIZE_BIDI];
    char head[4096];
};
static int g_links;
static u8 g_sessions[4096];
static br_ssl_session_cache_lru g_cache;
static pthread_mutex_t g_cache_lock = PTHREAD_MUTEX_INITIALIZER;

static int low_read(void *c, unsigned char *b, size_t n) { ssize_t r; do r = recv(*(int *)c, b, n, 0); while (r < 0 && errno == EINTR); return r > 0 ? (int)r : -1; }
static int low_write(void *c, const unsigned char *b, size_t n) {
#ifdef MSG_NOSIGNAL
    ssize_t r; do r = send(*(int *)c, b, n, MSG_NOSIGNAL); while (r < 0 && errno == EINTR);
#else
    ssize_t r; do r = send(*(int *)c, b, n, 0); while (r < 0 && errno == EINTR);
#endif
    return r > 0 ? (int)r : -1;
}

/** "age_ms x y z x y z", as many people as there are numbers. */
/** "age x y z x y z ...": how old the picture is in ms, then everyone in it. */
void take_positions(char *s) {
    char *end;
    double age = strtod(s, &end);
    if (end == s) return;
    v3 p[8];
    int n = 0;
    for (s = end; n < (int)countof(p); n++) {
        float v[3];
        int i = 0;
        for (; i < 3; i++, s = end) { v[i] = strtof(s, &end); if (end == s) break; }
        if (i < 3) break;
        p[n] = {v[0], v[1], v[2]};
    }
    if (isfinite(age)) track_sample(p, n, seconds() - clamp(age, 0.0, 400.0) * 1e-3);
}
static bool reply(Link &l, const char *status, const char *type, long size) {
    // The policy keeps the page to this console: MediaPipe would otherwise report usage figures to Google.
    char h[600];
    int n = snprintf(h, sizeof h, "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %ld\r\nCache-Control: %s\r\nX-Content-Type-Options: nosniff\r\n"
        "Content-Security-Policy: default-src 'self'; script-src 'self' 'unsafe-inline' 'wasm-unsafe-eval' blob:; style-src 'unsafe-inline'; worker-src 'self' blob:; media-src 'self' blob:; "
        "connect-src 'self'; frame-ancestors 'none'; base-uri 'none'; form-action 'none'\r\nReferrer-Policy: no-referrer\r\n\r\n", status, type, size, size > 100000 ? "max-age=604800" : "no-store");
    return br_sslio_write_all(&l.io, h, n) == 0;
}
static bool serve(Link &l) {
    int n = 0;
    while (n < 4 || memcmp(l.head + n - 4, "\r\n\r\n", 4)) {
        if (n >= (int)sizeof l.head - 1 || br_sslio_read_all(&l.io, l.head + n, 1)) return false;
        n++;
    }
    l.head[n] = 0;
    char method[8], path[64];
    if (sscanf(l.head, "%7s %63s", method, path) != 2) return false;
    if (char *q = strchr(path, '?')) *q = 0;
    long body = 0;
    for (char *p = l.head; (p = strchr(p, '\n')); p++) if (!strncasecmp(p + 1, "content-length:", 15)) body = strtol(p + 16, nullptr, 10);
    if (!strcmp(method, "POST")) {
        char text[512];
        if (body < 0 || body >= (long)sizeof text || br_sslio_read_all(&l.io, text, body)) return false;
        text[body] = 0;
        if (!strcmp(path, "/t")) take_positions(text);
        else if (!strcmp(path, "/centre")) track_recentre();
        else if (!strcmp(path, "/log")) { for (char *c = text; *c; c++) if ((u8)*c < 32) *c = ' '; log_line("phone: %.200s", text); }
        else return reply(l, "404 Not Found", "text/plain", 0) && !br_sslio_flush(&l.io);
        const char players[2] = {(char)('0' + T.players), 0};
        return reply(l, "200 OK", "text/plain", 1) && !br_sslio_write_all(&l.io, players, 1) && !br_sslio_flush(&l.io);
    }
    if (body) return false;
    for (auto &f : FILES) {
        if (strcmp(path, f.path)) continue;
        FILE *d = fopen(asset_path(f.file), "rb");
        if (!d) { log_line("FAILED: no %s", f.file); break; }
        fseeko(d, 0, SEEK_END);
        long size = ftello(d);
        rewind(d);
        bool ok = reply(l, "200 OK", f.type, size);
        u8 *block = (u8 *)malloc(65536);
        while (ok && size > 0) { size_t r = fread(block, 1, 65536, d); if (!r) { ok = false; break; } ok = br_sslio_write_all(&l.io, block, r) == 0; size -= (long)r; }
        free(block);
        fclose(d);
        return ok && !br_sslio_flush(&l.io);
    }
    return reply(l, "404 Not Found", "text/plain", 0) && !br_sslio_flush(&l.io);
}
/** Session cache shared by all connections; BearSSL leaves the locking to us. */
struct Cache { const br_ssl_session_cache_class *vtable; };
static void cache_save(const br_ssl_session_cache_class **, br_ssl_server_context *s, const br_ssl_session_parameters *p) {
    pthread_mutex_lock(&g_cache_lock);
    g_cache.vtable->save(&g_cache.vtable, s, p);
    pthread_mutex_unlock(&g_cache_lock);
}
static int cache_load(const br_ssl_session_cache_class **, br_ssl_server_context *s, br_ssl_session_parameters *p) {
    pthread_mutex_lock(&g_cache_lock);
    int r = g_cache.vtable->load(&g_cache.vtable, s, p);
    pthread_mutex_unlock(&g_cache_lock);
    return r;
}
static const br_ssl_session_cache_class CACHE = {sizeof(Cache), cache_save, cache_load};
static Cache g_shared = {&CACHE};

static void *link_thread(void *arg) {
    Link &l = *(Link *)arg;
    const br_x509_certificate chain = {g_id.der, (size_t)g_id.size};
    const br_ec_private_key key = {BR_EC_secp256r1, g_id.key, 32};
    br_ssl_server_init_full_ec(&l.sc, &chain, 1, BR_KEYTYPE_EC, &key);
    br_ssl_engine_set_versions(&l.sc.eng, BR_TLS12, BR_TLS12);
    br_ssl_engine_set_buffer(&l.sc.eng, l.buffer, sizeof l.buffer, 1);
    br_ssl_server_set_cache(&l.sc, &g_shared.vtable);
    unsigned long long noise[4];
    for (auto &n : noise) for (int i = 0; i < 100 && !_rdrand64_step(&n); i++) {}
    br_ssl_engine_inject_entropy(&l.sc.eng, noise, sizeof noise);
    if (br_ssl_server_reset(&l.sc)) {
        br_sslio_init(&l.io, &l.sc.eng, low_read, &l.fd, low_write, &l.fd);
        while (serve(l)) {}
        br_sslio_close(&l.io);
    }
    close(l.fd);
    free(&l);
    __atomic_sub_fetch(&g_links, 1, __ATOMIC_SEQ_CST);
    return nullptr;
}

/** The address other devices reach us at: what the system would send from. Nothing is sent. */
static u32 my_address() {
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) return 0;
    sockaddr_in to = {}, me = {};
    to.sin_family = AF_INET;
    to.sin_port = htons(9);
    to.sin_addr.s_addr = htonl(0x0a000001);
    socklen_t n = sizeof me;
    bool ok = false;
    static const u32 probes[3] = {0xc0a80001u, 0x0a000001u, 0x08080808u};
    for (u32 a : probes) {
        to.sin_addr.s_addr = htonl(a);
        if (!connect(s, (sockaddr *)&to, sizeof to) && !getsockname(s, (sockaddr *)&me, &n) && me.sin_addr.s_addr && (ntohl(me.sin_addr.s_addr) >> 24) != 127) { ok = true; break; }
    }
    close(s);
    return ok ? me.sin_addr.s_addr : 0;
}
static void *server_thread(void *) {
    signal(SIGPIPE, SIG_IGN);
    br_ssl_session_cache_lru_init(&g_cache, g_sessions, sizeof g_sessions);
    u32 ip;
    while (!(ip = my_address())) sleep(3);
    if (!identity(ip)) { log_line("FAILED: phone camera certificate"); return nullptr; }
    int s = socket(AF_INET, SOCK_STREAM, 0), on = 1, port = PORT;
#ifdef HOST_TEST
    if (getenv("PORT")) port = atoi(getenv("PORT"));
#endif
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = INADDR_ANY;
    if (s < 0 || bind(s, (sockaddr *)&a, sizeof a) || listen(s, 8)) { log_line("FAILED: phone camera can't listen on port %d (error %d)", port, errno); return nullptr; }
    const u8 *b = (const u8 *)&ip;
    char url[64];
    snprintf(url, sizeof url, "https://%d.%d.%d.%d:%d", b[0], b[1], b[2], b[3], port);
    static u8 code[qrcodegen_BUFFER_LEN_FOR_VERSION(6)], scratch[qrcodegen_BUFFER_LEN_FOR_VERSION(6)];
    if (qrcodegen_encodeText(url, scratch, code, qrcodegen_Ecc_MEDIUM, 1, 6, qrcodegen_Mask_AUTO, true)) {
        int n = qrcodegen_getSize(code);
        for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) T.qr[y * n + x] = qrcodegen_getModule(code, x, y);
        T.qr_size = n;
    }
    memcpy(T.url, url, sizeof url);
    log_line("phone camera page at %s", url);
    for (;;) {
        int fd = accept(s, nullptr, nullptr);
        if (fd < 0) { usleep(100000); continue; }
        timeval limit = {20, 0};
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit);
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof limit);
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);
        Link *l = __atomic_load_n(&g_links, __ATOMIC_SEQ_CST) < 10 ? (Link *)calloc(1, sizeof(Link)) : nullptr;
        if (!l) { close(fd); continue; }
        l->fd = fd;
        __atomic_add_fetch(&g_links, 1, __ATOMIC_SEQ_CST);
        if (!thread_start(link_thread, l)) { close(fd); free(l); __atomic_sub_fetch(&g_links, 1, __ATOMIC_SEQ_CST); }
    }
}
void track_start() {
    static bool begun;
    if (begun) return;
    begun = true;
    thread_start(server_thread, nullptr);
}
