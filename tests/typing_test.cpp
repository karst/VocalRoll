// Windows only (or Wine): a stand-in for FL that uses letter keys as a piano
// before its windows see them. Typing.hpp must get them first, and only while
// a lyric is being typed.
//   x86_64-w64-mingw32-g++ -std=gnu++11 -static tests/typing_test.cpp -o typing_test.exe && wine typing_test.exe
#include "../plugin/Typing.hpp"
#include <cstdio>
#include <vector>

static std::string piano, plugin;      // what FL and the plugin's window got
static HWND host, view, other;
static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (h == view && m == WM_CHAR) plugin += char(w);
    return DefWindowProcW(h, m, w, l);
}
static LRESULT CALLBACK flHook(int code, WPARAM w, LPARAM l) { // FL might also use a hook of its own
    if (code == HC_ACTION && !(l & (LPARAM(1) << 31)) && w == 'Q') { piano += 'Q'; return 1; }
    return CallNextHookEx(nullptr, code, w, l);
}
static void pump(int ms = 60) {
    const DWORD end = GetTickCount() + ms;
    MSG m;
    while (GetTickCount() < end) {
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            if (m.message == WM_KEYDOWN && m.wParam >= 'A' && m.wParam <= 'Z') { piano += char(m.wParam); continue; }
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        Sleep(2);
    }
}
static void key(WORD vk, bool up) {
    INPUT in = {};
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = vk;
    in.ki.wScan = WORD(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
    in.ki.dwFlags = up ? KEYEVENTF_KEYUP : 0;
    SendInput(1, &in, sizeof in);
}
static void tap(WORD vk) { key(vk, false); pump(); key(vk, true); pump(); }
static void click(HWND h) {
    POINT p = {20, 20};
    ClientToScreen(h, &p);
    SetCursorPos(p.x, p.y);
    INPUT in[2] = {};
    in[0].type = in[1].type = INPUT_MOUSE;
    in[0].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
    in[1].mi.dwFlags = MOUSEEVENTF_LEFTUP;
    SendInput(2, in, sizeof in[0]);
    pump(150);
}

struct Box : vr::TypingListener {
    vr::Typing typing;
    std::string text, keys;
    int elsewhere = 0;
    void open() { text.clear(); keys.clear(); if (!typing.start(this, uintptr_t(view))) keys = "no hook"; }
    void typedKey(vr::TypedKey k, bool shift) override {
        keys += "ETXB"[k];
        if (shift) keys += '+';
        if (k == vr::TypedTab) { const std::string t = text; open(); text = t + "|"; }
        if (k == vr::TypedEnter) typing.stop();
    }
    void typedText(unsigned, const char* s) override { text += s; }
    void clickedElsewhere() override { ++elsewhere; }
};
static int bad = 0;
static void check(const char* what, const std::string& got, const std::string& want) {
    const bool ok = got == want;
    std::printf("%s %s: \"%s\"%s\n", ok ? "ok  " : "FAIL", what, got.c_str(), ok ? "" : (" instead of \"" + want + "\"").c_str());
    bad += !ok;
}

int main() {
    WNDCLASSW c = {};
    c.lpfnWndProc = proc;
    c.lpszClassName = L"vrtest";
    RegisterClassW(&c);
    host = CreateWindowW(L"vrtest", L"host", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 50, 50, 600, 400, 0, 0, 0, 0);
    view = CreateWindowW(L"vrtest", L"", WS_CHILD | WS_VISIBLE, 0, 0, 200, 200, host, 0, 0, 0);
    other = CreateWindowW(L"vrtest", L"", WS_CHILD | WS_VISIBLE, 300, 0, 200, 200, host, 0, 0, 0);
    SetWindowsHookExW(WH_KEYBOARD, flHook, nullptr, GetCurrentThreadId());
    SetForegroundWindow(host);
    SetFocus(view);
    pump(300);

    tap('K'); tap('A');
    check("before: FL's piano gets the letters", piano, "KA");
    check("before: the plugin gets nothing", plugin, "");

    Box box;
    piano.clear();
    box.open();
    tap('K'); tap('A'); tap('Q'); tap(VK_SPACE);
    key(VK_SHIFT, false); pump(); tap('N'); key(VK_SHIFT, true); pump();
    tap(VK_TAB); tap('O');
    check("typing: the lyric", box.text, "kaq N|o");
    check("typing: FL's piano is silent", piano, "");
    check("typing: nothing arrives twice", plugin, "");
    SetFocus(host); // FL took the focus away
    tap('I');
    check("typing without focus", box.text, "kaq N|oi");
    tap(VK_BACK);
    check("backspace", box.keys, "B");

    key(VK_RETURN, false); pump(); key(VK_RETURN, false); pump(); // held down
    check("a held Enter counts once", box.keys, "BE");
    key(VK_RETURN, true); pump();
    box.typing.idle();
    tap('K');
    check("afterwards: FL's piano works again", piano, "K");

    piano.clear();
    box.open();
    key(VK_CONTROL, false); key(VK_MENU, false); pump(); tap('Y');
    vr::pressingShortcut() = true;
    piano.clear();
    MSG m; int got = 0; // FL's shortcut: Alt makes it a WM_SYSKEYDOWN or WM_KEYDOWN
    key('Y', false); Sleep(30);
    while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) got += (m.message == WM_KEYDOWN || m.message == WM_SYSKEYDOWN) && m.wParam == 'Y';
    key('Y', true); pump();
    vr::pressingShortcut() = false;
    key(VK_MENU, true); key(VK_CONTROL, true); pump();
    check("VocalRoll's own shortcut still reaches FL", std::to_string(got), "1");

    click(view);
    check("a click inside keeps the keyboard", std::to_string(box.elsewhere), "0");
    click(other);
    check("a click elsewhere ends typing", std::to_string(box.elsewhere), "1");
    piano.clear();
    tap('K');
    check("and FL's piano works", piano, "K");
    std::printf(bad ? "%d FAILED\n" : "all ok\n", bad);
    return bad;
}
