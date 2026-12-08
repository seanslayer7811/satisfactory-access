#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <deque>
#include <mutex>
#include <atomic>
#include "pad.h"

namespace {
struct XusbReport { USHORT wButtons; BYTE bLeftTrigger; BYTE bRightTrigger; SHORT sThumbLX, sThumbLY, sThumbRX, sThumbRY; };
using Alloc = void* (*)(); using Connect = int (*)(void*); using TargetAlloc = void* (*)();
using TargetAdd = int (*)(void*, void*); using Update = int (*)(void*, void*, XusbReport);
using TargetRemove = int (*)(void*, void*); using TargetFree = void (*)(void*);
using Disconnect = void (*)(void*); using Free = void (*)(void*);
constexpr int VIGEM_OK = 0x20000000;

struct PressItem { USHORT buttons; BYTE lt, rt; DWORD ms; };
std::wstring dir;
void (*logFn)(const std::wstring&) = nullptr;
std::mutex lock;
std::deque<PressItem> queue;
HANDLE wake = nullptr, thread = nullptr;
std::atomic<bool> stopping{false}, connected{false};
HMODULE dll = nullptr;
void *client = nullptr, *target = nullptr;
Update update = nullptr;

void Log(const std::wstring& s) { if (logFn) logFn(L"PAD " + s); }

bool ConnectPad() {
    dll = LoadLibraryW((dir + L"ViGEmClient.dll").c_str());
    if (!dll) { Log(L"ViGEmClient.dll not found"); return false; }
    auto alloc = (Alloc)GetProcAddress(dll, "vigem_alloc");
    auto connect = (Connect)GetProcAddress(dll, "vigem_connect");
    auto talloc = (TargetAlloc)GetProcAddress(dll, "vigem_target_x360_alloc");
    auto add = (TargetAdd)GetProcAddress(dll, "vigem_target_add");
    update = (Update)GetProcAddress(dll, "vigem_target_x360_update");
    if (!alloc || !connect || !talloc || !add || !update) { Log(L"ViGEmClient.dll is incomplete"); return false; }
    if (!client) client = alloc();
    int code = client ? connect(client) : -1;
    if (code != VIGEM_OK) {
        wchar_t buf[64]; swprintf_s(buf, L"could not reach the ViGEmBus driver (0x%08X)", code);
        Log(buf); return false;
    }
    target = talloc();
    code = target ? add(client, target) : -1;
    if (code != VIGEM_OK) {
        wchar_t buf[64]; swprintf_s(buf, L"virtual controller could not be added (0x%08X)", code);
        Log(buf); target = nullptr; return false;
    }
    Log(L"virtual controller connected");
    return true;
}

void DisconnectPad() {
    if (!dll) return;
    auto remove = (TargetRemove)GetProcAddress(dll, "vigem_target_remove");
    auto tfree = (TargetFree)GetProcAddress(dll, "vigem_target_free");
    auto disconnect = (Disconnect)GetProcAddress(dll, "vigem_disconnect");
    auto vfree = (Free)GetProcAddress(dll, "vigem_free");
    if (client && target && remove) remove(client, target);
    if (target && tfree) tfree(target);
    if (client && disconnect) disconnect(client);
    if (client && vfree) vfree(client);
    client = target = nullptr;
    connected = false;
}

DWORD WINAPI Worker(void*) {
    connected = ConnectPad();
    for (int tries = 1; !connected && !stopping && tries < 4; tries++) {
        WaitForSingleObject(wake, 3000);
        if (!stopping) connected = ConnectPad();
    }
    while (!stopping) {
        WaitForSingleObject(wake, INFINITE);
        for (;;) {
            if (stopping) break;
            PressItem p;
            { std::lock_guard<std::mutex> g(lock); if (queue.empty()) break; p = queue.front(); queue.pop_front(); }
            if (!connected) continue;
            XusbReport r{}; r.wButtons = p.buttons; r.bLeftTrigger = p.lt; r.bRightTrigger = p.rt;
            update(client, target, r); Sleep(p.ms);
            XusbReport none{}; update(client, target, none); Sleep(60);
        }
    }
    DisconnectPad();
    return 0;
}

bool Button(const std::string& name, USHORT& buttons, BYTE& lt, BYTE& rt) {
    static const struct { const char* n; USHORT b; } map[] = {
        {"up", 0x1}, {"down", 0x2}, {"left", 0x4}, {"right", 0x8}, {"start", 0x10}, {"back", 0x20},
        {"ls", 0x40}, {"rs", 0x80}, {"lb", 0x100}, {"rb", 0x200}, {"a", 0x1000}, {"b", 0x2000}, {"x", 0x4000}, {"y", 0x8000}};
    buttons = 0; lt = 0; rt = 0;
    if (name == "lt") { lt = 255; return true; }
    if (name == "rt") { rt = 255; return true; }
    for (auto& m : map) if (name == m.n) { buttons = m.b; return true; }
    return false;
}
}

namespace Pad {
void Start(const std::wstring& modDir, void (*log)(const std::wstring&)) {
    dir = modDir; logFn = log; stopping = false;
    wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    thread = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);
}
void Stop() {
    stopping = true;
    if (wake) SetEvent(wake);
    if (thread) { WaitForSingleObject(thread, 3000); CloseHandle(thread); thread = nullptr; }
    if (wake) { CloseHandle(wake); wake = nullptr; }
}
bool Connected() { return connected; }
bool Press(const std::string& button, unsigned ms) {
    USHORT b; BYTE lt, rt;
    if (!Button(button, b, lt, rt)) return false;
    { std::lock_guard<std::mutex> g(lock); if (queue.size() >= 6) return false; queue.push_back({b, lt, rt, ms > 3000 ? 3000u : ms}); }
    SetEvent(wake);
    return true;
}
}
