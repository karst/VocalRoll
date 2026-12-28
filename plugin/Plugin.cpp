#include "DistrhoPlugin.hpp"
#include "Core.hpp"
#include "Port.hpp"
#include "Version.h"
#include "Versions.hpp"
#include <cmath>

START_NAMESPACE_DISTRHO

// Stores the notes with the project and sings the notes FL plays. Notes that
// can't be sung (no voicebank chosen, unknown lyric) get a plain "ah" tone.
class VocalRollPlugin : public Plugin {
    struct Voice { int key = -1; float phase = 0, env = 0, target = 0; float z[4] = {}; };
    static constexpr int kVoices = 8;
    Voice voices[kVoices];
    int nextVoice = 0;
    float params[kParamCount] = {0, 0, 1, -1, 0, 0};
    String notes, owned, folder, options;
    // Tone notes wait here for the latency, like the sung ones do.
    struct Later { int64_t at; bool on; int key; };
    Later later[256];
    int laterFrom = 0, laterTo = 0;
    int64_t clock = 0;

public:
    vr::Core core;
    vr::Sender& sender = core.sender;
    VocalRollPlugin() : Plugin(kParamCount, 0, 5), options("vibrato=1") {
        setLatency(uint32_t(vr::kLatency * getSampleRate()));
        if (!isDummyInstance()) vr::makePort();
    }

protected:
    const char* getLabel() const override { return "VocalRoll"; }
    const char* getDescription() const override { return "Rough test: piano roll that writes FL notes"; }
    const char* getMaker() const override { return "VocalRoll"; }
    const char* getLicense() const override { return "MIT"; }
    uint32_t getVersion() const override { const long v = vr::versionNumber(VR_VERSION);
        return d_version(uint8_t(v / 1000000), uint8_t(v / 1000 % 1000), uint8_t(v % 1000)); }

    void initParameter(uint32_t i, Parameter& p) override {
        static const char* const names[] = {"VR Request", "VR Ready", "VR Pattern", "VR Position", "VR Seek", "VR Helper"};
        static const float maxes[] = {3, 3, vr::kMaxPattern, 1e7f, 1e6f, 3};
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
        static const char* const keys[] = {"notes", "owned", "sent", "voice", "options"};
        s.key = keys[i];
        if (i == 4) s.defaultValue = "vibrato=1";
        s.label = s.key;
        s.hints = kStateIsHostReadable;
    }
    String getState(const char* key) const override {
        if (std::strcmp(key, "sent") == 0)
            return String(vr::serialize(const_cast<vr::Sender&>(sender).getSent()).c_str());
        return std::strcmp(key, "voice") == 0 ? folder : std::strcmp(key, "options") == 0 ? options
             : std::strcmp(key, "notes") == 0 ? notes : owned;
    }
    void setState(const char* key, const char* value) override {
        if (std::strcmp(key, "sent") == 0) sender.setSent(vr::parse(value));
        else if (std::strcmp(key, "voice") == 0) { folder = value; core.voice.setFolder(value); }
        else if (std::strcmp(key, "options") == 0) { options = value; core.voice.setVibrato(std::strstr(value, "vibrato=0") == nullptr); }
        else if (std::strcmp(key, "owned") == 0) owned = value;
        else if (std::strcmp(key, "notes") == 0) { notes = value; core.setNotes(vr::parse(value)); }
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

    void activate() override {
        core.voice.clear();
        laterFrom = laterTo;
        for (Voice& v : voices) v = Voice();
    }
    void sampleRateChanged(double r) override { setLatency(uint32_t(vr::kLatency * r)); }

    void tone(int key, bool on, int offset) {
        const int next = (laterTo + 1) % 256;
        if (next == laterFrom) return;
        later[laterTo].at = clock + offset + int64_t(vr::kLatency * getSampleRate());
        later[laterTo].on = on;
        later[laterTo].key = key;
        laterTo = next;
    }
    // `live`: from VocalRoll's own window, so heard at once.
    void play(int key, int id, int offset, bool live) {
        if (core.voice.noteOn(key, id, offset, live)) return;
        if (live) noteOn(key); else tone(key, true, offset);
    }
    void stop(int key, int offset, bool live) {
        core.voice.noteOff(key, offset, live);
        if (live) noteOff(key); else tone(key, false, offset);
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
        core.voice.setHost(t.bbt.valid ? t.bbt.beatsPerMinute : 0, sr);
        sender.playRemote([this](int k, int id) { play(k, id, 0, true); }, [this](int k) { stop(k, 0, true); });
        for (uint32_t i = 0; i < evCount; ++i) {
            if (ev[i].size != 3) continue;
            const int st = ev[i].data[0] & 0xF0, key = ev[i].data[1], velocity = ev[i].data[2], at = int(ev[i].frame);
            const bool live = (ev[i].data[0] & 0x0F) == kWindowChannel;
            if (st == 0x90 && velocity && !live) core.heard(key, vr::idFromVelocity(velocity));
            if (st == 0x90 && velocity) play(key, vr::idFromVelocity(velocity), at, live);
            else if (st == 0x80 || st == 0x90) stop(key, at, live);
            else if (st == 0xB0 && (key == 120 || key == 123)) {
                core.voice.allOff();
                laterFrom = laterTo;
                for (Voice& v : voices) v.target = 0;
            }
        }
        for (uint32_t i = 0; i < frames; ++i) {
            for (; laterFrom != laterTo && later[laterFrom].at <= clock + i; laterFrom = (laterFrom + 1) % 256)
                if (later[laterFrom].on) noteOn(later[laterFrom].key); else noteOff(later[laterFrom].key);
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
            out[0][i] = mix;
        }
        clock += frames;
        core.voice.mix(out[0], int(frames));
        std::memcpy(out[1], out[0], frames * sizeof(float));
    }
    DISTRHO_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(VocalRollPlugin)
};

vr::Core& coreOf(void* plugin) { return static_cast<VocalRollPlugin*>(static_cast<Plugin*>(plugin))->core; }

Plugin* createPlugin() { return new VocalRollPlugin(); }

END_NAMESPACE_DISTRHO
