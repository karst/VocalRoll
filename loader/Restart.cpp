// VocalRoll-restart.exe <process id> <program>
// Waits until FL Studio has closed, then starts it again. Gives up after two
// minutes, so cancelling FL's "save changes?" question cancels the restart.
#include <windows.h>
#include <shellapi.h>
#include <cstdlib>

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    int n = 0;
    LPWSTR* const args = CommandLineToArgvW(GetCommandLineW(), &n);
    if (!args || n != 3) return 1;
    const HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, DWORD(_wtoi(args[1])));
    if (p && WaitForSingleObject(p, 120000) != WAIT_OBJECT_0) return 2;
    Sleep(500);
    return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", args[2], nullptr, nullptr, SW_SHOWNORMAL)) > 32 ? 0 : 3;
}
