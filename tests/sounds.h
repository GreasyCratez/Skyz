// sounds.h - the test sounds, all made here from sines and noise: drums, a plucked chord phrase, a pad, a sung vowel, a snare.
#pragma once
#include "../src/sky_dsp.h"

namespace snd {

struct Stereo { std::vector<float> l, r; };
inline Stereo silence(float fs, double sec) { const size_t n = (size_t)(fs * sec); return { std::vector<float>(n, 0.0f), std::vector<float>(n, 0.0f) }; }
inline double midi(double n) { return 440.0 * std::pow(2.0, (n - 69.0) / 12.0); }

inline void kick(Stereo& s, float fs, double at, float g)
{
    double ph = 0;
    for (size_t i = 0; i < (size_t)(0.35 * fs); ++i)
    {
        const size_t k = (size_t)(at * fs) + i; if (k >= s.l.size()) return;
        const double t = (double)i / fs; ph += (48.0 + 130.0 * std::exp(-t * 38.0)) / fs;
        const float y = g * (float)(std::sin(2 * M_PI * ph) * std::exp(-t * 11.0));
        s.l[k] += y; s.r[k] += y;
    }
}
inline void noiseHit(Stereo& s, float fs, double at, float g, double decay, double hz, double tone, uint32_t seed)
{
    sky::Rng r(seed); float z = 0; double ph = 0;
    const float a = sky::lpCoef((float)hz, fs);
    for (size_t i = 0; i < (size_t)(decay * 7.0 * fs); ++i)
    {
        const size_t k = (size_t)(at * fs) + i; if (k >= s.l.size()) return;
        const double t = (double)i / fs; const float n = r.bi() * std::sqrt(fs / 48000.0f); z += a * (n - z); ph += tone / fs;
        const float y = g * (float)((0.8 * (n - z) * std::exp(-t / decay)) + (tone > 0 ? 0.6 * std::sin(2 * M_PI * ph) * std::exp(-t * 22.0) : 0.0));
        s.l[k] += y; s.r[k] += y;
    }
}
inline void snare(Stereo& s, float fs, double at, float g, uint32_t seed = 9) { noiseHit(s, fs, at, g, 0.055, 900.0, 190.0, seed); }
inline void hat(Stereo& s, float fs, double at, float g, uint32_t seed = 4) { noiseHit(s, fs, at, g, 0.018, 7000.0, 0.0, seed); }
inline void pluck(Stereo& s, float fs, double at, double hz, float g, float pan, double decay = 1.1)
{
    for (int h = 1; h <= 14 && hz * h < 0.45 * fs; ++h)
        for (size_t i = 0; i < (size_t)(decay * 4 * fs); ++i)
        {
            const size_t k = (size_t)(at * fs) + i; if (k >= s.l.size()) break;
            const double t = (double)i / fs, e = std::exp(-t / decay * (0.7 + 0.45 * h)) * std::min(1.0, t * 700.0);
            const float y = g * (float)(std::sin(2 * M_PI * hz * h * t * (1.0 + 0.00012 * h * h)) * e / (h * std::sqrt((double)h)));
            s.l[k] += y * (1.0f - pan); s.r[k] += y * (1.0f + pan);
        }
}
inline Stereo drums(float fs, double sec)
{
    Stereo s = silence(fs, sec);
    for (int b = 0; b * 0.5 < sec; ++b)
    {
        if (b % 4 == 0 || b % 4 == 2) kick(s, fs, b * 0.5, 0.75f);
        if (b % 8 == 5) kick(s, fs, b * 0.5 + 0.25, 0.55f);
        if (b % 2 == 1) snare(s, fs, b * 0.5, 0.45f, 9u + (uint32_t)b);
        hat(s, fs, b * 0.5, 0.18f, 3u + (uint32_t)b); hat(s, fs, b * 0.5 + 0.25, 0.12f, 77u + (uint32_t)b);
    }
    return s;
}
inline Stereo chords(float fs, double sec)
{
    Stereo s = silence(fs, sec);
    static const int c[4][4] = { { 52, 59, 64, 67 }, { 48, 55, 64, 67 }, { 55, 59, 62, 71 }, { 50, 57, 62, 66 } };
    for (int b = 0; b * 1.5 < sec; ++b) for (int k = 0; k < 4; ++k) pluck(s, fs, b * 1.5 + 0.055 * k, midi(c[b % 4][k]), 0.20f, k % 2 ? 0.25f : -0.25f);
    return s;
}
inline Stereo pad(float fs, double sec)
{
    Stereo s = silence(fs, sec);
    static const int c[2][4] = { { 48, 55, 60, 64 }, { 45, 52, 60, 64 } };
    for (size_t i = 0; i < s.l.size(); ++i)
    {
        const double t = (double)i / fs; const int b = (int)(t / 4.0) % 2; const double u = std::fmod(t, 4.0), e = std::min(1.0, std::min(u / 0.8, (4.0 - u) / 0.8));
        double l = 0, r = 0;
        for (int k = 0; k < 4; ++k) for (int h = 1; h <= 7; ++h)
        {
            const double f = midi(c[b][k]) * h;
            l += std::sin(2 * M_PI * f * 0.9985 * t + k) / (h * h); r += std::sin(2 * M_PI * f * 1.0015 * t + 2.0 * k) / (h * h);
        }
        s.l[i] = (float)(0.075 * e * l); s.r[i] = (float)(0.075 * e * r);
    }
    return s;
}
// a sung phrase: a buzzing source through three moving formants
inline Stereo voice(float fs, double sec)
{
    Stereo s = silence(fs, sec);
    static const int n[6] = { 57, 60, 62, 60, 64, 57 };
    static const float f[3][3] = { { 730, 1090, 2440 }, { 400, 1900, 2550 }, { 450, 800, 2830 } };
    sky::Svf q[3]; double ph = 0; float hz[3] = { 730, 1090, 2440 };
    for (size_t i = 0; i < s.l.size(); ++i)
    {
        const double t = (double)i / fs; const int b = (int)(t / 0.75); const double u = std::fmod(t, 0.75);
        const double p = midi(n[b % 6]) * (1.0 + 0.006 * std::sin(2 * M_PI * 5.3 * t)), e = (b % 4 == 3) ? 0.0 : std::min(1.0, std::min(u / 0.04, (0.70 - std::min(u, 0.70)) / 0.12));
        ph += p / fs; ph -= std::floor(ph);
        if (i % 32 == 0) for (int k = 0; k < 3; ++k) { hz[k] += 0.02f * (f[b % 3][k] - hz[k]); q[k].set(hz[k], 9.0f, fs); }
        const float x = (float)((std::exp(-ph * 9.0) - 0.11) * e); float y = 0;
        for (int k = 0; k < 3; ++k) { q[k].lp(x); y += q[k].bp * (k == 0 ? 0.55f : 0.35f); }
        s.l[i] = s.r[i] = 0.35f * y;
    }
    return s;
}
inline double rms(const std::vector<float>& x, size_t a = 0, size_t b = (size_t)-1)
{
    b = std::min(b, x.size()); double e = 0; for (size_t i = a; i < b; ++i) e += (double)x[i] * x[i];
    return b > a ? std::sqrt(e / (double)(b - a)) : 0.0;
}
inline double peak(const std::vector<float>& x) { double p = 0; for (float v : x) p = std::max(p, (double)std::fabs(v)); return p; }
inline double db(double x) { return 20.0 * std::log10(std::max(x, 1e-12)); }

}  // namespace snd
