// dsp_test.cpp - what a reverb must prove, measured on the engine itself (no plugin, no host).
//   dsp_test [group ...] [-v]     groups: decay density tail level stereo shimmer robust smooth rates exact bent programs cpu demos
// "ok" and "FAIL" lines are checks, "--" lines are measurements for docs/DESIGN.md.
//
// SPDX-License-Identifier: MIT
#include "../src/skyz_params.h"
#include "sounds.h"

#include <chrono>
#include <complex>
#include <cstdarg>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>

using namespace sky;
using snd::Stereo;
using snd::db;

static int fails = 0, checks = 0;
static void check(bool ok, const char* fmt, ...)
{
    ++checks; if (!ok) ++fails;
    std::printf(ok ? "ok   " : "FAIL ");
    va_list a; va_start(a, fmt); std::vprintf(fmt, a); va_end(a); std::printf("\n"); std::fflush(stdout);
}
static const char* kType[3] = { "Plate", "Room", "Spring" };
static std::unique_ptr<Engine> E;

static Stereo render(const Settings& s, const Stereo& in, float fs, int block = 512)
{
    E->prepare(fs);
    Stereo o = in;
    for (size_t p = 0; p < in.l.size(); p += (size_t)block)
    {
        const int n = (int)std::min((size_t)block, in.l.size() - p);
        E->process(s, in.l.data() + p, in.r.data() + p, o.l.data() + p, o.r.data() + p, n);
    }
    return o;
}
// settings may change: f(second, settings) is called for every block
static Stereo renderMoving(Settings s, const Stereo& in, float fs, const std::function<void(double, Settings&)>& f, int block = 64)
{
    E->prepare(fs);
    Stereo o = in;
    for (size_t p = 0; p < in.l.size(); p += (size_t)block)
    {
        const int n = (int)std::min((size_t)block, in.l.size() - p);
        f((double)p / fs, s);
        E->process(s, in.l.data() + p, in.r.data() + p, o.l.data() + p, o.r.data() + p, n);
    }
    return o;
}
static Stereo burst(float fs, double sec, double len = 0.02, bool same = false, uint32_t seed = 5)
{
    Stereo s = snd::silence(fs, sec); Rng r(seed);
    const float g = 0.5f * std::sqrt(fs / 48000.0f);
    for (size_t i = 0; i < (size_t)(len * fs); ++i) { s.l[i] = g * r.bi(); s.r[i] = same ? s.l[i] : g * r.bi(); }
    return s;
}
static Stereo impulse(float fs, double sec) { Stereo s = snd::silence(fs, sec); s.l[0] = s.r[0] = 1.0f; return s; }

static std::vector<double> octave(const std::vector<float>& x, double hz, double fs)      // energy of one octave band
{
    const double g = std::tan(M_PI * hz / fs), k = 1.0, a1 = 1 / (1 + g * (g + k)), a2 = g * a1, a3 = g * a2;       // three stages: 18 dB / octave a side, as in a standard octave filter
    double s1[3] = {}, s2[3] = {}; std::vector<double> e(x.size());
    for (size_t i = 0; i < x.size(); ++i)
    {
        double v = x[i];
        for (int q = 0; q < 3; ++q) { const double v3 = v - s2[q], v1 = a1 * s1[q] + a2 * v3, v2 = s2[q] + a2 * s1[q] + a3 * v3; s1[q] = 2 * v1 - s1[q]; s2[q] = 2 * v2 - s2[q]; v = v1 * k; }
        e[i] = v * v;
    }
    return e;
}
static double t30(const std::vector<double>& e, double fs)                                // Schroeder, -5 to -35 dB
{
    std::vector<double> c(e.size() + 1, 0.0); for (size_t i = e.size(); i-- > 0;) c[i] = c[i + 1] + e[i];
    double sx = 0, sy = 0, sxx = 0, sxy = 0; int n = 0;
    for (size_t i = 0; i < e.size(); i += 64)
    {
        const double d = 10 * std::log10(c[i] / c[0] + 1e-30);
        if (d < -5 && d > -35) { const double t = (double)i / fs; sx += t; sy += d; sxx += t * t; sxy += t * d; ++n; }
    }
    return n < 4 ? -1 : -60.0 / ((n * sxy - sx * sy) / (n * sxx - sx * sx));
}
typedef std::complex<double> cd;
static void fft(std::vector<cd>& a)
{
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i) { size_t b = n >> 1; for (; j & b; b >>= 1) j ^= b; j ^= b; if (i < j) std::swap(a[i], a[j]); }
    for (size_t len = 2; len <= n; len <<= 1)
    {
        const cd w = std::polar(1.0, -2 * M_PI / (double)len);
        for (size_t i = 0; i < n; i += len) { cd q = 1; for (size_t k = 0; k < len / 2; ++k) { const cd u = a[i + k], v = a[i + k + len / 2] * q; a[i + k] = u + v; a[i + k + len / 2] = u - v; q *= w; } }
    }
}
static std::vector<double> power(const std::vector<float>& x, size_t at, size_t n)
{
    std::vector<cd> a(n); for (size_t i = 0; i < n; ++i) a[i] = (at + i < x.size() ? (double)x[at + i] : 0.0) * (0.5 - 0.5 * std::cos(2 * M_PI * (double)i / (double)n));
    fft(a); std::vector<double> p(n / 2); for (size_t i = 0; i < n / 2; ++i) p[i] = std::norm(a[i]);
    return p;
}
static double tone(const std::vector<float>& x, size_t a, size_t b, double hz, double fs)      // amplitude at one frequency (Hann)
{
    cd s = 0; for (size_t i = a; i < b; ++i) s += (double)x[i] * (0.5 - 0.5 * std::cos(2 * M_PI * (double)(i - a) / (double)(b - a))) * std::polar(1.0, -2 * M_PI * hz * (double)i / fs);
    return std::abs(s) * 4.0 / (double)(b - a);
}
static double correlation(const Stereo& o, size_t a, size_t b)
{
    double lr = 0, ll = 0, rr = 0; for (size_t i = a; i < b; ++i) { lr += (double)o.l[i] * o.r[i]; ll += (double)o.l[i] * o.l[i]; rr += (double)o.r[i] * o.r[i]; }
    return lr / std::sqrt(ll * rr + 1e-30);
}
static Settings wetOnly(int verb, float knob, int mod = 0)
{
    Settings s; s.verb = verb; s.rt = decaySec(knob); s.mod = mod; s.mix = 1.0f; s.preMs = 0.0f; s.low = s.high = 1.0f;
    return s;
}

// ---------------------------------------------------------------------------------------------------------------------
static void gDecay()
{
    const float fs = 48000;
    const double hz[7] = { 125, 250, 500, 1000, 2000, 4000, 8000 };
    double worstMid[3] = {}, worstAll[3] = {};
    for (int mod = 0; mod < 3; ++mod) for (int v = 0; v < 3; ++v) for (float k : { 0.0f, 0.1f, 0.2f, 0.3f, 0.45f, 0.6f, 0.75f, 0.88f, 1.0f })
    {
        if (mod && k != 0.0f && k != 0.3f && k != 0.6f && k != 0.88f && k != 1.0f) continue;
        const Settings s = wetOnly(v, k, mod);
        // the mean of several noise bursts, each at another moment of the tank's sway: at short decays one burst alone is off
        // by several %, whatever the reverb
        std::vector<double> bands[7]; const int takes = s.rt < 1 ? 12 : s.rt < 3 ? 6 : 1;
        for (int k2 = 0; k2 < takes; ++k2)
        {
            Stereo in = burst(fs, std::min(60.0, s.rt * 0.95 + 0.6), 0.02, false, 5u + 77u * (uint32_t)k2);
            const size_t lead = (size_t)(0.61 * k2 * fs);
            in.l.insert(in.l.begin(), lead, 0.0f); in.r.insert(in.r.begin(), lead, 0.0f);
            Stereo o = render(s, in, fs);
            o.l.erase(o.l.begin(), o.l.begin() + (std::ptrdiff_t)lead);
            for (int i = 0; i < 7; ++i) { const std::vector<double> e = octave(o.l, hz[i], fs); if (k2 == 0) bands[i] = e; else for (size_t z = 0; z < e.size(); ++z) bands[i][z] += e[z]; }
        }
        std::string line; char b[32]; double mid = 0, all = 0;
        for (int i = 0; i < 7; ++i)
        {
            const double r = t30(bands[i], fs) / s.rt, e = std::fabs(r - 1.0);
            std::snprintf(b, sizeof b, " %+5.1f", (r - 1) * 100); line += b;
            if (i >= 2 && i <= 4) mid = std::max(mid, e);
            if (!(v == kSpring && i == 6)) all = std::max(all, e);
        }
        worstMid[v] = std::max(worstMid[v], mid); worstAll[v] = std::max(worstAll[v], all);
        check(mid < 0.10 && all < 0.20, "%-6s mod %d Decay %3.0f = %5.2f s, error %% at 125..8k:%s", kType[v], mod, k * 100, s.rt, line.c_str());
    }
    for (int v = 0; v < 3; ++v) std::printf("-- %s: RT60 error up to %.1f %% (500 Hz to 2 kHz), %.1f %% (all octaves)\n", kType[v], worstMid[v] * 100, worstAll[v] * 100);
    for (int v = 0; v < 3; ++v) for (int q = 0; q < 3; ++q)
    {
        Settings s = wetOnly(v, 0.45f); if (q == 0) s.low = 0.0f; if (q == 1) s.high = 0.0f; if (q == 2) { s.low = 0.70f; s.high = 0.65f; }
        const Stereo o = render(s, burst(fs, 4), fs); double t[7]; std::string line; char b[32];
        for (int i = 0; i < 7; ++i) { t[i] = t30(octave(o.l, hz[i], fs), fs); std::snprintf(b, sizeof b, " %5.2f", t[i]); line += b; }
        const char* what[3] = { "Low 0", "High 0", "Low 70 High 65" };
        if (q == 0) check(t[0] < 0.55 * t[3] && t[3] > 0.85 * s.rt, "%-6s %-15s RT60 125..8k:%s", kType[v], what[q], line.c_str());
        if (q == 1) check(t[5] < 0.45 * t[2] && t[2] > 0.80 * s.rt, "%-6s %-15s RT60 125..8k:%s", kType[v], what[q], line.c_str());
        if (q == 2) check(t[0] < t[3] && t[5] < t[3], "%-6s %-15s RT60 125..8k:%s", kType[v], what[q], line.c_str());
    }
}

// echo density: the share of samples outside one deviation, against what noise has (Abel and Huang)
static double density(const std::vector<float>& x, double at, double fs)
{
    const size_t w = (size_t)(0.02 * fs), a = (size_t)(at * fs); const double s = snd::rms(x, a, a + w); size_t n = 0;
    for (size_t i = a; i < a + w; ++i) if (std::fabs(x[i]) > s) ++n;
    return (double)n / (double)w / 0.3173;
}
static void gDensity()
{
    const float fs = 48000;
    for (int v = 0; v < 3; ++v) for (float k : { 0.1f, 0.45f, 0.88f })
    {
        const Stereo o = render(wetOnly(v, k), impulse(fs, 1.5), fs);
        std::string line; char b[32]; double full = -1;
        for (double t : { 0.0, 0.01, 0.02, 0.04, 0.08, 0.12, 0.2, 0.3 }) { std::snprintf(b, sizeof b, " %.2f", density(o.l, t, fs)); line += b; }
        for (double t = 0.0; t < 1.2; t += 0.002) if (density(o.l, t, fs) > 0.9 && density(o.l, t + 0.01, fs) > 0.85) { full = t; break; }
        double e = 0, tot = 0, t10 = 0, t50 = 0; size_t on = 0; for (float x : o.l) tot += (double)x * x;
        const double pk = snd::peak(o.l);
        while (on < o.l.size() && std::fabs(o.l[on]) < 0.02 * pk) ++on;
        for (size_t i = 0; i < o.l.size(); ++i) { e += (double)o.l[i] * o.l[i]; if (t10 == 0 && e > 0.1 * tot) t10 = (double)i / fs; if (t50 == 0 && e > 0.5 * tot) { t50 = (double)i / fs; break; } }
        std::printf("-- %-6s Decay %2.0f: density at 0 10 20 40 80 120 200 300 ms:%s | full after %.0f ms | first sound %.1f ms, 10 %% of the energy by %.0f ms, half by %.0f ms\n",
                    kType[v], k * 100, line.c_str(), full * 1000, 1000.0 * (double)on / fs, t10 * 1000, t50 * 1000);
        if (v == kPlate) check(full >= 0 && full < 0.045 && on < (size_t)(0.004 * fs), "Plate is dense within %.0f ms and starts at %.1f ms", full * 1000, 1000.0 * (double)on / fs);
        if (v == kRoom && k == 0.88f) check(density(o.l, 0.02, fs) < 0.6 && full > 0.03 && full < 0.35, "a big Room has separate reflections first (dense after %.0f ms)", full * 1000);
        if (v == kRoom && k == 0.10f) check(full >= 0 && full < 0.06, "a small Room is dense after %.0f ms", full * 1000);
    }
    // the dispersion: lows and highs of the first arrival
    auto arrive = [&](int v, double lo, double hi) {
        const Stereo o = render(wetOnly(v, 0.3f), impulse(fs, 0.4), fs); double c[2]; int i = 0;
        for (double f : { lo, hi }) { const std::vector<double> e = octave(o.l, f, fs); double tot = 0, s = 0; for (size_t q = 0; q < (size_t)(0.3 * fs); ++q) tot += e[q]; size_t q = 0; for (; q < e.size() && s < 0.02 * tot; ++q) s += e[q]; c[i++] = 1000.0 * (double)q / fs; }
        return std::pair<double, double>(c[0], c[1]);
    };
    const auto p = arrive(kPlate, 200, 6000), s = arrive(kSpring, 400, 3500);
    check(p.second < p.first - 1.0, "Plate: highs (6 kHz, %.1f ms) come before lows (200 Hz, %.1f ms)", p.second, p.first);
    check(s.second > s.first + 6.0, "Spring: the chirp: 400 Hz at %.1f ms, 3.5 kHz at %.1f ms", s.first, s.second);
}

static double peakToAverage(const std::vector<float>& x, double a, double b, double fs, double f0 = 200, double f1 = 5000)
{
    const size_t n = 65536; std::vector<double> p(n / 2, 0.0); int m = 0;
    for (size_t at = (size_t)(a * fs); at + n <= (size_t)(b * fs) && at + n <= x.size(); at += n / 2)
    {
        const std::vector<double> q = power(x, at, n); double s = 0; for (double v : q) s += v;
        for (size_t i = 0; i < p.size(); ++i) p[i] += q[i] / (s + 1e-30); ++m;
    }
    double worst = 0; const double bin = fs / (double)n;
    for (double f = f0; f < f1; f *= 1.06)
    {
        const size_t i0 = (size_t)(f / 1.09 / bin), i1 = (size_t)(f * 1.09 / bin); double av = 0, mx = 0;
        for (size_t i = i0; i < i1; ++i) { av += p[i]; mx = std::max(mx, p[i]); }
        worst = std::max(worst, 10 * std::log10(mx / (av / (double)(i1 - i0))));
    }
    return m ? worst : -1;
}
// The yardstick for "metallic": the plate of Dattorro's 1997 paper (Effect Design, part 1), written here from its figure with
// its own delays, all-pass gains and modulation, set to the same decay. A tail of ours must not ring more than that one.
static std::vector<float> yardstick(const Stereo& in, double fs, double rt, bool moving)
{
    struct D { std::vector<double> b; size_t w = 0; void size(double n) { b.assign((size_t)n + 40, 0.0); } void put(double x) { b[w] = x; w = (w + 1) % b.size(); } double at(double d) const { const size_t i = (size_t)d; const double f = d - (double)i; const size_t n = b.size(); const double p = b[(w + n - i) % n], q = b[(w + n - i - 1) % n]; return p + f * (q - p); } };
    const double k = fs / 29761.0; const double di[4] = { 142, 107, 379, 277 }, gi[4] = { .75, .75, .625, .625 }, m[2] = { 672, 908 }, l1[2] = { 4453, 4217 }, a2[2] = { 1800, 2656 }, l2[2] = { 3720, 3163 };
    D id[4], ma[2], la[2], ab[2], lb[2]; for (int i = 0; i < 4; ++i) id[i].size(di[i] * k); for (int i = 0; i < 2; ++i) { ma[i].size((m[i] + 20) * k); la[i].size(l1[i] * k); ab[i].size(a2[i] * k); lb[i].size(l2[i] * k); }
    const double g = std::pow(10.0, -3.0 * (m[0] + m[1] + l1[0] + l1[1] + a2[0] + a2[1] + l2[0] + l2[1]) / 29761.0 / rt / 4.0); double fb[2] = {}; std::vector<float> o(in.l.size());
    for (size_t n = 0; n < o.size(); ++n)
    {
        double x = 0.5 * (in.l[n] + in.r[n]); for (int i = 0; i < 4; ++i) { const double z = id[i].at(std::floor(di[i] * k)), v = x - gi[i] * z; id[i].put(v); x = z + gi[i] * v; }
        double nb[2]; double y = 0;
        for (int i = 0; i < 2; ++i)
        {
            double v = x + g * fb[1 - i]; const double z = ma[i].at((m[i] + (moving ? 8.0 * std::sin(2 * M_PI * (double)n / fs + i * 1.57) : 0.0)) * k), w = v + 0.7 * z; ma[i].put(w); v = z - 0.7 * w;
            const double d = la[i].at(std::floor(l1[i] * k)); y += la[i].at(std::floor(l1[i] * k * 0.43)) - la[i].at(std::floor(l1[i] * k * 0.81)); la[i].put(v); v = d * g;
            const double q = ab[i].at(std::floor(a2[i] * k)), u = v - 0.5 * q; ab[i].put(u); v = q + 0.5 * u; nb[i] = lb[i].at(std::floor(l2[i] * k)); y += lb[i].at(std::floor(l2[i] * k * 0.55)); lb[i].put(v);
        }
        fb[0] = nb[0]; fb[1] = nb[1]; o[n] = (float)(0.6 * y);
    }
    return o;
}
static void gTail()
{
    const float fs = 48000;
    Stereo n = burst(fs, 16, 16); const double ref = peakToAverage(n.l, 3, 15, fs);
    std::printf("-- noise itself: peak to average %.1f dB\n", ref);
    double ys[2][2];
    for (int m = 0; m < 2; ++m)
    {
        const std::vector<float> o = yardstick(burst(fs, 16, 0.5), fs, 60, m == 1); ys[m][0] = peakToAverage(o, 3, 15, fs, 200, 800); ys[m][1] = peakToAverage(o, 3, 15, fs, 800, 5000);
        std::printf("-- the 1997 plate at 60 s, %s: %.1f dB below 800 Hz, %.1f above\n", m ? "moving" : "still", ys[m][0], ys[m][1]);
    }
    for (int v = 0; v < 3; ++v) for (int mod = 0; mod < 3; ++mod)
    {
        Settings s = wetOnly(v, 1.0f, mod);
        const Stereo o = render(s, burst(fs, 16, 0.5), fs); const double a = peakToAverage(o.l, 3, 15, fs, 200, 800), b = peakToAverage(o.l, 3, 15, fs, 800, 5000); const double* y = ys[mod ? 1 : 0];
        if (v == kSpring) std::printf("-- Spring longest tail, mod %d: peak to average %.1f / %.1f dB (a spring rings)\n", mod, a, b);
        else check(a < y[0] + 0.5 && b < y[1] + 0.5, "%-6s longest tail, mod %d: peak to average %.1f dB below 800 Hz, %.1f above (yardstick %.1f, %.1f)", kType[v], mod, a, b, y[0], y[1]);
    }
}

static void gLevel()
{
    const float fs = 48000;
    const Stereo src[4] = { snd::drums(fs, 10), snd::chords(fs, 10), snd::pad(fs, 10), snd::voice(fs, 10) };
    for (int v = 0; v < 3; ++v)
    {
        double lo = 99, hi = -99, av = 0; int n = 0;
        for (float k : { 0.0f, 0.2f, 0.45f, 0.7f, 0.88f, 1.0f })
        {
            Settings s; s.verb = v; s.mix = 1; s.rt = decaySec(k); std::string line; char b[32];
            for (const Stereo& x : src)
            {
                const Stereo o = render(s, x, fs);
                const double d = db(std::sqrt((std::pow(snd::rms(o.l), 2) + std::pow(snd::rms(o.r), 2)) / (std::pow(snd::rms(x.l), 2) + std::pow(snd::rms(x.r), 2))));
                std::snprintf(b, sizeof b, " %+5.1f", d); line += b; lo = std::min(lo, d); hi = std::max(hi, d); av += d; ++n;
            }
            std::printf("-- %-6s Decay %3.0f, all wet against dry: drums chords pad voice%s dB\n", kType[v], k * 100, line.c_str());
        }
        check(hi < 4.0 && lo > -9.0 && av / n > -3.5 && av / n < 0.5, "%-6s wet level %.1f .. %.1f dB of the dry, mean %.1f", kType[v], lo, hi, av / n);
    }
}

static void gStereo()
{
    const float fs = 48000;
    auto lean = [](const Stereo& o) { return db(snd::rms(o.l) / snd::rms(o.r)); };
    double worstAv = 0;
    for (int v = 0; v < 3; ++v) for (float k : { 0.2f, 0.45f, 0.88f })
    {
        const Settings s = [&] { Settings q; q.verb = v; q.mix = 1; q.rt = decaySec(k); return q; }();
        double worst = 0; Stereo all = snd::silence(fs, 0.01);
        for (int n = 36; n <= 84; n += 2)
        {
            Stereo x = snd::silence(fs, 3.0); snd::pluck(x, fs, 0.0, snd::midi(n), 0.4f, 0.0f);
            const Stereo o = render(s, x, fs); worst = std::max(worst, std::fabs(lean(o)));
            all.l.insert(all.l.end(), o.l.begin(), o.l.end()); all.r.insert(all.r.end(), o.r.begin(), o.r.end());
        }
        Stereo x = snd::chords(fs, 12); for (size_t i = 0; i < x.l.size(); ++i) x.l[i] = x.r[i] = 0.5f * (x.l[i] + x.r[i]);
        const double c = lean(render(s, x, fs)), d = lean(render(s, snd::drums(fs, 12), fs)), a = lean(all);
        worstAv = std::max({ worstAv, std::fabs(a), std::fabs(c), std::fabs(d) });
        check(std::fabs(a) < 1.0 && std::fabs(c) < 1.0 && std::fabs(d) < 1.0 && worst < 3.0, "%-6s Decay %2.0f: left against right: 25 notes %+.2f dB (worst single note %.1f), chords %+.2f, drums %+.2f", kType[v], k * 100, a, worst, c, d);
        const Stereo b = render(wetOnly(v, k), burst(fs, 5, 0.3, true), fs);
        const size_t t0 = (size_t)(0.6 * fs), t1 = (size_t)(std::min(4.9, 0.6 + 0.5 * s.rt) * fs);
        const double cor = correlation(b, t0, t1); Stereo m = b; for (size_t i = 0; i < m.l.size(); ++i) m.l[i] = 0.5f * (m.l[i] + m.r[i]);
        const double mono = db(snd::rms(m.l)) - db(std::sqrt(0.5 * (std::pow(snd::rms(b.l), 2) + std::pow(snd::rms(b.r), 2))));
        check(std::fabs(cor) < 0.35, "%-6s Decay %2.0f: left and right of the late tail correlate %+.2f", kType[v], k * 100, cor);
        // two unrelated sides lose 3 dB of power by averaging while a dry centre loses none: "a mono mix loses less than 3 dB"
        check(mono > -4.0, "%-6s Decay %2.0f: mono sum %.1f dB (two unrelated sides: -3.0)", kType[v], k * 100, mono);
        Stereo L = burst(fs, 3, 0.02); std::fill(L.r.begin(), L.r.end(), 0.0f); const Stereo o = render(wetOnly(v, k), L, fs);
        const double early = db(snd::rms(o.l, 0, (size_t)(0.1 * fs)) / snd::rms(o.r, 0, (size_t)(0.1 * fs))), late = db(snd::rms(o.l, (size_t)(0.4 * fs), (size_t)(0.8 * fs)) / snd::rms(o.r, (size_t)(0.4 * fs), (size_t)(0.8 * fs)));
        check(early > 1.0 && std::fabs(late) < 1.0, "%-6s Decay %2.0f: left-only sound: first 100 ms %+.1f dB to the left, then %+.1f", kType[v], k * 100, early, late);
    }
    std::printf("-- worst lean over notes, chords and drums: %.2f dB\n", worstAv);
}

static double centsAt(const std::vector<float>& x, size_t a, size_t b, double hz, double fs, double* amp = nullptr)
{
    double best = -1, at = 0; for (double c = -80; c <= 80; c += 2) { const double q = tone(x, a, b, hz * std::pow(2, c / 1200), fs); if (q > best) { best = q; at = c; } }
    const double mid = at; for (double c = mid - 2; c <= mid + 2; c += 0.2) { const double q = tone(x, a, b, hz * std::pow(2, c / 1200), fs); if (q > best) { best = q; at = c; } }
    if (amp) *amp = best;
    return at;
}
static void gShimmer()
{
    const float fs = 48000;
    double worst = 0, dirt = -99;
    for (float ratio : { 2.0f, 3.0f, 1.4983071f, 0.5f }) for (int n : { 45, 50, 57, 61, 64, 69, 76 })
    {   // the shifter alone on a steady note with three partials
        std::vector<float> mem(16384); Line l; l.b = mem.data(); l.mask = 16383; Shifter sh; sh.prepare(fs);
        std::vector<float> o((size_t)(6 * fs)); const double f = snd::midi(n);
        for (size_t i = 0; i < o.size(); ++i) { const double t = (double)i / fs; l.put((float)(0.3 * std::sin(2 * M_PI * f * t) + 0.12 * std::sin(4 * M_PI * f * t) + 0.06 * std::sin(6 * M_PI * f * t))); o[i] = sh.run(l, ratio); }
        double a = 0; const double c = centsAt(o, (size_t)fs, o.size(), f * ratio, fs, &a);
        const double r = snd::rms(o, (size_t)fs), want = std::sqrt(0.5 * (0.09 + 0.0144 + 0.0036)), d = db(r / want), pure = db(a / 0.3);
        worst = std::max(worst, std::fabs(c)); dirt = std::max(dirt, std::max(std::fabs(d), std::fabs(pure)));
        if (std::fabs(c) >= 5.0 || std::fabs(d) > 1.5 || pure < -1.5) check(false, "shifter x%.2f note %d: %.1f cents, level %+.1f dB, tone %+.1f dB", (double)ratio, n, c, d, pure);
    }
    check(worst < 5.0, "shifter alone: pitch within %.1f cents, level and purity within %.1f dB (4 intervals, 7 notes)", worst, dirt);
    double worstTank = 0, loud = 0; int nl = 0;
    for (int v = 0; v < 3; ++v) for (int voice = 0; voice < 5; ++voice) for (int n : { 50, 57, 64 })
    {
        Settings s = wetOnly(v, 0.7f); s.shimmer = 0.6f; s.voice = voice; s.low = 0.8f; s.high = 0.8f;
        Stereo x = snd::silence(fs, 9); const double f = snd::midi(n); for (size_t i = 0; i < x.l.size(); ++i) x.l[i] = x.r[i] = (float)(0.25 * std::sin(2 * M_PI * f * (double)i / fs));
        const Stereo o = render(s, x, fs); const double ratio = voiceRatio(voice, v); double a = 0; const double c = centsAt(o.l, (size_t)(2 * fs), o.l.size(), f * ratio, fs, &a), base = tone(o.l, (size_t)(2 * fs), o.l.size(), f, fs);
        worstTank = std::max(worstTank, std::fabs(c));
        loud += db(a / base); ++nl;
        if (std::fabs(c) >= 5.0) check(false, "%s voice %d note %d: %.1f cents, %.1f dB against the note", kType[v], voice, n, c, db(a / base));
    }
    check(loud / nl > -30, "shimmer in the tank: %.1f dB against the note it comes from, mean of %d", loud / nl, nl);
    check(worstTank < 5.0, "shimmer in the tank: pitch within %.1f cents on steady notes (3 types, 5 voices, 3 notes)", worstTank);
    for (int v = 0; v < 3; ++v)
    {   // how loud, and does it climb and stay bounded
        std::string line; char b[48];
        for (float k : { 0.3f, 0.7f, 1.0f }) for (float q : { 0.5f, 1.0f })
        {
            Settings s; s.verb = v; s.mix = 1; s.rt = decaySec(k); const Stereo x = snd::chords(fs, 12); const Stereo p = render(s, x, fs); s.shimmer = q; const Stereo o = render(s, x, fs);
            const double d = db(snd::rms(o.l) / snd::rms(p.l)); std::snprintf(b, sizeof b, " %+.1f", d); line += b;
            check(d < 5.0 && snd::peak(o.l) < 1.41, "%-6s Decay %3.0f Shimmer %3.0f: %+.1f dB louder than without, peak %.2f", kType[v], k * 100, q * 100, d, snd::peak(o.l));
        }
        std::printf("-- %s, shimmer 50 / 100 at Decay 30, 70, 100 adds%s dB\n", kType[v], line.c_str());
    }
    for (int v = 0; v < 3; ++v)
    {   // shimmer 0 = a tank without the shifter: the voice must not matter, bit for bit
        Settings s = wetOnly(v, 0.6f, 1), t = s; t.voice = kFifth; const Stereo x = snd::chords(fs, 3); const Stereo a = render(s, x, fs), b = render(t, x, fs);
        check(a.l == b.l && a.r == b.r, "%s: at Shimmer 0 the shifter is out of the circuit", kType[v]);
    }
    for (float q : { 0.3f, 0.5f, 0.75f, 1.0f })
    {   // the pulse of the octave down
        Settings s = wetOnly(kSpring, 0.88f); s.shimmer = q; const Stereo o = render(s, burst(fs, 9, 9, true), fs);
        std::vector<double> env; for (size_t i = (size_t)fs; i + 240 < o.l.size(); i += 240) env.push_back(std::pow(snd::rms(o.l, i, i + 240), 2));
        double m = 0; for (double e : env) m += e; m /= (double)env.size(); double best = 0, at = 0;
        for (double f = 0.5; f < 12; f += 0.05) { cd z = 0; for (size_t i = 0; i < env.size(); ++i) z += (env[i] - m) * std::polar(1.0, -2 * M_PI * f * (double)i * 240 / fs); if (std::abs(z) > best) { best = std::abs(z); at = f; } }
        check(std::fabs(at - tremHz(q)) < 0.15, "Spring shimmer %3.0f pulses at %.2f Hz (wanted %.2f)", q * 100, at, tremHz(q));
    }
}

static void gRobust()
{
    const float fs = 44100; Rng r(99); double worst = 0, dcMax = 0; int runs = 0;
    Stereo x = snd::pad(fs, 60); for (size_t i = 0; i < x.l.size(); ++i) { x.l[i] = clampf(x.l[i] * 3.0f, -0.95f, 0.95f); x.r[i] = clampf(x.r[i] * 3.0f, -0.95f, 0.95f); }
    auto judge = [&](const Settings& s, const Stereo& in, const char* what) {
        const Stereo o = render(s, in, fs); const size_t n = o.l.size(), t = (size_t)(10 * fs); double dc = 0, dcIn = 0; bool fin = true;
        for (size_t i = n - t; i < n; ++i) { dc += o.l[i]; dcIn += in.l[i]; } for (float q : o.l) fin = fin && std::isfinite(q); for (float q : o.r) fin = fin && std::isfinite(q);
        dc = std::fabs(dc - dcIn * (s.mix >= 1 ? 0 : 1)) / (double)t; const double pk = std::max(snd::peak(o.l), snd::peak(o.r)), a = snd::rms(o.l, n - 4 * t, n - 2 * t), b = snd::rms(o.l, n - 2 * t, n);
        worst = std::max(worst, pk); dcMax = std::max(dcMax, dc); ++runs;
        const bool ok = fin && pk <= 1.41 && dc < 0.005 * std::max(b, 0.1) && (b < a * 1.33 || b < 1e-4);
        if (!ok) check(false, "%s verb %d voice %d rt %.0f: finite %d peak %.2f dc %.5f, 20 to 40 s %.3f, 40 to 60 s %.3f", what, s.verb, s.voice, s.rt, fin, pk, dc, a, b);
    };
    for (int v = 0; v < 3; ++v) for (int q = 0; q < 6; ++q)
    {
        Settings s = wetOnly(v, 1.0f, q % 3); s.shimmer = q == 5 ? 0.0f : 1.0f; s.voice = q; if (q == 5) { s.voice = 0; s.low = s.high = 1; }
        judge(s, x, "loud, longest, shimmer full");
        s.bend = true; s.gravity = s.leak = s.weather = s.swarm = s.rust = s.ice = 1.0f; s.clock = q % 3; judge(s, x, "same with every bend at full");
        if (q < 3) { for (float* p : { &s.gravity, &s.weather, &s.leak, &s.ice, &s.rust, &s.swarm }) *p = r.uni(); s.rt = decaySec(r.uni()); s.shimmer = r.uni(); judge(s, x, "random bends"); judge(s, snd::drums(fs, 60), "random bends, drums"); }
    }
    check(fails == 0, "%d runs of 60 s (loud, longest tails, shimmer and bends at full): peak %.2f, DC %.5f, nothing runs away", runs, worst, dcMax);
    for (int v = 0; v < 3; ++v)
    {   // hold: never fades, never grows
        Settings s = wetOnly(v, 0.5f, 2); s.low = 0.5f; s.high = 0.5f; const Stereo in = snd::chords(fs, 70);
        const Stereo o = renderMoving(s, in, fs, [](double t, Settings& q) { q.hold = t > 3.0; });
        const double a = snd::rms(o.l, (size_t)(5 * fs), (size_t)(15 * fs)), b = snd::rms(o.l, (size_t)(58 * fs), (size_t)(68 * fs));
        check(std::fabs(db(b / a)) < 1.5 && a > 0.005, "%-6s Hold: %.1f dB after a minute (level %.1f dB)", kType[v], db(b / a), db(a));
    }
    for (int v = 0; v < 3; ++v) for (float k : { 0.3f, 0.75f })
    {   // silence comes back, exactly
        Settings s = wetOnly(v, k, 2); s.shimmer = 0.6f; Stereo in = snd::silence(fs, s.rt * 3.0 + 8); const Stereo c = snd::chords(fs, 2); std::copy(c.l.begin(), c.l.end(), in.l.begin()); std::copy(c.r.begin(), c.r.end(), in.r.begin());
        const Stereo o = render(s, in, fs); size_t last = 0; for (size_t i = 0; i < o.l.size(); ++i) if (o.l[i] != 0.0f || o.r[i] != 0.0f) last = i;
        check(E->asleep() && last < o.l.size() - 100, "%-6s Decay %2.0f: silent again after %.1f s", kType[v], k * 100, (double)last / fs - 2);
    }
    Stereo bad = snd::chords(fs, 3); bad.l[5000] = NAN; bad.r[6000] = INFINITY; bad.l[7000] = 1e30f;
    const Stereo o = render(wetOnly(kPlate, 0.9f, 1), bad, fs); bool fin = true; for (float q : o.l) fin = fin && std::isfinite(q) && std::fabs(q) < 1.5f; for (float q : o.r) fin = fin && std::isfinite(q);
    check(fin, "one NaN, one infinity and one 1e30 in the input do no lasting harm");
}

static double maxCurve(const Stereo& o, size_t a, size_t b)
{
    double m = 0; for (size_t i = std::max<size_t>(a, 2); i < b; ++i) m = std::max({ m, (double)std::fabs(o.l[i] - 2 * o.l[i - 1] + o.l[i - 2]), (double)std::fabs(o.r[i] - 2 * o.r[i - 1] + o.r[i - 2]) });
    return m;
}
// a click is short: the roughest 10 ms near a moment against the roughest of the 60 ms on either side of it
static double clickAt(const Stereo& o, double t, double fs)
{
    auto m = [&](double x, double y) { return maxCurve(o, (size_t)((t + x) * fs), (size_t)((t + y) * fs)); };
    return m(-0.005, 0.035) / std::max({ m(-0.065, -0.005), m(0.035, 0.095), 1e-9 });
}
static void gSmooth()
{
    using namespace skp;
    const float fs = 48000; Stereo x = snd::silence(fs, 5);
    for (size_t i = 0; i < x.l.size(); ++i) { const double t = (double)i / fs; x.l[i] = x.r[i] = (float)(std::min(1.0, t * 4) * (0.22 * std::sin(2 * M_PI * 110 * t) + 0.12 * std::sin(2 * M_PI * 277.2 * t))); }
    static const char* nm[kNumParams] = { "Level", "Decay", "Pre-Delay", "Low", "High", "Shimmer", "Mix", "Verb", "Mod", "Fav", "Engage", "Voice", "Hold", "Swell", "Duck", "Sync", "Low Keep", "Width", "Trails", "Save",
                                          "Gravity", "Weather", "Leak", "Ice", "Rust", "Swarm", "Clock", "Bend" };
    auto run = [&](const std::function<void(double, float*)>& f, int verb, bool bend) {
        float v[kNumParams]; for (int i = 0; i < kNumParams; ++i) v[i] = kRange[i].def;
        v[kVerb] = (float)verb; v[kMix] = 90; v[kDecay] = 60; v[kShimmer] = 30; v[kBend] = bend; if (bend) { v[kBSwarm] = 40; v[kBLeak] = 30; }
        return renderMoving(settingsOf(v, 120), x, fs, [&](double t, Settings& s) { f(t, v); s = settingsOf(v, 120); });
    };
    double worst = 0; std::string who; const size_t a = (size_t)(1.5 * fs), b = (size_t)(4.9 * fs);
    for (int verb = 0; verb < 3; ++verb) for (int p = 0; p < kNumParams; ++p)
    {
        if (p == kFav || p == kSave || p == kTrails || p == kBIce || p == kBRust) continue;       // Ice and Rust are clicks by design
        const Range g = kRange[p]; const bool choice = g.hi - g.lo < 13, bend = p >= kBGravity;
        double ref = 1e-9;
        for (float q : { g.lo, 0.5f * (g.lo + g.hi), g.hi }) ref = std::max(ref, maxCurve(run([&](double, float* v) { v[p] = choice ? std::floor(q) : q; }, verb, bend), a, b));
        auto moves = [&](double t, float* v) {
            if (t < 1.6) return;
            const double u = std::fmod(t - 1.6, 0.4) / 0.4, w = u < 0.5 ? 2 * u : 2 - 2 * u;
            v[p] = choice ? g.lo + std::floor((float)std::fmod((t - 1.6) / 0.35, (double)(g.hi - g.lo + 1.0f))) : g.lo + (g.hi - g.lo) * (float)w;
        };
        if (p == kHold)
        {   // Hold catches the shimmer in the tank, which is brighter than either still sound for as long as it is held (steady, not
            // a click). So with the shimmer on, the moments of the switch are compared with what is around them.
            const Stereo h = run(moves, verb, bend); double c = 0;
            for (int k = 1; k < 9; ++k) c = std::max(c, clickAt(h, 1.6 + 0.35 * k, fs));
            check(c < 1.6, "%-6s Hold with shimmer: at the switch %.2f x as rough as just before or after", kType[verb], c);
            ref = 1e-9; for (float q : { 0.0f, 1.0f }) ref = std::max(ref, maxCurve(run([&](double, float* v) { v[p] = q; v[kShimmer] = 0; }, verb, bend), a, b));
        }
        const Stereo o = run([&](double t, float* v) { if (p == kHold) v[kShimmer] = 0; moves(t, v); }, verb, bend);
        const double q = maxCurve(o, a, b) / ref; if (q > worst) { worst = q; who = std::string(kType[verb]) + " " + nm[p]; }
        check(q < 3.0, "%-6s %-9s moved fast: roughest sample %.2f x the still sound", kType[verb], nm[p], q);
    }
    std::printf("-- roughest of all: %s, %.2f x\n", who.c_str(), worst);
    // the same measure on a hard switch, to know what a click reads
    Stereo c = run([](double, float*) {}, 0, false); const double still = maxCurve(c, a, b); for (size_t i = (size_t)(2 * fs); i < (size_t)(3 * fs); ++i) c.l[i] = 0;
    check(maxCurve(c, a, b) / still > 8, "a hard cut reads %.0f x on this meter", maxCurve(c, a, b) / still);
    check(clickAt(c, 2.0, fs) > 8, "and %.0f x on the one that looks at a single moment", clickAt(c, 2.0, fs));
    // turning Decay on a held note must not bend its pitch
    for (int v = 0; v < 3; ++v)
    {
        Stereo y = snd::silence(fs, 4); for (size_t i = 0; i < y.l.size(); ++i) y.l[i] = y.r[i] = (float)(0.3 * std::sin(2 * M_PI * 440 * (double)i / fs));
        const Stereo o = renderMoving(wetOnly(v, 0.5f), y, fs, [](double t, Settings& s) { s.rt = decaySec((float)(0.5 + 0.45 * std::sin(2 * M_PI * 1.5 * std::max(0.0, t - 1)))); });
        const std::vector<double> p = power(o.l, (size_t)(1.2 * fs), 65536); double in = 0, out = 0; const double bin = fs / 65536.0;
        for (size_t i = 0; i < p.size(); ++i) (std::fabs((double)i * bin - 440) < 440 * 0.045 ? in : out) += p[i];
        check(10 * std::log10(out / in) < -26, "%-6s Decay turned to and fro on a held A: %.0f dB outside the note", kType[v], 10 * std::log10(out / in));
    }
}

static void gRates()
{
    const double hz[7] = { 125, 250, 500, 1000, 2000, 4000, 8000 };
    for (int v = 0; v < 3; ++v)
    {
        double e[3][7], rt[3][7], worst = 0, worstT = 0; int q = 0;
        for (float fs : { 44100.0f, 48000.0f, 96000.0f })
        {
            Settings s = wetOnly(v, 0.45f, 1); s.low = 0.7f; s.high = 0.65f; const Stereo o = render(s, burst(fs, 4, 0.3), fs);
            for (int i = 0; i < 7; ++i) { const std::vector<double> b = octave(o.l, hz[i], fs); double t = 0; for (double z : b) t += z / fs; e[q][i] = 10 * std::log10(t); rt[q][i] = t30(b, fs); }
            ++q;
        }
        // different noise at every rate: about 1 dB of the difference is the noise itself
        for (int k = 0; k < 3; k += 2) for (int i = 0; i < (v == kSpring ? 5 : 6); ++i) { double n = 0; for (int j = 0; j < 6; ++j) n += (e[k][j] - e[1][j]) / 6; worst = std::max(worst, std::fabs(e[k][i] - e[1][i] - n)); worstT = std::max(worstT, std::fabs(rt[k][i] / rt[1][i] - 1)); }
        check(worst < 2.5 && worstT < 0.12, "%-6s at 44.1 and 96 kHz against 48: octave levels within %.1f dB, decay within %.0f %%", kType[v], worst, worstT * 100);
    }
}

static void gExact()
{
    const float fs = 48000; const Stereo x = snd::chords(fs, 3);
    float v[skp::kNumParams];
    for (int p = 0; p < skp::kNumPrograms; ++p)
    {
        skp::programValues(p, v); const Settings s = skp::settingsOf(v, 120); const Stereo a = render(s, x, fs, 512); bool same = true;
        for (int b : { 1, 7, 32, 100, 480 }) { const Stereo o = render(s, x, fs, b); same = same && o.l == a.l && o.r == a.r; }
        check(same, "%s: blocks of 1, 7, 32, 100, 480 and 512 give the same samples", skp::kPrograms[p].name);
    }
    for (int k = 0; k < 3; ++k)
    {
        Settings s = wetOnly(k, 0.6f, 2); s.mix = 0.6f; s.shimmer = 0.5f; s.engage = false; s.level = 2.0f; const Stereo o = render(s, x, fs);
        check(o.l == x.l && o.r == x.r, "%s: Engage off is the input, bit for bit", kType[k]);
        s.engage = true; s.level = 1.0f; s.mix = 0.0f; s.swell = 0.4f; const Stereo m = render(s, x, fs); check(m.l == x.l && m.r == x.r, "%s: Mix 0 is the input, bit for bit", kType[k]);
        s.keepHz = 150; const Stereo q = render(s, x, fs); check(q.l == x.l && q.r == x.r, "%s: Mix 0 with Low Keep too", kType[k]);
        s.mix = 0.7f; Settings t = s; t.gravity = 0.9f; t.weather = 0.8f; t.leak = 0.7f; t.ice = 1; t.rust = 0.5f; t.swarm = 0.6f; t.clock = 2; const Stereo a = render(s, x, fs), b = render(t, x, fs);
        check(a.l == b.l && a.r == b.r, "%s: Bend down, its knobs anywhere: not one sample differs", kType[k]);
    }
    // bypass after playing: trails ring on, the dry is exact once they are gone; without trails it is exact at once
    for (int trails = 0; trails < 2; ++trails)
    {
        Settings s = wetOnly(kPlate, 0.3f, 1); s.mix = 0.6f; s.trails = trails == 1; Stereo y = snd::silence(fs, 9); std::copy(x.l.begin(), x.l.end(), y.l.begin()); y.r = y.l;
        const Stereo o = renderMoving(s, y, fs, [](double t, Settings& q) { q.engage = t < 2.0; }); double late = 0; for (size_t i = (size_t)(3.05 * fs); i < (size_t)(3.4 * fs); ++i) late = std::max(late, (double)std::fabs(o.l[i] - y.l[i])); bool end = true; for (size_t i = (size_t)(8.8 * fs); i < o.l.size(); ++i) end = end && o.l[i] == y.l[i];
        if (trails) check(late > 1e-3 && end, "Trails on: the tail rings over the bypass (%.4f), then the input exactly", late); else check(late == 0.0 && end, "Trails off: the input exactly, at once");
    }
    // the first note must be there at once
    Settings s = wetOnly(kPlate, 0.45f); const Stereo a = render(s, x, fs); check(snd::rms(a.l, 0, 4800) > 0.02, "the first note after loading sounds at once (%.3f)", snd::rms(a.l, 0, 4800));
    std::printf("-- delay memory: %.2f MB in one block\n", (double)E->memoryBytes() / 1048576.0); check(E->memoryBytes() < 8u * 1048576u, "memory under 8 MB");
}

static void gBent()
{
    const float fs = 48000; const Stereo x = [&] { Stereo a = snd::chords(fs, 6), b = snd::drums(fs, 6); for (size_t i = 0; i < a.l.size(); ++i) { a.l[i] = 0.6f * (a.l[i] + b.l[i]); a.r[i] = 0.6f * (a.r[i] + b.r[i]); } return a; }();
    static const char* nm[7] = { "Gravity", "Weather", "Leak", "Ice", "Rust", "Swarm", "Clock" };
    for (int v = 0; v < 3; ++v)
    {
        Settings s; s.verb = v; s.mix = 0.6f; s.rt = decaySec(0.6f); s.bend = true; const Stereo base = render(s, x, fs); std::string line; char b[48];
        { Settings t = s; t.bend = false; const Stereo o = render(t, x, fs); check(o.l == base.l, "%s: Bend up with every knob at 0 changes nothing", kType[v]); }
        for (int k = 0; k < 7; ++k) for (float q : { 0.5f, 1.0f })
        {
            Settings t = s; float* kn[6] = { &t.gravity, &t.weather, &t.leak, &t.ice, &t.rust, &t.swarm }; if (k < 6) *kn[k] = q; else t.clock = q < 0.7f ? 1 : 2;
            const Stereo o = render(t, x, fs); double d = 0; for (size_t i = 0; i < o.l.size(); ++i) d += std::pow((double)o.l[i] - base.l[i], 2);
            const double diff = db(std::sqrt(d / (double)o.l.size()) / snd::rms(base.l)), lev = db(snd::rms(o.l) / snd::rms(base.l)); std::snprintf(b, sizeof b, " %s %.0f:%.0f/%+.1f", nm[k], q * 100, diff, lev); line += b;
            if (diff < -32 || std::fabs(lev) > 4.0 || snd::peak(o.l) > 1.3) check(false, "%s %s %.0f: change %.0f dB, level %+.1f dB, peak %.2f", kType[v], nm[k], q * 100, diff, lev, snd::peak(o.l));
        }
        std::printf("-- %s, bend: change / level in dB:%s\n", kType[v], line.c_str());
    }
    check(true, "every bend is heard and none shouts");
}

static void gPrograms()
{
    const float fs = 48000; const Stereo src[4] = { snd::drums(fs, 8), snd::chords(fs, 8), snd::pad(fs, 8), snd::voice(fs, 8) };
    for (int p = 0; p < skp::kNumPrograms; ++p)
    {
        float v[skp::kNumParams]; skp::programValues(p, v); const Settings s = skp::settingsOf(v, 120); double pk = 0, lo = 99, hi = -99, av = 0;
        for (const Stereo& x : src) { const Stereo o = render(s, x, fs); pk = std::max({ pk, snd::peak(o.l), snd::peak(o.r) }); const double d = db(std::hypot(snd::rms(o.l), snd::rms(o.r)) / std::hypot(snd::rms(x.l), snd::rms(x.r))); lo = std::min(lo, d); hi = std::max(hi, d); av += d / 4; }
        check(pk < 1.3 && lo > -5 && hi < 4, "%-22s level %+.1f .. %+.1f dB (mean %+.1f), peak %.2f", skp::kPrograms[p].name, lo, hi, av, pk);
    }
}

static void gCpu()
{
    const float fs = 44100; const Stereo x = snd::chords(fs, 8); double worst = 0; std::string who;
    for (int p = 0; p < skp::kNumPrograms; ++p)
    {
        float v[skp::kNumParams]; skp::programValues(p, v); const Settings s = skp::settingsOf(v, 120); double best = 99;
        for (int k = 0; k < 4; ++k) { const auto t = std::chrono::steady_clock::now(); render(s, x, fs, 128); best = std::min(best, std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count() / 8 * 100); }
        std::printf("-- cpu %-22s %.2f %% of one core\n", skp::kPrograms[p].name, best); if (best > worst) { worst = best; who = skp::kPrograms[p].name; }
    }
    check(worst < 3.0, "worst program: %s, %.2f %% of one core of this PC", who.c_str(), worst);
}

static void wav(const std::string& path, const Stereo& s, int fs)
{
    FILE* f = std::fopen(path.c_str(), "wb"); if (!f) { check(false, "cannot write %s", path.c_str()); return; }
    const uint32_t n = (uint32_t)s.l.size() * 4; auto u32 = [&](uint32_t q) { std::fwrite(&q, 4, 1, f); }; auto u16 = [&](uint16_t q) { std::fwrite(&q, 2, 1, f); };
    std::fwrite("RIFF", 4, 1, f); u32(36 + n); std::fwrite("WAVEfmt ", 8, 1, f); u32(16); u16(1); u16(2); u32((uint32_t)fs); u32((uint32_t)fs * 4); u16(4); u16(16); std::fwrite("data", 4, 1, f); u32(n);
    for (size_t i = 0; i < s.l.size(); ++i) for (float q : { s.l[i], s.r[i] }) { const int16_t z = (int16_t)std::lround(clampf(q * 0.8f, -1.0f, 1.0f) * 32767.0f); std::fwrite(&z, 2, 1, f); }
    std::fclose(f);
}
static void gDemos()                                       // build/demos: a dry bar or two, then the effect
{
    const float fs = 48000; Stereo sn = snd::silence(fs, 6); snd::snare(sn, fs, 0.05, 0.8f);
    struct D { const char* file; Stereo src; double play; std::vector<const char*> prog; };
    auto cut = [&](Stereo s, double at) { const size_t a = (size_t)(at * fs); for (size_t i = a; i < s.l.size(); ++i) { const float g = std::max(0.0f, 1.0f - (float)(i - a) / (0.05f * fs)); s.l[i] *= g; s.r[i] *= g; } return s; };
    const D d[5] = { { "1_drums", cut(snd::drums(fs, 9), 6), 0, { "", "Drum Room", "Snare Plate", "Dub Spring", "Bent: Frost On Rust" } },
                     { "2_plucked_chords", cut(snd::chords(fs, 14), 8.6), 0, { "", "Init", "Climbing Light", "Choir In The Plate", "Under The Pier", "Bent: Falling Swallow" } },
                     { "3_voice", cut(snd::voice(fs, 10), 6), 0, { "", "Vocal Plate", "Balcony Seats", "Seasick Attic", "Lo-Fi Sky" } },
                     { "4_pad", cut(snd::pad(fs, 16), 8), 0, { "", "Pad Cathedral", "Slow Sunrise", "Bent: Night Swarm" } },
                     { "5_snare_hit", sn, 0, { "", "Kitchen Table", "Balcony Seats", "Snare Plate", "Tailgate Spring" } } };
    for (const D& q : d)
    {
        Stereo all;
        for (const char* n : q.prog)
        {
            Stereo o = q.src;
            for (int p = 0; p < skp::kNumPrograms; ++p) if (!std::strcmp(n, skp::kPrograms[p].name)) { float v[skp::kNumParams]; skp::programValues(p, v); o = render(skp::settingsOf(v, 120), q.src, fs); }
            all.l.insert(all.l.end(), o.l.begin(), o.l.end()); all.r.insert(all.r.end(), o.r.begin(), o.r.end());
        }
        std::string names; for (const char* n : q.prog) names += std::string(names.empty() ? "" : ", ") + (*n ? n : "dry");
        wav(std::string("build/demos/") + q.file + ".wav", all, (int)fs); std::printf("-- build/demos/%s.wav: %s\n", q.file, names.c_str());
    }
}

int main(int argc, char** argv)
{

    E.reset(new Engine);
    struct G { const char* n; void (*f)(); };
    const G g[] = { { "decay", gDecay }, { "density", gDensity }, { "tail", gTail }, { "level", gLevel }, { "stereo", gStereo }, { "shimmer", gShimmer }, { "robust", gRobust }, { "smooth", gSmooth }, { "rates", gRates }, { "exact", gExact }, { "bent", gBent }, { "programs", gPrograms }, { "cpu", gCpu }, { "demos", gDemos } };
    for (const G& q : g) { bool on = argc < 2; for (int i = 1; i < argc; ++i) on = on || !std::strcmp(argv[i], q.n); if (on) { std::printf("== %s\n", q.n); q.f(); } }
    std::printf("dsp_test: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
