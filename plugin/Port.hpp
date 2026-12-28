// The MIDI port FL's helper script is attached to. FL only runs a script that
// has a port; no MIDI goes through it. Windows 11's own MIDI service can make
// one (a "loopback"), without a driver, administrator rights or anything that
// starts with the computer. The port lasts until Windows restarts, so it is
// made again when VocalRoll loads. FL notices it at once and attaches the
// script, because the names match (supportedDevices in device_VocalRoll.py).
// Where Windows can't do this, nothing happens and loopMIDI is still needed.
#pragma once
#ifdef _WIN32
#include <mutex>
#include <string>
#include <windows.h>
#include <mmsystem.h>
#include <objbase.h>

namespace vr {
namespace port {
// From WindowsMidiServices.idl in github.com/microsoft/MIDI (MIT license).
struct Transport : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Activate(REFIID iid, void** out) = 0;
};
struct Config : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Initialize(GUID transport, void* devices, void* service) = 0;
    virtual HRESULT STDMETHODCALLTYPE UpdateConfiguration(LPCWSTR json, LPWSTR* response) = 0;
    virtual HRESULT STDMETHODCALLTYPE Shutdown() = 0;
};

inline bool exists() {
    for (UINT i = 0, n = midiInGetNumDevs(); i < n; ++i) {
        MIDIINCAPSW c;
        if (midiInGetDevCapsW(i, &c, sizeof c) == MMSYSERR_NOERROR && wcscmp(c.szPname, L"VocalRoll") == 0) return true;
    }
    return false;
}

inline void create() {
    static const GUID service = {0x2BA15E4E, 0x5417, 0x4A66, {0x85, 0xB8, 0x2B, 0x22, 0x60, 0xEF, 0xBC, 0x84}};
    static const GUID transportId = {0xEA264200, 0x3328, 0x49E5, {0x88, 0x15, 0x73, 0x64, 0x9A, 0x87, 0x48, 0xBE}};
    static const GUID configId = {0xF19DD642, 0x1809, 0x4497, {0x9E, 0xEE, 0xF2, 0x30, 0xB1, 0x1B, 0xD6, 0xFB}};
    static const GUID loopback = {0x942BF02D, 0x93C0, 0x4EA8, {0xB0, 0x3E, 0xD5, 0x11, 0x56, 0xCA, 0x75, 0xE1}};
    // A loopback always has two ends. FL uses the first one.
    static const wchar_t json[] =
        L"{\"endpointTransportPluginSettings\":{\"{942BF02D-93C0-4EA8-B03E-D51156CA75E1}\":{\"create\":{"
        L"\"{7B0C1F52-6E0B-4B0E-9C39-5A1D2F3E8C70}\":{"
        L"\"endpointA\":{\"name\":\"VocalRoll\",\"description\":\"Lets VocalRoll work in FL Studio\","
        L"\"uniqueIdentifier\":\"VocalRollA\",\"umpOnly\":false},"
        L"\"endpointB\":{\"name\":\"VocalRoll (unused)\",\"description\":\"Other end of the VocalRoll port\","
        L"\"uniqueIdentifier\":\"VocalRollB\",\"umpOnly\":false}}}}}}";
    Transport* t = nullptr;
    if (FAILED(CoCreateInstance(service, nullptr, CLSCTX_ALL, transportId, reinterpret_cast<void**>(&t))) || !t) return;
    Config* c = nullptr;
    if (SUCCEEDED(t->Activate(configId, reinterpret_cast<void**>(&c))) && c) {
        if (SUCCEEDED(c->Initialize(loopback, nullptr, nullptr))) {
            LPWSTR answer = nullptr;
            c->UpdateConfiguration(json, &answer); // refused if another FL just made it, which is fine
            CoTaskMemFree(answer);
        }
        c->Shutdown();
        c->Release();
    }
    t->Release();
}

inline DWORD WINAPI thread(void*) {
    if (exists()) return 0;
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return 0;
    create();
    CoUninitialize();
    return 0;
}
} // namespace port

// Returns at once. Asking the MIDI service can take a moment, and FL is waiting.
// Checked for every new instance, because the MIDI service can restart.
inline void makePort() {
    static std::mutex m;
    static HANDLE busy = nullptr;
    std::lock_guard<std::mutex> l(m);
    if (busy) {
        if (WaitForSingleObject(busy, 0) != WAIT_OBJECT_0) return;
        CloseHandle(busy);
    }
    busy = CreateThread(nullptr, 0, port::thread, nullptr, 0, nullptr);
}
} // namespace vr
#else
namespace vr { inline void makePort() {} }
#endif
