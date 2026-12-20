#include "common/glyph_scale.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace glyphscale {

namespace {

using Plane = std::vector<float>;

constexpr int kRounds = 8;             // sharpening: rounds of putting each texel's coverage back
constexpr float kSmoothing = 0.55f;    // all-or-nothing fonts: the outline's blur, in the font's texels
constexpr float kNone = 1.0f / 255.0f;  // less coverage than this is none

// the finer texels' weights on the texels around them (Catmull-Rom), the edges repeated
struct Taps {
    uint32_t at[4];
    float w[4];
};

float CatmullRom(float t) {
    t = std::fabs(t);
    if (t < 1) return 1.5f * t * t * t - 2.5f * t * t + 1;
    if (t < 2) return -0.5f * t * t * t + 2.5f * t * t - 4 * t + 2;
    return 0;
}

std::vector<Taps> CubicTaps(uint32_t n, uint32_t k) {
    std::vector<Taps> taps(size_t(n) * k);
    for (uint32_t i = 0; i < n * k; i++) {
        float s = (float(i) + 0.5f) / float(k) - 0.5f;  // the finer texel's centre in the texture's texels
        int f = int(std::floor(s));
        for (int j = 0; j < 4; j++) {
            taps[i].at[j] = uint32_t(std::clamp(f - 1 + j, 0, int(n) - 1));
            taps[i].w[j] = CatmullRom(s - float(f - 1 + j));
        }
    }
    return taps;
}

Plane UpCubic(const Plane& in, uint32_t w, uint32_t h, uint32_t k) {
    const uint32_t W = w * k, H = h * k;
    const std::vector<Taps> tx = CubicTaps(w, k), ty = CubicTaps(h, k);
    Plane rows(size_t(W) * h);
    for (uint32_t y = 0; y < h; y++) {
        const float* src = &in[size_t(y) * w];
        float* dst = &rows[size_t(y) * W];
        for (uint32_t x = 0; x < W; x++) {
            const Taps& t = tx[x];
            dst[x] = src[t.at[0]] * t.w[0] + src[t.at[1]] * t.w[1] + src[t.at[2]] * t.w[2] + src[t.at[3]] * t.w[3];
        }
    }
    Plane out(size_t(W) * H);
    for (uint32_t y = 0; y < H; y++) {
        const Taps& t = ty[y];
        const float* r[4];
        for (int j = 0; j < 4; j++) r[j] = &rows[size_t(t.at[j]) * W];
        float* dst = &out[size_t(y) * W];
        for (uint32_t x = 0; x < W; x++) dst[x] = r[0][x] * t.w[0] + r[1][x] * t.w[1] + r[2][x] * t.w[2] + r[3][x] * t.w[3];
    }
    return out;
}

Plane UpNearest(const Plane& in, uint32_t w, uint32_t h, uint32_t k) {
    const uint32_t W = w * k;
    Plane out(size_t(W) * h * k);
    for (uint32_t y = 0; y < h * k; y++)
        for (uint32_t x = 0; x < W; x++) out[size_t(y) * W + x] = in[size_t(y / k) * w + x / k];
    return out;
}

// each texel the average of the finer texels under it
Plane Down(const Plane& in, uint32_t w, uint32_t h, uint32_t k) {
    const uint32_t W = w * k;
    Plane out(size_t(w) * h, 0.0f);
    for (uint32_t y = 0; y < h * k; y++)
        for (uint32_t x = 0; x < W; x++) out[size_t(y / k) * w + x / k] += in[size_t(y) * W + x];
    const float n = 1.0f / float(k * k);
    for (float& v : out) v *= n;
    return out;
}

Plane Blur(const Plane& in, uint32_t w, uint32_t h, float sigma) {
    const int r = int(std::ceil(sigma * 3));
    std::vector<float> kern(size_t(2 * r + 1));
    float sum = 0;
    for (int i = -r; i <= r; i++) sum += kern[size_t(i + r)] = std::exp(-float(i * i) / (2 * sigma * sigma));
    for (float& v : kern) v /= sum;
    Plane mid(in.size()), out(in.size());
    for (uint32_t y = 0; y < h; y++)
        for (uint32_t x = 0; x < w; x++) {
            float v = 0;
            for (int i = -r; i <= r; i++) v += kern[size_t(i + r)] * in[size_t(y) * w + uint32_t(std::clamp(int(x) + i, 0, int(w) - 1))];
            mid[size_t(y) * w + x] = v;
        }
    for (uint32_t y = 0; y < h; y++)
        for (uint32_t x = 0; x < w; x++) {
            float v = 0;
            for (int i = -r; i <= r; i++) v += kern[size_t(i + r)] * mid[size_t(std::clamp(int(y) + i, 0, int(h) - 1)) * w + x];
            out[size_t(y) * w + x] = v;
        }
    return out;
}

// an edge from about slope texels down to one: values around half pushed apart
void Ramp(Plane& p, float slope) {
    for (float& v : p) v = std::clamp((v - 0.5f) * slope + 0.5f, 0.0f, 1.0f);
}

void Clamp(Plane& p) {
    for (float& v : p) v = std::clamp(v, 0.0f, 1.0f);
}

// anti-aliased: sharpened, then the finer texels under each texel brought back to its coverage, a few rounds; then
// whatever is still off spread evenly
Plane Sharpen(const Plane& in, uint32_t w, uint32_t h, uint32_t k) {
    Plane x = UpCubic(in, w, h, k);
    Clamp(x);
    Ramp(x, float(k));
    auto off = [&] {
        Plane d = Down(x, w, h, k);
        for (size_t i = 0; i < d.size(); i++) d[i] = in[i] - d[i];
        return d;
    };
    for (int round = 0; round < kRounds; round++) {
        Plane e = UpCubic(off(), w, h, k);
        for (size_t i = 0; i < x.size(); i++) x[i] += e[i];
        Clamp(x);
        Ramp(x, float(k));
    }
    Plane e = UpNearest(off(), w, h, k);
    for (size_t i = 0; i < x.size(); i++) x[i] += e[i];
    Clamp(x);
    return x;
}

// all or nothing: the texels' squares blurred, then cut at half. A texel that would end up on the other side of half
// (a lone dot or a line one texel thin fading out, a hole of one texel filling in) keeps its square.
Plane Smooth(const Plane& in, uint32_t w, uint32_t h, uint32_t k) {
    Plane x = Blur(UpNearest(in, w, h, k), w * k, h * k, kSmoothing * float(k));
    Ramp(x, float(k));
    const Plane mean = Down(x, w, h, k);
    const uint32_t W = w * k;
    for (uint32_t ty = 0; ty < h; ty++) {
        for (uint32_t tx = 0; tx < w; tx++) {
            float v = in[size_t(ty) * w + tx];
            if ((v >= 0.5f) == (mean[size_t(ty) * w + tx] >= 0.5f)) continue;
            for (uint32_t y = ty * k; y < ty * k + k; y++)
                for (uint32_t x0 = tx * k; x0 < tx * k + k; x0++) x[size_t(y) * W + x0] = v;
        }
    }
    return x;
}

// premultiplied, 0 to 255: B, G, R, A
struct Mixed {
    float c[4];
};
Mixed Premultiplied(uint32_t bgra) {
    float a = float(bgra >> 24);
    Mixed m;
    for (int ch = 0; ch < 3; ch++) m.c[ch] = float((bgra >> (ch * 8)) & 0xFF) * a / 255.0f;
    m.c[3] = a;
    return m;
}
float Distance(const Mixed& x, const Mixed& y) {
    float d = 0;
    for (int ch = 0; ch < 4; ch++) d += (x.c[ch] - y.c[ch]) * (x.c[ch] - y.c[ch]);
    return d;
}

}  // namespace

bool AllOrNothing(const Grey& in) {
    size_t covered = 0, partly = 0;
    for (float a : in.alpha) {
        if (a <= 0.02f) continue;
        covered++;
        partly += a > 0.1f && a < 0.9f;
    }
    return partly * 50 < covered;  // under 2%
}

Grey Upscale(const Grey& in, uint32_t factor) { return Upscale(in, factor, AllOrNothing(in)); }

Grey Upscale(const Grey& in, uint32_t factor, bool steps) {
    if (factor <= 1 || !in.width || !in.height || in.alpha.size() < size_t(in.width) * in.height ||
        in.grey.size() < in.alpha.size())
        return in;
    const uint32_t w = in.width, h = in.height, k = factor;
    // the grey as coverage too (premultiplied): a white fill inside a black outline is an edge of its own
    Plane fill(size_t(w) * h);
    for (size_t i = 0; i < fill.size(); i++) fill[i] = in.alpha[i] * in.grey[i];
    Plane alpha = steps ? Smooth(in.alpha, w, h, k) : Sharpen(in.alpha, w, h, k);
    Plane lit = steps ? Smooth(fill, w, h, k) : Sharpen(fill, w, h, k);
    Grey out;
    out.width = w * k;
    out.height = h * k;
    out.grey.resize(alpha.size());
    for (size_t i = 0; i < alpha.size(); i++)
        out.grey[i] = alpha[i] > kNone ? std::clamp(lit[i] / alpha[i], 0.0f, 1.0f) : 1.0f;
    out.alpha = std::move(alpha);
    return out;
}

std::vector<uint8_t> Indexed(const Grey& in, uint32_t palette[256], bool free[256], uint8_t clear) {
    std::vector<uint8_t> out(in.alpha.size(), clear);
    Mixed colour[256];
    for (int i = 0; i < 256; i++) colour[i] = Premultiplied(palette[i]);
    // each covered texel's colour by its key (6 bits of alpha and grey), the texels of a key averaged
    constexpr uint32_t kUncovered = 0xFFFFFFFF;
    std::vector<uint32_t> keys(in.alpha.size(), kUncovered);
    struct Group {
        double a = 0, g = 0;
        uint32_t count = 0;
    };
    std::map<uint32_t, Group> groups;
    for (size_t i = 0; i < in.alpha.size(); i++) {
        float a = in.alpha[i], g = in.grey[i];
        if (a * 255.0f < 2.0f) continue;
        uint32_t key = (uint32_t(std::lround(a * 63.0f)) << 6) | uint32_t(std::lround(g * 63.0f));
        keys[i] = key;
        Group& grp = groups[key];
        grp.a += a, grp.g += g, grp.count++;
    }
    std::vector<std::pair<uint32_t, Group>> order(groups.begin(), groups.end());
    std::stable_sort(order.begin(), order.end(), [](const auto& x, const auto& y) { return x.second.count > y.second.count; });
    std::map<uint32_t, uint8_t> index;
    int next_free = 0;
    for (const auto& [key, grp] : order) {
        uint32_t a = uint32_t(std::lround(grp.a / grp.count * 255.0)), g = uint32_t(std::lround(grp.g / grp.count * 255.0));
        uint32_t bgra = (a << 24) | (g << 16) | (g << 8) | g;
        Mixed m = Premultiplied(bgra);
        int best = -1;
        float d = 0;
        for (int i = 0; i < 256; i++) {
            if (free[i]) continue;
            float e = Distance(m, colour[i]);
            if (best < 0 || e < d) best = i, d = e;
        }
        if (best >= 0 && d <= 3.0f * 4.0f * 4.0f) {
            index[key] = uint8_t(best);
            continue;
        }
        while (next_free < 256 && !free[next_free]) next_free++;
        if (next_free < 256) {
            palette[next_free] = bgra;
            colour[next_free] = m;
            free[next_free] = false;
            index[key] = uint8_t(next_free);
            continue;
        }
        index[key] = uint8_t(best < 0 ? clear : best);
    }
    for (size_t i = 0; i < out.size(); i++)
        if (keys[i] != kUncovered) out[i] = index[keys[i]];
    return out;
}

}  // namespace glyphscale
