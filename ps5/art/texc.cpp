// texc: reads "w h kind raw out" lines on stdin, writes GPU-compressed mip chains.
// kind: c = sRGB colour + mask (BC7), d = linear data (BC7), n = normal map (BC5)
#include "bc/bc7enc.h"
#define RGBCX_IMPLEMENTATION
#include "bc/rgbcx.h"
#include <atomic>
#include <cmath>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>
typedef std::vector<float> Image;
static float to_linear(float c) { return c <= .04045f ? c / 12.92f : powf((c + .055f) / 1.055f, 2.4f); }
static float to_srgb(float c) { return c <= .0031308f ? c * 12.92f : 1.055f * powf(c, 1 / 2.4f) - .055f; }
struct Job { int w, h; char kind; std::string in, out; };
static void run(const Job &j) {
    std::vector<uint8_t> raw(size_t(j.w) * j.h * 4);
    FILE *f = fopen(j.in.c_str(), "rb");
    if (!f || fread(raw.data(), 1, raw.size(), f) != raw.size()) { fprintf(stderr, "cannot read %s\n", j.in.c_str()); exit(1); }
    fclose(f);
    Image im(raw.size());
    for (size_t i = 0; i < raw.size(); i++) { float c = raw[i] / 255.f; im[i] = j.kind == 'c' && i % 4 < 3 ? to_linear(c) : j.kind == 'n' && i % 4 < 3 ? c * 2 - 1 : c; }
    bc7enc_compress_block_params q; bc7enc_compress_block_params_init(&q); q.m_uber_level = 1; q.m_max_partitions = 32;
    if (j.kind == 'c') bc7enc_compress_block_params_init_perceptual_weights(&q); else bc7enc_compress_block_params_init_linear_weights(&q);
    std::vector<uint8_t> out;
    for (int w = j.w, h = j.h;;) {
        for (int y = 0; y < h; y += 4) for (int x = 0; x < w; x += 4) {
            uint8_t px[64], b[16];
            for (int k = 0; k < 16; k++) {
                const float *s = &im[(size_t(std::min(y + k / 4, h - 1)) * w + std::min(x + k % 4, w - 1)) * 4];
                for (int c = 0; c < 4; c++) { float v = j.kind == 'c' && c < 3 ? to_srgb(s[c]) : j.kind == 'n' && c < 3 ? s[c] * .5f + .5f : s[c]; px[k * 4 + c] = uint8_t(std::min(1.f, std::max(0.f, v)) * 255 + .5f); }
            }
            if (j.kind == 'n') rgbcx::encode_bc5(b, px); else bc7enc_compress_block(b, px, &q);
            out.insert(out.end(), b, b + 16);
        }
        if (w == 1 && h == 1) break;
        int nw = std::max(1, w / 2), nh = std::max(1, h / 2);
        Image n(size_t(nw) * nh * 4);
        for (int y = 0; y < nh; y++) for (int x = 0; x < nw; x++) {
            float *d = &n[(size_t(y) * nw + x) * 4];
            for (int c = 0; c < 4; c++) { float a = 0; for (int k = 0; k < 4; k++) a += im[(size_t(std::min(y * 2 + k / 2, h - 1)) * w + std::min(x * 2 + k % 2, w - 1)) * 4 + c]; d[c] = a / 4; }
            if (j.kind == 'n') { float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]); if (l > 1e-5f) for (int c = 0; c < 3; c++) d[c] /= l; }
        }
        im.swap(n); w = nw; h = nh;
    }
    f = fopen(j.out.c_str(), "wb"); fwrite(out.data(), 1, out.size(), f); fclose(f);
}
int main() {
    bc7enc_compress_block_init(); rgbcx::init();
    std::vector<Job> jobs; char a[1024], b[1024], k; int w, h;
    while (scanf("%d %d %c %1023s %1023s", &w, &h, &k, a, b) == 5) jobs.push_back({w, h, k, a, b});
    std::atomic<size_t> next{0}; std::vector<std::thread> pool;
    for (unsigned i = 0; i < std::max(2u, std::thread::hardware_concurrency() - 2); i++) pool.emplace_back([&] { for (size_t n; (n = next++) < jobs.size();) run(jobs[n]); });
    for (auto &t : pool) t.join();
}
