#ifndef DISTRHO_PLUGIN_INFO_H_INCLUDED
#define DISTRHO_PLUGIN_INFO_H_INCLUDED
#include "Version.h"
// Only used to name the window class. Two versions can be loaded at once while
// updating, and each must get its own window code.
#define DISTRHO_PLUGIN_BRAND   "VocalRoll-" VR_VERSION
#define DISTRHO_PLUGIN_NAME    "VocalRoll"
#define DISTRHO_PLUGIN_URI     "urn:vocalroll:test"
#define DISTRHO_PLUGIN_CLAP_ID "vocalroll.test"
#define DISTRHO_PLUGIN_BRAND_ID  VRol
#define DISTRHO_PLUGIN_UNIQUE_ID vRl1
#define DISTRHO_PLUGIN_HAS_UI          1
#define DISTRHO_PLUGIN_IS_SYNTH        1
#define DISTRHO_PLUGIN_IS_RT_SAFE      1
#define DISTRHO_PLUGIN_NUM_INPUTS      0
#define DISTRHO_PLUGIN_NUM_OUTPUTS     2
#define DISTRHO_PLUGIN_WANT_MIDI_INPUT 1
#define DISTRHO_PLUGIN_WANT_STATE      1
#define DISTRHO_PLUGIN_WANT_FULL_STATE 1
#define DISTRHO_PLUGIN_WANT_TIMEPOS    1
#define DISTRHO_PLUGIN_WANT_DIRECT_ACCESS 1
#define DISTRHO_PLUGIN_WANT_LATENCY    1
#define DISTRHO_UI_USE_NANOVG          1
#define DISTRHO_UI_USER_RESIZABLE      1
#define DISTRHO_UI_DEFAULT_WIDTH       1000
#define DISTRHO_UI_DEFAULT_HEIGHT      600

// The helper script finds these by name, so keep them in step with
// fl/device_VocalRoll.py.
enum Params {
    kRequest = 0, // plugin -> helper: 0 none, 1 send notes, 2 show FL's piano roll
    kReady,       // helper -> plugin: 0 none, 1 piano roll focused, 2 refused
    kPattern,     // helper -> plugin: current FL pattern, 1..999
    kPlayPos,     // output: song position in ticks (for the playhead)
    kSeek,        // plugin -> helper: 0 none, else tick + 1 to move FL's playback to
    kHelper,      // helper <-> helper, when FL runs it on two ports: 1 I am here, 2 anyone?
    kParamCount
};
#endif
