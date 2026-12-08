// Developer tool: explores the game's DLLs with their shipped PDBs, offline.
//   symtool find <dll> <mask>              symbols matching a mask (decorated names)
//   symtool vtable <dll> <symbol> <count>  entries of a vftable, named
//   symtool type <dll> <TypeName>          members of a type with offsets
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dbghelp.h>
#include <cstdio>
#include <string>
#pragma comment(lib, "dbghelp.lib")

enum { SymTagFunction = 5, SymTagData = 7, SymTagBaseClass = 18 };
static HANDLE proc = (HANDLE)0x5A17;
static DWORD64 base;

static BOOL CALLBACK Enum(PSYMBOL_INFOW s, ULONG, PVOID) {
    wprintf(L"%llx +%llx %s\n", s->Address, s->Address - base, s->Name);
    return TRUE;
}
static std::wstring Name(ULONG64 module, ULONG index, IMAGEHLP_SYMBOL_TYPE_INFO what = TI_GET_SYMNAME) {
    WCHAR* n = nullptr;
    if (!SymGetTypeInfo(proc, module, index, what, &n) || !n) return L"?";
    std::wstring r = n; LocalFree(n); return r;
}
static void Members(ULONG64 module, ULONG type, int depth) {
    DWORD count = 0;
    if (!SymGetTypeInfo(proc, module, type, TI_GET_CHILDRENCOUNT, &count) || !count) return;
    auto* p = (TI_FINDCHILDREN_PARAMS*)calloc(1, sizeof(TI_FINDCHILDREN_PARAMS) + count * sizeof(ULONG));
    p->Count = count;
    if (SymGetTypeInfo(proc, module, type, TI_FINDCHILDREN, p)) {
        for (DWORD i = 0; i < count; i++) {
            ULONG c = p->ChildId[i]; DWORD tag = 0; SymGetTypeInfo(proc, module, c, TI_GET_SYMTAG, &tag);
            DWORD offset = 0; ULONG64 len = 0; ULONG t = 0;
            SymGetTypeInfo(proc, module, c, TI_GET_TYPEID, &t);
            SymGetTypeInfo(proc, module, t, TI_GET_LENGTH, &len);
            if (tag == SymTagData && SymGetTypeInfo(proc, module, c, TI_GET_OFFSET, &offset))
                wprintf(L"%*s+%04x (%llu) %s : %s\n", depth * 2, L"", offset, len, Name(module, c).c_str(), Name(module, t).c_str());
            else if (tag == SymTagBaseClass) {
                SymGetTypeInfo(proc, module, c, TI_GET_OFFSET, &offset);
                wprintf(L"%*sbase +%04x %s\n", depth * 2, L"", offset, Name(module, t).c_str());
            } else if (tag == SymTagFunction) {
                DWORD vo = 0; BOOL isVirtual = SymGetTypeInfo(proc, module, c, TI_GET_VIRTUALBASEOFFSET, &vo);
                if (isVirtual) wprintf(L"%*svirtual @%u %s\n", depth * 2, L"", vo / 8, Name(module, c).c_str());
            }
        }
    }
    free(p);
}

int wmain(int argc, wchar_t** argv) {
    if (argc < 4) { puts("usage: symtool find|vtable|type <dll> ..."); return 1; }
    SymSetOptions(SYMOPT_DEFERRED_LOADS | SYMOPT_FAIL_CRITICAL_ERRORS | SYMOPT_PUBLICS_ONLY * 0);
    if (!SymInitializeW(proc, nullptr, FALSE)) { puts("SymInitialize failed"); return 1; }
    HMODULE image = LoadLibraryExW(argv[2], nullptr, DONT_RESOLVE_DLL_REFERENCES);
    if (!image) { printf("cannot map %ls (%lu)\n", argv[2], GetLastError()); return 1; }
    base = (DWORD64)image;
    base = SymLoadModuleExW(proc, nullptr, argv[2], nullptr, (DWORD64)image, 0, nullptr, 0);
    if (!base) { printf("SymLoadModule failed %lu\n", GetLastError()); return 1; }
    IMAGEHLP_MODULEW64 info{ sizeof(info) }; SymGetModuleInfoW64(proc, base, &info);
    wprintf(L"pdb: %s (type %d)\n", info.LoadedPdbName, info.SymType);
    std::wstring cmd = argv[1];
    if (cmd == L"find") SymEnumSymbolsW(proc, base, argv[3], Enum, nullptr);
    else if (cmd == L"vtable") {
        char buf[sizeof(SYMBOL_INFOW) + 2048]{}; auto* s = (PSYMBOL_INFOW)buf; s->SizeOfStruct = sizeof(SYMBOL_INFOW); s->MaxNameLen = 1000;
        if (!SymFromNameW(proc, argv[3], s)) { puts("symbol not found"); return 1; }
        int count = argc > 4 ? _wtoi(argv[4]) : 40;
        auto* table = (DWORD64*)s->Address;
        for (int i = 0; i < count; i++) {
            DWORD64 f = table[i], d = 0;
            if (!SymFromAddrW(proc, f, &d, s)) { wprintf(L"[%d] %llx ?\n", i, f); continue; }
            wprintf(L"[%d] +%llx %s\n", i, f - base, s->Name);
            s->MaxNameLen = 1000;
        }
    } else if (cmd == L"type") {
        char buf[sizeof(SYMBOL_INFOW) + 2048]{}; auto* s = (PSYMBOL_INFOW)buf; s->SizeOfStruct = sizeof(SYMBOL_INFOW); s->MaxNameLen = 1000;
        if (!SymGetTypeFromNameW(proc, base, argv[3], s)) { puts("type not found"); return 1; }
        wprintf(L"%s size %u\n", s->Name, s->Size);
        Members(base, s->TypeIndex, 1);
    }
    return 0;
}
