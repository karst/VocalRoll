// The file FL loads as "the plugin". It holds no VocalRoll code itself: each
// time FL creates an instance, it hands the work to the newest version found.
// That is how an update can be used without closing FL: reopening the project
// creates new instances. Versions that were loaded stay loaded, because other
// open instances may still use them.
#include "../plugin/Versions.hpp"
#include "travesty/factory.h"
#include <cstring>
#include <mutex>
#ifdef _WIN32
#define EXPORT extern "C" __declspec(dllexport)
#else
#include <dlfcn.h>
#define EXPORT extern "C" __attribute__((visibility("default")))
#endif

namespace {

struct FactoryTable { // as laid out by VST3
    v3_result (V3_API *query_interface)(void*, const v3_tuid, void**);
    uint32_t (V3_API *ref)(void*);
    uint32_t (V3_API *unref)(void*);
    v3_plugin_factory v1;
    v3_plugin_factory_2 v2;
    v3_plugin_factory_3 v3;
};
typedef FactoryTable** Factory;

std::mutex mutex;
struct Loaded { vr::Path path; Factory factory; }; // factory: null if it could not be loaded
std::vector<Loaded> loaded;
v3_funknown** hostContext = nullptr;

vr::Path ownFolder() {
#ifdef _WIN32
    HMODULE m = nullptr;
    wchar_t buf[2048] = L"";
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&ownFolder), &m);
    GetModuleFileNameW(m, buf, 2048);
    const vr::Path p = buf;
    return p.substr(0, p.find_last_of(L'\\'));
#else
    Dl_info i;
    if (!dladdr(reinterpret_cast<void*>(&ownFolder), &i)) return "";
    const vr::Path p = i.dli_fname;
    return p.substr(0, p.find_last_of('/'));
#endif
}

Factory open(const vr::Path& path) {
    typedef const void* (*GetFactory)();
#ifdef _WIN32
    const HMODULE m = LoadLibraryExW(path.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!m) return nullptr;
    typedef bool (*Init)();
    const auto init = reinterpret_cast<Init>(reinterpret_cast<void*>(GetProcAddress(m, "InitDll")));
    const auto get = reinterpret_cast<GetFactory>(reinterpret_cast<void*>(GetProcAddress(m, "GetPluginFactory")));
    if (!get || (init && !init())) return nullptr;
#else
    void* const m = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!m) return nullptr;
    typedef bool (*Init)(void*);
    const auto init = reinterpret_cast<Init>(dlsym(m, "ModuleEntry"));
    const auto get = reinterpret_cast<GetFactory>(dlsym(m, "GetPluginFactory"));
    if (!get || (init && !init(m))) return nullptr;
#endif
    const Factory f = static_cast<Factory>(const_cast<void*>(get()));
    if (f && hostContext) (*f)->v3.set_host_context(f, hostContext);
    return f;
}

// The newest version that works. If a download is broken, the next one is used.
Factory newest() {
    std::lock_guard<std::mutex> l(mutex);
    for (const vr::FoundCore& c : vr::findCores(ownFolder())) {
        auto it = std::find_if(loaded.begin(), loaded.end(), [&](const Loaded& x) { return x.path == c.path; });
        if (it == loaded.end()) {
            const Loaded x = {c.path, open(c.path)};
            loaded.push_back(x);
            it = loaded.end() - 1;
        }
        if (it->factory) return it->factory;
    }
    return nullptr;
}

v3_result V3_API query(void* self, const v3_tuid iid, void** out) {
    if (v3_tuid_match(iid, v3_funknown_iid) || v3_tuid_match(iid, v3_plugin_factory_iid) ||
        v3_tuid_match(iid, v3_plugin_factory_2_iid) || v3_tuid_match(iid, v3_plugin_factory_3_iid)) {
        *out = self;
        return V3_OK;
    }
    *out = nullptr;
    return V3_NO_INTERFACE;
}
uint32_t V3_API keep(void*) { return 1; } // lives as long as the loader
v3_result V3_API factoryInfo(void*, v3_factory_info* i) { const Factory f = newest(); return f ? (*f)->v1.get_factory_info(f, i) : V3_INTERNAL_ERR; }
int32_t V3_API numClasses(void*) { const Factory f = newest(); return f ? (*f)->v1.num_classes(f) : 0; }
v3_result V3_API classInfo(void*, int32_t n, v3_class_info* i) { const Factory f = newest(); return f ? (*f)->v1.get_class_info(f, n, i) : V3_INTERNAL_ERR; }
v3_result V3_API create(void*, const v3_tuid c, const v3_tuid iid, void** out) { const Factory f = newest(); return f ? (*f)->v1.create_instance(f, c, iid, out) : V3_INTERNAL_ERR; }
v3_result V3_API classInfo2(void*, int32_t n, v3_class_info_2* i) { const Factory f = newest(); return f ? (*f)->v2.get_class_info_2(f, n, i) : V3_INTERNAL_ERR; }
v3_result V3_API classInfo3(void*, int32_t n, v3_class_info_3* i) { const Factory f = newest(); return f ? (*f)->v3.get_class_info_utf16(f, n, i) : V3_INTERNAL_ERR; }
v3_result V3_API hostContextSet(void*, v3_funknown** host) {
    std::lock_guard<std::mutex> l(mutex);
    if (host) (*host)->ref(host);
    if (hostContext) (*hostContext)->unref(hostContext);
    hostContext = host;
    for (const Loaded& x : loaded) if (x.factory) (*x.factory)->v3.set_host_context(x.factory, host);
    return V3_OK;
}

FactoryTable table = {query, keep, keep, {factoryInfo, numClasses, classInfo, create}, {classInfo2}, {classInfo3, hostContextSet}};
FactoryTable* tablePtr = &table;

} // namespace

EXPORT const void* GetPluginFactory() { return &tablePtr; }
#ifdef _WIN32
EXPORT bool InitDll() { return true; }
EXPORT bool ExitDll() { return true; }
#else
EXPORT bool ModuleEntry(void*) { return true; }
EXPORT bool ModuleExit() { return true; }
#endif
