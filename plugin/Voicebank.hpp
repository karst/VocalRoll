// UTAU voicebanks: a folder of recordings plus oto.ini files that say where
// each syllable is and how it should be joined to the one before it.
#pragma once
#include "Text.hpp"
#include "Zip.hpp"
#include <cmath>
#ifndef _WIN32
#include <dirent.h>
#include <sys/stat.h>
#else
#include <shlobj.h>
#endif
#include <map>
#include <memory>

namespace vr {

struct Sample {            // one recording, analysed once
    std::vector<float> data;
    double rate = 44100;
    struct Mark { float pos, period; bool voiced; };
    std::vector<Mark> marks; // one per vocal-cord pulse, or every 5 ms without voice
    float gain = 1;
};

struct Oto { std::string file; double offset, fixed, cutoff, pre, overlap; }; // times in ms

inline bool readWav(const std::string& path, Sample& out) {
    Bytes b;
    if (!readFile(path, b) || b.size() < 44 || std::memcmp(&b[0], "RIFF", 4) || std::memcmp(&b[8], "WAVE", 4)) return false;
    const auto u16 = [&](size_t i) { return unsigned(b[i] | b[i + 1] << 8); };
    const auto u32 = [&](size_t i) { return u16(i) | u16(i + 2) << 16; };
    unsigned format = 0, channels = 0, bits = 0;
    for (size_t i = 12; i + 8 <= b.size();) {
        size_t size = u32(i + 4);
        const size_t body = i + 8;
        if (size > b.size() - body) size = b.size() - body; // some recorders leave the size wrong
        if (!std::memcmp(&b[i], "fmt ", 4) && size >= 16) {
            format = u16(body); channels = u16(body + 2); out.rate = u32(body + 4); bits = u16(body + 14);
            if (format == 0xFFFE && size >= 26) format = u16(body + 24);
        } else if (!std::memcmp(&b[i], "data", 4)) {
            const unsigned bytes = bits / 8, frame = bytes * channels;
            if (!frame || out.rate < 4000 || !(format == 1 || (format == 3 && bits == 32)) || bits % 8 || bits > 32) return false;
            out.data.resize(size / frame);
            for (size_t f = 0; f < out.data.size(); ++f) {
                float sum = 0;
                for (unsigned c = 0; c < channels; ++c) {
                    const size_t p = body + f * frame + c * bytes;
                    if (format == 3) { float v; const unsigned u = u32(p); std::memcpy(&v, &u, 4); sum += std::isfinite(v) ? v : 0; }
                    else if (bytes == 1) sum += (int(b[p]) - 128) / 128.f;
                    else { unsigned u = 0; for (unsigned k = 0; k < bytes; ++k) u |= unsigned(b[p + k]) << (8 * (4 - bytes + k)); sum += int(u) / 2147483648.f; }
                }
                out.data[f] = sum / channels;
            }
            return !out.data.empty();
        }
        i = body + size + (size & 1);
    }
    return false;
}

// Pitch per 5 ms frame, 0 where there is no voice (after YIN: the lag at which
// the sound looks most like itself).
inline std::vector<float> trackPitch(const Sample& s) {
    const int dec = std::max(1, int(s.rate / 11000));
    const double rate = s.rate / dec;
    std::vector<float> x(s.data.size() / dec);
    for (size_t i = 0; i < x.size(); ++i) {
        float a = 0;
        for (int k = 0; k < dec; ++k) a += s.data[i * dec + k];
        x[i] = a / dec;
    }
    const int hop = int(rate * 0.005), win = int(rate * 0.025), lo = int(rate / 900), hi = int(rate / 70);
    std::vector<float> f0, score, d(hi + 2);
    float peak = 0;
    for (float v : x) peak = std::max(peak, std::abs(v));
    double fromHz = 70, toHz = 900;
    for (int pass = 0; pass < 2; ++pass) {
        f0.clear();
        for (size_t c = 0; c < x.size(); c += hop) {
            const long a = long(c) - (win + hi) / 2;
            float hz = 0;
            if (a >= 0 && a + win + hi + 1 < long(x.size())) {
                float energy = 0;
                for (int i = 0; i < win; ++i) energy += x[a + i] * x[a + i];
                if (std::sqrt(energy / win) > peak * 0.02f) {
                    double sum = 0;
                    d[0] = 1;
                    for (int t = 1; t <= hi + 1; ++t) {
                        double e = 0;
                        for (int i = 0; i < win; ++i) { const float q = x[a + i] - x[a + i + t]; e += q * q; }
                        sum += e;
                        d[t] = sum > 0 ? float(e * t / sum) : 1;
                    }
                    const int from = std::max(lo, int(rate / toHz)), to = std::min(hi, int(rate / fromHz));
                    int best = -1;
                    for (int t = from; t <= to; ++t)
                        if (d[t] < 0.15f) { while (t < to && d[t + 1] < d[t]) ++t; best = t; break; }
                    if (best < 0) { best = from; for (int t = from; t <= to; ++t) if (d[t] < d[best]) best = t; if (d[best] > 0.35f) best = -1; }
                    if (best > 0) {
                        const float l = d[best - 1], m = d[best], r = d[best + 1], q = l - 2 * m + r;
                        hz = float(rate / (best + (q > 1e-9f ? 0.5f * (l - r) / q : 0)));
                    }
                }
            }
            f0.push_back(hz);
        }
        // Voicebanks are recorded on one note, so the second pass only looks near the usual pitch.
        std::vector<float> v;
        for (float h : f0) if (h > 0) v.push_back(h);
        if (v.size() < 4) break;
        std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
        fromHz = v[v.size() / 2] / 1.6; toHz = v[v.size() / 2] * 1.6;
    }
    std::vector<float> out = f0; // single odd frames are mistakes
    for (size_t i = 1; i + 1 < f0.size(); ++i) {
        const float a = f0[i - 1], b = f0[i], c = f0[i + 1];
        out[i] = std::max(std::min(a, b), std::min(std::max(a, b), c));
    }
    for (size_t i = 0; i < out.size(); ++i) { // bridge gaps of up to 25 ms inside a vowel
        if (out[i] > 0 || i == 0 || out[i - 1] <= 0) continue;
        size_t e = i;
        while (e < out.size() && out[e] <= 0) ++e;
        if (e < out.size() && e - i <= 5 && std::abs(out[e] / out[i - 1] - 1) < 0.1f)
            for (size_t k = i; k < e; ++k) out[k] = out[i - 1] + (out[e] - out[i - 1]) * float(k - i + 1) / float(e - i + 1);
    }
    return out;
}

inline void analyse(Sample& s) {
    const std::vector<float> f0 = trackPitch(s);
    const int n = int(s.data.size());
    const double hop = s.rate * 0.005;
    const auto pitchAt = [&](double p) { const int i = int(p / hop + 0.5); return i >= 0 && i < int(f0.size()) ? f0[i] : 0.f; };
    // smooth over about 1 ms, so that the strongest pulse is easy to find
    const int w = std::max(1, int(s.rate * 0.0005));
    std::vector<float> y(n);
    double acc = 0;
    for (int i = 0; i < n + w; ++i) {
        if (i < n) acc += s.data[i];
        if (i - 2 * w - 1 >= 0) acc -= s.data[i - 2 * w - 1];
        if (i - w >= 0) y[i - w] = float(acc);
    }
    float hiPeak = 0, loPeak = 0;
    for (float v : y) { hiPeak = std::max(hiPeak, v); loPeak = std::min(loPeak, v); }
    const float sign = hiPeak >= -loPeak ? 1.f : -1.f;
    const auto strongest = [&](double from, double to) {
        int best = std::max(0, int(from));
        for (int i = best; i <= std::min(n - 1, int(to)); ++i) if (sign * y[i] > sign * y[best]) best = i;
        return best;
    };
    // The next pulse is where the sound looks most like the last one. Its highest
    // peak alone may jump to another ripple, which would be heard as a click.
    const auto mostAlike = [&](int m, double T) {
        const int half = int(T / 2), lo = int(m + 0.85 * T), hi = int(m + 1.15 * T + 1), step = std::max(1, int(s.rate / 22050));
        if (m - half < 0 || hi + half >= n) return int(m + T);
        int best = int(m + T);
        double top = -1;
        for (int c = lo; c <= hi; ++c) {
            double xy = 0, yy = 1e-12;
            for (int i = -half; i <= half; i += step) { xy += y[m + i] * y[c + i]; yy += y[c + i] * y[c + i]; }
            const double like = xy / std::sqrt(yy);
            if (like > top) { top = like; best = c; }
        }
        return best;
    };
    bool was = false;
    int last = 0;
    for (double p = 0; p < n;) {
        const float hz = pitchAt(p);
        if (hz > 0) {
            const double T = s.rate / hz;
            const int m = was ? mostAlike(last, T) : strongest(p, p + T);
            if (m >= n) break;
            last = m;
            s.marks.push_back({float(m), float(T), true});
            p = std::max(m + T, p + 1);
        } else {
            s.marks.push_back({float(p), float(hop), false});
            p += hop;
        }
        was = hz > 0;
    }
    // even out loudness between recordings
    double sum = 0; int count = 0;
    for (const Sample::Mark& m : s.marks) if (m.voiced) {
        const int a = std::max(0, int(m.pos - m.period / 2)), b = std::min(n, int(m.pos + m.period / 2));
        double e = 0;
        for (int i = a; i < b; ++i) e += s.data[i] * s.data[i];
        sum += std::sqrt(e / std::max(1, b - a)); ++count;
    }
    if (count) s.gain = std::max(0.3f, std::min(6.f, float(0.12 / std::max(1e-4, sum / count))));
}

inline int keyFromName(const std::string& s) { // "C#4" -> 61 (UTAU calls MIDI 60 C4)
    static const int base[] = {9, 11, 0, 2, 4, 5, 7};
    if (s.size() < 2 || s[0] < 'A' || s[0] > 'G') return -1;
    const bool sharp = s[1] == '#';
    return base[s[0] - 'A'] + sharp + 12 * (std::atoi(s.c_str() + 1 + sharp) + 1);
}

inline std::vector<std::string> foldersIn(const std::string& dir) {
    std::vector<std::string> out;
#ifdef _WIN32
    WIN32_FIND_DATAW f;
    const HANDLE h = FindFirstFileW(widen(dir + "/*").c_str(), &f);
    if (h == INVALID_HANDLE_VALUE) return out;
    do if ((f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && f.cFileName[0] != L'.') out.push_back(narrow(f.cFileName));
    while (FindNextFileW(h, &f));
    FindClose(h);
#else
    if (DIR* const d = opendir(dir.c_str())) {
        while (const dirent* const e = readdir(d)) if (e->d_type == DT_DIR && e->d_name[0] != '.') out.push_back(e->d_name);
        closedir(d);
    }
#endif
    std::sort(out.begin(), out.end());
    return out;
}
inline void makeFolder(const std::string& path) { // one level
#ifdef _WIN32
    CreateDirectoryW(widen(path).c_str(), nullptr);
#else
    mkdir(path.c_str(), 0755);
#endif
}

// ---- voicebanks that came as a ZIP are unpacked here, one folder each
inline std::string library() {
#ifdef _WIN32
    wchar_t buf[MAX_PATH] = L"";
    if (SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, buf) != S_OK) return "";
    const std::string root = narrow(buf) + "/VocalRoll";
#else
    const char* const home = std::getenv("VR_LIBRARY");
    const std::string root = home ? home : "/tmp/vocalroll-library";
#endif
    makeFolder(root);
    makeFolder(root + "/Voicebanks");
    return root + "/Voicebanks";
}
inline bool isZip(const std::string& path) { return path.size() > 4 && lower(path.substr(path.size() - 4)) == ".zip"; }

// A name from inside a ZIP must stay inside the folder and be allowed by Windows.
inline bool safeName(const std::string& n) {
    if (n.empty() || n[0] == '/' || n.find_first_of(":*?\"<>|") != std::string::npos) return false;
    for (unsigned char c : n) if (c < 32) return false;
    for (size_t i = 0; i <= n.size();) {
        const size_t e = std::min(n.find('/', i), n.size());
        const std::string part = n.substr(i, e - i);
        if (part == ".." || part == "." || (!part.empty() && (part.back() == '.' || part.back() == ' '))) return false;
        i = e + 1;
    }
    return true;
}
// Unpacks once; after that the ZIP is no longer needed. Returns "" on failure.
inline std::string unpack(const std::string& zipPath) {
    const size_t cut = zipPath.find_last_of("/\\");
    std::string stem = zipPath.substr(cut == std::string::npos ? 0 : cut + 1);
    stem.resize(stem.size() - 4);
    while (!stem.empty() && (stem.back() == '.' || stem.back() == ' ')) stem.pop_back();
    const std::string root = library(), to = root + "/" + stem, mark = to + "/vocalroll-unpacked.txt";
    if (root.empty() || stem.empty()) return "";
    Bytes done, data;
    const bool have = readFile(mark, done);
    if (!readFile(zipPath, data, size_t(1) << 30)) return have ? to : "";
    const std::string stamp = std::to_string(data.size());
    if (have && std::string(done.begin(), done.end()) == stamp) return to;
    const Zip zip(data);
    makeFolder(to);
    int files = 0;
    std::string content;
    for (const Zip::Entry& e : zip.entries) {
        if (!safeName(e.name)) continue;
        for (size_t p = e.name.find('/'); p != std::string::npos; p = e.name.find('/', p + 1)) makeFolder(to + "/" + e.name.substr(0, p));
        if (e.name.back() == '/') continue;
        if (!zip.read(e, content) || !saveFile(to + "/" + e.name, content)) return "";
        ++files;
    }
    return files && saveFile(mark, stamp) ? to : "";
}

class Voicebank {
public:
    std::string folder, name;
    std::map<std::string, Oto> sounds;
    std::string prefix[128], suffix[128];

    static std::shared_ptr<Voicebank> load(std::string folder) {
        std::shared_ptr<Voicebank> v(new Voicebank);
        if (isZip(folder)) folder = unpack(folder);
        if (folder.empty()) return v;
        while (folder.size() > 3 && (folder.back() == '/' || folder.back() == '\\')) folder.pop_back();
        folder = mainFolder(folder);
        v->folder = folder;
        const size_t cut = folder.find_last_of("/\\");
        v->name = cut == std::string::npos ? folder : folder.substr(cut + 1);
        Bytes b;
        const std::string named = nameOf(folder);
        if (!named.empty()) v->name = named;
        if (readFile(folder + "/prefix.map", b))
            for (const std::string& l : lines(decodeText(b))) {
                const size_t t1 = l.find('\t'), t2 = t1 == std::string::npos ? t1 : l.find('\t', t1 + 1);
                const int k = keyFromName(l);
                if (t2 == std::string::npos || k < 0 || k > 127) continue;
                v->prefix[k] = trim(l.substr(t1 + 1, t2 - t1 - 1));
                v->suffix[k] = trim(l.substr(t2 + 1));
            }
        v->scan(folder, 0);
        return v;
    }

    // The folder with character.txt, which may be one or two levels down.
    static std::string mainFolder(const std::string& folder, int depth = 0) {
        Bytes b;
        if (readFile(folder + "/character.txt", b) || readFile(folder + "/oto.ini", b)) return folder;
        if (depth < 2) for (const std::string& d : foldersIn(folder)) {
            const std::string f = mainFolder(folder + "/" + d, depth + 1);
            if (readFile(f + "/character.txt", b)) return f;
        }
        return folder;
    }
    static std::string nameOf(const std::string& folder) {
        Bytes b;
        if (readFile(folder + "/character.txt", b))
            for (const std::string& l : lines(decodeText(b)))
                if (lower(l).compare(0, 5, "name=") == 0) return trim(l.substr(5));
        return "";
    }

    // The best sound for a lyric, given the vowel sung just before it ("" after a rest).
    const Oto* find(const std::string& lyric, const std::string& before, int key) const {
        std::vector<std::string> forms(1, lyric);
        const std::string k = kanaOf(lyric), l = latinOf(lyric);
        if (!k.empty() && k != lyric) forms.push_back(k);
        if (!l.empty() && l != lyric) forms.push_back(l);
        key = std::max(0, std::min(127, key));
        for (int plain = 0; plain < 2; ++plain) {
            const std::string pre = plain ? "" : prefix[key], suf = plain ? "" : suffix[key];
            if (plain && prefix[key].empty() && suffix[key].empty()) break;
            // "a か" is か sung after an a, "* あ" is あ after any vowel, "- か" starts a phrase
            for (const std::string& lead : {before.empty() ? std::string("- ") : before + " ", before.empty() ? std::string("- ") : std::string("* "), std::string(), std::string("- ")})
                for (const std::string& f : forms) {
                    const auto it = sounds.find(pre + lead + f + suf);
                    if (it != sounds.end()) return &it->second;
                }
        }
        return nullptr;
    }
    const Sample* sample(const std::string& file) { // singing thread only
        std::unique_ptr<Sample>& s = samples[file];
        if (!s) {
            s.reset(new Sample);
            if (readWav(file, *s)) analyse(*s);
        }
        return s->data.empty() ? nullptr : s.get();
    }

private:
    std::map<std::string, std::unique_ptr<Sample>> samples;

    void scan(const std::string& dir, int depth) {
        Bytes b;
        if (readFile(dir + "/oto.ini", b))
            for (const std::string& l : lines(decodeText(b))) {
                const size_t eq = l.find('=');
                if (eq == std::string::npos) continue;
                std::vector<std::string> f;
                for (size_t i = eq + 1; f.size() < 6;) {
                    const size_t c = std::min(l.find(',', i), l.size());
                    f.push_back(l.substr(i, c - i));
                    if (c == l.size()) break;
                    i = c + 1;
                }
                f.resize(6);
                const auto num = [&](int i) { const double d = std::atof(f[i].c_str()); return std::isfinite(d) ? d : 0; };
                const std::string file = trim(l.substr(0, eq));
                const Oto o = {dir + "/" + file, num(1), num(2), num(3), num(4), num(5)};
                const std::string alias = trim(f[0]), stem = file.substr(0, file.find_last_of('.'));
                if (!alias.empty()) sounds.insert(std::make_pair(alias, o));
                sounds.insert(std::make_pair(stem, o));
            }
        if (depth >= 3) return;
        for (const std::string& d : foldersIn(dir)) scan(dir + "/" + d, depth + 1);
    }
};

} // namespace vr
