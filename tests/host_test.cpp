// The real plugin class behind its VST2 face, with a host that answers audioMasterGetTime (the MPC always has a tempo):
// SYNC follows the tempo, FAV recalls and lets go, Save stores, programs and projects behave, every program renders.
#include "../src/Skyz.cpp"

#include <algorithm>

static VstTimeInfo ti;
static VstIntPtr host(AEffect*, VstInt32 op, VstInt32, VstIntPtr, void*, float)
{
    if (op == audioMasterGetTime) return reinterpret_cast<VstIntPtr>(&ti);
    return op == 1 ? 2400 : 0;
}

static int fails = 0;
#define CHECK(c, ...) do { const bool ok_ = (c); if (!ok_) ++fails; std::printf(ok_ ? "ok   " : "FAIL "); std::printf(__VA_ARGS__); std::printf("\n"); } while (0)

struct Unit
{
    AEffect* e;
    explicit Unit(double bpm = 120.0)
    {
        std::memset(&ti, 0, sizeof ti);
        ti.tempo = bpm; ti.sampleRate = 44100.0; ti.flags = kVstTempoValid | kVstPpqPosValid | kVstTransportPlaying;
        e = VSTPluginMain(host);
        e->dispatcher(e, effOpen, 0, 0, nullptr, 0.0f);
        e->dispatcher(e, effSetSampleRate, 0, 0, nullptr, 44100.0f);
        e->dispatcher(e, effSetBlockSize, 0, 128, nullptr, 0.0f);
        e->dispatcher(e, effMainsChanged, 0, 1, nullptr, 0.0f);
    }
    ~Unit() { e->dispatcher(e, effClose, 0, 0, nullptr, 0.0f); }
    Unit(const Unit&) = delete;
    Unit& operator=(const Unit&) = delete;
    void set(int p, float raw) { e->setParameter(e, p, (raw - kRange[p].lo) / (kRange[p].hi - kRange[p].lo)); }
    // a click every `every` seconds (0 = one click at the start), mono sum out
    std::vector<float> run(double sec, double every = 0, float amp = 0.5f)
    {
        const int total = (int)(sec * 44100.0), gap = (int)(every * 44100.0);
        std::vector<float> out((size_t)total), L(128), R(128);
        for (int p = 0; p < total; p += 128)
        {
            const int n = std::min(128, total - p);
            for (int i = 0; i < n; ++i) { const int k = gap ? (p + i) % gap : p + i; L[(size_t)i] = R[(size_t)i] = k < 40 ? (k % 2 ? -amp : amp) : 0.0f; }
            float* io[2] = { L.data(), R.data() };
            e->processReplacing(e, io, io, n);
            for (int i = 0; i < n; ++i) out[(size_t)(p + i)] = 0.5f * (L[(size_t)i] + R[(size_t)i]);
        }
        return out;
    }
};
static double energy(const std::vector<float>& x, double a, double b)
{
    double s = 0; size_t n = 0;
    for (size_t i = (size_t)(a * 44100); i < std::min(x.size(), (size_t)(b * 44100)); ++i, ++n) s += (double)x[i] * x[i];
    return 10.0 * std::log10(s / (double)std::max<size_t>(1, n) + 1e-20);
}
static double first(const std::vector<float>& x) { for (size_t i = 0; i < x.size(); ++i) if (std::fabs(x[i]) > 0.002f) return (double)i / 44.1; return 1e9; }

int main()
{
    for (double bpm : { 120.0, 90.0 })                      // the pre-delay at 1/16 and 1/8 is as long as the note
        for (int y : { 6, 9 })
        {
            Unit u(bpm);
            u.set(kMix, 100); u.set(kMod, 0); u.set(kSync, (float)y); u.run(0.5, 0, 0.0f);
            const double t = first(u.run(1.0)), want = 60000.0 / bpm * kSyncQuarters[y];
            CHECK(std::fabs(t - want) < 4.0, "SYNC %s at %.0f BPM: first reflection after %.1f ms, the note is %.1f ms", kSyncName[y], bpm, t, want);
        }

    // FAV: the tail tells which sound plays (long Decay = favourite, short = the panel)
    auto tail = [](Unit& u) { const std::vector<float> o = u.run(2.2, 2.2); return energy(o, 1.7, 2.2) - energy(o, 0.05, 0.25); };
    {
        Unit u;
        u.set(kMix, 100); u.set(kDecay, 70); u.run(0.1);
        const double longT = tail(u);
        u.set(kSave, 1); u.run(0.1); u.set(kSave, 0); u.run(0.1);          // keep it
        u.set(kDecay, 5); u.run(6.0);
        const double shortT = tail(u);
        CHECK(longT > shortT + 20, "the two sounds differ: tail %.1f and %.1f dB", longT, shortT);
        u.set(kFav, 1); u.run(0.3);
        const double fav = tail(u);
        CHECK(std::fabs(fav - longT) < 4, "FAV on plays the saved sound: tail %.1f dB", fav);
        u.e->dispatcher(u.e, effMainsChanged, 0, 0, nullptr, 0); u.e->dispatcher(u.e, effSetSampleRate, 0, 0, nullptr, 44100.0f); u.e->dispatcher(u.e, effMainsChanged, 0, 1, nullptr, 0);
        u.run(0.3);
        const double again = tail(u);
        CHECK(std::fabs(again - longT) < 4, "a restart of the audio keeps the favourite: tail %.1f dB", again);
        {
            Unit w; w.set(kMix, 100); w.set(kDecay, 5); w.set(kFav, 1); w.run(0.3);
            const double lit = tail(w);
            CHECK(lit > shortT + 20, "FAV lit before the first sound is recalled too: tail %.1f dB", lit);
        }
        u.set(kLow, 40); u.run(0.3);
        const double other = tail(u);
        CHECK(other > shortT + 20, "turning another control keeps the favourite's DECAY: tail %.1f dB", other);
        // the project, saved while the favourite plays, comes back the same
        void* chunk = nullptr;
        const VstIntPtr size = u.e->dispatcher(u.e, effGetChunk, 0, 0, &chunk, 0);
        std::vector<uint8_t> kept((uint8_t*)chunk, (uint8_t*)chunk + size);
        u.set(kDecay, 6); u.run(6.0);
        const double turned = tail(u);
        CHECK(turned < longT - 20, "turning DECAY takes over from the favourite: tail %.1f dB", turned);
        {
            Unit w;
            w.run(0.1);
            w.e->dispatcher(w.e, effSetChunk, 0, (VstIntPtr)kept.size(), kept.data(), 0); w.run(0.3);
            const double back = tail(w);
            CHECK(std::fabs(back - other) < 4, "a project saved with FAV lit sounds the same when loaded: tail %.1f dB", back);
            w.set(kFav, 0); w.run(6.0);
            const double off = tail(w);
            CHECK(off < longT - 20, "and FAV off goes back to the panel: tail %.1f dB", off);
        }
        for (uint8_t cut : { (uint8_t)3, (uint8_t)40 }) { std::vector<uint8_t> bad(kept.begin(), kept.end() - cut); Unit w; w.e->dispatcher(w.e, effSetChunk, 0, (VstIntPtr)bad.size(), bad.data(), 0); const auto o = w.run(0.5); bool f = true; for (float x : o) f = f && std::isfinite(x); CHECK(f, "a chunk cut short by %d bytes does no harm", cut); }
        // picking programs neither stores nor recalls
        for (int p = 0; p < 6; ++p) { u.e->dispatcher(u.e, effSetProgram, 0, p, nullptr, 0); u.run(0.05); }
        u.e->dispatcher(u.e, effSetProgram, 0, 0, nullptr, 0); u.set(kMix, 100); u.run(6.0);
        u.set(kFav, 1); u.run(0.3);
        const double after = tail(u);
        CHECK(std::fabs(after - longT) < 5, "program picks leave the favourite alone: tail %.1f dB", after);
    }
    for (int trails = 0; trails < 2; ++trails)
    {
        Unit u;
        u.set(kDecay, 70); u.set(kMix, 100); u.set(kTrails, (float)trails); u.run(0.4);
        u.set(kEngage, 0);
        const double left = energy(u.run(0.6, 0, 0.0f), 0.3, 0.6);
        CHECK(trails ? left > -60 : left < -150, "TRAILS %s: half a second after switching off the tail is at %.1f dB", trails ? "on" : "off", left);
    }
    {
        Unit a;
        a.set(kEngage, 0); a.set(kTrails, 0); a.run(1.0);
        const std::vector<float> o = a.run(0.5);
        double worst = 0;
        for (size_t i = 0; i < o.size(); ++i) worst = std::max(worst, std::fabs((double)o[i] - (i < 40 ? (i % 2 ? -0.5 : 0.5) : 0.0)));
        CHECK(worst < 1e-6, "Engage off is the dry sound, bit for bit (largest difference %.1e)", worst);
    }
    for (int k = 0; k < kNumPrograms; ++k)
    {
        Unit u;
        u.e->dispatcher(u.e, effSetProgram, 0, k, nullptr, 0);
        const std::vector<float> o = u.run(4.0, 0.5);
        double pk = 0; bool finite = true;
        for (float x : o) { finite = finite && std::isfinite(x); pk = std::max(pk, (double)std::fabs(x)); }
        CHECK(finite && pk < 0.99 && energy(o, 0, 4) > -60, "program %-22s peak %.3f, %.1f dB", kPrograms[k].name, pk, energy(o, 0, 4));
    }
    std::printf(fails ? "host_test: %d FAILURES\n" : "host_test: all passed\n", fails);
    return fails ? 1 : 0;
}
