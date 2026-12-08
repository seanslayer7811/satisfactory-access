// Satisfactory Access: screen reader support for Satisfactory's menus.
// Loaded by the dwmapi.dll proxy (proxy.cpp), which can reload it while the
// game runs. Everything that touches the engine runs on the game thread, in a
// 50 ms timer on the game window (the window's thread is the game thread).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <sapi.h>
#include <string>
#include <vector>
#include <deque>
#include <mutex>
#include <atomic>
#include <fstream>
#include <sstream>
#include <functional>
#include <algorithm>
#include "engine.h"
#include "pad.h"

static const wchar_t* VERSION = L"0.2";

static std::wstring modDir, dataDir, devDir;
static Engine E;
static bool bound = false;
static HWND gameWindow = nullptr;
static WNDPROC original = nullptr;
static std::atomic<bool> stopping{false};
static std::atomic<bool> wantsReload{false};
static std::atomic<ULONGLONG> lastTickAt{0};
static std::atomic<int> tickCount{0}, phase{0}, devChecks{0};
// Set by the tick (game thread), read by the window procedure (same thread).
static bool menuKeys = false;      // a menu is up: arrows, Enter, Escape press the pad
static bool editingText = false;   // a text box has the focus: only Up and Down press the pad
static bool swallowed[256]{};
static bool swallowChar = false;
static HANDLE stoppedEvent = nullptr, watcherThread = nullptr, speechThread = nullptr, speechWake = nullptr;
static std::mutex speechLock;
static std::wstring pendingSpeech;
static bool pendingInterrupt = true;
static constexpr UINT_PTR TIMER_ID = 0x5A71;
static constexpr UINT WM_MOD_START = WM_APP + 0x5A0;
static constexpr UINT WM_MOD_STOP = WM_APP + 0x5A1;

// ---------------------------------------------------------------------------
// Text helpers and logging
// ---------------------------------------------------------------------------
static std::string Utf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0); WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}
static std::wstring Wide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0); MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}
static void Log(const std::wstring& line) {
    std::ofstream f(dataDir + L"access.log", std::ios::app | std::ios::binary);
    SYSTEMTIME t; GetLocalTime(&t);
    char stamp[32]; sprintf_s(stamp, "%02d:%02d:%02d.%03d ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    f << stamp << Utf8(line) << "\n";
}
// Rich text markup: <Style>text</>, <img id="..."/>; removed, keeping the text.
static std::wstring StripMarkup(const std::wstring& s) {
    std::wstring r; r.reserve(s.size());
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == L'<') {
            size_t end = s.find(L'>', i);
            if (end != std::wstring::npos && end - i < 200) {
                std::wstring tag = s.substr(i + 1, end - i - 1);
                bool looksLikeTag = tag.empty() || tag == L"/" || iswalpha(tag[0]) || tag[0] == L'/';
                if (looksLikeTag) {
                    if (tag.size() > 1 && tag.back() == L'/') r += L' '; // inline image
                    i = end; continue;
                }
            }
        }
        r += s[i];
    }
    return r;
}
static std::wstring Trim(const std::wstring& s) {
    size_t a = 0, b = s.size();
    while (a < b && iswspace(s[a])) a++;
    while (b > a && iswspace(s[b - 1])) b--;
    std::wstring r = s.substr(a, b - a);
    for (auto& c : r) if (c == L'\r' || c == L'\n' || c == L'\t') c = L' ';
    return r;
}

// ---------------------------------------------------------------------------
// Speech: NVDA when it runs, otherwise SAPI, on a worker thread.
// ---------------------------------------------------------------------------
static void Say(const std::wstring& text, bool interrupt = true) {
    if (text.empty()) return;
    Log((interrupt ? L"SAY " : L"QUEUE ") + text);
    {
        std::lock_guard<std::mutex> g(speechLock);
        if (!interrupt && !pendingSpeech.empty()) pendingSpeech += L". ";
        else if (interrupt) pendingSpeech.clear();
        pendingSpeech += text;
        pendingInterrupt = interrupt;
    }
    SetEvent(speechWake);
}
// Speech goes through Tolk (Tolk.dll in the mod folder), inside the game
// process: NVDA through its controller client (nvdaControllerClient64.dll,
// beside Tolk), JAWS and other screen readers Tolk knows, and SAPI when none
// runs. All Tolk calls stay on this one thread.
static DWORD WINAPI SpeechWorker(void*) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    // Tolk loads the screen readers' client DLLs by name; they are in the mod
    // folder, not next to the game executable. Loading the NVDA client by its
    // full path first makes Tolk's load by name find it.
    SetDllDirectoryW(modDir.c_str());
    LoadLibraryW((modDir + L"nvdaControllerClient64.dll").c_str());
    HMODULE tolk = LoadLibraryW((modDir + L"Tolk.dll").c_str());
    using LoadFn = void(__cdecl*)(); using BoolFn = void(__cdecl*)(bool);
    using OutputFn = bool(__cdecl*)(const wchar_t*, bool); using DetectFn = const wchar_t*(__cdecl*)();
    auto load = tolk ? (LoadFn)GetProcAddress(tolk, "Tolk_Load") : nullptr;
    auto unload = tolk ? (LoadFn)GetProcAddress(tolk, "Tolk_Unload") : nullptr;
    auto trySapi = tolk ? (BoolFn)GetProcAddress(tolk, "Tolk_TrySAPI") : nullptr;
    auto output = tolk ? (OutputFn)GetProcAddress(tolk, "Tolk_Output") : nullptr;
    auto detect = tolk ? (DetectFn)GetProcAddress(tolk, "Tolk_DetectScreenReader") : nullptr;
    bool useTolk = load && unload && output;
    if (useTolk) {
        if (trySapi) trySapi(true); // SAPI when no screen reader runs
        load();
    }
    SetDllDirectoryW(nullptr);
    std::wstring reader;
    if (useTolk && detect) { const wchar_t* r = detect(); reader = r ? r : L""; }
    Log(useTolk ? L"Tolk loaded, screen reader: " + (reader.empty() ? std::wstring(L"none (SAPI)") : reader)
                : L"Tolk.dll not found or incomplete; SAPI only");
    // Without Tolk: SAPI directly.
    ISpVoice* voice = nullptr;
    if (!useTolk) CoCreateInstance(CLSID_SpVoice, nullptr, CLSCTX_ALL, IID_ISpVoice, (void**)&voice);
    ULONGLONG nextDetect = GetTickCount64() + 5000;
    while (!stopping) {
        WaitForSingleObject(speechWake, INFINITE);
        if (stopping) break;
        std::wstring text; bool interrupt;
        { std::lock_guard<std::mutex> g(speechLock); text.swap(pendingSpeech); interrupt = pendingInterrupt; pendingInterrupt = true; }
        if (text.empty()) continue;
        if (useTolk) {
            // Note a screen reader started or stopped since (NVDA restarted).
            if (detect && GetTickCount64() >= nextDetect) {
                nextDetect = GetTickCount64() + 5000;
                const wchar_t* r = detect(); std::wstring now = r ? r : L"";
                if (now != reader) { reader = now; Log(L"Screen reader now: " + (now.empty() ? std::wstring(L"none (SAPI)") : now)); }
            }
            output(text.c_str(), interrupt); // interrupt: stops what is being said first
        } else if (voice) voice->Speak(text.c_str(), SPF_ASYNC | SPF_IS_NOT_XML | (interrupt ? SPF_PURGEBEFORESPEAK : 0), nullptr);
    }
    if (useTolk) unload();
    if (tolk) FreeLibrary(tolk);
    if (voice) voice->Release();
    CoUninitialize();
    return 0;
}

// ---------------------------------------------------------------------------
// Reading the focus
// ---------------------------------------------------------------------------
static bool Contains(SWidget* root, SWidget* target, int depth = 0) {
    if (root == target) return true;
    if (depth > 60) return false;
    for (SWidget* c : E.Children(root)) if (Contains(c, target, depth + 1)) return true;
    return false;
}
// A focusable widget under root, other than skip and its own subtree.
static bool OtherControl(SWidget* root, SWidget* skip, int depth = 0) {
    if (root == skip || depth > 60 || !Engine::Visible(root)) return false;
    if (depth > 0 && E.Focusable(root)) return true;
    for (SWidget* c : E.Children(root)) if (OtherControl(c, skip, depth + 1)) return true;
    return false;
}
static void CollectTexts(SWidget* w, std::vector<std::wstring>& out, int depth = 0) {
    if (depth > 60 || !Engine::Visible(w) || out.size() > 40) return;
    std::wstring t = Trim(StripMarkup(E.Text(w)));
    if (!t.empty() && (out.empty() || out.back() != t)) out.push_back(t);
    for (SWidget* c : E.Children(w)) CollectTexts(c, out, depth + 1);
}
static bool FindType(SWidget* w, const wchar_t* type, SWidget*& found, int depth = 0) {
    if (depth > 30 || !Engine::Visible(w)) return false;
    if (E.TypeName(w) == type) { found = w; return true; }
    for (SWidget* c : E.Children(w)) if (FindType(c, type, found, depth + 1)) return true;
    return false;
}

// Texts under w that are not inside a control (headings, messages).
static void CollectLooseTexts(SWidget* w, std::vector<std::wstring>& out, int depth = 0, size_t limit = 40) {
    if (depth > 60 || !Engine::Visible(w) || out.size() > limit) return;
    if (depth > 0 && E.Focusable(w)) return;
    // Controller hints are listed with F6, not read as text.
    if (void* u = E.UserWidget(w)) if (E.ClassName(u).find(L"ButtonHint") != std::wstring::npos) return;
    std::wstring t = Trim(StripMarkup(E.Text(w)));
    if (!t.empty() && (out.empty() || out.back() != t)) out.push_back(t);
    for (SWidget* c : E.Children(w)) CollectLooseTexts(c, out, depth + 1, limit);
}
static std::wstring Collapse(const std::wstring& s) {
    std::wstring r;
    for (wchar_t c : s) {
        if (c == L' ' && !r.empty() && r.back() == L' ') continue;
        // "Main Menu?." and "fields.." from joining sentences: one mark is enough.
        if ((c == L'.' || c == L',') && !r.empty() && (r.back() == L'.' || r.back() == L'?' || r.back() == L'!' || r.back() == L':')) continue;
        r += c;
    }
    return r;
}

// Developer: the properties of every user widget in the focused row and the
// two around it.
static void CollectUserWidgets(SWidget* w, std::vector<void*>& out, int depth = 0) {
    if (depth > 40 || !Engine::Visible(w) || out.size() > 30) return;
    if (void* u = E.UserWidget(w)) out.push_back(u);
    for (SWidget* c : E.Children(w)) CollectUserWidgets(c, out, depth + 1);
}
// A user widget around the focus: its Slate widget and its UObject.
struct Level { SWidget* widget; void* object; };

struct Description {
    std::wstring speech;              // what is said
    std::vector<std::wstring> parts;  // the same, piece by piece (label, value, role, state)
    std::wstring screen;              // outermost user widget class
    std::wstring chain;               // user widget classes, focus outwards (for the log)
    std::vector<Level> levels;        // user widgets, focus outwards
    SWidget* row = nullptr;
};

// Spoken names for screens and panels. An empty name means: say nothing
// for it (a container whose own texts are not a name).
static const struct { const wchar_t* cls; const wchar_t* name; } screenNames[] = {
    {L"BP_FrontEnd_C", L""},
    {L"BP_MainMenuWidget_C", L"Main menu"},
    {L"Widget_SubMenuBackground_C", L""},
    {L"Widget_MenuSwitcherContainer_C", L""},
    {L"Widget_Scrollbox_C", L""},
    {L"BPW_Options_C", L"Options"},
    {L"Widget_PlayMenu_Alpha_C", L"New Game"},
    {L"BP_GameUI_C", L""},
    {L"BP_PauseWidget_C", L"Pause menu"},
    {L"Widget_LoadSession_C", L"Load"},
    {L"Widget_Window_DarkMode_C", L""},
    {L"Widget_Window_ContentBackground_DarkMode_C", L""},
};

static bool Has(const std::wstring& s, const wchar_t* part) { return s.find(part) != std::wstring::npos; }

static SWidget* FindUserWidgetObject(SWidget* w, void* object, int depth = 0) {
    if (depth > 60 || !Engine::Visible(w)) return nullptr;
    if (E.UserWidget(w) == object) return w;
    for (SWidget* c : E.Children(w)) if (SWidget* r = FindUserWidgetObject(c, object, depth + 1)) return r;
    return nullptr;
}
static std::wstring ButtonLabel(SWidget* root, void* button) {
    if (!button) return L"";
    SWidget* w = FindUserWidgetObject(root, button);
    if (!w) return L"";
    std::vector<std::wstring> t; CollectTexts(w, t);
    return t.empty() ? L"" : t[0];
}

// What to say when the focus enters a new screen, panel, group or popup.
static std::wstring Humanize(std::wstring n) {
    for (const wchar_t* p : {L"BPW_", L"Widget_", L"BP_"}) if (n.rfind(p, 0) == 0) { n = n.substr(wcslen(p)); break; }
    if (n.size() > 2 && n.compare(n.size() - 2, 2, L"_C") == 0) n.resize(n.size() - 2);
    std::wstring r;
    for (size_t i = 0; i < n.size(); i++) {
        if (n[i] == L'_') { r += L' '; continue; }
        if (i > 0 && iswupper(n[i]) && iswlower(n[i - 1])) r += L' ';
        r += n[i];
    }
    return r;
}
static std::wstring ContextSpeech(const Level& l, const std::wstring& outerClass) {
    std::wstring cls = E.ClassName(l.object);
    for (auto& s : screenNames) if (cls == s.cls) return s.name;
    // Screens of the title menu are named after their class (BPW_JoinGame_C).
    if (outerClass == L"Widget_MenuSwitcherContainer_C") return Humanize(cls);
    // The game's popups: title, message, and how to answer.
    if (E.FindProperty(l.object, L"mPopupData")) {
        std::wstring title = Trim(StripMarkup(E.ValueAt(l.object, L"mPopupData.Title")));
        std::wstring body = Trim(StripMarkup(E.ValueAt(l.object, L"mPopupData.Body")));
        std::wstring confirm = ButtonLabel(l.widget, E.ReadObject(l.object, L"mConfirmButton"));
        std::wstring cancel = ButtonLabel(l.widget, E.ReadObject(l.object, L"mCancelButtonRef"));
        std::wstring r = title;
        if (!body.empty()) r += (r.empty() ? L"" : L". ") + body;
        if (!confirm.empty()) r += L". Enter: " + confirm;
        if (!cancel.empty()) r += L". Escape: " + cancel;
        return Collapse(r);
    }
    std::vector<std::wstring> texts;
    CollectLooseTexts(l.widget, texts);
    // Popups and messages are read whole; anything else only when its loose
    // text is a title (one or two pieces), not a list.
    bool popup = Has(cls, L"Popup") || Has(cls, L"Screen") || Has(cls, L"Modal") || Has(cls, L"Dialog") || Has(cls, L"Message");
    if (!popup && texts.size() > 2) return L"";
    std::wstring r;
    for (auto& t : texts) {
        if (r.size() > 800) break;
        if (!r.empty()) r += (r.back() == L'.' || r.back() == L'!' || r.back() == L'?' || r.back() == L':') ? L" " : L". ";
        r += t;
    }
    return Collapse(r);
}

// The kind of control and its state, from the game's widget classes first,
// then from Slate's.
static void RoleOf(SWidget* row, SWidget* focused, std::wstring& role, std::wstring& state) {
    std::vector<void*> widgets;
    CollectUserWidgets(row, widgets);
    for (SWidget* w = focused; w && w != E.Parent(row); w = E.Parent(w))
        if (void* u = E.UserWidget(w)) if (std::find(widgets.begin(), widgets.end(), u) == widgets.end()) widgets.push_back(u);
    for (void* u : widgets) {
        std::wstring cls = E.ClassName(u);
        bool b;
        if (Has(cls, L"Checkbox") && E.ReadBool(u, L"mIsChecked", b)) { role = L"check box"; state = b ? L"checked" : L"not checked"; return; }
        if (Has(cls, L"OptionSelection")) { role = L"selector"; return; }
        if (Has(cls, L"OptionsSlider")) { role = L"slider"; return; }
        if (Has(cls, L"DropdownBox")) { role = L"drop down"; return; }
    }
    for (void* u : widgets) {
        bool selected;
        if (E.ClassName(u) == L"Widget_FrontEnd_Button_C" && E.ReadBool(u, L"IsSelected", selected) && selected) {
            role = L"button"; state = L"selected"; return;
        }
    }
    SWidget* found = nullptr;
    if (FindType(row, L"SCheckBox", found)) {
        role = L"check box";
        int s = E.CheckState(found);
        state = s == 1 ? L"checked" : s == 0 ? L"not checked" : L"";
    } else if (FindType(row, L"SSlider", found)) role = L"slider";
    else if (FindType(row, L"SEditableText", found)) role = L"edit";
    else if (FindType(row, L"SComboButton", found)) role = L"combo box";
    else if (FindType(row, L"SSpinBox", found)) role = L"spin box";
    else if (FindType(row, L"SButton", found) || E.TypeName(focused) == L"SButton") role = L"button";
}

// The text just before a control that has no label of its own ("Session
// Name" before its text box), unless another control comes first.
static std::wstring PrecedingLabel(SWidget* row) {
    SWidget* child = row;
    for (int up = 0; up < 3; up++) {
        SWidget* p = E.Parent(child);
        if (!p) break;
        auto kids = E.Children(p);
        int idx = -1;
        for (int i = 0; i < (int)kids.size(); i++) if (kids[i] == child) idx = i;
        for (int i = idx - 1; i >= 0; i--) {
            if (!Engine::Visible(kids[i])) continue;
            if (E.Focusable(kids[i]) || OtherControl(kids[i], nullptr)) return L"";
            std::vector<std::wstring> t;
            CollectLooseTexts(kids[i], t);
            if (!t.empty()) return t.back();
        }
        child = p;
    }
    return L"";
}
// A name from the widget itself for a control without text ("mYouTube").
static std::wstring NameFromObject(void* object) {
    std::wstring n = E.ObjectName(object);
    if (n.empty() || n.find(L"_C_") != std::wstring::npos || n.find(L"Widget_") == 0 || n.find(L"BPW_") == 0) return L"";
    if (n.size() > 1 && n[0] == L'm' && iswupper(n[1])) n = n.substr(1);
    std::wstring r;
    for (size_t i = 0; i < n.size(); i++) {
        if (n[i] == L'_') { r += L' '; continue; }
        if (i > 0 && iswupper(n[i]) && iswlower(n[i - 1])) r += L' ';
        r += n[i];
    }
    return r;
}

static Description Describe(SWidget* focused) {
    Description d;
    // The row: the largest ancestor holding no other control.
    SWidget* row = focused;
    for (int i = 0; i < 8; i++) {
        SWidget* p = E.Parent(row);
        if (!p || OtherControl(p, focused)) break;
        row = p;
    }
    std::vector<std::wstring> texts;
    CollectTexts(row, texts);
    {
        // A row full of text (the credits around their Back button): the
        // control's own text is enough.
        size_t total = 0; for (auto& t : texts) total += t.size();
        std::vector<std::wstring> own; CollectTexts(focused, own);
        if (total > 400 && !own.empty()) texts = own;
    }
    std::wstring role, state;
    RoleOf(row, focused, role, state);
    if (role == L"edit") {
        // The typed text is the value; an empty box says so.
        SWidget* box = nullptr;
        if (FindType(row, L"SEditableText", box) && Trim(E.Text(box)).empty()) state = L"blank";
    }
    if (texts.empty() || role == L"edit" || role == L"check box" || role == L"slider") {
        std::wstring label = PrecedingLabel(row);
        if (!label.empty() && std::find(texts.begin(), texts.end(), label) == texts.end()) texts.insert(texts.begin(), label);
    }
    if (texts.empty()) {
        for (SWidget* w = focused; w; w = E.Parent(w)) {
            if (void* u = E.UserWidget(w)) { std::wstring n = NameFromObject(u); if (!n.empty()) texts.push_back(n); break; }
            if (w == row) break;
        }
        if (texts.empty()) { std::vector<void*> inner; CollectUserWidgets(row, inner); for (void* u : inner) { std::wstring n = NameFromObject(u); if (!n.empty()) { texts.push_back(n); break; } } }
    }
    d.parts = texts;
    if (!role.empty()) d.parts.push_back(role);
    if (!state.empty()) d.parts.push_back(state);
    if (!Engine::Enabled(focused)) d.parts.push_back(L"unavailable");
    std::wstring s;
    for (auto& t : d.parts) { if (!s.empty()) s += L", "; s += t; }
    d.speech = Collapse(s);
    d.row = row;

    for (SWidget* w = focused; w; w = E.Parent(w)) {
        if (void* u = E.UserWidget(w)) {
            d.levels.push_back({w, u});
            std::wstring cls = E.ClassName(u);
            if (!d.chain.empty()) d.chain += L" < ";
            d.chain += cls;
            d.screen = cls;
        }
    }
    return d;
}

// ---------------------------------------------------------------------------
// Developer dump
// ---------------------------------------------------------------------------
static void DumpTree(std::wostringstream& o, SWidget* w, int depth, bool all, SWidget* focus) {
    if (depth > 80) return;
    bool vis = Engine::Visible(w);
    if (!vis && !all) return;
    o << std::wstring(depth * 2, L' ') << E.TypeName(w);
    if (w == focus) o << L" [FOCUS]";
    if (!vis) o << L" (hidden)";
    if (E.Focusable(w)) o << L" focusable";
    if (!Engine::Enabled(w)) o << L" disabled";
    if (void* u = E.UserWidget(w)) o << L" <" << E.ClassName(u) << L" " << E.ObjectName(u) << L">";
    std::wstring t = Trim(StripMarkup(E.Text(w)));
    if (!t.empty()) o << L" \"" << t << L"\"";
    o << L"\n";
    for (SWidget* c : E.Children(w)) DumpTree(o, c, depth + 1, all, focus);
}
static std::wstring Dump(const std::wstring& file, bool all) {
    std::wostringstream o;
    SharedPtr f = E.Focused();
    o << L"Focus chain:\n";
    for (SWidget* w = f.object; w; w = E.Parent(w)) {
        o << L"  " << E.TypeName(w);
        if (void* u = E.UserWidget(w)) o << L" <" << E.ClassName(u) << L" " << E.ObjectName(u) << L">";
        if (E.Focusable(w)) o << L" focusable";
        o << L"\n";
    }
    if (f.object) o << L"Described: " << Describe(f.object).speech << L"\n";
    o << L"\nWindows:\n";
    for (SWidget* w : E.Windows()) DumpTree(o, w, 1, all, f.object);
    Engine::Release(f);
    std::ofstream out(devDir + file, std::ios::binary);
    out << Utf8(o.str());
    return devDir + file;
}

// ---------------------------------------------------------------------------
// The tick
// ---------------------------------------------------------------------------
static SWidget* lastFocus = nullptr;
static std::wstring lastSpeech, lastScreen, lastSaid;
static ULONGLONG nextDescribe = 0;
static int errors = 0;
static std::deque<std::wstring> keyEvents;
static std::vector<void*> lastLevels;
static std::vector<std::wstring> lastParts;
static ULONGLONG detailsAt = 0;
static SWidget* detailsFocus = nullptr;
static bool detailsBaselineOnly = false;
static bool screenChanged = false;
static std::vector<std::wstring> prevLoose;
static bool frontEnd = false;

static bool FindUserWidget(SWidget* w, const wchar_t* cls, int depth = 0) {
    if (depth > 14 || !Engine::Visible(w)) return false;
    if (void* u = E.UserWidget(w)) if (E.ClassName(u) == cls) return true;
    for (SWidget* c : E.Children(w)) if (FindUserWidget(c, cls, depth + 1)) return true;
    return false;
}

// Every visible text of the screen the focus is in (the outermost user widget
// below the root), or of the whole window when nothing is focused.
static std::wstring ScreenText() {
    SharedPtr f = E.Focused();
    SWidget* root = nullptr;
    if (f.object) {
        Description d = Describe(f.object);
        if (d.levels.size() >= 2) root = d.levels[d.levels.size() - 2].widget;
        else if (!d.levels.empty()) root = d.levels.back().widget;
    }
    std::vector<std::wstring> texts;
    if (root) CollectTexts(root, texts);
    else for (SWidget* w : E.Windows()) CollectTexts(w, texts);
    Engine::Release(f);
    std::wstring r;
    for (auto& t : texts) { if (!r.empty()) r += L". "; r += t; }
    return r.empty() ? L"No text" : Collapse(r);
}

static std::wstring Props(const std::wstring& file) {
    std::wstring o;
    SharedPtr f = E.Focused();
    if (f.object) {
        Description d = Describe(f.object);
        std::vector<void*> objs;
        CollectUserWidgets(d.row, objs);
        int outside = 0;
        for (auto& l : d.levels) {
            if (std::find(objs.begin(), objs.end(), l.object) != objs.end()) continue;
            objs.push_back(l.object);
            if (++outside >= 2) break;
        }
        for (void* u : objs) o += E.ClassName(u) + L" " + E.ObjectName(u) + L"\n" + E.DescribeProperties(u) + L"\n";
    } else o = L"no focus\n";
    Engine::Release(f);
    std::ofstream out(devDir + file, std::ios::binary);
    out << Utf8(o);
    return devDir + file;
}

// ---------------------------------------------------------------------------
// Controller hints on screen ("X Apply", "Y Reset", "B Back"): listed with F6,
// pressed with Ctrl+number (the controller button, held when the hint is a
// long press).
// ---------------------------------------------------------------------------
struct Hint { std::wstring text; std::string button; double hold; };
static std::string PadButtonFor(const std::wstring& key) {
    static const struct { const wchar_t* key; const char* button; } map[] = {
        {L"Gamepad_FaceButton_Bottom", "a"}, {L"Gamepad_FaceButton_Right", "b"}, {L"Gamepad_FaceButton_Left", "x"},
        {L"Gamepad_FaceButton_Top", "y"}, {L"Gamepad_LeftShoulder", "lb"}, {L"Gamepad_RightShoulder", "rb"},
        {L"Gamepad_LeftTrigger", "lt"}, {L"Gamepad_RightTrigger", "rt"}, {L"Gamepad_Special_Left", "back"},
        {L"Gamepad_Special_Right", "start"}, {L"Gamepad_LeftThumbstick", "ls"}, {L"Gamepad_RightThumbstick", "rs"},
        {L"Gamepad_DPad_Up", "up"}, {L"Gamepad_DPad_Down", "down"}, {L"Gamepad_DPad_Left", "left"}, {L"Gamepad_DPad_Right", "right"}};
    for (auto& m : map) if (key == m.key) return m.button;
    return "";
}
// The keyboard key the mod gives a controller button in menus.
static std::wstring KeyboardFor(const std::string& b) {
    if (b == "a") return L"Enter"; if (b == "b") return L"Escape"; if (b == "x") return L"Delete"; if (b == "y") return L"Insert";
    if (b == "lb") return L"Page Up"; if (b == "rb") return L"Page Down"; if (b == "lt") return L"Shift Page Up"; if (b == "rt") return L"Shift Page Down";
    if (b == "up" || b == "down" || b == "left" || b == "right") return L"arrow " + Wide(b);
    return L"";
}
static void CollectHints(SWidget* w, std::vector<Hint>& out, int depth = 0) {
    if (depth > 80 || !Engine::Visible(w) || out.size() > 20) return;
    if (void* u = E.UserWidget(w)) {
        std::wstring key = E.ValueAt(u, L"mKeyHint.Key.KeyName");
        if (!key.empty()) {
            if (key == L"None" || E.ValueAt(u, L"mKeyHint.Disabled") == L"true") return;
            std::wstring text = E.ValueAt(u, L"mKeyHint.HintText");
            if (text.empty()) { std::vector<std::wstring> t; CollectTexts(w, t); if (!t.empty()) text = t[0]; }
            std::string button = PadButtonFor(key);
            double hold = _wtof(E.ValueAt(u, L"mKeyHint.LongPressSeconds").c_str());
            if (!text.empty() && !button.empty() && text != L"Not shown") {
                for (auto& h : out) if (h.text == text && h.button == button) return; // shown twice
                out.push_back({Trim(text), button, hold});
            }
            return;
        }
    }
    for (SWidget* c : E.Children(w)) CollectHints(c, out, depth + 1);
}
static std::vector<Hint> Hints() {
    std::vector<Hint> out;
    for (SWidget* w : E.Windows()) CollectHints(w, out);
    return out;
}
static std::wstring HintsSpeech() {
    auto hints = Hints();
    if (hints.empty()) return L"No actions shown";
    std::wstring r;
    for (size_t i = 0; i < hints.size() && i < 9; i++) {
        std::wstring key = KeyboardFor(hints[i].button);
        r += std::to_wstring(i + 1) + L", " + hints[i].text;
        if (!key.empty()) r += L": " + key;
        if (hints[i].hold > 0) r += L", hold";
        r += L". ";
    }
    return r;
}
static void PressHint(int n) {
    auto hints = Hints();
    if (n < 1 || n > (int)hints.size()) { Say(L"No action " + std::to_wstring(n)); return; }
    const Hint& h = hints[n - 1];
    unsigned ms = h.hold > 0 ? (unsigned)(h.hold * 1000) + 300 : 80;
    Pad::Press(h.button, ms);
    Say(h.text);
}

// The first visible user widget with this object or class name.
static SWidget* FindUserWidgetNamed(SWidget* w, const std::wstring& name, void** object, int depth = 0) {
    if (depth > 80 || !Engine::Visible(w)) return nullptr;
    if (void* u = E.UserWidget(w)) if (E.ObjectName(u) == name || E.ClassName(u) == name) { *object = u; return w; }
    for (SWidget* c : E.Children(w)) if (SWidget* r = FindUserWidgetNamed(c, name, object, depth + 1)) return r;
    return nullptr;
}
static std::wstring PropsOf(const std::wstring& name) {
    void* u = nullptr;
    for (SWidget* w : E.Windows()) if (FindUserWidgetNamed(w, name, &u)) break;
    if (!u) return L"not found\n";
    return E.ClassName(u) + L" " + E.ObjectName(u) + L"\n" + E.DescribeProperties(u);
}

static UINT KeyCode(const std::wstring& name);
// Developer: a real key press through SendInput (the game must be in front).
static bool SendKey(const std::wstring& name) {
    UINT vk = KeyCode(name);
    if (!vk || GetForegroundWindow() != gameWindow) return false;
    bool ext = vk == VK_UP || vk == VK_DOWN || vk == VK_LEFT || vk == VK_RIGHT;
    INPUT in[2]{};
    for (int i = 0; i < 2; i++) {
        in[i].type = INPUT_KEYBOARD; in[i].ki.wVk = (WORD)vk;
        in[i].ki.wScan = (WORD)MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
        in[i].ki.dwFlags = (ext ? KEYEVENTF_EXTENDEDKEY : 0) | (i ? KEYEVENTF_KEYUP : 0);
    }
    return SendInput(2, in, sizeof(INPUT)) == 2;
}
static UINT KeyCode(const std::wstring& name) {
    UINT vk = 0;
    if (name == L"up") vk = VK_UP; else if (name == L"down") vk = VK_DOWN;
    else if (name == L"left") vk = VK_LEFT; else if (name == L"right") vk = VK_RIGHT;
    else if (name == L"enter") vk = VK_RETURN; else if (name == L"escape") vk = VK_ESCAPE;
    else if (name == L"tab") vk = VK_TAB; else if (name == L"space") vk = VK_SPACE;
    else if (name == L"backspace") vk = VK_BACK;
    else if (name.size() == 1) vk = towupper(name[0]);
    return vk;
}
// Developer: a key press posted to the game window, as the keyboard would.
static bool PostKey(const std::wstring& name) {
    UINT vk = 0;
    if (name == L"up") vk = VK_UP; else if (name == L"down") vk = VK_DOWN;
    else if (name == L"left") vk = VK_LEFT; else if (name == L"right") vk = VK_RIGHT;
    else if (name == L"enter") vk = VK_RETURN; else if (name == L"escape") vk = VK_ESCAPE;
    else if (name == L"tab") vk = VK_TAB; else if (name == L"space") vk = VK_SPACE;
    else if (name == L"backspace") vk = VK_BACK;
    else if (name.size() == 1) vk = towupper(name[0]);
    if (!vk || !gameWindow) return false;
    UINT scan = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    bool ext = vk == VK_UP || vk == VK_DOWN || vk == VK_LEFT || vk == VK_RIGHT;
    LPARAM down = 1 | (scan << 16) | (ext ? (1 << 24) : 0);
    LPARAM up = down | (1u << 30) | (1u << 31);
    PostMessageW(gameWindow, WM_KEYDOWN, vk, down);
    PostMessageW(gameWindow, WM_KEYUP, vk, up);
    return true;
}

static void DevCommands() {
    devChecks++;
    if (GetFileAttributesW((devDir + L"devcmd.txt").c_str()) == INVALID_FILE_ATTRIBUTES) return;
    std::ifstream in(devDir + L"devcmd.txt", std::ios::binary);
    if (!in) return;
    std::string text((std::istreambuf_iterator<char>(in)), {});
    in.close();
    DeleteFileW((devDir + L"devcmd.txt").c_str());
    if (text.size() >= 3 && (uint8_t)text[0] == 0xEF) text = text.substr(3);
    std::wstring result;
    std::istringstream lines(text);
    std::string lineA;
    while (std::getline(lines, lineA)) {
        std::wstring line = Trim(Wide(lineA));
        if (line.empty()) continue;
        std::wstring cmd = line.substr(0, line.find(L' '));
        std::wstring arg = line.size() > cmd.size() ? Trim(line.substr(cmd.size())) : L"";
        if (cmd == L"dump") result += L"wrote " + Dump(arg.empty() ? L"dump.txt" : arg, false) + L"\n";
        else if (cmd == L"dumpall") result += L"wrote " + Dump(arg.empty() ? L"dump-all.txt" : arg, true) + L"\n";
        else if (cmd == L"say") { Say(arg); result += L"said\n"; }
        else if (cmd == L"focus") {
            SharedPtr f = E.Focused();
            if (f.object) { Description d = Describe(f.object); result += E.TypeName(f.object) + L": " + d.speech + L"\n  " + d.chain + L"\n"; }
            else result += L"no focus\n";
            Engine::Release(f);
        }
        else if (cmd == L"reload") { wantsReload = true; result += L"reloading\n"; }
        else if (cmd == L"key") result += PostKey(arg) ? L"posted " + arg + L"\n" : L"unknown key\n";
        else if (cmd == L"send") result += SendKey(arg) ? L"sent " + arg + L"\n" : L"not sent (unknown key or game not in front)\n";
        else if (cmd == L"screen") result += ScreenText() + L"\n";
        else if (cmd == L"props") result += L"wrote " + Props(arg.empty() ? L"props.txt" : arg) + L"\n";
        else if (cmd == L"propsof") result += PropsOf(arg);
        else if (cmd == L"hints") result += HintsSpeech() + L"\n";
        else if (cmd == L"pad") {
            size_t sp = arg.find(L' ');
            std::string b = Utf8(arg.substr(0, sp));
            unsigned ms = sp == std::wstring::npos ? 80 : (unsigned)_wtoi(arg.c_str() + sp + 1);
            result += Pad::Press(b, ms) ? L"pressed\n" : L"not pressed\n";
        }
        else if (cmd == L"value") { size_t sp = arg.find(L' '); void* u = nullptr; for (SWidget* w : E.Windows()) if (FindUserWidgetNamed(w, arg.substr(0, sp), &u)) break; result += (u && sp != std::wstring::npos ? E.ValueAt(u, arg.substr(sp + 1)) : L"not found") + L"\n"; }
        else result += L"unknown command " + cmd + L"\n";
    }
    std::ofstream out(devDir + L"devresult.txt", std::ios::binary);
    out << Utf8(result);
}

static void TickBody() {
    if (!bound) {
        std::wstring error;
        static ULONGLONG nextTry = 0;
        if (GetTickCount64() < nextTry) return;
        nextTry = GetTickCount64() + 1000;
        if (!E.Bind(error)) { static bool logged = false; if (!logged) { Log(L"waiting: " + error); logged = true; } return; }
        bound = true;
        Log(L"engine bound");
        Say(std::wstring(L"Satisfactory Access ") + VERSION);
    }
    if (!E.Ready()) return;
    phase = 2;
    DevCommands();
    phase = 3;
    while (!keyEvents.empty()) {
        std::wstring k = keyEvents.front(); keyEvents.pop_front();
        if (k == L"dump") { Dump(L"dump.txt", false); Say(L"Dumped"); }
        else if (k == L"repeat") Say(lastSaid.empty() ? L"Nothing" : lastSaid);
        else if (k == L"readscreen") Say(ScreenText());
        else if (k == L"hints") Say(HintsSpeech());
        else if (k.rfind(L"hint", 0) == 0) PressHint(_wtoi(k.c_str() + 4));
    }
    ULONGLONG now = GetTickCount64();
    phase = 4;
    SharedPtr f = E.Focused();
    SWidget* focus = f.object;
    phase = 5;
    if (focus != lastFocus || now >= nextDescribe) {
        nextDescribe = now + 200;
        std::wstring type = focus ? E.TypeName(focus) : L"";
        // The game viewport or the window itself: nothing in particular.
        bool general = !focus || type == L"SViewport" || type == L"SWindow";
        bool editing = type == L"SEditableText" || type == L"SMultiLineEditableText";
        if (general) {
            // Nothing focused: the keys drive the menus on the title screen only.
            static ULONGLONG nextScan = 0;
            if (now >= nextScan || focus != lastFocus) {
                nextScan = now + 1000;
                frontEnd = false;
                for (SWidget* w : E.Windows()) if (FindUserWidget(w, L"BP_FrontEnd_C")) { frontEnd = true; break; }
            }
            menuKeys = frontEnd;
        } else menuKeys = true;
        editingText = !general && editing;
        if (!general) {
            Description d = Describe(focus);
            phase = 6;
            bool moved = focus != lastFocus;
            if (moved || d.speech != lastSpeech) {
                Log(L"FOCUS " + type + L" | " + d.speech + L" | " + d.chain);
                std::wstring speech = d.speech;
                bool loading = d.chain.find(L"LoadingScreen") != std::wstring::npos;
                std::wstring context;
                if (moved) {
                    // Entering a new screen or popup: the outermost user widget
                    // that changed, when it is around the control, not part of it.
                    size_t n = d.levels.size(), m = lastLevels.size();
                    screenChanged = n != m;
                    for (size_t k = 0; k < n; k++) {
                        void* now = d.levels[n - 1 - k].object;
                        void* before = k < m ? lastLevels[m - 1 - k] : nullptr;
                        if (now == before) continue;
                        if (!Contains(d.row, d.levels[n - 1 - k].widget)) screenChanged = true;
                        // Every level from the first that changed inwards, staying
                        // outside the control itself: screen, then group.
                        for (size_t j = n - k; j-- > 0;) {
                            const Level& l = d.levels[j];
                            if (Contains(d.row, l.widget)) break;
                            std::wstring c = ContextSpeech(l, j + 1 < n ? E.ClassName(d.levels[j + 1].object) : L"");
                            if (c.empty()) continue;
                            Log(L"CONTEXT " + E.ClassName(l.object) + L" | " + c);
                            if (!context.empty()) context += L". ";
                            context += c;
                        }
                        break;
                    }
                    if (!context.empty()) speech = context + L". " + speech;
                } else {
                    // The same control changed (a value, a check box): only
                    // what changed, from the first piece that differs.
                    size_t i = 0;
                    while (i < d.parts.size() && i < lastParts.size() && d.parts[i] == lastParts[i]) i++;
                    if (i > 0 && i < d.parts.size()) {
                        std::wstring s;
                        for (size_t j = i; j < d.parts.size(); j++) {
                            // Leave out the role when only the value changed.
                            if (j + 1 == d.parts.size() && j > i && j < lastParts.size() && d.parts[j] == lastParts.back()) break;
                            if (!s.empty()) s += L", ";
                            s += d.parts[j];
                        }
                        speech = s;
                    }
                }
                if (moved) {
                    // Into a control's own part (a selector's value): editing it.
                    bool sameLevels = !lastLevels.empty() && lastLevels.size() == d.levels.size();
                    for (size_t i = 0; sameLevels && i < d.levels.size(); i++) sameLevels = d.levels[i].object == lastLevels[i];
                    for (SWidget* w = E.Parent(focus); sameLevels && w && lastFocus; w = E.Parent(w))
                        if (w == lastFocus) { speech = L"Editing, " + speech; break; }
                    // A popup whose message has the focus: the message was just read.
                    if (!context.empty() && !d.speech.empty() && context.find(d.speech) != std::wstring::npos)
                        speech = context;
                    // A details panel that follows the focus is read a moment later.
                    detailsAt = now + 500; detailsFocus = focus;
                    detailsBaselineOnly = screenChanged;
                }
                if (!speech.empty() && !loading) { Say(speech); lastSaid = speech; }
            }
            lastSpeech = d.speech; lastScreen = d.screen; lastParts = d.parts;
            lastLevels.clear();
            for (auto& l : d.levels) lastLevels.push_back(l.object);
        } else if (focus != lastFocus) {
            Log(L"FOCUS general " + type);
            lastSpeech.clear(); lastLevels.clear();
        }
        lastFocus = focus;
    }
    if (detailsAt && now >= detailsAt) {
        detailsAt = 0;
        if (focus && focus == detailsFocus) {
            Description d = Describe(focus);
            SWidget* root = d.levels.size() >= 2 ? d.levels[d.levels.size() - 2].widget : (d.levels.empty() ? nullptr : d.levels.back().widget);
            std::vector<std::wstring> loose;
            if (root) CollectLooseTexts(root, loose, 0, 300);
            if (!detailsBaselineOnly) {
                std::vector<std::wstring> fresh;
                for (auto& t : loose)
                    if (t.size() > 1 && std::find(prevLoose.begin(), prevLoose.end(), t) == prevLoose.end() &&
                        std::find(d.parts.begin(), d.parts.end(), t) == d.parts.end()) fresh.push_back(t);
                if (!fresh.empty() && fresh.size() <= 3) {
                    std::wstring s;
                    for (auto& t : fresh) { if (!s.empty()) s += L". "; s += t; }
                    Say(Collapse(s), false);
                } else if (!fresh.empty()) Log(L"DETAILS skipped, " + std::to_wstring(fresh.size()) + L" new texts");
            }
            prevLoose = loose;
        }
    }
    Engine::Release(f);
}

static int Filter(unsigned code) {
    errors++;
    if (errors <= 20 || errors % 100 == 0) Log(L"ERROR exception " + std::to_wstring(code) + L" in tick");
    return EXCEPTION_EXECUTE_HANDLER;
}
static void SafeTick() {
    lastTickAt = GetTickCount64();
    tickCount++;
    phase = 1;
    __try { TickBody(); phase = 0; }
    __except (Filter(GetExceptionCode())) { lastFocus = nullptr; }
}

// ---------------------------------------------------------------------------
// The game window: timer and keys
// ---------------------------------------------------------------------------
// Keyboard keys that press a controller button while a menu is up.
static std::string MenuButton(unsigned vk, bool shift, bool ctrl, bool alt) {
    if (ctrl || alt) return "";
    switch (vk) {
    case VK_UP: return "up";
    case VK_DOWN: return "down";
    case VK_LEFT: return "left";
    case VK_RIGHT: return "right";
    case VK_RETURN: return "a";
    case VK_SPACE: return shift ? "" : "a";
    case VK_ESCAPE: case VK_BACK: return "b";
    case VK_DELETE: return "x";
    case VK_INSERT: return "y";
    case VK_PRIOR: return shift ? "lt" : "lb";
    case VK_NEXT: return shift ? "rt" : "rb";
    }
    return "";
}

static LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_TIMER && w == TIMER_ID) { SafeTick(); return 0; }
    if (msg == WM_MOD_START) { SetTimer(hwnd, TIMER_ID, 50, nullptr); Log(L"timer started on the game thread"); return 0; }
    if (msg == WM_MOD_STOP) {
        KillTimer(hwnd, TIMER_ID);
        WNDPROC orig = original;
        if ((WNDPROC)GetWindowLongPtrW(hwnd, GWLP_WNDPROC) == WindowProc) SetWindowLongPtrW(hwnd, GWLP_WNDPROC, (LONG_PTR)orig);
        else Log(L"window procedure was replaced by someone else; leaving it");
        SetEvent(stoppedEvent);
        return 0;
    }
    if (msg == WM_KEYUP && w < 256 && swallowed[w]) { swallowed[w] = false; return 0; }
    if (msg == WM_CHAR && swallowChar && (w == L'\r' || w == L' ' || w == L'\b' || w == 27)) { swallowChar = false; return 0; }
    if (msg == WM_KEYDOWN && w < 256) {
        bool repeat = (l & (1LL << 30)) != 0;
        bool shift = GetKeyState(VK_SHIFT) & 0x8000, ctrl = GetKeyState(VK_CONTROL) & 0x8000, alt = GetKeyState(VK_MENU) & 0x8000;
        if (!repeat && ctrl && shift && !alt && w == 'D') { keyEvents.push_back(L"dump"); return 0; }
        if (!repeat && ctrl && shift && !alt && w == 'R') { keyEvents.push_back(L"repeat"); return 0; }
        if (!repeat && ctrl && shift && !alt && w == 'T') { keyEvents.push_back(L"readscreen"); return 0; }
        // Menus: the keyboard drives the virtual controller.
        bool healthy = GetTickCount64() - lastTickAt < 1000;
        if (healthy && menuKeys && !repeat && !shift && !alt && !ctrl && w == VK_F6) { keyEvents.push_back(L"hints"); swallowed[w] = true; return 0; }
        if (healthy && menuKeys && !repeat && ctrl && !shift && !alt && w >= '1' && w <= '9') {
            keyEvents.push_back(L"hint" + std::to_wstring(w - '0')); swallowed[w] = true; return 0;
        }
        if (healthy && menuKeys && Pad::Connected()) {
            std::string button = MenuButton((unsigned)w, shift, ctrl, alt);
            if (editingText && button != "up" && button != "down") button.clear();
            if (!button.empty()) {
                bool held = button == "up" || button == "down" || button == "left" || button == "right";
                if (!repeat || held) Pad::Press(button);
                swallowed[w] = true; swallowChar = true;
                return 0;
            }
        }
    }
    return CallWindowProcW(original, hwnd, msg, w, l);
}

static BOOL CALLBACK FindGameWindow(HWND hwnd, LPARAM) {
    DWORD pid = 0; GetWindowThreadProcessId(hwnd, &pid);
    wchar_t cls[128]{}; GetClassNameW(hwnd, cls, 128);
    if (pid == GetCurrentProcessId() && IsWindowVisible(hwnd) && wcscmp(cls, L"UnrealWindow") == 0) {
        RECT r{}; GetClientRect(hwnd, &r);
        if (r.right - r.left >= 640) { gameWindow = hwnd; return FALSE; }
    }
    return TRUE;
}

static DWORD WINAPI Watcher(void*) {
    while (!stopping && !gameWindow) {
        EnumWindows(FindGameWindow, 0);
        if (!gameWindow) Sleep(500);
    }
    if (stopping) return 0;
    original = (WNDPROC)SetWindowLongPtrW(gameWindow, GWLP_WNDPROC, (LONG_PTR)WindowProc);
    Log(original ? L"game window hooked" : L"could not hook the game window");
    if (!original) return 0;
    PostMessageW(gameWindow, WM_MOD_START, 0, 0);
    // Watchdog: the window procedure must stay ours and the tick must run.
    while (!stopping) {
        Sleep(1000);
        if (stopping) break;
        LONG_PTR now = GetWindowLongPtrW(gameWindow, GWLP_WNDPROC);
        ULONGLONG age = GetTickCount64() - lastTickAt;
        static int beat = 0;
        if (++beat % 60 == 0) Log(L"HEARTBEAT ticks " + std::to_wstring(tickCount.load()) + L", last " + std::to_wstring(age) + L" ms ago, phase " + std::to_wstring(phase.load()) + L", dev checks " + std::to_wstring(devChecks.load()));
        if (now != (LONG_PTR)WindowProc) {
            Log(L"WATCHDOG window procedure replaced; hooking again");
            original = (WNDPROC)SetWindowLongPtrW(gameWindow, GWLP_WNDPROC, (LONG_PTR)WindowProc);
            PostMessageW(gameWindow, WM_MOD_START, 0, 0);
        } else if (age > 3000) {
            Log(L"WATCHDOG no tick for " + std::to_wstring(age) + L" ms; restarting the timer");
            PostMessageW(gameWindow, WM_MOD_START, 0, 0);
        }
    }
    return 0;
}

extern "C" __declspec(dllexport) int ModStart(const wchar_t* mod, const wchar_t* data) {
    modDir = mod; dataDir = data; devDir = data;
    // Developer tools exchange files in the folder named by devdir.txt (the
    // project's dev folder), when there is one.
    { std::wifstream d(modDir + L"devdir.txt"); std::wstring line; if (d && std::getline(d, line) && !Trim(line).empty()) { devDir = Trim(line); if (devDir.back() != L'\\') devDir += L'\\'; } }
    { std::ofstream f(dataDir + L"access.log", std::ios::binary | std::ios::trunc); }
    Log(std::wstring(L"Satisfactory Access ") + VERSION + L" starting");
    stoppedEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    speechWake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    speechThread = CreateThread(nullptr, 0, SpeechWorker, nullptr, 0, nullptr);
    watcherThread = CreateThread(nullptr, 0, Watcher, nullptr, 0, nullptr);
    Pad::Start(modDir, Log);
    return 1;
}

extern "C" __declspec(dllexport) void ModStop() {
    stopping = true;
    if (watcherThread) { WaitForSingleObject(watcherThread, 3000); CloseHandle(watcherThread); }
    if (gameWindow && original) {
        PostMessageW(gameWindow, WM_MOD_STOP, 0, 0);
        if (WaitForSingleObject(stoppedEvent, 5000) != WAIT_OBJECT_0) Log(L"game thread did not answer the stop");
    }
    Pad::Stop();
    SetEvent(speechWake);
    if (speechThread) { WaitForSingleObject(speechThread, 3000); CloseHandle(speechThread); }
    Log(L"stopped");
}

extern "C" __declspec(dllexport) int ModWantsReload() { return wantsReload.exchange(false) ? 1 : 0; }

BOOL WINAPI DllMain(HINSTANCE, DWORD, void*) { return TRUE; }
