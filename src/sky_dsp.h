// sky_dsp.h - Skyz's building blocks: one memory arena, delay lines, all-passes, band losses, a splicing pitch shifter
// and the resampler of the spring tank. No SDK dependency (the tests build it on its own).
//
// SPDX-License-Identifier: MIT
//
// The spring tank's resampler and the 4-lane vector helper come from our own Springz (src/spring_engine.h), the idea of
// the splice-search shifter from our own Tralalaz / Triadz. Everything here is allocated once, in the constructor.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace sky {

constexpr float kPi = 3.14159265358979f;
constexpr double kMaxFs = 96000.0;              // the memory is sized for this rate
constexpr int kCtl = 32;                        // control step in samples, on the engine's own counter

inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }
inline float smooth01(float t) { t = clampf(t, 0.0f, 1.0f); return t * t * (3.0f - 2.0f * t); }
inline float expMap(float x, float lo, float hi) { return lo * std::pow(hi / lo, clampf(x, 0.0f, 1.0f)); }
inline float lpCoef(float hz, float fs) { return 1.0f - std::exp(-2.0f * kPi * clampf(hz, 0.1f, 0.45f * fs) / fs); }
inline float dbGain(float db) { return std::pow(10.0f, db * 0.05f); }
// Linear up to the knee, then bends over and never passes `top`. Leaves normal levels untouched.
inline float softTop(float x, float knee, float top)
{
    const float a = x < 0.0f ? -x : x;
    if (a <= knee) return x;
    const float r = top - knee, e = (a - knee) / r, y = knee + r * (e / (1.0f + e));
    return x < 0.0f ? -y : y;
}

struct Rng
{
    uint32_t s;
    explicit Rng(uint32_t seed = 1) : s(seed ? seed : 1u) {}
    uint32_t next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    float uni() { return (float)(next() >> 8) * (1.0f / 16777216.0f); }
    float bi() { return uni() * 2.0f - 1.0f; }
};

// A value that glides at control rate (two poles, so a fade starts and ends softly), is ramped sample by sample, and lands
// exactly on its target.
struct Ramp
{
    float cur = 0.0f, next = 0.0f, mid = 0.0f, step = 0.0f;
    void snap(float v) { cur = next = mid = v; step = 0.0f; }
    void ctl(float target, float a)
    {
        cur = next;
        mid = std::fabs(target - mid) < 1.0e-5f ? target : mid + a * (target - mid);
        next = mid == target && std::fabs(target - next) < 2.0e-5f ? target : next + a * (mid - next);
        step = (next - cur) * (1.0f / (float)kCtl);
    }
    float run() { const float v = cur; cur += step; return step == 0.0f ? next : v; }
    bool still() const { return step == 0.0f && mid == next; }
};

// ---- memory -------------------------------------------------------------------------------------------------------
// Power-of-two ring. at(d) read before put() = the sample put d steps ago (d >= 1).
struct Line
{
    float* b = nullptr;
    int mask = 0, w = 0;
    bool dirty = false;
    void put(float x) { b[w] = x; w = (w + 1) & mask; }
    float at(int d) const { return b[(w - d) & mask]; }
    float lin(float d) const { const int i = (int)d; const float f = d - (float)i, a = at(i); return a + (at(i + 1) - a) * f; }
    float cubic(float d) const
    {
        const int i = (int)d;
        const float f = d - (float)i, m = at(i - 1), x0 = at(i), x1 = at(i + 1), x2 = at(i + 2);
        const float c1 = 0.5f * (x1 - m), c2 = m - 2.5f * x0 + 2.0f * x1 - 0.5f * x2, c3 = 0.5f * (x2 - m) + 1.5f * (x0 - x1);
        return ((c3 * f + c2) * f + c1) * f + x0;
    }
};

struct Arena
{
    std::vector<float> mem;
    std::vector<std::pair<Line*, int>> want;
    void add(Line& l, double seconds, int extra = 8)
    {
        int need = (int)(seconds * kMaxFs) + extra, n = 16;
        while (n < need) n <<= 1;
        want.push_back({ &l, n });
    }
    void build()
    {
        size_t tot = 0;
        for (auto& q : want) tot += (size_t)q.second;
        mem.assign(tot, 0.0f);
        size_t at = 0;
        for (auto& q : want) { q.first->b = mem.data() + at; q.first->mask = q.second - 1; q.first->w = 0; at += (size_t)q.second; }
    }
    void clear() { std::memset(mem.data(), 0, mem.size() * sizeof(float)); for (auto& q : want) q.first->w = 0; }
    size_t bytes() const { return mem.size() * sizeof(float); }
};

// Reads a line at a moving place through a first-order all-pass: every frequency keeps its level, so a long tail does not
// go dull because its delays move (linear interpolation loses 1 dB a lap at 8 kHz).
struct ApTap
{
    float z = 0.0f, d = 8.0f, inc = 0.0f;
    void snap(float v) { d = v; inc = 0.0f; }
    void ctl(float target) { inc = (target - d) * (1.0f / (float)kCtl); }
    float read(const Line& l)
    {
        d += inc;
        const int i = (int)(d - 0.5f);
        const float f = d - (float)i, e = (1.0f - f) / (1.0f + f);
        z = e * (l.at(i) - z) + l.at(i + 1);
        return z;
    }
};

struct Ap                                       // Schroeder all-pass, fixed length
{
    Line l;
    int d = 1;
    float g = 0.6f;
    void set(float ms, float fs, float gain) { d = std::max(1, std::min(l.mask - 2, (int)(ms * 0.001f * fs + 0.5f))); g = gain; }
    float run(float x) { const float z = l.at(d), v = x + g * z; l.put(v); return z - g * v; }
};

// Three bands with their own loss per lap (one-pole splits at 250 Hz and 3.2 kHz). With equal gains it is a plain gain.
struct Loss
{
    float z1 = 0.0f, z2 = 0.0f, gl = 0.0f, gm = 0.0f, gh = 0.0f;                            // where the gains should be
    float ul = 0.0f, um = 0.0f, uh = 0.0f, dl = 0.0f, dm = 0.0f, dh = 0.0f, vl = 0.0f, vm = 0.0f, vh = 0.0f;   // where they are
    void all(float g) { gl = gm = gh = g; }
    void ctl(bool snap, float a)                // glide there without a corner (two poles), sample by sample
    {
        auto one = [&](float g, float& v, float& u, float& d) {
            if (snap) { v = u = g; d = 0.0f; return; }
            v = std::fabs(g - v) < 1.0e-6f ? g : v + a * (g - v);
            const float to = std::fabs(v - u) < 1.0e-6f ? v : u + a * (v - u);
            d = (to - u) * (1.0f / (float)kCtl);
        };
        one(gl, vl, ul, dl); one(gm, vm, um, dm); one(gh, vh, uh, dh);
    }
    float run(float x, float a1, float a2)
    {
        ul += dl; um += dm; uh += dh;
        z1 += a1 * (x - z1); z2 += a2 * (x - z2);
        return ul * z1 + um * (z2 - z1) + uh * (x - z2);
    }
    // k = log10 of the wanted mid gain. rl, rh: the low and high decay times against the mid one. The one-pole splits leak into
    // the middle, so the three gains are scaled until the loudest point of the middle is exactly what the knob says.
    void set(float k, float rl, float rh, float a1, float a2, float fs)
    {
        gm = std::pow(10.0f, k);
        if (rl > 0.9995f && rh > 0.9995f) { gl = gh = gm; return; }
        const float want = gm;
        gl = std::pow(10.0f, k / rl); gh = std::pow(10.0f, k / rh);
        float top = 0.0f;
        for (float hz : { 450.0f, 700.0f, 1000.0f, 1500.0f })
        {
            const float w = 2.0f * kPi * hz / fs, c = std::cos(w), s = std::sin(w);
            float re[2], im[2];
            const float a[2] = { a1, a2 };
            for (int i = 0; i < 2; ++i)
            {
                const float dr = 1.0f - (1.0f - a[i]) * c, di = (1.0f - a[i]) * s, n = a[i] / (dr * dr + di * di);
                re[i] = dr * n; im[i] = -di * n;
            }
            const float hr = gl * re[0] + gm * (re[1] - re[0]) + gh * (1.0f - re[1]);
            const float hi = gl * im[0] + gm * (im[1] - im[0]) - gh * im[1];
            top = std::max(top, std::sqrt(hr * hr + hi * hi));
        }
        const float q = std::min(want / std::max(top, 1e-6f), 1.6f);
        gl = std::min(gl * q, 1.0f); gm = std::min(gm * q, 1.0f); gh = std::min(gh * q, 1.0f);
    }
};

struct Svf                                      // trapezoidal state-variable filter (safe to sweep)
{
    float a1 = 1.0f, a2 = 0.0f, a3 = 0.0f, k = 1.4142f, s1 = 0.0f, s2 = 0.0f, bp = 0.0f;
    void set(float hz, float q, float fs)
    {
        const float g = std::tan(kPi * clampf(hz, 5.0f, 0.45f * fs) / fs);
        k = 1.0f / q; a1 = 1.0f / (1.0f + g * (g + k)); a2 = g * a1; a3 = g * a2;
    }
    float lp(float x)
    {
        const float v3 = x - s2, v1 = a1 * s1 + a2 * v3, v2 = s2 + a2 * s1 + a3 * v3;
        s1 = 2.0f * v1 - s1; s2 = 2.0f * v2 - s2; bp = v1;
        return v2;
    }
    float hp(float x) { const float l = lp(x); return x - k * bp - l; }
    void clear() { s1 = s2 = bp = 0.0f; }
};

// ---- pitch --------------------------------------------------------------------------------------------------------
// Reads the ring at the shifted speed. When it runs out of line it splices to the place that looks most like where it is
// (a short correlation search), so a steady note loses or gains whole periods only and stays in tune. The fade keeps the
// loudness steady whatever the match was.
struct Shifter
{
    float fs = 48000.0f, d1 = 100.0f, d2 = 100.0f, corr = 1.0f, win = 6000.0f;
    int xf = -1, xfLen = 1000, stride = 2, span = 648, nCorr = 480;
    void prepare(float rate)
    {
        fs = rate; stride = std::max(1, (int)(fs / 22000.0f));
        span = (int)(0.0155f * fs); nCorr = (int)(0.011f * fs);
        reset();
    }
    void reset() { d1 = d2 = 0.05f * fs; xf = -1; corr = 1.0f; }
    float run(const Line& l, float ratio)
    {
        const float adv = ratio - 1.0f, spd = std::fabs(adv);
        float y;
        if (xf >= 0)
        {
            const float g = smooth01((float)xf / (float)xfLen), h = 1.0f - g;
            const float n = 1.0f / std::sqrt(std::max(0.2f, g * g + h * h + 2.0f * g * h * corr));
            y = (l.cubic(d1) * h + l.cubic(d2) * g) * n;
            d1 = clampf(d1 - adv, 3.0f, lim()); d2 = clampf(d2 - adv, 3.0f, lim());
            if (++xf >= xfLen) { d1 = d2; xf = -1; }
            return y;
        }
        y = l.cubic(d1);
        d1 = clampf(d1 - adv, 3.0f, lim());
        win = 0.13f * fs * clampf(spd, 1.0f, 1.7f);
        const int fade = (int)std::min(0.040f * fs, 0.30f * win / std::max(spd, 0.05f));
        const float need = spd * (float)fade + 6.0f;
        if ((adv > 0.0f && d1 < 4.0f + need) || (adv < 0.0f && d1 > win - need)) splice(l, adv, fade);
        return y;
    }
    float lim() const { return 0.33f * fs; }
private:
    void splice(const Line& l, float adv, int fade)
    {
        const int from = adv > 0.0f ? (int)win - span : 8 + (int)(std::fabs(adv) * (float)fade);
        const int ref = (int)d1;
        const float frac = d1 - (float)ref;
        float best = -2.0f; int at = from;
        for (int pass = 0; pass < 2; ++pass)
        {
            const int a = pass ? std::max(from, at - stride) : from, b = pass ? std::min(from + span, at + stride) : from + span;
            const int st = pass ? 1 : stride;
            for (int d = a; d <= b; d += st)
            {
                float sab = 0.0f, saa = 0.0f, sbb = 0.0f;
                for (int j = 0; j < nCorr; j += stride * 2)
                {
                    const float x = l.at(ref + j), y = l.at(d + j);
                    sab += x * y; saa += x * x; sbb += y * y;
                }
                const float c = sab / std::sqrt(saa * sbb + 1e-20f);
                if (c > best) { best = c; at = d; }
            }
        }
        corr = clampf(best, -0.2f, 1.0f);
        d2 = (float)at + frac; xfLen = std::max(32, fade); xf = 0;
    }
};

// ---- the spring tank's helpers (from our Springz) --------------------------------------------------------------------
typedef float v4f __attribute__((vector_size(16)));
inline v4f splat(float x) { return v4f{ x, x, x, x }; }

// Elliptic low-pass, x4: passes 0.095 fs, stops from 0.150 fs, 75 dB. Lanes 0 / 1 go down, 2 / 3 come up.
struct Resample4
{
    v4f z1[4], z2[4];
    void clear() { for (int i = 0; i < 4; ++i) z1[i] = z2[i] = splat(0.0f); }
    v4f run(v4f x)
    {
        static const float c[4][5] = {
            { 8.805240738538e-04f, -1.150132498108e-05f, 8.805240738538e-04f, -7.628195333384e-01f, 0.0f },
            { 1.0f, 1.0f, 0.0f, -1.525469314905e+00f, 6.502617195987e-01f },
            { 1.0f, -9.860443456864e-01f, 1.0f, -1.535026856875e+00f, 7.935208924920e-01f },
            { 1.0f, -1.232121550488e+00f, 1.0f, -1.577503038160e+00f, 9.335845348968e-01f } };
        for (int i = 0; i < 4; ++i)
        {
            const v4f y = c[i][0] * x + z1[i];
            z1[i] = c[i][1] * x - c[i][3] * y + z2[i];
            z2[i] = c[i][2] * x - c[i][4] * y;
            x = y;
        }
        return x;
    }
};

}  // namespace sky
