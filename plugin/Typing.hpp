// Typing a lyric inside FL. FL gives letter keys to its "typing keyboard to
// piano" and its own shortcuts before a plugin sees them. So while a lyric is
// being typed, take the keys as they leave Windows' message queue, before FL.
#pragma once
#include <atomic>
#include <string>
#ifdef _WIN32
#include <windows.h>
#endif

namespace vr {

// True while the "run last script" shortcut is being pressed: FL needs that one.
inline std::atomic<bool>& pressingShortcut() { static std::atomic<bool> b{false}; return b; }

enum TypedKey { TypedEnter, TypedTab, TypedEscape, TypedBackspace };
struct TypingListener {
    virtual ~TypingListener() {}
    virtual void typedKey(TypedKey key, bool shift) = 0;
    virtual void typedText(unsigned character, const char* utf8) = 0;
    virtual void clickedElsewhere() = 0;                         // outside the plugin's window
};

#ifdef _WIN32
// Everything here runs on the thread of FL's windows.
class Typing {
    TypingListener* listener = nullptr;
    HWND window = nullptr;
    HHOOK keys = nullptr, mouse = nullptr;
    bool down[256] = {}; // taken keys, still held: FL must not get their repeats or release
    wchar_t high = 0;    // first half of a character outside the BMP
    static Typing*& current() { static Typing* t = nullptr; return t; }

    static LRESULT CALLBACK onKey(int code, WPARAM w, LPARAM l) {
        Typing* const t = current();
        if (t && code >= 0 && t->take(unsigned(w) & 0xFF, l, code == HC_ACTION)) return 1;
        return CallNextHookEx(nullptr, code, w, l);
    }
    static LRESULT CALLBACK onMouse(int code, WPARAM w, LPARAM l) {
        Typing* const t = current();
        const bool press = w == WM_LBUTTONDOWN || w == WM_RBUTTONDOWN || w == WM_MBUTTONDOWN
                        || w == WM_NCLBUTTONDOWN || w == WM_NCRBUTTONDOWN;
        if (t && t->listener && code == HC_ACTION && press) {
            const HWND h = reinterpret_cast<const MOUSEHOOKSTRUCT*>(l)->hwnd;
            if (h != t->window && !IsChild(t->window, h)) {
                TypingListener* const who = t->listener;
                t->stop();
                who->clickedElsewhere();
            }
        }
        return CallNextHookEx(nullptr, code, w, l);
    }
    static bool held(int vk) { return GetKeyState(vk) & 0x8000; }

    bool take(unsigned vk, LPARAM l, bool real) {
        const bool release = l & (LPARAM(1) << 31), repeat = l & (LPARAM(1) << 30);
        if (release) {
            const bool mine = down[vk];
            if (real) down[vk] = false;
            return mine;
        }
        if (!listener) return down[vk] && repeat;
        switch (vk) {
        case VK_SHIFT: case VK_CONTROL: case VK_MENU: case VK_LSHIFT: case VK_RSHIFT: case VK_LCONTROL: case VK_RCONTROL:
        case VK_LMENU: case VK_RMENU: case VK_CAPITAL: case VK_NUMLOCK: case VK_LWIN: case VK_RWIN:
        case VK_PROCESSKEY: case VK_PACKET: return false;
        }
        if (vk >= VK_F1 && vk <= VK_F24) return false;
        const bool ctrl = held(VK_CONTROL), alt = held(VK_MENU);
        if (alt && !ctrl) return false;                              // Alt+F4 and menus
        if (pressingShortcut() && ctrl && alt && vk == 'Y') return false;
        if (!real) return true;
        down[vk] = true;
        ++taken;
        if (vk == VK_RETURN || vk == VK_TAB || vk == VK_ESCAPE || vk == VK_BACK) {
            if (!ctrl) listener->typedKey(vk == VK_RETURN ? TypedEnter : vk == VK_TAB ? TypedTab : vk == VK_ESCAPE ? TypedEscape : TypedBackspace, held(VK_SHIFT));
            return true;
        }
        if (ctrl && !alt) return true;
        BYTE state[256];
        wchar_t out[8] = L"";
        if (!GetKeyboardState(state)) return true;
        const int n = ToUnicodeEx(vk, UINT(l >> 16) & 0xFF, state, out, 8, 0, GetKeyboardLayout(0)); // < 0: accent, waits for the next key
        for (int i = 0; i < n && listener; ++i) {
            wchar_t c[2] = {out[i], 0};
            int size = 1;
            unsigned point = c[0];
            if (c[0] >= 0xD800 && c[0] < 0xDC00) { high = c[0]; continue; }
            if (c[0] >= 0xDC00 && c[0] < 0xE000) {
                if (!high) continue;
                point = 0x10000 + ((unsigned(high) - 0xD800) << 10) + (c[0] - 0xDC00u);
                c[1] = c[0]; c[0] = high; size = 2;
            }
            high = 0;
            char utf8[8] = "";
            WideCharToMultiByte(CP_UTF8, 0, c, size, utf8, 7, nullptr, nullptr);
            if (point >= 32 && point != 127) listener->typedText(point, utf8);
        }
        return true;
    }
    void unhook() {
        if (keys) UnhookWindowsHookEx(keys);
        if (mouse) UnhookWindowsHookEx(mouse);
        keys = mouse = nullptr;
        if (current() == this) current() = nullptr;
        for (bool& d : down) d = false;
    }

public:
    int taken = 0; // keys since start(), for the log

    ~Typing() { unhook(); }
    bool start(TypingListener* l, uintptr_t nativeWindow) {
        if (current() && current() != this) { // another VocalRoll window
            Typing* const other = current();
            TypingListener* const who = other->listener;
            other->stop();
            other->unhook();
            if (who) who->clickedElsewhere();
        }
        listener = l;
        window = reinterpret_cast<HWND>(nativeWindow);
        high = 0;
        taken = 0;
        current() = this;
        if (!keys) keys = SetWindowsHookExW(WH_KEYBOARD, onKey, nullptr, GetCurrentThreadId());
        if (!mouse) mouse = SetWindowsHookExW(WH_MOUSE, onMouse, nullptr, GetCurrentThreadId());
        return keys != nullptr;
    }
    void stop() { listener = nullptr; }
    // Regularly, from the window: lets go once every taken key is up.
    void idle() {
        if (listener || !keys) return;
        for (int k = 0; k < 256; ++k) if (down[k] && (GetAsyncKeyState(k) & 0x8000)) return;
        unhook();
    }
};
#else
class Typing {
public:
    int taken = 0;
    bool start(TypingListener*, uintptr_t) { return false; }
    void stop() {}
    void idle() {}
};
#endif

} // namespace vr
