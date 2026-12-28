// What the plugin and its window share.
#pragma once
#include <atomic>
#include <cstdint>
#include "Sender.hpp"
#include "Voice.hpp"

// Notes the window plays (previews, scrubbing) use this MIDI channel, so the
// plugin can tell them from the notes FL plays.
constexpr int kWindowChannel = 15;

namespace vr {
struct Core {
    Sender sender;
    Voice voice;
    void setNotes(const Patterns& p) {
        sender.share(p);
        voice.setNotes(p);
        uint64_t k[128] = {};
        for (const auto& pattern : p) for (const Note& n : pattern.second) k[n.key] |= uint64_t(1) << n.id;
        for (int i = 0; i < 128; ++i) known[i] = k[i];
        strangers = 0;
    }
    // Audio thread: FL plays a note.
    void heard(int key, int id) { if (id > kMaxId || !(known[key] >> id & 1)) ++strangers; }
    std::atomic<int> strangers{0}; // notes FL played that aren't in VocalRoll
private:
    std::atomic<uint64_t> known[128] = {};
};
} // namespace vr
