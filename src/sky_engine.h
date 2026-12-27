// sky_engine.h - Skyz: everything round the three reverbs of sky_types.h.
//
//   in --+------------------------------------------------------------------------------- dry ----------------+--> out
//        |                                                                                                     |
//        +- Low Keep (high-pass; the lows go to the dry side) - pre-delay or Swell taps - tone - Mod Deep -+   |
//                                                                                                          v   |
//                                     +---------------------------> [ Plate | Room | Spring ] --- tail --+     |
//                                     |                                   |                               |    |
//                                     |                                early pair                 two all-pass |
//                                     +-- 2 all-passes - band limit - pitch shifter - band limit --+    pairs  |
//                                              (Shimmer: inside the loop, so it climbs every lap) -+      |    |
//                                                                                       tremolo (Spring shimmer)
//                                                                                       Duck - Width - Mix ----+
//
// Time runs in steps of 32 samples on the engine's own counter: blocks of any size give the same samples.
// Switching VERB stops feeding the old type; what is left in it dies within 1.2 s while the new one builds up.
// Realtime: one block of memory, taken in the constructor. Nothing is allocated, locked or logged in process().
//
// SPDX-License-Identifier: MIT
#pragma once

#include "sky_types.h"

namespace sky {

enum Verb { kPlate, kRoom, kSpring };
enum Voice { kAuto, kOctUp, kTwelfth, kFifth, kOctDown };

struct Settings
{
    float level = 1.0f;                          // gain
    float rt = 3.0f;                             // seconds
    float preMs = 10.0f;
    float low = 0.7f, high = 0.65f, shimmer = 0.0f, mix = 0.45f;       // knobs, 0..1
    int verb = kPlate, mod = 1, voice = kAuto;
    bool engage = true, hold = false, trails = true;
    float swell = 0.0f, duck = 0.0f, keepHz = 0.0f, width = 1.0f;
    // BENT: nothing below matters while bend is false
    bool bend = false;
    float gravity = 0.0f, weather = 0.0f, leak = 0.0f, ice = 0.0f, rust = 0.0f, swarm = 0.0f;
    int clock = 0;
};

// Knob laws (shared with the plugin's read-outs)
inline float decaySec(float v) { return v <= 0.88f ? 0.4f * std::pow(50.0f, v / 0.88f) : 20.0f * std::pow(3.0f, (v - 0.88f) / 0.12f); }
inline float preDelayMs(float v) { return v <= 0.5f ? 120.0f * std::pow(v * 2.0f, 1.3f) : 120.0f * std::pow(500.0f / 120.0f, (v - 0.5f) * 2.0f); }
// Mix as an angle: 0 = dry, 45 degrees (50 / 50) at 0.8 (3 o'clock), 90 = wet only
inline float mixAngle(float v) { return v <= 0.8f ? 0.25f * kPi * std::pow(v / 0.8f, 1.35f) : 0.25f * kPi * (1.0f + (v - 0.8f) * 5.0f); }
inline float swellSec(float v) { return 0.08f * std::pow(15.0f, v); }
inline float voiceRatio(int voice, int verb)
{
    if (voice == kAuto) voice = verb == kPlate ? kOctUp : (verb == kRoom ? kTwelfth : kOctDown);
    return voice == kOctUp ? 2.0f : (voice == kTwelfth ? 3.0f : (voice == kFifth ? 1.4983071f : 0.5f));     // 3.0 = 19.02 semitones
}
inline float tremHz(float shimmer) { return shimmer <= 0.5f ? 1.0f : std::pow(8.0f, (shimmer - 0.5f) * 2.0f); }

class Engine
{
public:
    Engine()
    {
        plate_.want(mem_); room_.want(mem_); spring_.want(mem_);
        mem_.add(pre_[0], 2.3); mem_.add(pre_[1], 2.3);
        mem_.add(ring_, 0.335); mem_.add(ice_, 0.62);
        for (auto& l : deep_) mem_.add(l, 0.012);
        for (auto& c : swAp_) for (auto& a : c) mem_.add(a.l, 0.034);
        for (auto& c : out_) for (auto& a : c) mem_.add(a.l, 0.0125);
        for (auto& a : shAp_) mem_.add(a.l, 0.045);
        for (auto& a : fallAp_) mem_.add(a.l, 0.045);
        mem_.build();
    }

    void prepare(double sampleRate)
    {
        fs_ = (float)std::min(kMaxFs, std::max(8000.0, sampleRate));
        reset();
    }

    void reset()
    {
        mem_.clear();
        plate_.prepare(fs_); room_.prepare(fs_); spring_.prepare(fs_);
        static const float o[2][2] = { { 3.11f, 8.77f }, { 4.43f, 7.02f } };
        for (int c = 0; c < 2; ++c) for (int i = 0; i < 2; ++i) out_[c][i].set(o[c][i], fs_, 0.6f);
        static const float w[2][2] = { { 19.3f, 31.7f }, { 21.1f, 28.9f } };
        for (int c = 0; c < 2; ++c) for (int i = 0; i < 2; ++i) swAp_[c][i].set(w[c][i], fs_, 0.62f);
        shAp_[0].set(29.3f, fs_, 0.6f); shAp_[1].set(43.7f, fs_, 0.6f);
        fallAp_[0].set(26.9f, fs_, 0.6f); fallAp_[1].set(41.1f, fs_, 0.6f);
        shift_.prepare(fs_); fall_.prepare(fs_);
        keep_[0].clear(); keep_[1].clear(); shIn_.clear(); shHp_.clear(); fallIn_.clear(); fallHp_.clear(); leakHp_.clear(); leakLp_.clear();
        for (auto& r : rattle_) r.clear();
        for (auto& f : nightLp_) f.clear();
        shLp_ = block_[0] = block_[1] = dcOut_[0] = dcOut_[1] = 0.0f; toneL_[0] = toneL_[1] = toneH_[0] = toneH_[1] = 0.0f;
        deepTap_[0].z = deepTap_[1].z = 0.0f; deepTap_[0].snap(deepMid()); deepTap_[1].snap(deepMid());
        for (int i = 0; i < 3; ++i) { quiet_[i] = 1 << 20; pow_[i] = 0.0f; }
        tick_ = 0; first_ = true; env_ = 0.0f; tail_ = 0.0f; inPow_ = 0.0f; idle_ = 0; gov_ = 1.0f; asleep_ = false;
        preFade_ = 1.0f; preFading_ = false; tremPh_ = 0.0f; ratio_ = 0.0f;
        bendRng_ = Rng(0x77b1a3u);
        gust_ = gustT_ = 0.0f; iceOn_ = false; iceLen_ = 1000; icePos_ = 0; iceG_ = 0.0f; rustEnv_ = 0.0f; shCount_ = 0; shM_ = shM2_ = 0.0f;
        deepWv_[0].reset(); deepWv_[1].reset(); tremD_ = 0.0f; nightNow_ = 0; keepNow_ = keepWas_ = 0.0f;
        for (float& d : swD_) d = 0.0f;
        for (float& p : swPh_) p = 0.0f;
        swPh_[1] = 0.33f; swPh_[2] = 0.71f;
        rtNow_ = -1.0f;
        for (auto& r : rtOf_) r = 1.2f;
    }

    void process(const Settings& s, const float* inL, const float* inR, float* outL, float* outR, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            if (tick_ == 0) control(s);
            tick_ = (tick_ + 1) & (kCtl - 1);
            float l = inL[i], r = inR[i];
            if (dry_.still() && dry_.next == 1.0f && wetGate_.still() && (asleep_ || wetGate_.next == 0.0f) && !(bodyOn_))
            {   // bypassed, or nothing left to hear: the input, bit for bit
                if (!asleep_) { float a, b; wet(clean(l), clean(r), a, b); }
                else meter(clean(l), clean(r));
                outL[i] = l; outR[i] = r;
                continue;
            }
            l = clean(l); r = clean(r);
            float wl = 0.0f, wr = 0.0f, kl = 0.0f, kr = 0.0f;
            if (!asleep_) { wet(l, r, wl, wr); kl = keptL_; kr = keptR_; }
            else { meter(l, r); if (keepOn_) { kl = l - keep_[0].hp(l); kr = r - keep_[1].hp(r); } }
            const float d = dry_.run(), w = wetGate_.run(), b = body_.run();
            const float bl = d * l + b * kl, br = d * r + b * kr;
            outL[i] = over(bl, w * (wl - dcOut_[0]));
            outR[i] = over(br, w * (wr - dcOut_[1]));
            if (asleep_) dcOut_[0] = dcOut_[1] = 0.0f;                          // nothing below 7 Hz comes out, not even from the soft top
            else { dcOut_[0] += dcA_ * (outL[i] - bl); dcOut_[1] += dcA_ * (outR[i] - br); }
        }
    }

    // for the tests
    size_t memoryBytes() const { return mem_.bytes(); }
    float roomSize() const { return room_.size; }
    bool asleep() const { return asleep_; }
    float lapSeconds() const { return lap_; }

private:
    static float clean(float x) { return x > -16.0f && x < 16.0f ? x : (x >= 16.0f ? 16.0f : (x <= -16.0f ? -16.0f : 0.0f)); }
    // The reverb on top of the dry sound. The sum bends over from 0.60 and the reverb never lifts it past 0.93; the dry sound
    // itself is never touched, however loud it is.
    static float over(float dry, float wet)
    {
        const float a = std::fabs(dry), knee = std::max(0.60f, a), sum = dry + wet;
        if (knee > 0.929f) return clampf(sum, -knee, knee);
        return softTop(sum, knee, 0.93f);
    }
    float deepMid() const { return 0.0055f * fs_; }
    void meter(float l, float r)
    {
        const float q = std::max(std::fabs(l), std::fabs(r));
        env_ += (q > env_ ? envA_ : envR_) * (q - env_);
        inPow_ += l * l + r * r;
    }

    // ---- once per 32 samples --------------------------------------------------------------------------------------
    void control(const Settings& s)
    {
        const float dt = (float)kCtl / fs_;
        const bool snap = first_;
        const float fast = snap ? 1.0f : 1.0f - std::exp(-dt / 0.010f), slow = snap ? 1.0f : 1.0f - std::exp(-dt / 0.050f);
        envA_ = lpCoef(60.0f, fs_); envR_ = lpCoef(0.9f, fs_);
        auto ramp = [&](Ramp& r, float target, float a) { if (snap) r.snap(target); else r.ctl(target, a); };
        const bool bent = s.bend;
        const float weather = bent ? s.weather : 0.0f;

        // gusts (BENT Weather): a slow random wind with sudden pushes
        if (bent && weather > 0.0f)
        {
            if (bendRng_.uni() < dt * 1.1f) gustT_ = bendRng_.uni() < 0.45f ? 0.0f : bendRng_.uni();
            gust_ += (1.0f - std::exp(-dt / 0.18f)) * (gustT_ - gust_);
        }
        else gust_ = 0.0f;

        // --- type, decay ---
        const float rtKnob = s.rt * (bent ? (s.clock == 1 ? 1.35f : (s.clock == 2 ? 1.8f : 1.0f)) : 1.0f);
        rtNow_ = snap || rtNow_ <= 0.0f ? rtKnob : (std::fabs(rtKnob / rtNow_ - 1.0f) < 1.0e-4f ? rtKnob : rtNow_ * std::pow(rtKnob / rtNow_, slow));
        auto glide = [&](float& v, float to) { v = snap || std::fabs(to - v) < 1.0e-4f ? to : v + slow * (to - v); };
        glide(lowNow_, s.low); glide(highNow_, s.high);
        const int cur = std::min(2, std::max(0, s.verb));
        if (cur != verb_ && !snap) { rtOf_[cur] = rtNow_; if (cur == kRoom && quiet_[kRoom] > kSleepTicks) room_.size = 0.0f; }
        verb_ = cur;
        const bool feedOpen = !s.hold;
        lap_ = cur == kPlate ? 0.276f : (cur == kRoom ? 0.157f * Room::sizeOf(rtNow_) : 0.0746f);
        static const float lightMs[3] = { 0.32f, 0.36f, 0.30f }, deepMs[3] = { 1.05f, 1.15f, 0.90f };
        for (int t = 0; t < 3; ++t)
        {
            const bool on = t == cur;
            const float goal = on && (s.engage || s.trails) ? rtNow_ : (on ? 0.25f : std::min(rtNow_, 1.2f));
            rtOf_[t] = snap || on ? goal : rtOf_[t] + slow * (goal - rtOf_[t]);
            ramp(feed_[t], on && feedOpen ? drive(t, rtNow_) : 0.0f, fast);
            ramp(send_[t], on ? 1.0f : 0.0f, fast);
            if (on) quiet_[t] = 0;
            else if (quiet_[t] <= kSleepTicks) quiet_[t] = pow_[t] > 1.0e-11f ? 0 : quiet_[t] + 1;
            pow_[t] = 0.0f;
            if (!runs(t)) { fresh_[t] = true; continue; }
            TypeControl c;
            c.snap = snap || fresh_[t]; fresh_[t] = false; c.glide = 1.0f - std::exp(-dt / 0.012f);
            c.rt = rtOf_[t]; c.hold = s.hold && on && (s.engage || s.trails);
            c.low = lowNow_; c.high = highNow_;
            c.rl = lowNow_ >= 0.9995f ? 1.0f : 0.12f * std::pow(1.0f / 0.12f, lowNow_);
            c.rh = highNow_ >= 0.9995f ? 1.0f : 0.08f * std::pow(1.0f / 0.08f, highNow_);
            c.depthMs = s.mod == 0 ? 0.0f : (s.mod == 1 ? lightMs[t] : deepMs[t]);
            c.depthMs *= clampf(0.4f + 0.6f * c.rt, 0.0f, 1.0f);              // a tail of half a second has no time to sway: less, so its length stays true
            c.rate = s.mod == 2 ? 1.35f : 1.0f;
            if (weather > 0.0f) { c.depthMs += weather * (0.15f + 1.6f * gust_); c.rate *= 1.0f + 1.5f * weather * gust_; }
            if (t == kPlate) plate_.control(c);
            else if (t == kRoom) room_.control(c, on);
            else spring_.control(c);
        }
        // --- what goes in ---
        keepOn_ = s.keepHz > 1.0f;
        if (keepOn_ || keepNow_ > 21.0f)
        {
            const float goal = keepOn_ ? s.keepHz : 20.0f;
            keepNow_ = snap || keepNow_ < 1.0f ? goal : keepNow_ * std::pow(goal / keepNow_, slow);
            if (keepNow_ != keepWas_) { keepWas_ = keepNow_; for (auto& f : keep_) f.set(keepNow_, 0.7071f, fs_); }
            keepOn_ = true;
        }
        else keepNow_ = 0.0f;
        const float gl = dbGain(-9.0f * (1.0f - s.low)), gh = dbGain(-12.0f * (1.0f - s.high));
        ramp(toneLo_, cur == kSpring ? 1.0f : gl, slow); ramp(toneHi_, cur == kSpring ? 1.0f : gh, slow);
        blockA_ = lpCoef(14.0f, fs_); dcA_ = lpCoef(7.0f, fs_); toneLA_ = lpCoef(230.0f, fs_); toneHA_ = lpCoef(3600.0f, fs_);

        // pre-delay and Swell: two sets of read places, crossfaded when they move
        const float pre = clampf(s.preMs, 0.0f, 1000.0f) * 0.001f * fs_;
        if (snap) { placeTaps(0, pre, s.swell); placeTaps(1, pre, s.swell); preAt_ = pre; swAt_ = s.swell; preFading_ = false; }
        if (preFading_)
        {
            preFade_ += dt / 0.05f;
            if (preFade_ >= 1.0f) { preFading_ = false; preD_[0] = preD_[1]; std::memcpy(swT_[0], swT_[1], sizeof swT_[0]); }
        }
        if (!preFading_ && (std::fabs(pre - preAt_) > 0.5f || std::fabs(s.swell - swAt_) > 1.0e-4f))
        {
            placeTaps(1, pre, s.swell); preAt_ = pre; swAt_ = s.swell; preFading_ = true; preFade_ = 0.0f;
        }
        preS_ = preFade_; preInc_ = preFading_ ? 1.0f / (0.05f * fs_) : 0.0f;
        const float sw = smooth01(s.swell / 0.12f);
        if (sw > 0.0f && swMix_.next == 0.0f && !snap) for (auto& c : swAp_) for (auto& a : c) std::memset(a.l.b, 0, sizeof(float) * (size_t)(a.l.mask + 1));
        ramp(swMix_, sw, slow);

        // Mod Deep also moves what goes into the tank, left and right on their own
        const float deepAmt = s.mod == 2 ? 1.0f : 0.0f;
        ramp(deepMix_, deepAmt, slow);
        for (int c = 0; c < 2; ++c) deepTap_[c].ctl(deepMid() + 0.0017f * fs_ * deepWv_[c].run(dt));

        // --- shimmer ---
        const float wantRatio = voiceRatio(s.voice, cur);
        const float lapLoss = clampf(1.0f - std::pow(10.0f, -6.0f * lap_ / rtNow_), 1.0e-4f, 1.0f);
        static const float shTrim[3] = { 0.62f, 1.25f, 0.90f };
        const float amt = s.shimmer <= 0.0f || !feedOpen || wantRatio != ratio_ ? 0.0f : std::pow(s.shimmer, 1.25f) * 1.25f;
        const float shGoal = amt * shTrim[cur] * std::sqrt(lapLoss);
        ramp(shG_, shGoal, fast);
        if (snap || (wantRatio != ratio_ && shG_.next < 1.0e-5f))
        {
            ratio_ = wantRatio;
            if (snap) shG_.snap(0.0f);
            const float top = ratio_ > 1.0f ? std::min(3800.0f, 8200.0f / ratio_) : 3000.0f;       // soft-edged: nothing above 8 kHz
            shIn_.set(top, 0.6f, fs_); shLpA_ = lpCoef(ratio_ > 1.0f ? 6500.0f : 4000.0f, fs_);
            shHp_.set(ratio_ > 1.0f ? 170.0f : 62.0f, 0.7071f, fs_);
        }
        shOn_ = shG_.next > 0.0f || !shG_.still();

        // tremolo of the octave-down shimmer: a round pulse
        glide(tremD_, cur == kSpring && s.shimmer > 0.0f ? 0.80f * smooth01(s.shimmer / 0.3f) : 0.0f);
        tremPh_ += tremHz(s.shimmer) * dt; tremPh_ -= std::floor(tremPh_);
        ramp(trem_, 1.0f - tremD_ * (0.5f - 0.5f * std::cos(2.0f * kPi * tremPh_)), snap ? 1.0f : 0.7f);

        // --- the way out ---
        const float th = mixAngle(clampf(s.mix, 0.0f, 1.0f));
        const float gd = s.mix <= 0.0f ? 1.0f : (s.mix >= 1.0f ? 0.0f : std::cos(th)), gw = s.mix <= 0.0f ? 0.0f : std::sin(th);
        const float level = s.engage ? s.level : 1.0f;
        float duckG = 1.0f;
        if (s.duck > 0.0f) duckG = dbGain(-26.0f * s.duck * smooth01((20.0f * std::log10(env_ + 1.0e-6f) + 46.0f) / 30.0f));
        ramp(duck_, duckG, snap ? 1.0f : 0.35f);
        ramp(open_, s.engage ? 1.0f : 0.0f, fast);
        ramp(dry_, s.engage ? level * gd : 1.0f, fast);
        ramp(wetGate_, s.engage ? level * gw : (s.trails ? s.level * gw : 0.0f), fast);
        ramp(body_, s.engage && s.keepHz > 1.0f ? level * (1.0f - gd) : 0.0f, fast);
        bodyOn_ = body_.next != 0.0f || !body_.still();
        ramp(side_, s.width, slow);

        // --- keep it bounded: too much in the tank turns the feeding down, never the tail ---
        const float rms = std::sqrt(tail_ / (float)kCtl);
        const float g = rms > 0.45f ? 0.45f / rms : 1.0f;
        gov_ += (g < gov_ ? 0.3f : 0.01f) * (g - gov_);
        tail_ = 0.0f;

        bentControl(s, dt, snap, lapLoss);

        // --- sleep when there is nothing left ---
        const bool silent = inPow_ < 1.0e-12f && rms < 3.0e-6f;
        inPow_ = 0.0f;
        idle_ = silent && !s.hold ? std::min(idle_ + 1, 1 << 20) : 0;
        const bool nap = (float)idle_ * dt > 2.35f;
        if (asleep_ && !nap) { env_ = std::max(env_, 0.0f); }
        asleep_ = nap;
        first_ = false;
    }

    void bentControl(const Settings& s, float dt, bool snap, float lapLoss)
    {
        auto ramp = [&](Ramp& r, float target) { if (snap) r.snap(target); else r.ctl(target, 0.08f); };
        const bool on = s.bend;
        const bool open = !s.hold;
        ramp(fallG_, on && open ? s.gravity * 1.15f * std::sqrt(lapLoss) : 0.0f);
        fallRatio_ = std::pow(2.0f, -(0.4f + 4.6f * s.gravity * s.gravity) / 12.0f);
        ramp(leakG_, on && open ? s.leak * 0.115f * std::sqrt(lapLoss) : 0.0f);
        leakDrive_ = 3.0f + 26.0f * s.leak;
        ramp(iceMix_, on ? s.ice : 0.0f);
        ramp(rustG_, on ? s.rust : 0.0f);
        ramp(swarmG_, on ? s.swarm : 0.0f);
        ramp(gustG_, on && s.weather > 0.0f ? dbGain(s.weather * (7.0f * gust_ - 3.5f)) : 1.0f);
        const int night = on ? s.clock : 0;                              // fade out, change the rate, fade in
        ramp(nightG_, night == nightNow_ && night > 0 ? 1.0f : 0.0f);
        if (snap || nightG_.next < 1.0e-5f) nightNow_ = night;
        if (snap) nightG_.snap(night > 0 ? 1.0f : 0.0f);
        shN_ = nightNow_ > 0 ? std::max(1, (int)(fs_ / (nightNow_ == 1 ? 11000.0f : 5200.0f) + 0.5f)) : 1;
        bentOn_ = on || nightNow_ > 0 || !fallG_.still() || !leakG_.still() || !iceMix_.still() || !rustG_.still() || !swarmG_.still() || !gustG_.still() ||
                  fallG_.next != 0.0f || leakG_.next != 0.0f || iceMix_.next != 0.0f || rustG_.next != 0.0f || swarmG_.next != 0.0f || gustG_.next != 1.0f;
        if (!bentOn_) { iceOn_ = false; return; }
        fallIn_.set(4200.0f, 0.7071f, fs_); fallHp_.set(75.0f, 0.7071f, fs_);
        leakHp_.set(190.0f, 0.7071f, fs_); leakLp_.set(2400.0f, 0.7071f, fs_);
        static const float hz[4] = { 1130.0f, 1970.0f, 3190.0f, 4730.0f };
        for (int i = 0; i < 4; ++i) rattle_[i].set(hz[i], 22.0f, fs_);
        const float nl = nightNow_ == 2 ? 2300.0f : 5200.0f;
        for (auto& f : nightLp_) f.set(nl, 0.7071f, fs_);
        // Ice: now and then a grain sticks and repeats a few times
        if (!iceOn_ && s.ice > 0.0f && bendRng_.uni() < dt * (0.7f + 3.3f * s.ice))
        {
            iceOn_ = true; icePos_ = 0;
            iceLen_ = (int)((0.055f + 0.19f * bendRng_.uni()) * fs_);
            iceTurns_ = 2 + (int)(bendRng_.uni() * (2.0f + 6.0f * s.ice));
            iceFrom_ = ice_.w;
        }
        static const float r[3] = { 1.37f, 2.11f, 3.03f };
        for (int i = 0; i < 3; ++i)
        {
            swPh_[i] += r[i] * dt; swPh_[i] -= std::floor(swPh_[i]);
            const float d = (11.0f + 7.3f * (float)i + 3.4f * std::sin(2.0f * kPi * swPh_[i])) * 0.001f * fs_;
            if (snap || swD_[i] <= 0.0f) swD_[i] = d;
            swInc_[i] = (d - swD_[i]) * (1.0f / (float)kCtl);
        }
    }

    static constexpr int kSwell = 12;
    void placeTaps(int set, float pre, float swell)
    {
        preD_[set] = (int)(pre + 0.5f) + 1;
        const float t = swellSec(swell) * fs_;
        static const float jit[2][kSwell] = { { 0.21f, -0.17f, 0.33f, -0.29f, 0.11f, 0.37f, -0.23f, 0.07f, -0.35f, 0.27f, -0.05f, 0.31f },
                                              { -0.25f, 0.29f, -0.07f, 0.19f, -0.33f, 0.05f, 0.35f, -0.19f, 0.23f, -0.11f, 0.17f, -0.03f } };
        for (int c = 0; c < 2; ++c) for (int k = 0; k < kSwell; ++k)
            swT_[set][c][k] = std::min(pre_[c].mask - 2, (int)(pre + t * ((float)k + 0.5f + jit[c][k]) / (float)kSwell) + 1);
        if (swG_[kSwell - 1] == 0.0f)
        {
            float e = 0.0f;
            for (int k = 0; k < kSwell; ++k) { swG_[k] = std::pow(((float)k + 0.5f) / (float)kSwell, 1.5f); e += swG_[k] * swG_[k]; }
            for (float& g : swG_) g /= std::sqrt(e);
            for (int k = 0; k < kSwell; ++k) if (k % 3 == 1) swG_[k] = -swG_[k];
        }
    }

    // How hard a tank is driven: what piles up in it grows with decay time over lap time, so it is fed that much less and
    // the reverb stays about as loud as the sound itself at every Decay (measured in tests/dsp_test.cpp "level").
    float drive(int t, float rt) const
    {
        static const float g[3] = { 1.95f, 1.80f, 2.05f };
        return g[t] * std::pow(lap_ / std::max(rt, 0.7f), t == kSpring ? 0.36f : 0.44f);
    }
    static constexpr int kSleepTicks = 300;
    bool runs(int t) const { return quiet_[t] <= kSleepTicks; }

    // ---- one sample of reverb -------------------------------------------------------------------------------------------
    void wet(float l, float r, float& wl, float& wr)
    {
        meter(l, r);
        float x[2] = { l, r };
        keptL_ = keptR_ = 0.0f;
        if (keepOn_) { x[0] = keep_[0].hp(l); x[1] = keep_[1].hp(r); keptL_ = l - x[0]; keptR_ = r - x[1]; }
        const float sw = swMix_.run(), dm = deepMix_.run(), tl = toneLo_.run(), th = toneHi_.run();
        const float open = open_.run();
        preS_ += preInc_;
        const float pf = preFading_ ? smooth01(preS_) : 0.0f;
        for (int c = 0; c < 2; ++c)
        {
            pre_[c].put(x[c] * open);
            float y = 0.0f;
            if (sw < 1.0f) y = (1.0f - sw) * (preFading_ ? (1.0f - pf) * pre_[c].at(preD_[0]) + pf * pre_[c].at(preD_[1]) : pre_[c].at(preD_[0]));
            if (sw > 0.0f)
            {
                float t = 0.0f;
                if (preFading_) for (int k = 0; k < kSwell; ++k) t += swG_[k] * ((1.0f - pf) * pre_[c].at(swT_[0][c][k]) + pf * pre_[c].at(swT_[1][c][k]));
                else for (int k = 0; k < kSwell; ++k) t += swG_[k] * pre_[c].at(swT_[0][c][k]);
                y += sw * swAp_[c][1].run(swAp_[c][0].run(t));
            }
            toneL_[c] += toneLA_ * (y - toneL_[c]); toneH_[c] += toneHA_ * (y - toneH_[c]);
            y = tl * toneL_[c] + (toneH_[c] - toneL_[c]) + th * (y - toneH_[c]);
            deep_[c].put(y);
            if (dm > 0.0f) y = lerpf(y, deepTap_[c].read(deep_[c]), dm);
            else deepTap_[c].d += deepTap_[c].inc;
            block_[c] += blockA_ * (y - block_[c]);            // nothing below 14 Hz goes in: a tank would keep it for a minute
            x[c] = (y - block_[c]) * gov_;
        }

        // what the tank gave a moment ago, shifted, goes back in
        float back = 0.0f;
        const float sg = shG_.run();
        if (shOn_)
        {
            const float y = shift_.run(ring_, ratio_);
            shLp_ += shLpA_ * (y - shLp_);
            back = shAp_[1].run(shAp_[0].run(shHp_.hp(shLp_))) * sg * gov_;
        }
        if (bentOn_) back += bentBack();

        float e[2] = { 0.0f, 0.0f }, t[2] = { 0.0f, 0.0f };
        for (int k = 0; k < 3; ++k)
        {
            const float f = feed_[k].run(), snd = send_[k].run();
            if (!runs(k)) continue;
            const float b = back * snd;
            float el = 0.0f, er = 0.0f, a = 0.0f, q = 0.0f;
            if (k == kPlate) { plate_.run(x[0] * snd, x[1] * snd, f, b, el, er, a); q = a; el *= 0.33f; er *= 0.33f; }
            else if (k == kRoom) { room_.run(x[0] * snd, x[1] * snd, f, b, el, er, a); q = a; }
            else { spring_.run(x[0] * snd, x[1] * snd, f, b, a, q); }
            pow_[k] += a * a + q * q + el * el + er * er;
            e[0] += el; e[1] += er; t[0] += a; t[1] += q;
        }
        const float m = 0.5f * (t[0] + t[1]);
        tail_ += m * m;
        ring_.put(shIn_.lp(m));
        if (runs(kSpring)) { const float tr = trem_.run(); t[0] *= tr; t[1] *= tr; }      // the pulse is outside the loop
        if (bentOn_) bentFront(m, e, t);
        const float L = out_[0][1].run(out_[0][0].run(t[0] + e[0])), R = out_[1][1].run(out_[1][0].run(t[1] + e[1]));
        const float dg = duck_.run(), sd = side_.run(), mid = 0.5f * (L + R), side = 0.5f * (L - R) * sd;
        wl = (mid + side) * dg; wr = (mid - side) * dg;
    }

    float bentBack()
    {
        float b = 0.0f;
        const float f = fallG_.run(), lk = leakG_.run();
        if (f > 0.0f) b += fallAp_[1].run(fallAp_[0].run(fallHp_.hp(fallIn_.lp(fall_.run(ring_, fallRatio_))))) * f;
        if (lk > 0.0f)
        {
            const float y = ring_.at(1) * leakDrive_;
            b += leakLp_.lp(leakHp_.hp(y / (1.0f + std::fabs(y)))) * lk;
        }
        return b * gov_;
    }

    void bentFront(float m, float* e, float* t)
    {
        const float ic = iceMix_.run(), ru = rustG_.run(), sw = swarmG_.run(), gu = gustG_.run();
        float add = 0.0f, keep = 1.0f;
        if (sw > 0.0f)
        {
            for (int i = 0; i < 3; ++i) { swD_[i] += swInc_[i]; add += ring_.lin(swD_[i]) * (i == 1 ? -0.75f : 0.75f); }
            add *= sw; keep = 1.0f - 0.55f * sw;
        }
        if (ru > 0.0f)
        {
            const float a = std::fabs(m);
            rustEnv_ += (a > rustEnv_ ? 0.004f : 0.0003f) * (a - rustEnv_);
            const float over = a - 1.25f * rustEnv_;
            const float hit = over > 0.0f && rustEnv_ > 1.0e-5f ? over * (0.6f + 0.8f * bendRng_.uni()) * (m < 0.0f ? -1.0f : 1.0f) : 0.0f;
            float y = 0.0f;
            for (auto& f : rattle_) { f.lp(hit); y += f.bp; }
            add += y * ru * 2.6f;
        }
        ice_.put(m);
        if (iceOn_)
        {
            const float fd = 0.006f * fs_, p = (float)icePos_, w = std::min(1.0f, std::min(p, (float)(iceLen_ - icePos_)) / fd);
            const float y = ice_.b[(iceFrom_ - iceLen_ + icePos_) & ice_.mask] * w;
            iceG_ += 0.004f * (1.0f - iceG_);
            add += y * ic * iceG_ * 1.1f;
            keep *= 1.0f - 0.85f * ic * iceG_;
            if (++icePos_ >= iceLen_) { icePos_ = 0; if (--iceTurns_ <= 0) iceOn_ = false; }
        }
        else iceG_ += 0.004f * (0.0f - iceG_);
        for (int c = 0; c < 2; ++c) { t[c] = (t[c] * keep + add) * gu; e[c] *= keep; }
        if (shN_ > 1)
        {
            if (shCount_ == 0) { shM_ = t[0]; shM2_ = t[1]; }
            const float q = nightG_.run();
            t[0] = lerpf(t[0], nightLp_[0].lp(shM_), q); t[1] = lerpf(t[1], nightLp_[1].lp(shM2_), q);
            e[0] = lerpf(e[0], nightLp_[2].lp(e[0]), q); e[1] = lerpf(e[1], nightLp_[3].lp(e[1]), q);
            if (++shCount_ >= shN_) shCount_ = 0;
        }
    }

    float fs_ = 48000.0f;
    Arena mem_;
    Plate plate_; Room room_; Spring spring_;
    Line pre_[2], ring_, ice_, deep_[2];
    Ap swAp_[2][2], out_[2][2], shAp_[2], fallAp_[2];
    ApTap deepTap_[2];
    Wave deepWv_[2] = { { 0.0f, 0.4f, 0.57f, 0.23f }, { 0.45f, 0.1f, 0.71f, 0.19f } };
    Shifter shift_, fall_;
    Svf keep_[2], shIn_, shHp_, fallIn_, fallHp_, leakHp_, leakLp_, rattle_[4], nightLp_[4];
    Ramp feed_[3], send_[3], swMix_, deepMix_, toneLo_, toneHi_, shG_, trem_, duck_, open_, dry_, wetGate_, body_, side_;
    Ramp fallG_, leakG_, iceMix_, rustG_, swarmG_, gustG_, nightG_;
    Rng bendRng_;
    int tick_ = 0, verb_ = 0, quiet_[3] = {}, preD_[2] = {}, swT_[2][2][kSwell] = {}, idle_ = 0;
    float swG_[kSwell] = {}, rtNow_ = -1.0f, rtOf_[3] = {}, pow_[3] = {}, lap_ = 0.2f;
    float env_ = 0.0f, envA_ = 0.01f, envR_ = 0.0001f, inPow_ = 0.0f, tail_ = 0.0f, gov_ = 1.0f;
    float lowNow_ = 0.7f, highNow_ = 0.65f, toneL_[2] = {}, toneH_[2] = {}, toneLA_ = 0.03f, toneHA_ = 0.4f, keepNow_ = 0.0f, keepWas_ = 0.0f, keptL_ = 0.0f, keptR_ = 0.0f;
    float preAt_ = 0.0f, swAt_ = 0.0f, preFade_ = 1.0f, preS_ = 0.0f, preInc_ = 0.0f, tremPh_ = 0.0f, ratio_ = 0.0f, shLp_ = 0.0f, shLpA_ = 0.5f;
    float tremD_ = 0.0f, block_[2] = {}, blockA_ = 0.002f, dcOut_[2] = {}, dcA_ = 0.001f;
    int nightNow_ = 0;
    bool fresh_[3] = { true, true, true };
    bool first_ = true, asleep_ = false, keepOn_ = false, preFading_ = false, shOn_ = false, bodyOn_ = false, bentOn_ = false;
    // BENT
    float gust_ = 0.0f, gustT_ = 0.0f, fallRatio_ = 0.9f, leakDrive_ = 3.0f, iceG_ = 0.0f, rustEnv_ = 0.0f, swPh_[3] = {}, swD_[3] = {}, swInc_[3] = {};
    float shM_ = 0.0f, shM2_ = 0.0f;
    bool iceOn_ = false;
    int iceLen_ = 1000, icePos_ = 0, iceTurns_ = 0, iceFrom_ = 0, shN_ = 1, shCount_ = 0;
};

}  // namespace sky
