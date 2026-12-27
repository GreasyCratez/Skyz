// sky_types.h - the three reverbs of Skyz. Each is its own machine, not one tank with three equalisers:
//
//   Plate   input > dispersion (highs arrive first) > 4 diffusers a side > four coupled branches, each a moving all-pass,
//           a delay, the losses, two all-passes and a second delay > 16 taps. No early reflections, dense at once.
//   Room    early reflections in stereo > diffusers > an 8-line network with an all-pass in every line. Its size follows
//           the decay time: bedroom to arena. Sizes crossfade; nothing glides, so nothing changes pitch.
//   Spring  three springs (33 / 37 / 41 ms one way) and a short twin that carries what differs between left and right,
//           at a quarter of the rate: 96 dispersive all-pass stages a lap (lows first, highs late: the chirp), losses,
//           coupling at the mount, a splash when it is hit hard.
//
// Plate and Room give an early stereo pair (el, er) and ONE tail (m); Spring gives its tail with the short twin added on one
// side and taken off the other. The engine adds the two and makes left and right with two different all-pass pairs: a sound in
// the middle differs left and right in phase only, so no steady note can lean to one side. All delay lengths are our own.
//
// SPDX-License-Identifier: MIT
#pragma once

#include "sky_dsp.h"

namespace sky {

struct TypeControl
{
    float rt = 3.0f, rl = 1.0f, rh = 1.0f;     // seconds, and the low / high decay against it
    float low = 1.0f, high = 1.0f;             // the knobs, 0..1 (tone of the spring tank)
    float depthMs = 0.0f;                      // how far the delays move
    float rate = 1.0f;                         // and how fast
    bool hold = false;                         // no loss at all
    bool snap = false;                         // the first step after a restart: no gliding
    float glide = 0.1f;                        // how fast gains move, per control step
};

// Where the lows and the highs begin: the further a knob is down, the further its damping reaches into the middle.
inline float splitLo(float low) { return lerpf(360.0f, 230.0f, low); }
inline float splitHi(float high) { return expMap(high, 1500.0f, 3600.0f); }

struct Wave                                     // two slow sines that never line up: one per delay
{
    float p1, p2, r1, r2;
    float q1 = p1, q2 = p2;                      // where it starts
    void reset() { p1 = q1; p2 = q2; }
    float run(float dt)
    {
        p1 += r1 * dt; p2 += r2 * dt;
        p1 -= std::floor(p1); p2 -= std::floor(p2);
        return 0.68f * std::sin(2.0f * kPi * p1) + 0.32f * std::sin(2.0f * kPi * p2);
    }
};

// ---- Plate ---------------------------------------------------------------------------------------------------------
struct Plate
{
    static constexpr int kDisp = 12;
    Line la[4], lb[4], lc[4], d1[4], d2[4];
    Ap dif[2][4];
    ApTap mv[4];
    Loss loss[4], rest[4];                        // the losses act twice a lap, most of them right after the first delay
    static constexpr float kFirst = 0.9f;
    Wave wv[4] = { { 0.0f, 0.3f, 0.41f, 0.173f }, { 0.25f, 0.8f, 0.53f, 0.119f }, { 0.55f, 0.1f, 0.36f, 0.211f }, { 0.8f, 0.6f, 0.61f, 0.151f } };
    float x1[2][kDisp + 1] = {}, da[2] = { -0.9f, -0.8f };
    float fs = 48000.0f, a1 = 0.03f, a2 = 0.3f, fb[4] = {}, lapSec = 0.276f;
    int nb[4], nc[4], n1[4], n2[4], tp[4][4];
    float mid[4];
    float rtWas = -1.0f, rlWas = 0.0f, rhWas = 0.0f; bool holdWas = false;

    static constexpr float kA[4] = { 23.9f, 31.7f, 27.1f, 35.3f }, kB[4] = { 61.3f, 50.9f, 68.9f, 56.3f }, kC[4] = { 17.3f, 22.9f, 14.9f, 19.7f };
    static constexpr float k1[4] = { 79.7f, 97.3f, 88.3f, 74.9f }, k2[4] = { 93.1f, 67.9f, 59.3f, 83.9f };

    void want(Arena& m)
    {
        for (int i = 0; i < 4; ++i)
        {
            m.add(la[i], kA[i] * 0.001 + 0.004); m.add(lb[i], kB[i] * 0.001); m.add(lc[i], kC[i] * 0.001);
            m.add(d1[i], k1[i] * 0.001); m.add(d2[i], k2[i] * 0.001);
        }
        for (auto& c : dif) for (auto& a : c) m.add(a.l, 0.017);
    }
    void prepare(float rate)
    {
        fs = rate;
        const float ms = 0.001f * fs;
        static const float dl[4] = { 4.31f, 5.93f, 10.9f, 15.3f };
        for (int c = 0; c < 2; ++c) for (int i = 0; i < 4; ++i) dif[c][i].set(dl[i], fs, i < 2 ? 0.74f : 0.66f);
        static const float t[4][4] = { { 1.7f, 33.1f, 11.9f, 58.3f }, { 5.3f, 47.9f, 23.7f, 41.1f }, { 3.1f, 39.7f, 17.3f, 36.7f }, { 8.9f, 29.3f, 7.1f, 49.3f } };
        for (int i = 0; i < 4; ++i)
        {
            mid[i] = kA[i] * ms; nb[i] = (int)(kB[i] * ms); nc[i] = (int)(kC[i] * ms); n1[i] = (int)(k1[i] * ms); n2[i] = (int)(k2[i] * ms);
            for (int k = 0; k < 4; ++k) tp[i][k] = std::max(1, (int)(t[i][k] * ms));
        }
        // dispersion: 6 stages that hold the lows back 0.75 ms each, 6 that hold them 0.22 ms: about 6 ms from top to bottom
        const float g0 = 0.00075f * fs, g1 = 0.00022f * fs;
        da[0] = -(g0 - 1.0f) / (g0 + 1.0f); da[1] = -(g1 - 1.0f) / (g1 + 1.0f);
        rtWas = -1.0f;
        clear();
    }
    void clear()
    {
        for (int i = 0; i < 4; ++i) { mv[i].z = 0.0f; wv[i].reset(); mv[i].snap(mid[i]); loss[i].z1 = loss[i].z2 = rest[i].z1 = rest[i].z2 = 0.0f; fb[i] = 0.0f; }
        std::memset(x1, 0, sizeof x1);
    }
    void control(const TypeControl& c)
    {
        const float dt = (float)kCtl / fs, dep = c.depthMs * 0.001f * fs;
        for (int i = 0; i < 4; ++i) mv[i].ctl(mid[i] + dep * wv[i].run(dt * c.rate));
        if (c.rt != rtWas || c.rl != rlWas || c.rh != rhWas || c.hold != holdWas || c.snap) gains(c);
        for (int i = 0; i < 4; ++i) { loss[i].ctl(c.snap, c.glide); rest[i].ctl(c.snap, c.glide); }
    }
    void gains(const TypeControl& c)
    {
        rtWas = c.rt; rlWas = c.rl; rhWas = c.rh; holdWas = c.hold;
        a1 = lpCoef(splitLo(c.low), fs); a2 = lpCoef(splitHi(c.high), fs);
        for (int i = 0; i < 4; ++i)
        {
            const float sec = (kA[i] + kB[i] + kC[i] + k1[i] + k2[i]) * 0.001f;
            // most modes sit where the all-passes hold the sound longest: a real lap is 5.5 % longer than the sum of its delays;
            // near 0.5 s, with only a few laps in the tail, a little more (both measured, tests/dsp_test.cpp "decay")
            const float o = 0.9f * std::log2(c.rt / 0.52f), fit = 1.055f + 0.085f * std::exp(-o * o);
            if (c.hold) { loss[i].all(1.0f); rest[i].all(1.0f); continue; }
            const float lap = -3.0f * sec * fit / c.rt;
            loss[i].set(lap * kFirst, c.rl, c.rh, a1, a2, fs);
            rest[i].set(lap * (1.0f - kFirst), c.rl, c.rh, a1, a2, fs);
        }
    }
    // l, r: what the plate is driven with; feed: how much of it (and of the shimmer) enters the loop
    void run(float l, float r, float feed, float shim, float& el, float& er, float& m)
    {
        float in[2] = { l, r };
        for (int c = 0; c < 2; ++c)
        {
            float x = in[c], *s = x1[c];
            for (int k = 0; k < kDisp; ++k)                       // s[k] = the last input of stage k, s[k + 1] = its last output
            {
                const float a = da[k < 6 ? 0 : 1], y = a * (x - s[k + 1]) + s[k];
                s[k] = x; x = y;
            }
            s[kDisp] = x;
            for (auto& a : dif[c]) x = a.run(x);
            in[c] = x;
        }
        el = in[0]; er = in[1];
        const float il = in[0] * feed, ir = in[1] * feed;
        const float p = fb[0] + fb[1], q = fb[0] - fb[1], u = fb[2] + fb[3], v = fb[2] - fb[3];
        const float w[4] = { 0.5f * (p + u) + il + shim, 0.5f * (q + v) + ir - shim, 0.5f * (p - u) + il + shim, 0.5f * (q - v) + ir + shim };
        float t = 0.0f;
        for (int i = 0; i < 4; ++i)
        {
            float z = mv[i].read(la[i]);
            float b = w[i] + 0.55f * z;
            la[i].put(b); b = z - 0.55f * b;
            const float o1 = d1[i].at(n1[i]);
            t += (i & 1 ? -1.0f : 1.0f) * d1[i].at(tp[i][0]) + d1[i].at(tp[i][1]) - d2[i].at(tp[i][2]) + (i & 2 ? -1.0f : 1.0f) * d2[i].at(tp[i][3]);
            d1[i].put(b);
            b = loss[i].run(o1, a1, a2);
            z = lb[i].at(nb[i]); b += 0.46f * z; lb[i].put(b); b = z - 0.46f * b;
            z = lc[i].at(nc[i]); b += 0.55f * z; lc[i].put(b); b = z - 0.55f * b;
            fb[i] = rest[i].run(d2[i].at(n2[i]), a1, a2);
            d2[i].put(clampf(b, -8.0f, 8.0f));
        }
        m = 0.35f * t;
    }
};

// ---- Room ----------------------------------------------------------------------------------------------------------
struct Room
{
    static constexpr int kEr = 9;
    Line ln[8], ap[8], mo[8], er[2];
    Ap dif[2][3];
    ApTap mv[8];
    Loss loss[8];
    Wave wv[8] = { { 0.0f, 0.3f, 0.43f, 0.171f }, { 0.13f, 0.8f, 0.57f, 0.117f }, { 0.29f, 0.1f, 0.38f, 0.213f }, { 0.41f, 0.6f, 0.66f, 0.149f },
                   { 0.53f, 0.45f, 0.49f, 0.191f }, { 0.66f, 0.95f, 0.35f, 0.131f }, { 0.79f, 0.2f, 0.62f, 0.227f }, { 0.91f, 0.7f, 0.53f, 0.103f } };
    int n[2][8] = {}, a[2][8] = {}, e[2][kEr] = {}, late[2] = {};
    float g[kEr] = {}, erLp[2] = {}, erA = 0.6f, fs = 48000.0f, a1 = 0.03f, a2 = 0.3f;
    float size = 0.0f, xf = 0.0f, xfInc = 0.0f, lapSec = 0.1f, modMid = 100.0f, dep = 0.0f, hz[2] = {}, hiA = 0.4f;
    bool fading = false, holdWas = false;
    float rtWas = -1.0f, rlWas = 0.0f, rhWas = 0.0f;

    static constexpr float kN[8] = { 71.3f, 81.1f, 92.9f, 105.7f, 117.1f, 130.9f, 144.7f, 161.3f };
    static constexpr float kP[8] = { 34.9f, 47.7f, 29.3f, 55.7f, 41.5f, 61.9f, 26.7f, 50.5f };

    void want(Arena& m)
    {
        for (int i = 0; i < 8; ++i) { m.add(ln[i], kN[i] * 0.00102); m.add(ap[i], kP[i] * 0.00102); m.add(mo[i], 0.0045); }
        m.add(er[0], 0.165); m.add(er[1], 0.165);
        for (auto& c : dif) for (auto& q : c) m.add(q.l, 0.0085);
    }
    // 0.4 s is a bedroom, 12 s and more an arena
    static float sizeOf(float rt) { return 0.10f * std::pow(1.0f / 0.10f, clampf(std::log(rt / 0.4f) / std::log(12.0f / 0.4f), 0.0f, 1.0f)); }
    void lengths(int s, float sz)
    {
        static const float te[kEr] = { 11.3f, 24.1f, 35.3f, 51.7f, 66.1f, 84.3f, 100.9f, 123.7f, 139.3f };
        const float ms = 0.001f * fs * sz;
        for (int i = 0; i < 8; ++i) { n[s][i] = std::max(4, (int)(kN[i] * ms)); a[s][i] = std::max(3, (int)(kP[i] * ms)); }
        for (int k = 0; k < kEr; ++k) e[s][k] = std::max(1, (int)(te[k] * ms));
        late[s] = std::max(1, (int)(21.0f * ms));
    }
    void prepare(float rate)
    {
        fs = rate;
        static const float dl[2][3] = { { 2.03f, 3.79f, 7.01f }, { 2.29f, 3.53f, 7.57f } };
        for (int c = 0; c < 2; ++c) { for (int i = 0; i < 3; ++i) dif[c][i].set(dl[c][i], fs, 0.62f); }
        static const float sg[kEr] = { 1, -1, 1, 1, -1, 1, -1, -1, 1 };
        for (int k = 0; k < kEr; ++k) g[k] = sg[k] * 0.62f * std::pow(0.84f, (float)k);
        hiA = lpCoef(4200.0f, fs);
        modMid = 0.0021f * fs;
        size = 0.0f; rtWas = -1.0f;
        clear();
    }
    void clear()
    {
        for (int i = 0; i < 8; ++i) { mv[i].z = 0.0f; wv[i].reset(); mv[i].snap(modMid); loss[i].z1 = loss[i].z2 = 0.0f; }
        erLp[0] = erLp[1] = hz[0] = hz[1] = 0.0f;
        fading = false; xf = 0.0f; xfInc = 0.0f;
    }
    void gains(const TypeControl& c)
    {
        a1 = lpCoef(splitLo(c.low), fs); a2 = lpCoef(splitHi(c.high), fs);
        float sum = 0.0f;
        for (int i = 0; i < 8; ++i)
        {
            const float w = fading ? smooth01(xf) : 0.0f;
            const float sec = lerpf((float)(n[0][i] + a[0][i]), (float)(n[1][i] + a[1][i]), w) / fs + modMid / fs;
            sum += sec;
            if (c.hold) loss[i].all(1.0f);
            else loss[i].set(-3.0f * sec * 1.033f / c.rt, c.rl, c.rh, a1, a2, fs);      // 1.033: see Plate::control
        }
        lapSec = sum * 0.125f;
    }
    void control(const TypeControl& c, bool mayGrow)
    {
        const float dt = (float)kCtl / fs;
        { const float to = std::min(c.depthMs * 0.001f * fs, modMid - 4.0f) * std::sqrt(std::max(size, 0.10f)); dep = c.snap ? to : dep + 0.02f * (to - dep); }
        for (int i = 0; i < 8; ++i) mv[i].ctl(modMid + dep * wv[i].run(dt * c.rate));
        const float sz = sizeOf(c.rt);
        bool moved = false;
        if (size == 0.0f) { size = sz; lengths(0, sz); lengths(1, sz); moved = true; }
        if (fading)
        {
            xf += dt / 0.085f; moved = true;
            if (xf >= 1.0f)
            {
                fading = false; xf = 0.0f;
                std::memcpy(n[0], n[1], sizeof n[0]); std::memcpy(a[0], a[1], sizeof a[0]); std::memcpy(e[0], e[1], sizeof e[0]); late[0] = late[1];
            }
        }
        if (!fading && mayGrow && !c.hold && std::fabs(sz / size - 1.0f) > 0.004f) { size = sz; lengths(1, sz); fading = true; xf = 0.0f; moved = true; }
        erGain.ctl(c.snap, lerpf(0.80f, 0.62f, clampf((size - 0.10f) / 0.90f, 0.0f, 1.0f)));
        hiTone.ctl(c.snap, lerpf(1.0f, 0.62f, clampf((size - 0.10f) / 0.90f, 0.0f, 1.0f)));       // air: the big ones are darker from the start
        if (moved || c.rt != rtWas || c.rl != rlWas || c.rh != rhWas || c.hold != holdWas || c.snap) gains(c);
        for (auto& q : loss) q.ctl(c.snap, c.glide);
        rtWas = c.rt; rlWas = c.rl; rhWas = c.rh; holdWas = c.hold;
        xfInc = fading ? dt / 0.085f / (float)kCtl : 0.0f;
        xs = xf;
    }
    struct Slow { float v = 1.0f, d = 0.0f; void ctl(bool snap, float to) { if (snap) { v = to; d = 0.0f; } else d = 0.03f * (to - v) * (1.0f / (float)kCtl); } } erGain, hiTone;
    float xs = 0.0f;
    void run(float l, float r, float feed, float shim, float& el, float& er_, float& m)
    {
        er[0].put(l); er[1].put(r);
        erGain.v += erGain.d; hiTone.v += hiTone.d;
        float ea[2] = { 0.0f, 0.0f }, x[2], v[8];
        const float t = fading ? smooth01(xs) : 0.0f, k0 = 1.0f - t;
        for (int c = 0; c < 2; ++c)
        {
            for (int k = 0; k < kEr; ++k)
            {
                // Every third reflection comes from the other side. Both sides use the same times, so a sound in the middle stays
                // in the middle whatever its note is.
                const Line& s = er[(k % 3) == 2 ? 1 - c : c];
                ea[c] += g[k] * (fading ? k0 * s.at(e[0][k]) + t * s.at(e[1][k]) : s.at(e[0][k]));
            }
            erLp[c] += erA * (ea[c] - erLp[c]);
            ea[c] = erLp[c];
            const float dl = fading ? k0 * er[c].at(late[0]) + t * er[c].at(late[1]) : er[c].at(late[0]);
            x[c] = 0.75f * dl + 0.35f * ea[c];
            for (auto& q : dif[c]) x[c] = q.run(x[c]);
            hz[c] += hiA * (x[c] - hz[c]);
            x[c] = (hz[c] + hiTone.v * (x[c] - hz[c])) * feed;
        }
        el = ea[0] * erGain.v; er_ = ea[1] * erGain.v;
        for (int i = 0; i < 8; ++i)
        {
            const float o = fading ? k0 * ln[i].at(n[0][i]) + t * ln[i].at(n[1][i]) : ln[i].at(n[0][i]);
            mo[i].put(loss[i].run(o, a1, a2));
            float y = mv[i].read(mo[i]);
            const float z = fading ? k0 * ap[i].at(a[0][i]) + t * ap[i].at(a[1][i]) : ap[i].at(a[0][i]);
            y += 0.5f * z; ap[i].put(y); v[i] = z - 0.5f * y;
        }
        m = 0.42f * (v[0] - v[1] + v[2] + v[3] - v[4] + v[5] - v[6] - v[7]);
        for (int h = 1; h < 8; h <<= 1)
            for (int i = 0; i < 8; i += h * 2)
                for (int j = i; j < i + h; ++j) { const float p = v[j], q = v[j + h]; v[j] = p + q; v[j + h] = p - q; }
        static const float in[8] = { 1, 1, -1, 1, 1, -1, -1, -1 };
        for (int i = 0; i < 8; ++i) ln[i].put(clampf(v[i] * 0.35355339f + in[i] * (i & 1 ? x[1] : x[0]) + (i & 2 ? -shim : shim), -8.0f, 8.0f));
        xs += xfInc;
    }
};

// ---- Spring --------------------------------------------------------------------------------------------------------
struct Spring
{
    static constexpr int kA = 60, kB = 36;       // stages: kA rise towards the top of the band, kB peak at half of it
    Line ln[4];
    ApTap mv[4];
    Resample4 rs;
    v4f sa[2][kA + 1], sb[4][kB + 1], z1 = splat(0.0f), z2 = splat(0.0f), gl = splat(0.0f), gm = splat(0.0f), gh = splat(0.0f), dl = splat(0.0f), dm = splat(0.0f), dh = splat(0.0f);
    Loss loss[4];
    Wave wv[4] = { { 0.0f, 0.3f, 0.47f, 0.19f }, { 0.35f, 0.8f, 0.63f, 0.13f }, { 0.7f, 0.1f, 0.39f, 0.23f }, { 0.0f, 0.3f, 0.47f, 0.19f } };
    Svf lpM, lpS, hpM, hpS;
    float fs = 48000.0f, ft = 12000.0f, a = 0.6f, b = 0.3f, a1 = 0.1f, a2 = 0.7f, base[4] = {}, outHold[2] = {}, lapSec = 0.074f;
    int stretch = 1, pa = 0, pb = 0, idx = 0, half[4] = {};
    float envF = 0.0f, envS = 0.0f, splashLp = 0.0f, eA = 0.05f, eR = 0.01f, sA = 0.001f;
    float inM = 0.0f, inS = 0.0f, delaySec = 0.0f;
    float rtWas = -1.0f, rlWas = 0.0f, rhWas = 0.0f, lowWas = -1.0f, highWas = -1.0f; bool holdWas = false;
    Rng rng{ 0x51a7u };

    static constexpr float kMs[4] = { 66.3f, 74.9f, 82.7f, 66.3f };                  // there and back
    void want(Arena& m) { for (int i = 0; i < 4; ++i) m.add(ln[i], 0.0865 / 4.0 + 0.0011, 16); }
    // seconds one all-pass stage (a + z^-k) / (1 + a z^-k) holds a frequency back, at the tank's rate
    float hold(float c, int k, float hz) const { const float w = 2.0f * kPi * hz * (float)k / ft; return (float)k * (1.0f - c * c) / (1.0f + c * c + 2.0f * c * std::cos(w)) / ft; }
    // the coefficient that holds `hz` back `goal` seconds longer than the lowest notes, whatever the rate is
    float solve(int k, float hz, float goal) const
    {
        float lo = 0.0f, hi = 0.85f;
        for (int i = 0; i < 30; ++i) { const float m = 0.5f * (lo + hi); if (hold(m, k, hz) - hold(m, k, 60.0f) < goal) lo = m; else hi = m; }
        return 0.5f * (lo + hi);
    }
    void prepare(float rate)
    {
        fs = rate; ft = fs * 0.25f; stretch = fs > 60000.0f ? 2 : 1;
        a = solve(stretch, 4000.0f, 47.0e-6f); b = solve(2 * stretch, 2500.0f, 215.0e-6f);
        delaySec = (float)kA * hold(a, stretch, 600.0f) + (float)kB * hold(b, 2 * stretch, 600.0f);
        for (int i = 0; i < 4; ++i)
        {
            base[i] = (kMs[i] * 0.001f - delaySec) * ft;
            half[i] = std::max(2, (int)((kMs[i] * 0.0005f - delaySec) * ft));
        }
        eA = lpCoef(300.0f, fs); eR = lpCoef(18.0f, fs); sA = lpCoef(5.0f, fs);
        rtWas = lowWas = -1.0f;
        clear();
    }
    void clear()
    {
        std::memset(sa, 0, sizeof sa); std::memset(sb, 0, sizeof sb); rs.clear(); z1 = z2 = splat(0.0f);
        for (int i = 0; i < 4; ++i) { mv[i].z = 0.0f; wv[i].reset(); mv[i].snap(base[i]); }
        lpM.clear(); lpS.clear(); hpM.clear(); hpS.clear();
        rng = Rng(0x51a7u);
        outHold[0] = outHold[1] = envF = envS = splashLp = 0.0f; pa = pb = idx = 0;
    }
    void control(const TypeControl& c)
    {
        const float dt = (float)kCtl / fs, dep = c.depthMs * 0.001f * ft;
        const float slow = (float)kCtl * 0.25f;                                     // these taps move at the tank's rate
        for (int i = 0; i < 4; ++i) mv[i].inc = (base[i] + dep * wv[i].run(dt * c.rate) - mv[i].d) / slow;
        if (c.low != lowWas || c.high != highWas)
        {
            lowWas = c.low; highWas = c.high;                                       // the colour and age of the tank
            const float hp = expMap(1.0f - c.low, 62.0f, 330.0f), lp = expMap(c.high, 1700.0f, 5200.0f);
            hpM.set(hp, 0.72f, fs); hpS.set(hp, 0.72f, fs); lpM.set(lp, 0.75f, fs); lpS.set(lp, 0.75f, fs);
        }
        if (c.rt != rtWas || c.rl != rlWas || c.rh != rhWas || c.hold != holdWas || c.snap) gains(c);
        for (int i = 0; i < 4; ++i)
        {
            Loss& q = loss[i];
            q.ctl(c.snap, c.glide);
            if (c.snap) { gl[i] = q.ul; gm[i] = q.um; gh[i] = q.uh; }
            dl[i] = q.dl * 4.0f; dm[i] = q.dm * 4.0f; dh[i] = q.dh * 4.0f;               // the tank ticks eight times a control step
            q.ul += q.dl * (float)kCtl; q.um += q.dm * (float)kCtl; q.uh += q.dh * (float)kCtl;
        }
    }
    void gains(const TypeControl& c)
    {
        rtWas = c.rt; rlWas = c.rl; rhWas = c.rh; holdWas = c.hold;
        a1 = lpCoef(splitLo(c.low), ft); a2 = lpCoef(0.8f * splitHi(c.high), ft);
        for (int i = 0; i < 4; ++i)
        {
            Loss& q = loss[i];
            if (c.hold) q.all(1.0f);
            else q.set(-3.0f * kMs[i] * 0.001f / (i == 3 ? std::min(c.rt, 0.35f) : c.rt), c.rl, c.rh, a1, a2, ft);
            if (c.hold && i == 3) q.all(0.0f);
        }
    }
    void tank(float m, float s)
    {
        v4f r;
        for (int i = 0; i < 4; ++i) r[i] = mv[i].read(ln[i]);
        z1 += splat(a1) * (r - z1); z2 += splat(a2) * (r - z2);
        gl += dl; gm += dm; gh += dh;
        r = gl * z1 + gm * (z2 - z1) + gh * (r - z2);
        // the mount: neighbours swap a little of what arrives (rotations: no energy made or lost)
        const float cs = 0.9689f, sn = 0.2474f;
        float x = r[0], y = r[1], w = r[2];
        float t = cs * x - sn * y; y = sn * x + cs * y; x = t;
        t = cs * y - sn * w; w = sn * y + cs * w; y = t;
        t = cs * w - sn * x; x = sn * w + cs * x; w = t;
        v4f u{ x + m, y - m, w + m, r[3] + s };
        v4f *A = sa[pa], *B = sb[pb];
        pa = (pa + 1) & (stretch - 1); pb = (pb + 1) & (2 * stretch - 1);
        const v4f av = splat(a), bv = splat(b);
        for (int k = 0; k < kA; ++k) { const v4f o = av * (u - A[k + 1]) + A[k]; A[k] = u; u = o; }
        A[kA] = u;
        for (int k = 0; k < kB; ++k) { const v4f o = bv * (u - B[k + 1]) + B[k]; B[k] = u; u = o; }
        B[kB] = u;
        for (int i = 0; i < 4; ++i) ln[i].put(clampf(u[i], -8.0f, 8.0f));
        outHold[0] = 0.72f * (ln[0].at(half[0]) - ln[1].at(half[1]) + ln[2].at(half[2]));
        outHold[1] = 0.72f * ln[3].at(half[3]);
    }
    void run(float l, float r, float feed, float shim, float& tl, float& tr)
    {
        float mid = 0.5f * (l + r), side = 0.5f * (l - r);
        // hit hard, the springs clatter: a burst of rough noise that grows with the size of the jump
        const float q = std::fabs(mid);
        envF += (q > envF ? eA : eR) * (q - envF); envS += sA * (q - envS);
        const float jump = envF - 2.2f * envS - 0.10f;
        if (jump > 0.0f) { splashLp += 0.45f * (rng.bi() - splashLp); mid += 1.5f * jump * splashLp; }
        const v4f y = rs.run(v4f{ mid * feed + shim, side * feed, idx == 0 ? 4.0f * outHold[0] : 0.0f, idx == 0 ? 4.0f * outHold[1] : 0.0f });
        idx = (idx + 1) & 3;
        if (idx == 0) tank(y[0], y[1]);
        const float m = lpM.lp(hpM.hp(y[2])), s = lpS.lp(hpS.hp(y[3]));
        tl = m + s; tr = m - s;
    }
};

}  // namespace sky
