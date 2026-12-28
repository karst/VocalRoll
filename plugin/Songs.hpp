// Reading and writing songs of other vocal editors:
//   .ust (UTAU), .vsqx (Vocaloid 3 and 4), .vpr (Vocaloid 5 and 6)
#pragma once
#include "Model.hpp"
#include "Text.hpp"
#include <cmath>
#include <map>
#include <memory>
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#include "dgl/src/nanovg/stb_image.h" // only for unpacking .vpr files, which are zips
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace vr {

struct Track { std::string name; Notes notes; };
struct Song { double bpm = 0; std::vector<Track> tracks; std::string error; };

constexpr int kFilePPQ = 480; // all these formats count 480 ticks per beat
inline int fromFile(double t) { return int(std::floor(t * kPPQ / kFilePPQ + 0.5)); }

// ---- .ust
inline Song readUst(const std::string& text) {
    Song song;
    Track track;
    bool isNote = false;
    double pos = 0, length = 0;
    int key = -1;
    std::string lyric;
    const auto flush = [&]() {
        if (!isNote) return;
        if (key >= 0 && key < 128 && length > 0 && !lyric.empty() && lyric != "R" && lyric != "r") {
            const int a = fromFile(pos), b = fromFile(pos + length);
            if (b > a) track.notes.push_back(Note(a, b - a, key, false, lyric));
        }
        pos += length;
        isNote = false; length = 0; key = -1; lyric.clear();
    };
    for (const std::string& l : lines(text)) {
        if (l[0] == '[') {
            flush();
            isNote = l.size() > 2 && l[1] == '#' && l[2] >= '0' && l[2] <= '9';
            continue;
        }
        const size_t eq = l.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = l.substr(0, eq), v = l.substr(eq + 1);
        if (k == "Tempo" && song.bpm == 0) song.bpm = std::atof(v.c_str());
        else if (k == "ProjectName" || k == "TrackName") track.name = v;
        if (!isNote) continue;
        if (k == "Length") length = std::max(0., std::atof(v.c_str()));
        else if (k == "NoteNum") key = std::atoi(v.c_str());
        else if (k == "Lyric") lyric = trim(v);
    }
    flush();
    song.tracks.push_back(track);
    return song;
}

// ---- .vsqx: just enough XML for these files
struct Xml {
    const std::string& s;
    // Finds <tag ...>...</tag> between from and to; returns false when there are no more.
    bool next(const std::string& tag, size_t& from, size_t to, size_t& a, size_t& b) const {
        while (true) {
            const size_t p = s.find("<" + tag, from);
            if (p == std::string::npos || p >= to) return false;
            const char c = s[std::min(s.size() - 1, p + 1 + tag.size())];
            from = p + 1;
            if (c != '>' && c != ' ' && c != '/' && c != '\t' && c != '\r' && c != '\n') continue;
            const size_t open = s.find('>', p);
            if (open == std::string::npos) return false;
            if (s[open - 1] == '/') { from = open; continue; }
            const size_t close = s.find("</" + tag + ">", open);
            if (close == std::string::npos || close > to) return false;
            a = open + 1; b = close; from = close;
            return true;
        }
    }
    std::string text(const std::string& tag, size_t from, size_t to) const {
        size_t a, b;
        if (!next(tag, from, to, a, b)) return "";
        std::string v = trim(s.substr(a, b - a));
        if (v.compare(0, 9, "<![CDATA[") == 0) return v.substr(9, v.size() - 12);
        static const char* const e[][2] = {{"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&apos;", "'"}, {"&amp;", "&"}};
        for (const auto& r : e) for (size_t p = 0; (p = v.find(r[0], p)) != std::string::npos; ++p) v.replace(p, std::strlen(r[0]), r[1]);
        return v;
    }
    double number(const std::string& tag, size_t from, size_t to) const { return std::atof(text(tag, from, to).c_str()); }
};

struct RawNote { double pos, length; int key; std::string lyric; };
// Drops empty bars at the start, so the song begins in the first bar of the pattern.
inline void addTracks(Song& song, const std::vector<std::pair<std::string, std::vector<RawNote>>>& raw) {
    double first = 1e18;
    for (const auto& t : raw) for (const RawNote& n : t.second) first = std::min(first, n.pos);
    first = std::floor(first / (4 * kFilePPQ)) * 4 * kFilePPQ;
    for (const auto& t : raw) {
        Track out;
        out.name = t.first;
        for (const RawNote& n : t.second) {
            const int a = fromFile(n.pos - first), b = fromFile(n.pos + n.length - first);
            if (n.key >= 0 && n.key < 128 && b > a) out.notes.push_back(Note(a, b - a, n.key, false, n.lyric.empty() ? "a" : n.lyric));
        }
        if (!out.notes.empty()) song.tracks.push_back(out);
    }
}

inline Song readVsqx(const std::string& text) {
    Song song;
    const Xml x = {text};
    const bool v3 = text.find("<vsq3") != std::string::npos;
    if (!v3 && text.find("<vsq4") == std::string::npos) { song.error = "This doesn't look like a Vocaloid 3 or 4 file."; return song; }
    const char* const part = v3 ? "musicalPart" : "vsPart", *const pos = v3 ? "posTick" : "t", *const dur = v3 ? "durTick" : "dur",
              *const num = v3 ? "noteNum" : "n", *const lyric = v3 ? "lyric" : "y", *const name = v3 ? "trackName" : "name";
    size_t at = 0, a, b;
    if (x.next("tempo", at, text.size(), a, b)) song.bpm = x.number(v3 ? "bpm" : "v", a, b) / 100;
    std::vector<std::pair<std::string, std::vector<RawNote>>> raw;
    size_t ti = 0, ta, tb;
    while (x.next("vsTrack", ti, text.size(), ta, tb)) {
        raw.push_back(std::make_pair(x.text(name, ta, tb), std::vector<RawNote>()));
        size_t pi = ta, pa, pb;
        while (x.next(part, pi, tb, pa, pb)) {
            const double start = x.number(pos, pa, pb);
            size_t ni = pa, na, nb;
            while (x.next("note", ni, pb, na, nb))
                raw.back().second.push_back({start + x.number(pos, na, nb), x.number(dur, na, nb), int(x.number(num, na, nb)), x.text(lyric, na, nb)});
        }
    }
    addTracks(song, raw);
    return song;
}

// ---- .vpr: a zip with JSON inside
struct Json {
    enum Type { Null, Number, Text, List, Object } type = Null;
    double number = 0;
    std::string text;
    std::vector<Json> list;
    std::map<std::string, Json> fields;
    const Json& operator[](const char* k) const { static const Json none; const auto it = fields.find(k); return it == fields.end() ? none : it->second; }

    static bool parse(const char*& p, const char* end, Json& out, int depth = 0) {
        const auto space = [&]() { while (p < end && std::strchr(" \t\r\n", *p) && *p) ++p; };
        space();
        if (p >= end || depth > 64) return false;
        if (*p == '{' || *p == '[') {
            const bool object = *p++ == '{';
            const char close = object ? '}' : ']';
            out.type = object ? Object : List;
            for (space(); p < end && *p != close;) {
                Json key, value;
                if (object) {
                    if (!parse(p, end, key, depth + 1) || key.type != Text) return false;
                    space();
                    if (p >= end || *p++ != ':') return false;
                }
                if (!parse(p, end, value, depth + 1)) return false;
                if (object) out.fields[key.text] = value; else out.list.push_back(value);
                space();
                if (p < end && *p == ',') { ++p; space(); }
                else if (p >= end || *p != close) return false;
            }
            return p < end && *p++ == close;
        }
        if (*p == '"') {
            out.type = Text;
            for (++p; p < end && *p != '"'; ++p) {
                if (*p != '\\') { out.text += *p; continue; }
                if (++p >= end) return false;
                if (*p != 'u') { static const char from[] = "nrtbf", to[] = "\n\r\t\b\f"; const char* const f = std::strchr(from, *p); out.text += f && *p ? to[f - from] : *p; continue; }
                unsigned u = 0;
                if (end - p < 5 || std::sscanf(p + 1, "%4x", &u) != 1) return false;
                p += 4;
                if (u < 0x80) out.text += char(u);
                else if (u < 0x800) { out.text += char(0xC0 | u >> 6); out.text += char(0x80 | (u & 63)); }
                else { out.text += char(0xE0 | u >> 12); out.text += char(0x80 | (u >> 6 & 63)); out.text += char(0x80 | (u & 63)); }
            }
            return p < end && *p++ == '"';
        }
        const char* const s = p;
        while (p < end && !std::strchr(",]} \t\r\n", *p)) ++p;
        if (p == s) return false;
        out.type = (*s >= '0' && *s <= '9') || *s == '-' ? Number : Null; // true/false/null aren't needed
        out.number = std::atof(std::string(s, p).c_str());
        return true;
    }
};

inline bool unzip(const Bytes& z, const std::string& wanted, std::string& out) {
    const auto u16 = [&](size_t i) { return i + 2 <= z.size() ? unsigned(z[i] | z[i + 1] << 8) : 0u; };
    const auto u32 = [&](size_t i) { return u16(i) | u16(i + 2) << 16; };
    if (z.size() < 22) return false;
    size_t e = z.size() - 22;
    while (e && u32(e) != 0x06054b50) --e;
    if (u32(e) != 0x06054b50) return false;
    size_t p = u32(e + 16);
    for (unsigned i = 0, n = u16(e + 10); i < n && u32(p) == 0x02014b50; ++i) {
        const unsigned method = u16(p + 10), packed = u32(p + 20), nameLen = u16(p + 28), head = u32(p + 42);
        if (p + 46 + nameLen > z.size()) return false;
        std::string name(z.begin() + p + 46, z.begin() + p + 46 + nameLen);
        std::replace(name.begin(), name.end(), '\\', '/');
        if (name == wanted) {
            const size_t data = size_t(head) + 30 + u16(head + 26) + u16(head + 28);
            if (data > z.size() || packed > z.size() - data) return false;
            const char* const src = reinterpret_cast<const char*>(z.data() + data);
            if (method == 0) { out.assign(src, packed); return true; }
            if (method != 8) return false;
            int size = 0;
            char* const r = stbi_zlib_decode_malloc_guesssize_headerflag(src, int(packed), 1 << 20, &size, 0);
            if (!r) return false;
            out.assign(r, size);
            std::free(r);
            return true;
        }
        p += 46 + nameLen + u16(p + 30) + u16(p + 32);
    }
    return false;
}

inline Song readVpr(const Bytes& file) {
    Song song;
    std::string text;
    Json j;
    if (!unzip(file, "Project/sequence.json", text)) { song.error = "This doesn't look like a Vocaloid 5 or 6 file."; return song; }
    const char* p = text.data();
    if (!Json::parse(p, p + text.size(), j)) { song.error = "This Vocaloid file couldn't be read."; return song; }
    const Json& tempo = j["masterTrack"]["tempo"];
    if (!tempo["events"].list.empty()) song.bpm = tempo["events"].list[0]["value"].number / 100;
    std::vector<std::pair<std::string, std::vector<RawNote>>> raw;
    for (const Json& t : j["tracks"].list) {
        raw.push_back(std::make_pair(t["name"].text, std::vector<RawNote>()));
        for (const Json& part : t["parts"].list)
            for (const Json& n : part["notes"].list)
                raw.back().second.push_back({part["pos"].number + n["pos"].number, n["duration"].number, int(n["number"].number), n["lyric"].text});
    }
    addTracks(song, raw);
    return song;
}

inline Song readSong(const std::string& path) {
    Song song;
    Bytes b;
    const std::string ext = lower(path.substr(std::min(path.size(), path.find_last_of('.'))));
    if (!readFile(path, b)) { song.error = "Couldn't open that file."; return song; }
    if (ext == ".ust") song = readUst(decodeText(b));
    else if (ext == ".vsqx") song = readVsqx(decodeText(b));
    else if (ext == ".vpr") song = readVpr(b);
    else { song.error = "Choose a .ust, .vsqx or .vpr file."; return song; }
    for (Track& t : song.tracks) tidy(t.notes);
    song.tracks.erase(std::remove_if(song.tracks.begin(), song.tracks.end(), [](const Track& t) { return t.notes.empty(); }), song.tracks.end());
    if (song.tracks.empty() && song.error.empty()) song.error = "There are no notes in that file.";
    return song;
}

// ---- writing. Both formats sing one note at a time.
inline Notes oneVoice(Notes ns) {
    tidy(ns);
    Notes out;
    for (const Note& n : ns) {
        if (!out.empty() && n.start == out.back().start) continue;
        if (!out.empty() && n.start < out.back().start + out.back().len) out.back().len = n.start - out.back().start;
        out.push_back(n);
    }
    return out;
}

inline std::string writeUst(const Notes& notes, double bpm) {
    std::string out;
    char b[64];
    std::snprintf(b, sizeof b, "[#VERSION]\r\nUST Version1.2\r\n[#SETTING]\r\nTempo=%.2f\r\nTracks=1\r\n", bpm);
    out = b;
    int index = 0, pos = 0;
    const auto note = [&](int len, const std::string& lyric, int key) {
        std::snprintf(b, sizeof b, "[#%04d]\r\nLength=%d\r\nLyric=", index++, len * kFilePPQ / kPPQ);
        out += b + lyric + "\r\nNoteNum=" + std::to_string(key) + "\r\nPreUtterance=\r\n";
    };
    for (const Note& n : oneVoice(notes)) {
        if (n.start > pos) note(n.start - pos, "R", 60);
        note(n.len, isHold(n.lyric) ? "ー" : n.lyric, n.key);
        pos = n.start + n.len;
    }
    return toSjis(out + "[#TRACKEND]\r\n");
}

// Vocaloid also stores how a lyric is pronounced. Known for Japanese syllables;
// other lyrics need Vocaloid's own dictionary.
inline std::string phonemes(const std::string& lyric) {
    std::string l = latinOf(lyric);
    if (isHold(lyric)) return "-";
    if (l.empty()) return "a";
    if (l == "n") return "N\\";
    if (l == "wo") l = "o";
    static const char* const c[][3] = { // latin, before a u e o, before i
        {"ky","k'","k'"},{"gy","g'","g'"},{"sh","S","S"},{"ch","tS","tS"},{"ts","ts","ts"},{"ny","J","J"},{"hy","C","C"},{"by","b'","b'"},
        {"py","p'","p'"},{"my","m'","m'"},{"ry","4'","4'"},{"k","k","k'"},{"g","g","g'"},{"s","s","s"},{"z","dz","dz"},{"j","dZ","dZ"},{"t","t","t'"},
        {"d","d","d'"},{"n","n","J"},{"h","h","C"},{"f","p\\","p\\'"},{"b","b","b'"},{"p","p","p'"},{"m","m","m'"},{"y","j","j"},{"r","4","4'"},{"w","w","w"},{"v","b","b'"}};
    std::string vowel = l.substr(l.size() - 1), lead;
    const std::string cons = l.substr(0, l.size() - 1);
    for (const auto& r : c) if (cons == r[0]) { lead = std::string(vowel == "i" ? r[2] : r[1]) + " "; break; }
    return lead + (vowel == "u" ? "M" : vowel);
}

inline std::string writeVsqx(const Notes& notes, double bpm, const std::string& name) {
    const auto cdata = [](std::string s) { for (size_t p; (p = s.find("]]>")) != std::string::npos;) s.erase(p, 3); return "<![CDATA[" + s + "]]>"; };
    const Notes ns = oneVoice(notes);
    const auto ticks = [](int t) { return std::to_string(t * kFilePPQ / kPPQ); };
    const int end = ns.empty() ? 384 : (ns.back().start + ns.back().len + 383) / 384 * 384;
    std::string o = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"no\"?>\r\n"
        "<vsq3 xmlns=\"http://www.yamaha.co.jp/vocaloid/schema/vsq3/\" xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\" "
        "xsi:schemaLocation=\"http://www.yamaha.co.jp/vocaloid/schema/vsq3/ vsq3.xsd\">\r\n"
        "<vender>" + cdata("Yamaha corporation") + "</vender><version>" + cdata("3.0.0.11") + "</version>\r\n"
        "<vVoiceTable><vVoice><vBS>0</vBS><vPC>0</vPC><compID>" + cdata("BCXDC6CZLSZHZCB4") + "</compID><vVoiceName>" + cdata("VY2V3") + "</vVoiceName>"
        "<vVoiceParam><bre>0</bre><bri>0</bri><cle>0</cle><gen>0</gen><ope>0</ope></vVoiceParam></vVoice></vVoiceTable>\r\n"
        "<mixer><masterUnit><outDev>0</outDev><retLevel>0</retLevel><vol>0</vol></masterUnit>"
        "<vsUnit><vsTrackNo>0</vsTrackNo><inGain>0</inGain><sendLevel>-898</sendLevel><sendEnable>0</sendEnable><mute>0</mute><solo>0</solo><pan>64</pan><vol>0</vol></vsUnit>"
        "<seUnit><inGain>0</inGain><sendLevel>-898</sendLevel><sendEnable>0</sendEnable><mute>0</mute><solo>0</solo><pan>64</pan><vol>0</vol></seUnit>"
        "<karaokeUnit><inGain>0</inGain><mute>0</mute><solo>0</solo><vol>-129</vol></karaokeUnit></mixer>\r\n"
        "<masterTrack><seqName>" + cdata(name) + "</seqName><comment>" + cdata("Made with VocalRoll") + "</comment><resolution>480</resolution><preMeasure>4</preMeasure>"
        "<timeSig><posMes>0</posMes><nume>4</nume><denomi>4</denomi></timeSig><tempo><posTick>0</posTick><bpm>" + std::to_string(int(bpm * 100 + 0.5)) + "</bpm></tempo></masterTrack>\r\n"
        "<vsTrack><vsTrackNo>0</vsTrackNo><trackName>" + cdata(name) + "</trackName><comment>" + cdata("Track") + "</comment>\r\n"
        "<musicalPart><posTick>7680</posTick><playTime>" + ticks(end) + "</playTime><partName>" + cdata(name) + "</partName><comment>" + cdata("New Musical Part") + "</comment>"
        "<stylePlugin><stylePluginID>" + cdata("ACA9C502-A04B-42b5-B2EB-5CEA36D16FCE") + "</stylePluginID><stylePluginName>" + cdata("VOCALOID2 Compatible Style") + "</stylePluginName><version>" + cdata("3.0.0.1") + "</version></stylePlugin>"
        "<partStyle><attr id=\"accent\">50</attr><attr id=\"bendDep\">8</attr><attr id=\"bendLen\">0</attr><attr id=\"decay\">50</attr><attr id=\"fallPort\">0</attr><attr id=\"opening\">127</attr><attr id=\"risePort\">0</attr></partStyle>"
        "<singer><posTick>0</posTick><vBS>0</vBS><vPC>0</vPC></singer>\r\n";
    for (const Note& n : ns)
        o += "<note><posTick>" + ticks(n.start) + "</posTick><durTick>" + ticks(n.len) + "</durTick><noteNum>" + std::to_string(n.key) + "</noteNum><velocity>64</velocity><lyric>"
            + cdata(isHold(n.lyric) ? "-" : n.lyric) + "</lyric><phnms>" + cdata(phonemes(n.lyric)) + "</phnms>"
            "<noteStyle><attr id=\"accent\">50</attr><attr id=\"bendDep\">8</attr><attr id=\"bendLen\">0</attr><attr id=\"decay\">50</attr><attr id=\"fallPort\">0</attr>"
            "<attr id=\"opening\">127</attr><attr id=\"risePort\">0</attr><attr id=\"vibLen\">0</attr><attr id=\"vibType\">0</attr></noteStyle></note>\r\n";
    return o + "</musicalPart></vsTrack>\r\n<seTrack></seTrack><karaokeTrack></karaokeTrack><aux><auxID>" + cdata("AUX_VST_HOST_CHUNK_INFO") + "</auxID><content>" + cdata("VlNDSwAAAAADAAAA") + "</content></aux></vsq3>\r\n";
}

} // namespace vr
