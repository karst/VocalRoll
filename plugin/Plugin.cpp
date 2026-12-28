#include "DistrhoPlugin.hpp"
#include "Sender.hpp"
#include <cmath>

START_NAMESPACE_DISTRHO

// Stores the notes with the project and plays a plain "ah" tone for whatever
// notes FL sends. There is no singing engine in this test.
class VocalRollPlugin : public Plugin {
    struct Voice { int key = -1; float phase = 0, env = 0, target = 0; float z[4] = {}; };
    static constexpr int kVoices = 8;
    Voice voices[kVoices];
    int nextVoice = 0;
    float params[kParamCount] = {0, 0, 1, -1};
    String notes, owned;

public:
    vr::Sender sender;
    VocalRollPlugin() : Plugin(kParamCount, 0, 3) {}

protected:
    const char* getLabel() const override { return "VocalRoll"; }
    const char* getDescription() const override { return "Rough test: piano roll that writes FL notes"; }
    const char* getMaker() const override { return "VocalRoll"; }
    const char* getLicense() const override { return "ISC"; }
    uint32_t getVersion() const override { return d_version(0, 5, 2); }

    void initParameter(uint32_t i, Parameter& p) override {
        static const char* const names[] = {"VR Request", "VR Ready", "VR Pattern", "VR Position"};
        static const float maxes[] = {3, 3, vr::kMaxPattern, 1e7f};
        p.name = names[i];
        p.symbol = String(names[i]).replace(' ', '_');
        p.hints = i == kPlayPos ? kParameterIsOutput : (kParameterIsAutomatable | kParameterIsInteger);
        p.ranges.min = i == kPlayPos ? -1 : 0;
        p.ranges.max = maxes[i];
        p.ranges.def = i == kPattern ? 1 : p.ranges.min < 0 ? -1 : 0;
    }
    float getParameterValue(uint32_t i) const override { return params[i]; }
    void setParameterValue(uint32_t i, float v) override {
        params[i] = v;
        if (i == kReady) sender.helperSays(int(v + 0.5f));
    }

    void initState(uint32_t i, State& s) override {
        s.key = i == 0 ? "notes" : i == 1 ? "owned" : "sent";
        s.label = s.key;
        s.hints = kStateIsHostReadable;
    }
    String getState(const char* key) const override {
        if (std::strcmp(key, "sent") == 0)
            return String(vr::serialize(const_cast<vr::Sender&>(sender).getSent()).c_str());
        return std::strcmp(key, "notes") == 0 ? notes : owned;
    }
    void setState(const char* key, const char* value) override {
        if (std::strcmp(key, "sent") == 0) sender.setSent(vr::parse(value));
        else (std::strcmp(key, "notes") == 0 ? notes : owned) = value;
        if (std::strcmp(key, "notes") == 0) sender.share(vr::parse(value));
    }

    void noteOn(int key) {
        Voice& v = voices[nextVoice];
        nextVoice = (nextVoice + 1) % kVoices;
        v = Voice();
        v.key = key;
        v.target = 1;
    }
    void noteOff(int key) {
        for (Voice& v : voices)
            if (v.key == key) v.target = 0;
    }

    void run(const float**, float** out, uint32_t frames, const MidiEvent* ev, uint32_t evCount) override {
        const TimePosition& t = getTimePosition();
        params[kPlayPos] = t.playing && t.bbt.valid
            ? float(((t.bbt.bar - 1) * t.bbt.beatsPerBar + (t.bbt.beat - 1) + t.bbt.tick / t.bbt.ticksPerBeat)
                    * vr::kPPQ * 4 / t.bbt.beatType)
            : -1;
        const float sr = getSampleRate();
        // two resonances that make a saw wave sound like a rough "ah"
        const float f1 = 2 * std::sin(float(M_PI) * 750 / sr), f2 = 2 * std::sin(float(M_PI) * 1200 / sr);
        sender.playRemote([this](int k) { noteOn(k); }, [this](int k) { noteOff(k); });
        uint32_t e = 0;
        for (uint32_t i = 0; i < frames; ++i) {
            for (; e < evCount && ev[e].frame <= i; ++e) {
                if (ev[e].size != 3) continue;
                const int st = ev[e].data[0] & 0xF0, key = ev[e].data[1];
                if (st == 0x90 && ev[e].data[2]) noteOn(key);
                else if (st == 0x80 || st == 0x90) noteOff(key);
                else if (st == 0xB0 && (key == 120 || key == 123))
                    for (Voice& v : voices) v.target = 0;
            }
            float mix = 0;
            for (Voice& v : voices) {
                if (v.key < 0) continue;
                v.env += (v.target - v.env) * (v.target > 0 ? 200.f : 60.f) / sr;
                if (v.target == 0 && v.env < 1e-4f) { v.key = -1; continue; }
                v.phase += 440.f * std::exp2((v.key - 69) / 12.f) / sr;
                if (v.phase >= 1) v.phase -= std::floor(v.phase);
                const float saw = 2 * v.phase - 1;
                for (int k = 0; k < 2; ++k) {
                    const float f = k ? f2 : f1;
                    v.z[k * 2] += f * v.z[k * 2 + 1];
                    v.z[k * 2 + 1] += f * (saw - v.z[k * 2] - 0.15f * v.z[k * 2 + 1]);
                }
                mix += (v.z[1] + 0.6f * v.z[3]) * v.env * 0.05f;
            }
            out[0][i] = out[1][i] = mix;
        }
    }
    DISTRHO_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(VocalRollPlugin)
};

vr::Sender& senderOf(void* plugin) { return static_cast<VocalRollPlugin*>(static_cast<Plugin*>(plugin))->sender; }

Plugin* createPlugin() { return new VocalRollPlugin(); }

END_NAMESPACE_DISTRHO
