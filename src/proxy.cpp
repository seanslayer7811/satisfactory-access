// Satisfactory Access loader: dwmapi.dll placed next to the game executable.
// Every dwmapi export is forwarded to the system DLL (see build.cmd, which
// generates the forwarders). On load it starts a thread that loads the mod
// (SatisfactoryAccess\SatisfactoryAccess.dll) from a private copy, so the mod
// can be rebuilt and reloaded while the game runs: when the DLL beside the
// game changes, the old copy is stopped and unloaded and the new one started.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string>
#include "forwards.h"

static std::wstring modDir, dataDir;
using StartFn = int(*)(const wchar_t* modDir, const wchar_t* dataDir);
using StopFn = void(*)();
using WantsReloadFn = int(*)();

static void Log(const wchar_t* s) {
    HANDLE f = CreateFileW((dataDir + L"loader.log").c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    std::wstring line = std::to_wstring(GetTickCount64()) + L" " + s + L"\r\n";
    int n = WideCharToMultiByte(CP_UTF8, 0, line.c_str(), (int)line.size(), nullptr, 0, nullptr, nullptr);
    std::string u(n, 0); WideCharToMultiByte(CP_UTF8, 0, line.c_str(), (int)line.size(), &u[0], n, nullptr, nullptr);
    DWORD w; WriteFile(f, u.data(), (DWORD)u.size(), &w, nullptr); CloseHandle(f);
}

static FILETIME Stamp(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a)) return {};
    return a.ftLastWriteTime;
}

static DWORD WINAPI Loader(void*) {
    std::wstring source = modDir + L"SatisfactoryAccess.dll";
    HMODULE mod = nullptr; StopFn stop = nullptr; WantsReloadFn wantsReload = nullptr;
    FILETIME loaded{}; int generation = 0;
    for (;;) {
        FILETIME now = Stamp(source);
        bool changed = CompareFileTime(&now, &loaded) != 0 && (now.dwLowDateTime || now.dwHighDateTime);
        bool asked = wantsReload && wantsReload();
        if (changed || asked) {
            Sleep(changed ? 500 : 0); // let a build finish writing
            if (mod) {
                Log(L"stopping mod for reload");
                if (stop) stop();
                Sleep(300);
                FreeLibrary(mod); mod = nullptr; stop = nullptr; wantsReload = nullptr;
            }
            loaded = Stamp(source);
            std::wstring copy = dataDir + L"loaded-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(++generation) + L".dll";
            if (!CopyFileW(source.c_str(), copy.c_str(), FALSE)) { Log(L"copy of the mod failed"); Sleep(2000); continue; }
            mod = LoadLibraryW(copy.c_str());
            if (!mod) { Log(L"mod failed to load"); Sleep(2000); continue; }
            auto start = (StartFn)GetProcAddress(mod, "ModStart");
            stop = (StopFn)GetProcAddress(mod, "ModStop");
            wantsReload = (WantsReloadFn)GetProcAddress(mod, "ModWantsReload");
            if (!start || !stop) { Log(L"mod exports missing"); FreeLibrary(mod); mod = nullptr; continue; }
            start(modDir.c_str(), dataDir.c_str());
            Log((L"mod started, generation " + std::to_wstring(generation)).c_str());
        }
        Sleep(1000);
    }
}

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, void*) {
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    DisableThreadLibraryCalls(self);
    wchar_t path[MAX_PATH * 4]{}; GetModuleFileNameW(self, path, MAX_PATH * 4);
    std::wstring dir = path; dir = dir.substr(0, dir.find_last_of(L"\\/") + 1);
    modDir = dir + L"SatisfactoryAccess\\";
    wchar_t local[MAX_PATH * 4]{}; GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH * 4);
    dataDir = std::wstring(local) + L"\\Satisfactory Access\\";
    CreateDirectoryW(dataDir.c_str(), nullptr);
    // Old private copies from earlier sessions.
    WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileW((dataDir + L"loaded-*.dll").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) { do DeleteFileW((dataDir + fd.cFileName).c_str()); while (FindNextFileW(h, &fd)); FindClose(h); }
    HANDLE t = CreateThread(nullptr, 0, Loader, nullptr, 0, nullptr);
    if (t) CloseHandle(t);
    return TRUE;
}
