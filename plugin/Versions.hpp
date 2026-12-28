// Where downloaded versions live, and which one is the newest. Used by the
// loader (which starts the newest) and by the updater (which adds them).
//   Windows: %LOCALAPPDATA%\VocalRoll\versions\0.7.1\core.dll
// This folder needs no administrator rights, unlike the one for plugins.
#pragma once
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
#define VR_CORE "core.dll"
#else
#include <cstdlib>
#include <dirent.h>
#include <sys/stat.h>
#define VR_CORE "core.so"
#endif

namespace vr {

#ifdef _WIN32
typedef std::wstring Path;
#define VR_PATH2(s) L##s
#define VR_PATH(s) VR_PATH2(s)
#else
typedef std::string Path;
#define VR_PATH(s) s
#endif

// "0.7.1" -> a number that grows with the version; 0 if it isn't one.
inline long versionNumber(const std::string& s) {
    int a, b, c, used = 0;
    if (std::sscanf(s.c_str(), "%4d.%4d.%4d%n", &a, &b, &c, &used) != 3 || used != int(s.size())) return 0;
    if (a < 0 || b < 0 || c < 0 || b > 999 || c > 999) return 0;
    return (a * 1000L + b) * 1000 + c;
}

inline Path versionsFolder(bool create = false) {
#ifdef _WIN32
    wchar_t buf[MAX_PATH] = L"";
    if (SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, buf) != S_OK) return L"";
    const Path root = Path(buf) + L"\\VocalRoll", out = root + L"\\versions";
    if (create) { CreateDirectoryW(root.c_str(), nullptr); CreateDirectoryW(out.c_str(), nullptr); }
    return out;
#else
    const char* const e = std::getenv("VR_VERSIONS");
    const Path out = e ? e : "/tmp/vocalroll-versions";
    if (create) mkdir(out.c_str(), 0755);
    return out;
#endif
}

// The user's own settings, the same in every project.
inline Path settingsFile() {
#ifdef _WIN32
    const Path v = versionsFolder(true);
    return v.empty() ? v : v.substr(0, v.find_last_of(L'\\')) + L"\\settings.txt";
#else
    return versionsFolder() + "-settings.txt";
#endif
}

struct FoundCore { long number; std::string version; Path path; };

inline void addIfCore(std::vector<FoundCore>& out, const std::string& version, const Path& path) {
    const long n = versionNumber(version);
    if (!n) return;
#ifdef _WIN32
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return;
#else
    struct stat st;
    if (stat(path.c_str(), &st) != 0) return;
#endif
    const FoundCore c = {n, version, path};
    out.push_back(c);
}

// Downloaded versions, and with `beside` also the one the installer put next to
// the loader (VocalRoll-core-0.7.0.dll). Newest first.
inline std::vector<FoundCore> findCores(const Path& beside = Path()) {
    std::vector<FoundCore> out;
    const Path root = versionsFolder();
    const std::string prefix = "VocalRoll-core-";
#ifdef _WIN32
    WIN32_FIND_DATAW f;
    const auto plain = [](const wchar_t* w) { std::string s; for (; *w; ++w) s += *w < 128 ? char(*w) : '?'; return s; };
    HANDLE h = FindFirstFileW((root + L"\\*").c_str(), &f);
    if (h != INVALID_HANDLE_VALUE) {
        do addIfCore(out, plain(f.cFileName), root + L"\\" + f.cFileName + L"\\" VR_PATH(VR_CORE)); while (FindNextFileW(h, &f));
        FindClose(h);
    }
    if (!beside.empty() && (h = FindFirstFileW((beside + L"\\VocalRoll-core-*.dll").c_str(), &f)) != INVALID_HANDLE_VALUE) {
        do { const std::string n = plain(f.cFileName); addIfCore(out, n.substr(prefix.size(), n.size() - prefix.size() - 4), beside + L"\\" + f.cFileName); } while (FindNextFileW(h, &f));
        FindClose(h);
    }
#else
    if (DIR* const d = opendir(root.c_str())) {
        while (const dirent* const e = readdir(d)) addIfCore(out, e->d_name, root + "/" + e->d_name + "/" VR_CORE);
        closedir(d);
    }
    if (!beside.empty()) if (DIR* const d = opendir(beside.c_str())) {
        while (const dirent* const e = readdir(d)) {
            const std::string n = e->d_name;
            if (n.compare(0, prefix.size(), prefix) == 0 && n.size() > prefix.size() + 3) addIfCore(out, n.substr(prefix.size(), n.size() - prefix.size() - 3), beside + "/" + n);
        }
        closedir(d);
    }
#endif
    std::stable_sort(out.begin(), out.end(), [](const FoundCore& a, const FoundCore& b) { return a.number > b.number; });
    return out;
}

} // namespace vr
