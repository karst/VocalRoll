// Finds, downloads and prepares new versions from GitHub. Nothing is downloaded
// until the user asks for it; the check itself only reads the public release list.
#pragma once
#include "FlBridge.hpp"
#include "Songs.hpp" // Json, Zip
#include "Version.h"
#include "Versions.hpp"
#include "Voicebank.hpp" // makeFolder
#include <atomic>
#include <functional>
#include <mutex>
#ifdef _WIN32
#include <winhttp.h>
#define VR_WIDE2(s) L##s
#define VR_WIDE(s) VR_WIDE2(s)
#endif

namespace vr {

inline std::string sha256(const std::string& in) {
    static const uint32_t K[64] = {
        0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
        0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
        0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
        0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
    uint32_t h[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    std::string m = in + '\x80';
    while (m.size() % 64 != 56) m += '\0';
    for (int i = 7; i >= 0; --i) m += char(uint64_t(in.size()) * 8 >> (8 * i));
    const auto rot = [](uint32_t x, int n) { return x >> n | x << (32 - n); };
    for (size_t p = 0; p < m.size(); p += 64) {
        uint32_t w[64];
        for (int i = 0; i < 16; ++i) w[i] = uint32_t((unsigned char)m[p + i * 4]) << 24 | uint32_t((unsigned char)m[p + i * 4 + 1]) << 16 | uint32_t((unsigned char)m[p + i * 4 + 2]) << 8 | (unsigned char)m[p + i * 4 + 3];
        for (int i = 16; i < 64; ++i) w[i] = w[i - 16] + (rot(w[i - 15], 7) ^ rot(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] + (rot(w[i - 2], 17) ^ rot(w[i - 2], 19) ^ w[i - 2] >> 10);
        uint32_t s[8];
        std::copy(h, h + 8, s);
        for (int i = 0; i < 64; ++i) {
            const uint32_t t1 = s[7] + (rot(s[4], 6) ^ rot(s[4], 11) ^ rot(s[4], 25)) + ((s[4] & s[5]) ^ (~s[4] & s[6])) + K[i] + w[i];
            const uint32_t t2 = (rot(s[0], 2) ^ rot(s[0], 13) ^ rot(s[0], 22)) + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
            for (int k = 7; k > 0; --k) s[k] = s[k - 1];
            s[4] += t1; s[0] = t1 + t2;
        }
        for (int i = 0; i < 8; ++i) h[i] += s[i];
    }
    std::string out;
    char b[9];
    for (uint32_t v : h) { std::snprintf(b, sizeof b, "%08x", v); out += b; }
    return out;
}

// GETs a public https address. `progress` gets 0..100.
inline bool httpGet(const std::string& url, std::string& out, size_t limit, const std::function<void(int)>& progress) {
    out.clear();
#ifdef _WIN32
    const std::wstring w = widen(url);
    URL_COMPONENTS u = {};
    wchar_t host[256] = L"", path[2048] = L"";
    u.dwStructSize = sizeof u;
    u.lpszHostName = host; u.dwHostNameLength = 256;
    u.lpszUrlPath = path; u.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(w.c_str(), 0, 0, &u) || u.nScheme != INTERNET_SCHEME_HTTPS) return false;
    bool ok = false;
    const HINTERNET s = WinHttpOpen(L"VocalRoll/" VR_WIDE(VR_VERSION), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);
    const HINTERNET c = s ? WinHttpConnect(s, host, u.nPort, 0) : nullptr;
    const HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", path, nullptr, nullptr, nullptr, WINHTTP_FLAG_SECURE) : nullptr; // redirects may not leave https
    if (r && WinHttpSetTimeouts(r, 8000, 8000, 15000, 30000) && WinHttpSendRequest(r, nullptr, 0, nullptr, 0, 0, 0) && WinHttpReceiveResponse(r, nullptr)) {
        DWORD status = 0, size = sizeof status, total = 0, n = 0;
        WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &size, nullptr);
        size = sizeof total;
        if (!WinHttpQueryHeaders(r, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &total, &size, nullptr)) total = 0;
        std::vector<char> b(65536);
        ok = status == 200;
        while (ok) {
            if (!WinHttpReadData(r, b.data(), DWORD(b.size()), &n)) ok = false;
            else if (!n) break;
            else { out.append(b.data(), n); ok = out.size() <= limit; if (total) progress(int(out.size() * 100ull / total)); }
        }
        if (total && out.size() != total) ok = false;
    }
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    if (s) WinHttpCloseHandle(s);
    return ok;
#else
    if (url.find('\'') != std::string::npos) return false;
    FILE* const p = popen(("curl -sfL --max-time 20 '" + url + "'").c_str(), "r");
    if (!p) return false;
    char b[65536];
    size_t n;
    while ((n = std::fread(b, 1, sizeof b, p)) > 0 && out.size() <= limit) out.append(b, n);
    progress(100);
    return pclose(p) == 0 && out.size() <= limit;
#endif
}

class Updater {
public:
    enum State { Unknown, Checking, UpToDate, Available, Downloading, Ready, Failed };
    struct Info { State state = Unknown; std::string version, message; int percent = 0; bool needsRestart = false, early = false, foundEarly = false; };

    static Updater& get() { static Updater* const u = new Updater; return *u; } // never destroyed: its thread may outlive the window

    Info info() { std::lock_guard<std::mutex> l(mutex); return now; }
    // Early versions are the pre-releases on GitHub: newer, less tested.
    void setEarly(bool on) {
        {
            std::lock_guard<std::mutex> l(mutex);
            if (working) return;
            now.early = on;
            saveFile(utf8(settingsFile()), on ? "early=1\n" : "early=0\n");
            if (now.state == Ready) return; // already on this computer
        }
        check(true);
    }
    // Once per FL session by itself, or whenever the user clicks.
    void check(bool asked) {
        std::lock_guard<std::mutex> l(mutex);
        if (working || (!asked && now.state != Unknown)) return;
        const std::vector<FoundCore> have = findCores();
        if (!have.empty() && have[0].number > versionNumber(VR_VERSION)) { // downloaded, but the project wasn't reopened yet
            now.state = Ready; now.version = have[0].version;
            return;
        }
        now.state = Checking;
        start(false);
    }
    void install() {
        std::lock_guard<std::mutex> l(mutex);
        if (working || now.state != Available) return;
        now.state = Downloading; now.percent = 0;
        start(true);
    }

private:
    std::mutex mutex;
    Info now;
    std::string url, digest;
    bool working = false, installing = false;
    Worker* worker = nullptr;

    Updater() {
        Bytes b;
        if (readFile(utf8(settingsFile()), b)) now.early = std::string(b.begin(), b.end()).find("early=1") != std::string::npos;
    }
    void start(bool install) { // mutex held
        working = true; installing = install;
        delete worker; // the previous job is over
        worker = new Worker([](void* p) { static_cast<Updater*>(p)->work(); }, this);
    }
    void finish(State s, const std::string& message = "") {
        std::lock_guard<std::mutex> l(mutex);
        now.state = s; now.message = message; working = false;
    }
    static std::string releases(bool early) {
#ifndef _WIN32
        if (const char* const e = std::getenv(early ? "VR_UPDATE_URL_EARLY" : "VR_UPDATE_URL")) return e;
#endif
        // "latest" leaves out pre-releases; the list has both
        return std::string("https://api.github.com/repos/karst/VocalRoll/releases") + (early ? "?per_page=20" : "/latest");
    }
    static bool trusted(const std::string& u) {
#ifndef _WIN32
        if (std::getenv("VR_UPDATE_URL") || std::getenv("VR_UPDATE_URL_EARLY")) return true;
#endif
        static const std::string ours = "https://github.com/karst/VocalRoll/releases/download/";
        return u.compare(0, ours.size(), ours) == 0;
    }
    void work() {
        if (installing) return download();
        bool early;
        { std::lock_guard<std::mutex> l(mutex); early = now.early; }
        std::string text;
        Json j;
        if (!httpGet(releases(early), text, 8 << 20, [](int) {})) return finish(Failed, "Couldn't check for updates");
        const char* p = text.data();
        if (!Json::parse(p, p + text.size(), j)) return finish(Failed, "Couldn't check for updates");
        if (j.type != Json::List) { Json one; std::swap(one, j); j.type = Json::List; j.list.push_back(one); }
        long best = versionNumber(VR_VERSION);
        bool found = false;
        for (const Json& r : j.list) {
            const std::string tag = r["tag_name"].text, version = !tag.empty() && tag[0] == 'v' ? tag.substr(1) : tag;
            if (versionNumber(version) <= best) continue;
            for (const Json& a : r["assets"].list)
                if (a["name"].text == "VocalRoll-update.zip" && trusted(a["browser_download_url"].text) && a["digest"].text.compare(0, 7, "sha256:") == 0) {
                    std::lock_guard<std::mutex> l(mutex);
                    now.version = version; now.foundEarly = r["prerelease"].yes;
                    url = a["browser_download_url"].text; digest = a["digest"].text.substr(7);
                    best = versionNumber(version);
                    found = true;
                }
        }
        finish(found ? Available : UpToDate);
    }
    void download() {
        std::string data, version, from, expected;
        { std::lock_guard<std::mutex> l(mutex); version = now.version; from = url; expected = digest; }
        if (!httpGet(from, data, 100u << 20, [this](int percent) { std::lock_guard<std::mutex> l(mutex); now.percent = percent; }))
            return finish(Failed, "The download didn't finish");
        if (sha256(data) != expected) return finish(Failed, "The download was damaged");
        const Bytes b(data.begin(), data.end());
        const Zip zip(b);
        std::string core, helper, script, restart;
        if (!zip.read(VR_CORE, core) || core.size() < 100000 || !zip.read("device_VocalRoll.py", helper) || !zip.read("VocalRoll Apply.pyscript", script))
            return finish(Failed, "The download was incomplete");
        zip.read("VocalRoll-restart.exe", restart);
        // Written under a temporary name first, so a half-written version is never started.
        const Path root = versionsFolder(true), to = root + VR_PATH("/") + Path(version.begin(), version.end()), temp = to + VR_PATH(".new");
        const std::string t = utf8(temp);
        makeFolder(t);
        if (!saveFile(t + "/" VR_CORE, core) || (!restart.empty() && !saveFile(t + "/VocalRoll-restart.exe", restart)) || !move(temp, to))
            return finish(Failed, "Couldn't save the update");
        const bool restartNeeded = installFlScripts(helper, script);
        { std::lock_guard<std::mutex> l(mutex); now.needsRestart = restartNeeded; }
        finish(Ready);
    }
    static std::string utf8(const Path& p) {
#ifdef _WIN32
        return narrow(p);
#else
        return p;
#endif
    }
    static bool move(const Path& a, const Path& b) {
#ifdef _WIN32
        return MoveFileExW(a.c_str(), b.c_str(), 0) || GetFileAttributesW((b + L"\\" VR_PATH(VR_CORE)).c_str()) != INVALID_FILE_ATTRIBUTES;
#else
        return std::rename(a.c_str(), b.c_str()) == 0;
#endif
    }
    // True if FL's own script changed: FL only reads that one when it starts.
    static bool installFlScripts(const std::string& helper, const std::string& script) {
        bool changed = false;
        for (const std::string& s : scriptFolders()) {
            Bytes old;
            const std::string dir = s + "/Hardware/VocalRoll", file = dir + "/device_VocalRoll.py", apply = s + "/Piano roll scripts/VocalRoll Apply.pyscript";
            if (readFile(file, old) && std::string(old.begin(), old.end()) != helper) changed = saveFile(file, helper) || changed;
            if (!readFile(apply, old)) saveFile(apply, script);
        }
        return changed;
    }
};

} // namespace vr
