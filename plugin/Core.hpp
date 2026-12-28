// What the plugin and its window share.
#pragma once
#include "Sender.hpp"
#include "Voice.hpp"

// Notes the window plays (previews, scrubbing) use this MIDI channel, so the
// plugin can tell them from the notes FL plays.
constexpr int kWindowChannel = 15;

namespace vr {
struct Core {
    Sender sender;
    Voice voice;
    void setNotes(const Patterns& p) { sender.share(p); voice.setNotes(p); }
};
} // namespace vr
