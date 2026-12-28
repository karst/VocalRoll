// Text handling: UTF-8, Shift-JIS (most UTAU files), files with any name, and
// Japanese syllables written in kana or in Latin letters.
#pragma once
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <iconv.h>
#endif

namespace vr {

typedef std::vector<unsigned char> Bytes;

#ifdef _WIN32
inline std::wstring widen(const std::string& s, unsigned cp = CP_UTF8) {
    std::wstring w(MultiByteToWideChar(cp, 0, s.data(), int(s.size()), nullptr, 0), 0);
    if (!w.empty()) MultiByteToWideChar(cp, 0, s.data(), int(s.size()), &w[0], int(w.size()));
    return w;
}
inline std::string narrow(const std::wstring& w, unsigned cp = CP_UTF8) {
    std::string s(WideCharToMultiByte(cp, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr), 0);
    if (!s.empty()) WideCharToMultiByte(cp, 0, w.data(), int(w.size()), &s[0], int(s.size()), nullptr, nullptr);
    return s;
}
inline std::string fromSjis(const std::string& s) { return narrow(widen(s, 932)); }
inline std::string toSjis(const std::string& s) { return narrow(widen(s), 932); }
inline FILE* openFile(const std::string& path, const char* mode) { return _wfopen(widen(path).c_str(), widen(mode).c_str()); }
#else
inline std::string convert(const std::string& s, const char* to, const char* from) {
    iconv_t c = iconv_open(to, from);
    std::string out(s.size() * 3 + 4, 0);
    char *in = const_cast<char*>(s.data()), *o = &out[0];
    size_t inLeft = s.size(), outLeft = out.size();
    while (inLeft && iconv(c, &in, &inLeft, &o, &outLeft) == size_t(-1) && inLeft) { ++in; --inLeft; if (outLeft) { *o++ = '?'; --outLeft; } }
    iconv_close(c);
    out.resize(out.size() - outLeft);
    return out;
}
inline std::string fromSjis(const std::string& s) { return convert(s, "UTF-8", "CP932"); }
inline std::string toSjis(const std::string& s) { return convert(s, "CP932", "UTF-8"); }
inline FILE* openFile(const std::string& path, const char* mode) { return std::fopen(path.c_str(), mode); }
#endif

inline bool readFile(const std::string& path, Bytes& out, size_t limit = 200u << 20) {
    FILE* const f = openFile(path, "rb");
    if (!f) return false;
    out.clear();
    unsigned char b[65536];
    size_t n;
    while ((n = std::fread(b, 1, sizeof b, f)) > 0 && out.size() < limit) out.insert(out.end(), b, b + n);
    std::fclose(f);
    return true;
}
inline bool saveFile(const std::string& path, const std::string& data) {
    FILE* const f = openFile(path, "wb");
    if (!f) return false;
    const bool ok = std::fwrite(data.data(), 1, data.size(), f) == data.size();
    return std::fclose(f) == 0 && ok;
}

inline bool isUtf8(const std::string& s) {
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = s[i];
        const int n = c < 0x80 ? 1 : c >= 0xC2 && c < 0xE0 ? 2 : c >= 0xE0 && c < 0xF0 ? 3 : c >= 0xF0 && c < 0xF5 ? 4 : 0;
        if (!n || i + n > s.size()) return false;
        for (int k = 1; k < n; ++k) if ((s[i + k] & 0xC0) != 0x80) return false;
        i += n;
    }
    return true;
}
inline std::string decodeText(const Bytes& b) {
    std::string s(b.begin(), b.end());
    if (s.compare(0, 3, "\xEF\xBB\xBF") == 0) return s.substr(3);
    return isUtf8(s) ? s : fromSjis(s);
}
inline std::vector<std::string> lines(const std::string& s) {
    std::vector<std::string> out;
    for (size_t i = 0; i < s.size();) {
        size_t e = s.find_first_of("\r\n", i);
        if (e == std::string::npos) e = s.size();
        if (e > i) out.push_back(s.substr(i, e - i));
        i = e + 1;
    }
    return out;
}
inline std::string trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
inline std::vector<std::string> letters(const std::string& s) { // one string per character
    std::vector<std::string> out;
    for (size_t i = 0; i < s.size();) {
        size_t n = 1;
        while (i + n < s.size() && (s[i + n] & 0xC0) == 0x80) ++n;
        out.push_back(s.substr(i, n));
        i += n;
    }
    return out;
}
inline std::string lower(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c += 32;
    return s;
}

// ---- kana
struct Syllable { const char *kana, *latin; };
inline const std::vector<Syllable>& syllables() {
    static const std::vector<Syllable> t = {
        {"あ","a"},{"い","i"},{"う","u"},{"え","e"},{"お","o"},
        {"か","ka"},{"き","ki"},{"く","ku"},{"け","ke"},{"こ","ko"},{"きゃ","kya"},{"きゅ","kyu"},{"きょ","kyo"},
        {"が","ga"},{"ぎ","gi"},{"ぐ","gu"},{"げ","ge"},{"ご","go"},{"ぎゃ","gya"},{"ぎゅ","gyu"},{"ぎょ","gyo"},
        {"さ","sa"},{"し","shi"},{"す","su"},{"せ","se"},{"そ","so"},{"しゃ","sha"},{"しゅ","shu"},{"しぇ","she"},{"しょ","sho"},{"すぃ","s'i"},
        {"ざ","za"},{"じ","ji"},{"ず","zu"},{"ぜ","ze"},{"ぞ","zo"},{"じゃ","ja"},{"じゅ","ju"},{"じぇ","je"},{"じょ","jo"},{"ずぃ","z'i"},
        {"た","ta"},{"ち","chi"},{"つ","tsu"},{"て","te"},{"と","to"},{"ちゃ","cha"},{"ちゅ","chu"},{"ちぇ","che"},{"ちょ","cho"},
        {"てぃ","t'i"},{"とぅ","t'u"},{"つぁ","tsa"},{"つぃ","tsi"},{"つぇ","tse"},{"つぉ","tso"},
        {"だ","da"},{"で","de"},{"ど","do"},{"でぃ","di"},{"どぅ","du"},
        {"な","na"},{"に","ni"},{"ぬ","nu"},{"ね","ne"},{"の","no"},{"にゃ","nya"},{"にゅ","nyu"},{"にょ","nyo"},
        {"は","ha"},{"ひ","hi"},{"ふ","fu"},{"へ","he"},{"ほ","ho"},{"ひゃ","hya"},{"ひゅ","hyu"},{"ひょ","hyo"},
        {"ふぁ","fa"},{"ふぃ","fi"},{"ふぇ","fe"},{"ふぉ","fo"},
        {"ば","ba"},{"び","bi"},{"ぶ","bu"},{"べ","be"},{"ぼ","bo"},{"びゃ","bya"},{"びゅ","byu"},{"びょ","byo"},
        {"ぱ","pa"},{"ぴ","pi"},{"ぷ","pu"},{"ぺ","pe"},{"ぽ","po"},{"ぴゃ","pya"},{"ぴゅ","pyu"},{"ぴょ","pyo"},
        {"ま","ma"},{"み","mi"},{"む","mu"},{"め","me"},{"も","mo"},{"みゃ","mya"},{"みゅ","myu"},{"みょ","myo"},
        {"や","ya"},{"ゆ","yu"},{"いぇ","ye"},{"よ","yo"},
        {"ら","ra"},{"り","ri"},{"る","ru"},{"れ","re"},{"ろ","ro"},{"りゃ","rya"},{"りゅ","ryu"},{"りょ","ryo"},
        {"わ","wa"},{"うぃ","wi"},{"うぇ","we"},{"を","wo"},{"ん","n"},
        {"ヴぁ","va"},{"ヴぃ","vi"},{"ヴ","vu"},{"ヴぇ","ve"},{"ヴぉ","vo"},
        // other spellings, only used for reading
        {"し","si"},{"ち","ti"},{"つ","tu"},{"ふ","hu"},{"じ","zi"},{"しゃ","sya"},{"しゅ","syu"},{"しょ","syo"},
        {"ちゃ","tya"},{"ちゅ","tyu"},{"ちょ","tyo"},{"じゃ","zya"},{"じゅ","zyu"},{"じょ","zyo"},{"じゃ","jya"},{"じゅ","jyu"},{"じょ","jyo"},
        {"ら","la"},{"り","li"},{"る","lu"},{"れ","le"},{"ろ","lo"},{"ん","nn"},{"ん","N"},{"ぢ","ji"},{"づ","zu"},{"お","wo"}};
    return t;
}
inline std::string toHiragana(const std::string& s) { // katakana -> hiragana, except ヴ
    std::string out;
    for (const std::string& c : letters(s)) {
        if (c.size() == 3 && (unsigned char)c[0] == 0xE3) {
            const int u = 0x3000 | ((c[1] & 0x3F) << 6) | (c[2] & 0x3F);
            if (u >= 0x30A1 && u <= 0x30F3) {
                const int h = u - 0x60;
                out += char(0xE3); out += char(0x80 | ((h >> 6) & 0x3F)); out += char(0x80 | (h & 0x3F));
                continue;
            }
        }
        out += c;
    }
    return out;
}
inline std::string kanaOf(const std::string& lyric) { // "" if it isn't a Japanese syllable
    const std::string h = toHiragana(lyric), l = lower(lyric);
    for (const Syllable& s : syllables()) if (h == s.kana) return h;
    for (const Syllable& s : syllables()) if (l == s.latin || lyric == s.latin) return s.kana;
    return "";
}
inline std::string latinOf(const std::string& lyric) {
    const std::string k = kanaOf(lyric);
    for (const Syllable& s : syllables()) if (k == s.kana) return s.latin;
    return "";
}
inline bool isHold(const std::string& s) { return s == "-" || s == "+" || s == "ー" || s == "~"; }
// The vowel a lyric ends on: "a i u e o n", or "" if unknown.
inline std::string vowelOf(const std::string& lyric) {
    std::string l = latinOf(lyric);
    if (l.empty()) l = lower(lyric);
    while (!l.empty() && !std::strchr("aiueon", l.back())) l.pop_back();
    return l.empty() ? "" : l.substr(l.size() - 1);
}
// "さくら" -> さ く ら. Text that isn't all kana is split on spaces only.
inline std::vector<std::string> splitLyrics(const std::string& text) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i < text.size()) {
        size_t e = text.find(' ', i);
        if (e == std::string::npos) e = text.size();
        const std::string word = text.substr(i, e - i);
        i = e + 1;
        if (word.empty()) continue;
        const std::vector<std::string> cs = letters(word);
        std::vector<std::string> parts;
        bool kana = true;
        for (size_t k = 0; k < cs.size() && kana;) {
            if (k + 1 < cs.size() && !kanaOf(cs[k] + cs[k + 1]).empty() && cs[k].size() == 3) { parts.push_back(cs[k] + cs[k + 1]); k += 2; }
            else if (cs[k].size() == 3 && (!kanaOf(cs[k]).empty() || isHold(cs[k]))) parts.push_back(cs[k++]);
            else kana = false;
        }
        if (kana) out.insert(out.end(), parts.begin(), parts.end());
        else out.push_back(word);
    }
    return out;
}

} // namespace vr
