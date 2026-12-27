// Skyz.cpp - a sky-blue reverb pedal: plate, room and spring, a shimmer that lives inside the tank, a swaying tank, and a
// favourite under the left footswitch. For standalone MPCs and, as Knob FX, the MPC Sample.
//
// SPDX-License-Identifier: MIT
//
// The sound (and the signal-flow picture) is in src/sky_engine.h, the three reverbs in src/sky_types.h, the parameter list and
// the programs in src/skyz_params.h. This file maps parameters and tempo to the engine and keeps the favourite.
//
// The favourite: with FAV lit the saved sound plays although no control has moved. As soon as a control is turned, that one
// takes over. A tap on Save stores the sound that plays now. The favourite is saved with the project; programs never touch it.
//
// Threads: no worker threads and no host calls of our own (the one exception is gc_preset_report.h's short report after a
// preset pick). prepare() / reset() may come from the UI thread, so they only leave a note for the audio thread.

#include "mpc_plugin.h"
#include "gc_preset_report.h"   // the MPC's knobs follow a preset pick
#include "skyz_params.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

using namespace skp;

class Skyz : public mpc::Plugin
{
public:
    Skyz() : mpc::Plugin(makeInfo())
    {
        using namespace mpc;
        auto knob = [&](int p, const char* id, const char* name) { addParam(floatParam(id, name, kRange[p].lo, kRange[p].hi, kRange[p].def, "", 1)); };
        knob(kLevel, "level", "Level");
        // the pedal's face
        knob(kDecay, "decay", "Decay");
        knob(kPreDelay, "predelay", "Pre-Delay");
        knob(kLow, "low", "Low");
        knob(kHigh, "high", "High");
        knob(kShimmer, "shimmer", "Shimmer");
        knob(kMix, "mix", "Mix");
        addParam(choiceParam("verb", "Verb", { "Plate", "Room", "Spring" }, 0));
        addParam(choiceParam("mod", "Mod", { "Off", "Light", "Deep" }, 1));
        addParam(boolParam("fav", "Fav", false));
        addParam(boolParam("engage", "Engage", true));
        // ours
        addParam(choiceParam("voice", "Voice", { "Auto", "Oct Up", "Oct+5th", "Fifth", "Oct Down" }, 0));
        addParam(boolParam("hold", "Hold", false));
        knob(kSwell, "swell", "Swell");
        knob(kDuck, "duck", "Duck");
        addParam(choiceParam("sync", "Sync", std::vector<std::string>(kSyncName, kSyncName + kNumSync), 0));
        knob(kLowKeep, "lowkeep", "Low Keep");
        knob(kWidth, "width", "Width");
        addParam(boolParam("trails", "Trails", true));
        Param save = boolParam("save", "Save Fav", false);
        save.automatable = false;                                  // a tap, not a setting
        addParam(save);
        // BENT: every one is inert while Bend is down
        knob(kBGravity, "b_gravity", "Gravity");
        knob(kBWeather, "b_weather", "Weather");
        knob(kBLeak, "b_leak", "Leak");
        knob(kBIce, "b_ice", "Ice");
        knob(kBRust, "b_rust", "Rust");
        knob(kBSwarm, "b_swarm", "Swarm");
        addParam(choiceParam("b_clock", "Clock", { "DAY", "DUSK", "NIGHT" }, 0));
        addParam(boolParam("b_bend", "Bend", false));
        if (numParams() != kNumParams) mpc::log("Skyz: parameter count mismatch");
        for (int i = 0; i < kNumParams; ++i) if (param(i).def != kRange[i].def) mpc::log("Skyz: default of parameter %d differs", i);
        for (int p = 0; p < kNumPrograms; ++p)
        {
            std::vector<float> v((size_t)kNumParams);
            programValues(p, v.data());
            addProgram(kPrograms[p].name, v);
        }
        for (int i = 0; i < kNumParams; ++i) { eff_[i].store(get(i)); held_[i].store(false); }
        for (int k = 0; k < kNumFav; ++k) fav_[k].store(kFavFactory[k]);
    }

    void prepare(double sampleRate, int /*maxBlockSize*/) override { pendingFs_.store(sampleRate > 1000.0 ? sampleRate : 48000.0, std::memory_order_release); }
    void reset() override { resetPending_.store(true, std::memory_order_release); }

    // Save counts taps. A program pick or a loaded project sets every parameter in turn: that is not a tap.
    void parameterChanged(int index, float value) override
    {
        const int run = index == lastIndex_.load(std::memory_order_relaxed) + 1 ? run_.load(std::memory_order_relaxed) + 1 : 0;
        lastIndex_.store(index, std::memory_order_relaxed); run_.store(run, std::memory_order_relaxed);
        if (index != kSave) return;
        const bool on = value >= 0.5f;
        if (on != saveWas_.exchange(on) && run < 6) taps_.fetch_add(1, std::memory_order_release);
    }

    void process(mpc::ProcessContext& ctx) override
    {
        mpc::ScopedDenormalsOff noDenormals;
        const double newFs = pendingFs_.exchange(0.0, std::memory_order_acq_rel);
        if (newFs > 0.0) { const bool first = fs_ == 0.0; engine_.prepare(newFs); fs_ = newFs; resetPending_.store(false); if (first) start(); }
        else if (fs_ == 0.0) { engine_.prepare(ctx.sampleRate); fs_ = ctx.sampleRate; start(); }
        if (resetPending_.exchange(false, std::memory_order_acq_rel)) engine_.reset();
        int ready = kReady;
        if (stage_.compare_exchange_strong(ready, kReading, std::memory_order_acq_rel))
        {
            for (int k = 0; k < kNumFav; ++k)
            {
                fav_[k].store(staged_.fav[k]);
                const int i = kFavParams[k];
                if (staged_.held[k]) hold(i, staged_.eff[k]); else held_[i].store(false);
            }
            lastFav_ = getBool(kFav);                 // the project brings its own picture of what was recalled
            stage_.store(kIdle, std::memory_order_release);
        }
        favourite();

        float v[kNumParams];
        for (int i = 0; i < kNumParams; ++i) v[i] = eff_[i].load(std::memory_order_relaxed);
        const mpc::Transport& t = ctx.transport;
        const sky::Settings s = settingsOf(v, t.valid && t.tempoValid ? t.bpm : 120.0);
        const float* inL = ctx.inputs[0];
        const float* inR = ctx.numInputs > 1 ? ctx.inputs[1] : ctx.inputs[0];
        float* outL = ctx.outputs[0];
        float* outR = ctx.numOutputs > 1 ? ctx.outputs[1] : ctx.outputs[0];
        engine_.process(s, inL, inR, outL, outR, ctx.numFrames);
    }

    bool formatValue(int index, float v, std::string& out) override
    {
        char buf[32];
        const int iv = (int)std::lround(v);
        const float f = v * 0.01f;
        switch (index)
        {
            case kLevel: std::snprintf(buf, sizeof buf, "%+.1f dB", (double)v); break;
            case kDecay:
            {
                const float sec = sky::decaySec(f);
                std::snprintf(buf, sizeof buf, sec < 9.95f ? "%.2f s" : "%.1f s", (double)sec); break;
            }
            case kPreDelay:
            {
                const int y = getInt(kSync);
                if (y > 0 && y < kNumSync) { out = kSyncName[y]; return true; }
                std::snprintf(buf, sizeof buf, "%.0f ms", (double)sky::preDelayMs(f)); break;
            }
            case kSwell:
                if (iv <= 0) { out = "Off"; return true; }
                std::snprintf(buf, sizeof buf, "%.2f s", (double)sky::swellSec(f)); break;
            case kDuck:
                if (iv <= 0) { out = "Off"; return true; }
                std::snprintf(buf, sizeof buf, "-%.1f dB", (double)(26.0f * f)); break;
            case kLowKeep:
                if (v < 0.5f) { out = "Off"; return true; }
                std::snprintf(buf, sizeof buf, "%.0f Hz", (double)keepHz(v)); break;
            case kLow: case kHigh: case kMix: case kWidth: std::snprintf(buf, sizeof buf, "%d %%", iv); break;
            case kShimmer: case kBGravity: case kBWeather: case kBLeak: case kBIce: case kBRust: case kBSwarm:
                if (iv <= 0) { out = "Off"; return true; }
                std::snprintf(buf, sizeof buf, "%d %%", iv); break;
            default: return false;
        }
        out = buf;
        return true;
    }

    void saveExtraState(std::vector<uint8_t>& out) override
    {
        out.clear();
        auto put = [&](const void* p, size_t n) { const uint8_t* b = (const uint8_t*)p; out.insert(out.end(), b, b + n); };
        const uint32_t magic = kMagic, n = kNumFav;
        put(&magic, 4); put(&n, 4);
        for (int k = 0; k < kNumFav; ++k)
        {
            const float a = fav_[k].load(), b = eff_[kFavParams[k]].load();
            const uint8_t h = held_[kFavParams[k]].load() ? 1 : 0;
            put(&a, 4); put(&b, 4); put(&h, 1);
        }
    }

    void loadExtraState(const uint8_t* data, size_t size) override
    {
        uint32_t magic = 0, n = 0;
        if (data == nullptr || size < 8) return;
        std::memcpy(&magic, data, 4); std::memcpy(&n, data + 4, 4);
        if (magic != kMagic || n == 0 || n > (uint32_t)kNumFav || size < 8 + (size_t)n * 9) return;
        for (;;)                                    // microseconds at most: the audio thread is reading the one before
        {
            int st = stage_.load(std::memory_order_acquire);
            if (st != kReading && stage_.compare_exchange_weak(st, kWriting, std::memory_order_acq_rel)) break;
            std::this_thread::yield();
        }
        for (int k = 0; k < kNumFav; ++k) { staged_.fav[k] = kFavFactory[k]; staged_.held[k] = false; staged_.eff[k] = 0.0f; }
        for (uint32_t k = 0; k < n; ++k)
        {
            const Range g = kRange[kFavParams[k]];
            float a = 0, b = 0;
            std::memcpy(&a, data + 8 + k * 9, 4); std::memcpy(&b, data + 12 + k * 9, 4);
            if (a >= g.lo && a <= g.hi) staged_.fav[k] = a;
            if (b >= g.lo && b <= g.hi) { staged_.eff[k] = b; staged_.held[k] = data[16 + k * 9] != 0; }
        }
        stage_.store(kReady, std::memory_order_release);
    }

private:
    static constexpr uint32_t kMagic = 0x315A4B53;   // "SKZ1"
    enum { kIdle, kWriting, kReady, kReading };
    struct Staged { float fav[kNumFav], eff[kNumFav]; bool held[kNumFav]; };

    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo i;
        i.name = "Skyz";
        i.vendor = "GreasyCratez";
        i.uniqueId = MPC_FOURCC('S', 'k', 'y', 'z');   // == "uid" in plugin.json
        i.version = 1000;
        i.isInstrument = false;
        i.numInputs = 2;
        i.numOutputs = 2;
        i.sendsMidi = false;
        i.wantsMidi = false;
        i.tailSamples = 441000;
        return i;
    }

    // ---- audio thread only ----
    void hold(int i, float value) { held_[i].store(true); heldAt_[i] = getNormalised(i); eff_[i].store(value); }
    void start()                                    // the first block: a FAV that is already lit is recalled; taps before it do not count
    {                                               // (a loaded project then puts back exactly what was held). Later restarts change nothing here.
        lastFav_ = false;
        tapsSeen_ = taps_.load(std::memory_order_acquire);
    }
    void favourite()
    {
        const uint32_t taps = taps_.load(std::memory_order_acquire);
        if (taps != tapsSeen_) { tapsSeen_ = taps; for (int k = 0; k < kNumFav; ++k) fav_[k].store(eff_[kFavParams[k]].load()); }
        const bool on = getBool(kFav);
        if (on != lastFav_)
        {
            lastFav_ = on;
            for (int k = 0; k < kNumFav; ++k) { if (on) hold(kFavParams[k], fav_[k].load()); else held_[kFavParams[k]].store(false); }
        }
        for (int i = 0; i < kNumParams; ++i)
        {
            if (held_[i].load(std::memory_order_relaxed)) { if (getNormalised(i) == heldAt_[i]) continue; held_[i].store(false); }
            eff_[i].store(get(i), std::memory_order_relaxed);
        }
    }

    sky::Engine engine_;
    std::atomic<double> pendingFs_{ 0.0 };
    std::atomic<bool> resetPending_{ false }, saveWas_{ false };
    std::atomic<uint32_t> taps_{ 0 };
    std::atomic<int> lastIndex_{ -10 }, run_{ 0 }, stage_{ kIdle };
    std::atomic<float> eff_[kNumParams], fav_[kNumFav];
    std::atomic<bool> held_[kNumParams];
    float heldAt_[kNumParams] = {};
    Staged staged_{};
    double fs_ = 0.0;
    uint32_t tapsSeen_ = 0;
    bool lastFav_ = false;
};

GC_PLUGIN_ENTRY(Skyz)
