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

} // namespace vr
