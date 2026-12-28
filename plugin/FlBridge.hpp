// Windows-only parts: where FL keeps its scripts, and the shortcut that makes
// FL run the last piano roll script again.
#pragma once
#include "Typing.hpp"
#include <algorithm>
#include <atomic>
#include <mutex>
#include <string>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <commdlg.h>
#include <shlobj.h>
#include <shobjidl.h>

namespace vr {
inline bool isDir(const std::wstring& p) {
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

// FL's user data folder can be moved; FL records it in the registry. Older
// installs can leave a second one in Documents, so return every one that exists.
inline std::vector<std::wstring> settingsDirs() {
    std::vector<std::wstring> out;
    const auto add = [&](std::wstring root) {
        while (!root.empty() && (root.back() == L'\\' || root.back() == L'/')) root.pop_back();
        const std::wstring p = root + L"\\FL Studio\\Settings";
        if (isDir(p) && std::find(out.begin(), out.end(), p) == out.end()) out.push_back(p);
    };
    wchar_t buf[1024];
    DWORD size = sizeof buf;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Image-Line\\Shared\\Paths", L"Shared data",
                     RRF_RT_REG_SZ, nullptr, buf, &size) == ERROR_SUCCESS)
        add(buf);
    if (SHGetFolderPathW(nullptr, CSIDL_PERSONAL, nullptr, SHGFP_TYPE_CURRENT, buf) == S_OK)
        add(std::wstring(buf) + L"\\Image-Line");
    return out;
}

inline std::vector<std::string> scriptFolders() { // the same, as UTF-8
    std::vector<std::string> out;
    for (const std::wstring& w : settingsDirs()) {
        std::string s(WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr), 0);
        WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), &s[0], int(s.size()), nullptr, nullptr);
        out.push_back(s);
    }
    return out;
}

inline bool writeFile(const std::wstring& path, const std::string& text) {
    const HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD done = 0;
    const BOOL ok = WriteFile(h, text.data(), DWORD(text.size()), &done, nullptr);
    CloseHandle(h);
    return ok && done == text.size();
}

inline bool writeScript(const std::string& text) {
    const std::vector<std::wstring> dirs = settingsDirs();
    bool ok = !dirs.empty();
    for (const std::wstring& s : dirs) {
        const std::wstring dir = s + L"\\Piano roll scripts";
        CreateDirectoryW(dir.c_str(), nullptr);
        ok = writeFile(dir + L"\\VocalRoll Apply.pyscript", text) && ok;
    }
    return ok;
}

inline void writeLog(const std::string& text) {
    for (const std::wstring& s : settingsDirs())
        writeFile(s + L"\\Piano roll scripts\\VocalRoll log.txt", text);
}

// Finds FL's "Piano roll - ..." window inside this process.
struct RollSearch { HWND found; bool hiddenToo; };
inline BOOL CALLBACK rollChild(HWND h, LPARAM p) {
    wchar_t t[64];
    RollSearch* const s = reinterpret_cast<RollSearch*>(p);
    if ((s->hiddenToo || IsWindowVisible(h)) && InternalGetWindowText(h, t, 64) > 0 && _wcsnicmp(t, L"Piano roll", 10) == 0) {
        s->found = h;
        return FALSE;
    }
    return TRUE;
}
inline BOOL CALLBACK rollTop(HWND h, LPARAM p) {
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid != GetCurrentProcessId()) return TRUE;
    if (!rollChild(h, p)) return FALSE;
    EnumChildWindows(h, rollChild, p);
    return reinterpret_cast<RollSearch*>(p)->found == nullptr;
}
inline HWND findRoll(bool hiddenToo = false) {
    RollSearch s{nullptr, hiddenToo};
    EnumWindows(rollTop, reinterpret_cast<LPARAM>(&s));
    return s.found;
}
inline bool rollVisible() { return findRoll() != nullptr; }

// While `on`, an FL piano roll that opens gets an empty window shape: FL still
// treats it as open, but nothing is drawn and clicks pass through to what is
// behind it. FL has no findable piano roll window while it is closed, so this
// listens to the messages of FL's main thread and acts as the window appears.
// Editors that were already on screen are left alone.
class Veil {
    struct Item { HWND h; HRGN shape; }; // shape: the window's own, or null
    std::mutex mutex;                    // never held while calling SetWindowRgn
    std::vector<Item> veiled;
    std::vector<HWND> known;             // editors visible before `on`
    HHOOK hook = nullptr;
    static std::atomic<Veil*>& active() { static std::atomic<Veil*> a{nullptr}; return a; }

    static bool isEditor(HWND h) {
        wchar_t c[32];
        return GetClassNameW(h, c, 32) > 0 && wcscmp(c, L"TEventEditForm") == 0;
    }
    static BOOL CALLBACK noteChild(HWND h, LPARAM p) {
        if (IsWindowVisible(h) && isEditor(h)) reinterpret_cast<Veil*>(p)->known.push_back(h);
        return TRUE;
    }
    static BOOL CALLBACK noteTop(HWND h, LPARAM p) {
        noteChild(h, p);
        EnumChildWindows(h, noteChild, p);
        return TRUE;
    }
    static bool isEmpty(HWND h) { RECT r; return GetWindowRgnBox(h, &r) == NULLREGION; }
    static void makeEmpty(HWND h) { SetWindowRgn(h, CreateRectRgn(0, 0, 0, 0), FALSE); }

    void seen(HWND h, UINT msg) {
        {
            std::lock_guard<std::mutex> l(mutex);
            for (const Item& i : veiled)
                if (i.h == h) { // FL may give the window a new shape: take it away again
                    if (msg != WM_WINDOWPOSCHANGED || isEmpty(h)) return;
                    goto again;
                }
            if (IsWindowVisible(h) && std::find(known.begin(), known.end(), h) != known.end()) return;
            HRGN shape = CreateRectRgn(0, 0, 0, 0);
            if (GetWindowRgn(h, shape) == ERROR) { DeleteObject(shape); shape = nullptr; }
            veiled.push_back({h, shape}); // before SetWindowRgn, which sends messages itself
        }
    again:
        makeEmpty(h);
    }
    static LRESULT CALLBACK onMessage(int code, WPARAM w, LPARAM l) {
        const CWPSTRUCT* const m = reinterpret_cast<const CWPSTRUCT*>(l);
        Veil* const v = active();
        if (code == HC_ACTION && v) switch (m->message) {
            case WM_CREATE: case WM_SHOWWINDOW: case WM_WINDOWPOSCHANGING: case WM_WINDOWPOSCHANGED:
            case WM_SIZE: case WM_NCPAINT: case WM_ERASEBKGND:
                if (isEditor(m->hwnd)) v->seen(m->hwnd, m->message);
        }
        return CallNextHookEx(nullptr, code, w, l);
    }
public:
    void on() { // on FL's main thread
        off();
        Veil* none = nullptr;
        if (!active().compare_exchange_strong(none, this)) return; // another VocalRoll is sending
        known.clear();
        EnumThreadWindows(GetCurrentThreadId(), noteTop, reinterpret_cast<LPARAM>(this));
        hook = SetWindowsHookExW(WH_CALLWNDPROC, onMessage, nullptr, GetCurrentThreadId());
        if (!hook) active() = nullptr;
    }
    void off() {
        Veil* me = this;
        active().compare_exchange_strong(me, nullptr);
        if (hook) UnhookWindowsHookEx(hook);
        hook = nullptr;
        std::vector<Item> items;
        { std::lock_guard<std::mutex> l(mutex); items.swap(veiled); }
        for (const Item& i : items)
            if (IsWindow(i.h)) SetWindowRgn(i.h, i.shape, TRUE); // Windows now owns the shape
            else if (i.shape) DeleteObject(i.shape);
    }
    std::string describe() {
        const HWND roll = findRoll();
        if (!hook) return ", not hidden (could not listen)";
        if (!roll) return ", no piano roll on screen";
        if (isEmpty(roll)) return ", hidden";
        std::lock_guard<std::mutex> l(mutex);
        for (const Item& i : veiled) if (i.h == roll) return ", not hidden (FL reset its shape)";
        return ", not hidden (" + std::to_string(veiled.size()) + " others caught, "
             + std::to_string(known.size()) + " known)";
    }
};

// The dialog of readScript(): hidden and closed as soon as its title is read.
struct TitleSearch { HWND found; std::wstring* text; };
inline BOOL CALLBACK titleWindow(HWND h, LPARAM p) {
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid != GetCurrentProcessId()) return TRUE;
    wchar_t head[8] = L"";
    InternalGetWindowText(h, head, 8);
    if (wcsncmp(head, L"VRDATA", 6) != 0) return TRUE;
    TitleSearch* const s = reinterpret_cast<TitleSearch*>(p);
    s->text->resize(262144);
    s->text->resize(size_t(std::max(0, InternalGetWindowText(h, &(*s->text)[0], 262144))));
    s->found = h;
    return FALSE;
}
inline BOOL CALLBACK titleTop(HWND h, LPARAM p) {
    if (!titleWindow(h, p)) return FALSE;
    EnumChildWindows(h, titleWindow, p);
    return reinterpret_cast<TitleSearch*>(p)->found == nullptr;
}
inline bool takeTitle(std::string& out) {
    std::wstring text;
    TitleSearch s = {nullptr, &text};
    EnumWindows(titleTop, reinterpret_cast<LPARAM>(&s));
    if (!s.found) return false;
    SetWindowRgn(s.found, CreateRectRgn(0, 0, 0, 0), TRUE);
    out.clear();
    for (wchar_t c : text) out += c < 128 ? char(c) : '?';
    for (int i = 0; i < 20 && IsWindow(s.found) && IsWindowVisible(s.found); ++i) { PostMessageW(s.found, WM_CLOSE, 0, 0); Sleep(50); }
    if (IsWindow(s.found)) SetWindowRgn(s.found, nullptr, TRUE); // if it won't close, let the user do it
    return true;
}
// For the log, when that didn't work: which windows did FL show?
inline BOOL CALLBACK listWindow(HWND h, LPARAM p) {
    DWORD pid = 0;
    wchar_t c[48] = L"", t[48] = L"";
    GetWindowThreadProcessId(h, &pid);
    if (pid != GetCurrentProcessId() || !IsWindowVisible(h)) return TRUE;
    GetClassNameW(h, c, 48);
    InternalGetWindowText(h, t, 48);
    std::string& out = *reinterpret_cast<std::string*>(p);
    out += " [";
    for (const wchar_t* q = c; *q; ++q) out += *q < 128 ? char(*q) : '?';
    out += ": ";
    for (const wchar_t* q = t; *q; ++q) out += *q < 128 ? char(*q) : '?';
    out += "]";
    return out.size() < 1500;
}
inline std::string visibleWindows() { std::string s; EnumWindows(listWindow, reinterpret_cast<LPARAM>(&s)); return s; }

// "Copy to MIDI clipboard" of FL's piano roll.
inline unsigned clipboardNumber() { return GetClipboardSequenceNumber(); }
inline bool midiFromClipboard(std::vector<unsigned char>& out) {
    static const UINT format = RegisterClipboardFormatW(L"Standard MIDI File");
    if (!IsClipboardFormatAvailable(format) || !OpenClipboard(nullptr)) return false;
    if (const HANDLE h = GetClipboardData(format)) {
        const unsigned char* const p = static_cast<const unsigned char*>(GlobalLock(h));
        if (p) out.assign(p, p + GlobalSize(h));
        GlobalUnlock(h);
    }
    CloseClipboard();
    return !out.empty();
}

// Shortcuts and focus changes would clash with a held key or mouse button.
inline bool userIsBusy() {
    for (int k : {VK_LBUTTON, VK_RBUTTON, VK_MBUTTON, VK_SHIFT, VK_CONTROL, VK_MENU})
        if (GetAsyncKeyState(k) & 0x8000) return true;
    return false;
}

// Remembers where keyboard focus was, to give it back afterwards.
class FocusKeeper {
    HWND focus = nullptr;
public:
    void save() { focus = GetFocus(); } // called on FL's main thread
    void giveBack() {
        DWORD pid = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &pid);
        if (!focus || !IsWindow(focus) || pid != GetCurrentProcessId()) return;
        const DWORD ui = GetWindowThreadProcessId(focus, nullptr);
        AttachThreadInput(GetCurrentThreadId(), ui, TRUE);
        SetForegroundWindow(GetAncestor(focus, GA_ROOT));
        SetFocus(focus);
        AttachThreadInput(GetCurrentThreadId(), ui, FALSE);
        focus = nullptr;
    }
};

// Keys go to whichever window has keyboard focus. That is usually VocalRoll's
// own (it was just clicked), so hand focus to FL's piano roll first.
// Returns a line for the log; `ok` is false if nothing was pressed.
inline std::string pressRunLastScript(bool& ok) {
    ok = false;
    MSG m; // sharing focus with FL needs a message queue on this thread
    PeekMessageW(&m, nullptr, 0, 0, PM_NOREMOVE);
    DWORD pid = 0;
    const HWND front = GetForegroundWindow();
    GetWindowThreadProcessId(front, &pid);
    if (pid != GetCurrentProcessId()) return "FL is not the front window";

    HWND target = findRoll();
    const bool haveRoll = target != nullptr;
    if (!target) target = FindWindowW(L"TFruityLoopsMainForm", nullptr);
    std::string note = haveRoll ? "piano roll window found" : "piano roll window NOT found, using main window";
    if (target) {
        wchar_t title[96] = L"";
        InternalGetWindowText(target, title, 96);
        note += " \"";
        for (const wchar_t* c = title; *c; ++c) note += *c < 128 ? char(*c) : '?';
        note += "\"";
        const DWORD ui = GetWindowThreadProcessId(target, &pid);
        if (pid == GetCurrentProcessId()) {
            const HWND root = GetAncestor(target, GA_ROOT);
            if (root != front) SetForegroundWindow(root);
            AttachThreadInput(GetCurrentThreadId(), ui, TRUE);
            const HWND before = GetFocus();
            if (before != target && !IsChild(target, before)) SetFocus(target);
            const HWND after = GetFocus();
            AttachThreadInput(GetCurrentThreadId(), ui, FALSE);
            wchar_t a[64] = L"", b[64] = L"";
            GetClassNameW(before, a, 64);
            GetClassNameW(after, b, 64);
            note += ", focus ";
            for (const wchar_t* c = a; *c; ++c) note += char(*c);
            note += " -> ";
            for (const wchar_t* c = b; *c; ++c) note += char(*c);
        }
    }
    Sleep(40);
    const WORD keys[] = {VK_CONTROL, VK_MENU, 'Y'};
    int sent = 0;
    pressingShortcut() = true;
    for (int i = 0; i < 6; ++i) {
        const WORD k = keys[i < 3 ? i : 5 - i];
        INPUT in = {};
        in.type = INPUT_KEYBOARD;
        in.ki.wVk = k;
        in.ki.wScan = WORD(MapVirtualKeyW(k, MAPVK_VK_TO_VSC));
        in.ki.dwFlags = i < 3 ? 0 : KEYEVENTF_KEYUP;
        sent += int(SendInput(1, &in, sizeof in));
        Sleep(20);
    }
    Sleep(60); // FL may still have to pick the keys up
    pressingShortcut() = false;
    ok = sent == 6;
    return note + (ok ? ", shortcut pressed" : ", Windows blocked the shortcut");
}

// One background thread. Stopping it keeps answering window messages, because
// the thread may be waiting on FL's main thread at that moment.
class Worker {
    HANDLE thread = nullptr;
    void (*fn)(void*);
    void* arg;
    static DWORD WINAPI entry(LPVOID p) {
        Worker* w = static_cast<Worker*>(p);
        w->fn(w->arg);
        return 0;
    }
public:
    Worker(void (*f)(void*), void* a) : fn(f), arg(a) { thread = CreateThread(nullptr, 0, entry, this, 0, nullptr); }
    ~Worker() { if (thread) CloseHandle(thread); } // after join(), or when the job is known to be over
    void join() {
        if (!thread) return;
        while (MsgWaitForMultipleObjects(1, &thread, FALSE, INFINITE, QS_SENDMESSAGE) == WAIT_OBJECT_0 + 1) {
            MSG m;
            PeekMessageW(&m, nullptr, 0, 0, PM_NOREMOVE);
        }
        CloseHandle(thread);
        thread = nullptr;
    }
};
inline void sleepMs(int ms) { Sleep(DWORD(ms)); }

enum Pick { PickNothing, PickSong, PickFolder, SaveUst, SaveVsqx, PickZip };
// Remembered until FL closes, also by a newer version of this plugin.
inline void remember(const char* name) { SetEnvironmentVariableA(name, "1"); }
inline bool remembered(const char* name) { char b[4]; return GetEnvironmentVariableA(name, b, 4) > 0; }

inline BOOL CALLBACK findFl(HWND h, LPARAM p) {
    DWORD pid = 0;
    wchar_t c[64] = L"";
    GetWindowThreadProcessId(h, &pid);
    GetClassNameW(h, c, 64);
    if (pid != GetCurrentProcessId() || wcscmp(c, L"TFruityLoopsMainForm") != 0) return TRUE;
    *reinterpret_cast<HWND*>(p) = h;
    return FALSE;
}
// Asks FL to close, exactly like clicking its X, so FL offers to save. A small
// program next to this one waits for that and then starts FL again.
inline bool restartFl() {
    HWND fl = nullptr;
    EnumWindows(findFl, reinterpret_cast<LPARAM>(&fl));
    HMODULE self = nullptr;
    wchar_t own[2048] = L"", exe[2048] = L"";
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&restartFl), &self);
    if (!fl || !GetModuleFileNameW(self, own, 2048) || !GetModuleFileNameW(nullptr, exe, 2048)) return false;
    std::wstring tool = own;
    tool = tool.substr(0, tool.find_last_of(L'\\')) + L"\\VocalRoll-restart.exe";
    std::wstring line = L"\"" + tool + L"\" " + std::to_wstring(GetCurrentProcessId()) + L" \"" + exe + L"\"";
    STARTUPINFOW si = {};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(tool.c_str(), &line[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    PostMessageW(fl, WM_CLOSE, 0, 0);
    return true;
}

// The normal File Explorer window, set to choose a folder. Windows remembers the
// last place per `kVoicebanks`, so it doesn't mix with FL's own file windows.
inline bool pickFolder(HWND owner, const std::string& startIn, wchar_t* path, size_t size) {
    static const GUID kVoicebanks = {0x6d0b5c1e, 0x7a53, 0x4f0e, {0x9b, 0x1d, 0x52, 0x8e, 0x33, 0xc4, 0xa7, 0x16}};
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool ok = false;
    IFileOpenDialog* d = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(FileOpenDialog), nullptr, CLSCTX_INPROC_SERVER, __uuidof(IFileOpenDialog), reinterpret_cast<void**>(&d)))) {
        DWORD options = 0;
        d->SetClientGuid(kVoicebanks);
        d->GetOptions(&options);
        d->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR);
        d->SetTitle(L"Choose a UTAU voicebank folder");
        d->SetOkButtonLabel(L"Use this voicebank");
        IShellItem* item = nullptr;
        if (!startIn.empty()) { // open next to the current voicebank, to switch easily
            std::wstring w(MultiByteToWideChar(CP_UTF8, 0, startIn.c_str(), -1, nullptr, 0), 0);
            MultiByteToWideChar(CP_UTF8, 0, startIn.c_str(), -1, &w[0], int(w.size()));
            w.resize(w.size() - 1);
            std::replace(w.begin(), w.end(), L'/', L'\\');
            const size_t cut = w.find_last_of(L'\\');
            if (cut != std::wstring::npos) w.resize(cut + 1);
            if (SUCCEEDED(SHCreateItemFromParsingName(w.c_str(), nullptr, __uuidof(IShellItem), reinterpret_cast<void**>(&item)))) {
                d->SetFolder(item);
                item->Release();
                item = nullptr;
            }
        }
        if (d->Show(owner) == S_OK && SUCCEEDED(d->GetResult(&item))) {
            PWSTR p = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &p))) {
                if (wcslen(p) < size) { wcscpy(path, p); ok = true; }
                CoTaskMemFree(p);
            }
            item->Release();
        }
        d->Release();
    }
    if (SUCCEEDED(com)) CoUninitialize();
    return ok;
}

// Windows' own file windows. Returns "" if the user cancels.
inline std::string pickFile(Pick what, uintptr_t window, const std::string& startIn) {
    const HWND owner = GetAncestor(reinterpret_cast<HWND>(window), GA_ROOT);
    wchar_t path[2048] = L"";
    bool ok = false;
    if (what == PickFolder) {
        ok = pickFolder(owner, startIn, path, 2048);
    } else {
        const bool open = what == PickSong || what == PickZip;
        OPENFILENAMEW o = {};
        o.lStructSize = sizeof o;
        o.hwndOwner = owner;
        o.lpstrFile = path;
        o.nMaxFile = 2048;
        o.lpstrTitle = what == PickZip ? L"Choose a UTAU voicebank ZIP" : nullptr;
        o.lpstrFilter = what == PickZip ? L"Voicebank ZIP\0*.zip\0" : what == PickSong ? L"UTAU and Vocaloid songs\0*.ust;*.vsqx;*.vpr\0" : what == SaveUst ? L"UTAU song\0*.ust\0" : L"Vocaloid 3 song\0*.vsqx\0";
        o.lpstrDefExt = what == SaveUst ? L"ust" : what == SaveVsqx ? L"vsqx" : nullptr;
        o.Flags = OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_HIDEREADONLY | OFN_PATHMUSTEXIST | (open ? OFN_FILEMUSTEXIST : OFN_OVERWRITEPROMPT);
        ok = open ? GetOpenFileNameW(&o) : GetSaveFileNameW(&o);
    }
    if (!ok) return "";
    std::string s(WideCharToMultiByte(CP_UTF8, 0, path, -1, nullptr, 0, nullptr, nullptr), 0);
    WideCharToMultiByte(CP_UTF8, 0, path, -1, &s[0], int(s.size()), nullptr, nullptr);
    s.resize(s.size() - 1);
    return s;
}
// A font with Japanese characters; every Windows version has one of these.
inline std::vector<std::string> japaneseFonts() {
    char dir[MAX_PATH] = "C:\\Windows";
    GetWindowsDirectoryA(dir, MAX_PATH);
    std::vector<std::string> out;
    for (const char* f : {"YuGothM.ttc", "meiryo.ttc", "msgothic.ttc", "YuGothic.ttf"}) out.push_back(std::string(dir) + "\\Fonts\\" + f);
    return out;
}
} // namespace vr
#else
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>
namespace vr { // stand-ins so the window can be tested on Linux
inline bool writeScript(const std::string& text) {
    FILE* f = std::fopen("/tmp/VocalRoll Apply.pyscript", "w");
    if (!f) return false;
    std::fwrite(text.data(), 1, text.size(), f);
    std::fclose(f);
    return true;
}
inline void writeLog(const std::string& text) {
    if (FILE* f = std::fopen("/tmp/VocalRoll log.txt", "w")) { std::fputs(text.c_str(), f); std::fclose(f); }
}
inline bool rollVisible() { return std::getenv("VR_ROLL") != nullptr; }
struct Veil { void on() {} void off() {} std::string describe() { return ""; } };
struct FocusKeeper { void save() {} void giveBack() {} };
inline bool takeTitle(std::string& out) { // the tests put a title in a file
    FILE* const f = std::fopen("/tmp/vr-title", "r");
    if (!f) return false;
    char b[4096];
    out.assign(b, std::fread(b, 1, sizeof b, f));
    std::fclose(f);
    std::remove("/tmp/vr-title");
    return true;
}
inline std::string visibleWindows() { return ""; }
inline unsigned clipboardNumber() { return 0; }
inline bool midiFromClipboard(std::vector<unsigned char>&) { return false; }
inline bool userIsBusy() { return false; }
inline std::string pressRunLastScript(bool& ok) { ok = true; return "test: shortcut pressed"; }
class Worker {
    std::thread t;
public:
    Worker(void (*f)(void*), void* a) : t(f, a) {}
    ~Worker() { if (t.joinable()) t.detach(); }
    void join() { if (t.joinable()) t.join(); }
};
inline void sleepMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
enum Pick { PickNothing, PickSong, PickFolder, SaveUst, SaveVsqx, PickZip };
inline std::string pickFile(Pick what, unsigned long, const std::string&) { // the tests answer through the environment
    static const char* const names[] = {"", "VR_SONG", "VR_FOLDER", "VR_UST", "VR_VSQX", "VR_ZIP"};
    const char* const v = std::getenv(names[what]);
    return v ? v : "";
}
inline std::vector<std::string> scriptFolders() { const char* const e = std::getenv("VR_SETTINGS"); return e ? std::vector<std::string>(1, e) : std::vector<std::string>(); }
inline void remember(const char* name) { setenv(name, "1", 1); }
inline bool remembered(const char* name) { return std::getenv(name) != nullptr; }
inline bool restartFl() { return false; }
inline std::vector<std::string> japaneseFonts() { return {"/usr/share/fonts/truetype/vlgothic/VL-Gothic-Regular.ttf"}; }
} // namespace vr
#endif
