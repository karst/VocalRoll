// Notes, their saved form, and the piano roll script that hands them to FL.
// No plugin or window code here, so it can be tested on its own.
#pragma once
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace vr {

constexpr int kPPQ = 96; // ticks per quarter note inside the plugin
constexpr int kMaxPattern = 999;
constexpr int kMaxId = 63;

// FL stores velocity in steps of 1/128; ids use every second one, so a rounding
// error of one on the way to the plugin does no harm.
inline int idFromVelocity(int midiVelocity) { return (midiVelocity + 1) / 2; }

struct Note {
    int start, len, key;
    bool sel; // selected in the editor; not saved and ignored when comparing
    int id;   // 1..kMaxId, sent to FL as the note's velocity, so that the note FL
              // plays can be traced back to this one and its lyric. 0 = not given yet
    std::string lyric;
    Note(int s = 0, int l = 0, int k = 0, bool selected = false, const std::string& ly = "a", int i = 0)
        : start(s), len(l), key(k), sel(selected), id(i), lyric(ly) {}
    bool operator<(const Note& o) const {
        if (start != o.start) return start < o.start;
        if (key != o.key) return key < o.key;
        return len < o.len;
    }
    // Same note as far as FL is concerned: a new lyric needs no update there.
    bool operator==(const Note& o) const { return start == o.start && len == o.len && key == o.key && id == o.id; }
    bool samePlace(const Note& o) const { return start == o.start && len == o.len && key == o.key; }
};
using Notes = std::vector<Note>;
using Patterns = std::map<int, Notes>;

// Lyrics may hold any character, so the few that the format uses are escaped.
inline std::string escape(const std::string& s) {
    std::string out;
    char b[4];
    for (unsigned char c : s)
        if (c < 33 || c == ',' || c == ';' || c == '|' || c == ':' || c == '%' || c == 127) {
            std::snprintf(b, sizeof b, "%%%02X", c);
            out += b;
        } else out += char(c);
    return out;
}
inline std::string unescape(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        unsigned v;
        if (s[i] == '%' && i + 2 < s.size() && std::sscanf(s.c_str() + i + 1, "%2x", &v) == 1) { out += char(v); i += 2; }
        else out += s[i];
    }
    return out;
}

// "1:0,96,60,la,5;96,96,62,le,1|2:0,48,64" (lyric and id are missing in old projects)
inline std::string serialize(const Patterns& ps) {
    std::string out;
    char b[64];
    for (const auto& p : ps) {
        if (p.second.empty()) continue;
        if (!out.empty()) out += '|';
        out += std::to_string(p.first) + ':';
        bool first = true;
        for (const Note& n : p.second) {
            std::snprintf(b, sizeof b, "%s%d,%d,%d,", first ? "" : ";", n.start, n.len, n.key);
            out += b + escape(n.lyric) + ',' + std::to_string(n.id);
            first = false;
        }
    }
    return out;
}

inline Patterns parse(const char* s) {
    Patterns ps;
    while (s && *s) {
        int pat = 0, used = 0;
        if (std::sscanf(s, "%d:%n", &pat, &used) != 1 || used == 0) break;
        s += used;
        Notes ns;
        for (;;) {
            Note n;
            if (std::sscanf(s, "%d,%d,%d%n", &n.start, &n.len, &n.key, &used) != 3) break;
            s += used;
            used = 0;
            if (*s == ',') {
                const char* const e = s + 1 + std::strcspn(s + 1, ",;|");
                n.lyric = unescape(std::string(s + 1, e));
                s = e;
                if (*s == ',') { n.id = std::atoi(s + 1); s += 1 + std::strspn(s + 1, "0123456789"); }
                if (n.id < 0 || n.id > kMaxId) n.id = 0;
            }
            if (n.start >= 0 && n.len > 0 && n.key >= 0 && n.key < 128) ns.push_back(n);
            if (*s != ';') break;
            ++s;
        }
        if (pat >= 1 && pat <= kMaxPattern && !ns.empty()) ps[pat] = ns;
        if (*s != '|') break;
        ++s;
    }
    return ps;
}

inline std::string pyList(const Notes& ns) {
    std::string out = "[";
    char b[80];
    for (const Note& n : ns) {
        std::snprintf(b, sizeof b, "(%d,%d,%d,%d),", n.start, n.len, n.key, n.id);
        out += b;
    }
    return out + "]";
}

// FL scripts cannot read files, so the notes are written into the script.
// `owned` is every note this plugin has already sent to the pattern. If the
// piano roll holds anything else, the script stops rather than erase it.
// `connecting` is the once-per-session run from FL's menu, which says when it is done.
inline std::string makeScript(const Notes& notes, const Notes& owned, bool connecting = false) {
    return "# Script.Name = \"VocalRoll Apply\"\n"
           "# Script.Category = \"VocalRoll\"\n"
           "# Written by the VocalRoll plugin each time it sends notes. Do not edit.\n"
           "import flpianoroll as flp\n\n"
           "NOTES = " + pyList(notes) + "\n"
           "OWNED = " + pyList(owned) + "\n"
           "CONNECTING = " + (connecting ? "True" : "False") + "\n"
           R"PY(

def ticks(v):
    return int(round(v * flp.score.PPQ / 96.0))


def key(t):
    return (ticks(t[0]), max(1, ticks(t[1])), t[2])


def message(text):
    try:
        flp.Utils.ShowMessage(text)
    except Exception:
        pass


def run():
    score = flp.score
    ours = set(key(t) for t in OWNED)
    for i in range(score.noteCount):
        n = score.getNote(i)
        if (n.time, n.length, n.number) not in ours:
            message("VocalRoll left this pattern alone: it has notes that "
                    "VocalRoll did not write. Use an empty pattern, or delete "
                    "those notes first.")
            return
    try:
        score.clearNotes(True)
    except TypeError:
        score.clearNotes()
    for t in NOTES:
        time, length, number = key(t)
        n = flp.Note()
        n.number = number
        n.time = time
        n.length = length
        n.velocity = t[3] * 2 / 128.0 if t[3] else 0.8
        score.addNote(n)
    if CONNECTING:
        message("VocalRoll is connected. Close this piano roll to go back.")


run()
)PY";
}

// ---- editing. "Targets" are the selected notes, or all notes if none are
// selected, which is how FL's own piano roll tools work.
inline bool anySelected(const Notes& ns) {
    return std::any_of(ns.begin(), ns.end(), [](const Note& n) { return n.sel; });
}
inline void selectAll(Notes& ns, bool on) { for (Note& n : ns) n.sel = on; }
inline void removeSelected(Notes& ns) {
    ns.erase(std::remove_if(ns.begin(), ns.end(), [](const Note& n) { return n.sel; }), ns.end());
}
inline void tidy(Notes& ns) { // sorted, no exact doubles
    std::stable_sort(ns.begin(), ns.end());
    ns.erase(std::unique(ns.begin(), ns.end(), [](const Note& a, const Note& b) { return a.samePlace(b); }), ns.end());
}
// No two notes of the same pitch may share an id, in any pattern. The current
// pattern gives way, because its notes are about to be sent to FL anyway.
// (With more than 63 notes of one pitch, ids repeat and the timing decides.)
inline void assignIds(Patterns& ps, int current) {
    int used[128][kMaxId + 1] = {};
    for (const auto& p : ps)
        if (p.first != current) for (const Note& n : p.second) ++used[n.key][n.id];
    for (Note& n : ps[current]) {
        if (n.id && used[n.key][n.id]) n.id = 0;
        ++used[n.key][n.id];
    }
    for (Note& n : ps[current]) {
        if (n.id) continue;
        n.id = int(std::min_element(used[n.key] + 1, used[n.key] + kMaxId + 1) - used[n.key]);
        ++used[n.key][n.id];
    }
}
// Moves the targets as one block; the block stops at the edges.
inline void shift(Notes& ns, int ticks, int keys, bool selectedOnly = false) {
    const bool all = !selectedOnly && !anySelected(ns);
    int minStart = 1 << 30, lo = 127, hi = 0;
    for (const Note& n : ns) if (all || n.sel) {
        minStart = std::min(minStart, n.start); lo = std::min(lo, n.key); hi = std::max(hi, n.key);
    }
    ticks = std::max(ticks, -minStart);
    keys = std::max(-lo, std::min(127 - hi, keys));
    for (Note& n : ns) if (all || n.sel) { n.start += ticks; n.key += keys; }
}
inline int snapTo(int t, int s) { return std::max(0, (t + s / 2) / s * s); }
inline void quantize(Notes& ns, int s, bool endsToo) {
    const bool all = !anySelected(ns);
    for (Note& n : ns) if (all || n.sel) {
        const int end = n.start + n.len;
        n.start = snapTo(n.start, s);
        if (endsToo) n.len = std::max(s, snapTo(end, s) - n.start);
    }
}
// Each target is stretched or cut to meet the next one.
inline void legato(Notes& ns) {
    const bool all = !anySelected(ns);
    tidy(ns);
    for (Note& n : ns) {
        if (!all && !n.sel) continue;
        for (const Note& next : ns)
            if (next.start > n.start && (all || next.sel)) { n.len = next.start - n.start; break; }
    }
}
// Ctrl+B: a copy of the targets directly after them. The copy ends up selected.
inline void duplicate(Notes& ns, int s) {
    if (ns.empty()) return;
    if (!anySelected(ns)) selectAll(ns, true);
    int from = 1 << 30, to = 0;
    for (const Note& n : ns) if (n.sel) { from = std::min(from, n.start); to = std::max(to, n.start + n.len); }
    from = from / s * s;
    const int by = (to - from + s - 1) / s * s;
    Notes copy;
    for (Note& n : ns) if (n.sel) { copy.push_back(Note(n.start + by, n.len, n.key, true, n.lyric)); n.sel = false; }
    ns.insert(ns.end(), copy.begin(), copy.end());
}
inline bool slice(Notes& ns, int i, int at) {
    const Note n = ns[i];
    if (at <= n.start || at >= n.start + n.len) return false;
    ns[i].len = at - n.start;
    ns.push_back(Note(at, n.start + n.len - at, n.key, n.sel, "-")); // held on
    return true;
}

// ---- FL -> VocalRoll. FL scripts have no way to hand data out, except that a
// dialog they open has a title. This script puts the notes there; the plugin
// reads the title and closes the dialog again (see FlBridge.hpp).
struct FlNote { double start, len; int key, velocity; }; // in beats; velocity 0..127

inline std::string readScript() {
    return "# Script.Name = \"VocalRoll Apply\"\n"
           "# Script.Category = \"VocalRoll\"\n"
           "# Written by the VocalRoll plugin to read this pattern. Do not edit.\n"
           R"PY(import flpianoroll as flp

score = flp.score
parts = ["VRDATA", str(score.PPQ), str(score.noteCount)]
for i in range(score.noteCount):
    n = score.getNote(i)
    parts.append("%d,%d,%d,%d" % (n.time, n.length, n.number, round(n.velocity * 128)))
parts.append("END")
form = flp.ScriptDialog(" ".join(parts), "VocalRoll is reading this pattern. You can close this window.")
form.Execute()
)PY";
}
// False if the text isn't complete.
inline bool parseTitle(const std::string& t, std::vector<FlNote>& out) {
    int ppq = 0, count = -1, used = 0;
    out.clear();
    if (std::sscanf(t.c_str(), "VRDATA %d %d%n", &ppq, &count, &used) != 2 || ppq < 1 || count < 0) return false;
    const char* p = t.c_str() + used;
    int a, b, k, v;
    while (std::sscanf(p, " %d,%d,%d,%d%n", &a, &b, &k, &v, &used) == 4) {
        const FlNote n = {double(a) / ppq, double(b) / ppq, k, std::min(127, v)};
        out.push_back(n);
        p += used;
    }
    return std::strcmp(p, " END") == 0 && int(out.size()) == count;
}

// The same notes as a Standard MIDI File, which is what FL's "Copy to MIDI
// clipboard" makes. All tracks and channels together.
inline bool parseMidi(const std::vector<unsigned char>& d, std::vector<FlNote>& out) {
    const auto be = [&](size_t i, int n) { unsigned v = 0; while (n--) v = v << 8 | (i < d.size() ? d[i] : 0), ++i; return v; };
    out.clear();
    if (d.size() < 14 || std::memcmp(&d[0], "MThd", 4)) return false;
    const unsigned ppq = be(12, 2);
    if (!ppq || (ppq & 0x8000)) return false;
    for (size_t i = 8 + be(4, 4); i + 8 <= d.size();) {
        const size_t size = std::min(size_t(be(i + 4, 4)), d.size() - i - 8), end = i + 8 + size;
        if (!std::memcmp(&d[i], "MTrk", 4)) {
            struct Held { unsigned at; int velocity; };
            std::map<int, std::vector<Held>> held;
            unsigned time = 0, status = 0;
            const auto length = [&](size_t& p) { unsigned v = 0; for (int k = 0; k < 4 && p < end; ++k) { const unsigned c = d[p++]; v = v << 7 | (c & 127); if (c < 128) break; } return v; };
            for (size_t p = i + 8; p < end;) {
                time += length(p);
                if (p >= end) break;
                if (d[p] & 0x80) status = d[p++];
                if (status == 0xFF) { ++p; const unsigned n = length(p); p += n; continue; }
                if (status == 0xF0 || status == 0xF7) { const unsigned n = length(p); p += n; continue; }
                const int type = status >> 4, n = type == 12 || type == 13 ? 1 : 2;
                if (type < 8 || p + n > end) break;
                const int a = d[p] & 127, b = n > 1 ? d[p + 1] & 127 : 0, id = (status & 15) << 8 | a;
                p += n;
                if (type == 9 && b) { const Held h = {time, b}; held[id].push_back(h); }
                else if ((type == 8 || type == 9) && !held[id].empty()) {
                    const Held h = held[id].front();
                    held[id].erase(held[id].begin());
                    const FlNote f = {double(h.at) / ppq, double(time - h.at) / ppq, a, h.velocity};
                    if (time > h.at) out.push_back(f);
                }
            }
        }
        i = end;
    }
    return true;
}

// What the pattern should hold after reading it from FL. FL decides where the
// notes are; lyrics come from the note with the same id, or else from the one in
// the same place. `lyricOf` may know notes copied from another VocalRoll.
template <class Lookup> Notes merge(const Notes& mine, const std::vector<FlNote>& fl, Lookup lyricOf) {
    Notes out;
    std::vector<char> used(mine.size(), 0);
    for (const FlNote& f : fl) {
        Note n(std::max(0, int(f.start * kPPQ + 0.5)), std::max(1, int(f.len * kPPQ + 0.5)), std::max(0, std::min(127, f.key)));
        const int id = idFromVelocity(f.velocity);
        int best = -1;
        for (int pass = 0; pass < 3 && best < 0; ++pass)
            for (int i = 0; i < int(mine.size()) && best < 0; ++i) {
                const Note& m = mine[i];
                if (used[i]) continue;
                if (pass == 0 ? m.id == id && m.samePlace(n) : pass == 1 ? m.start == n.start && m.key == n.key : m.id == id && m.key == n.key && m.len == n.len) best = i;
            }
        if (best >= 0) { used[best] = 1; n.lyric = mine[best].lyric; n.id = mine[best].id; }
        else n.lyric = lyricOf(n.key, id, n.len);
        out.push_back(n);
    }
    tidy(out);
    return out;
}

} // namespace vr
