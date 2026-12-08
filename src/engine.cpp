#include "engine.h"
#include <unordered_map>

struct Engine::NameCache { std::unordered_map<uint64_t, std::wstring> map; };

template <class T> static bool Export(HMODULE m, const char* name, T& out) {
    out = m ? (T)GetProcAddress(m, name) : nullptr;
    return out != nullptr;
}

bool Engine::Bind(std::wstring& error) {
    HMODULE slate = GetModuleHandleW(L"FactoryGameSteam-Slate-Win64-Shipping.dll");
    HMODULE core = GetModuleHandleW(L"FactoryGameSteam-Core-Win64-Shipping.dll");
    if (!slate || !core) { error = L"engine modules not loaded yet"; return false; }
    bool ok = true;
    ok &= Export(slate, "?CurrentApplication@FSlateApplication@@0V?$TSharedPtr@VFSlateApplication@@$00@@A", app_);
    ok &= Export(slate, "?GetUserFocusedWidget@FSlateApplication@@UEBA?AV?$TSharedPtr@VSWidget@@$00@@I@Z", getUserFocused_);
    ok &= Export(core, "?ToString@FName@@QEBAXAEAVFString@@@Z", nameToString_);
    ok &= Export(core, "?ToString@FText@@QEBAAEBVFString@@XZ", textToString_);
    ok &= Export(core, "?Free@FMemory@@SAXPEAX@Z", free_);
    if (!ok) { error = L"a required engine export is missing (game updated?)"; return false; }
    Export(slate, "?GetCheckedState@SCheckBox@@QEBA?AW4ECheckBoxState@@XZ", checkState_);
    Export(slate, "?GetValue@SSlider@@QEBAMXZ", sliderValue_);
    Export(slate, "?GetText@SEditableText@@QEBA?AVFText@@XZ", editableGetText_);
    if (!names_) names_ = new NameCache();
    return true;
}

bool Engine::Ready() const { return app_ && *(void**)app_; }

SharedPtr Engine::Focused() const {
    SharedPtr r{};
    if (!Ready()) return r;
    getUserFocused_(*(void**)app_, &r, 0);
    return r;
}

void Engine::Release(SharedPtr& p) {
    RefController* c = p.controller;
    p = {};
    if (!c) return;
    if (InterlockedDecrement(&c->shared) == 0) {
        ((void (*)(RefController*))c->vtable[0])(c); // DestroyObject
        if (InterlockedDecrement(&c->weak) == 0) ((void (*)(RefController*, unsigned))c->vtable[1])(c, 1);
    }
}

std::wstring Engine::NameOf(const FName& n) {
    uint64_t key = ((uint64_t)n.index << 32) | n.number;
    auto it = names_->map.find(key);
    if (it != names_->map.end()) return it->second;
    FString s{};
    nameToString_(&n, &s);
    std::wstring r = (s.data && s.num > 0) ? std::wstring(s.data, s.num - 1) : L"";
    if (s.data) free_(s.data);
    if (names_->map.size() < 50000) names_->map.emplace(key, r);
    return r;
}

std::wstring Engine::TypeName(SWidget* w) {
    return NameOf(*(FName*)((uint8_t*)w + layout::TypeOfWidget));
}

bool Engine::Focusable(SWidget* w) {
    auto fn = (bool (*)(const void*))(*(void***)w)[layout::SupportsKeyboardFocus];
    return fn(w);
}

SWidget* Engine::Parent(SWidget* w) {
    auto* p = (SharedPtr*)((uint8_t*)w + layout::ParentWidget);
    if (!p->object || !p->controller || p->controller->shared <= 0) return nullptr;
    return p->object;
}

std::vector<SWidget*> Engine::Children(SWidget* w) {
    std::vector<SWidget*> out;
    void* children = ((void* (*)(void*))(*(void***)w)[layout::GetChildren])(w);
    if (!children) return out;
    void** vt = *(void***)children;
    int n = ((int (*)(void*))vt[layout::ChildrenNum])(children);
    if (n < 0 || n > 10000) return out;
    for (int i = 0; i < n; i++) {
        SharedPtr r{};
        ((void* (*)(void*, SharedPtr*, int))vt[layout::ChildrenGetChildAt])(children, &r, i);
        if (r.object) out.push_back(r.object);
        Release(r);
    }
    return out;
}

static void ReleaseText(FText& t) {
    if (t.textData) ((uint32_t (*)(void*))(*(void***)t.textData)[2])(t.textData);
    t.textData = nullptr;
}

std::wstring Engine::Text(SWidget* w) {
    std::wstring type = TypeName(w);
    const FString* s = nullptr;
    std::wstring r;
    if (type == L"STextBlock" || type == L"SRichTextBlock") {
        // STextBlock: TSlateAttribute<FText>; SRichTextBlock: TAttribute<FText>.
        // Both keep the value first at the same offset.
        s = textToString_((FText*)((uint8_t*)w + layout::TextBlockText));
        if (s && s->data && s->num > 0) r.assign(s->data, s->num - 1);
    } else if (type == L"SEditableText" && editableGetText_) {
        FText t{}; editableGetText_(w, &t);
        if (t.textData) { s = textToString_(&t); if (s && s->data && s->num > 0) r.assign(s->data, s->num - 1); }
        ReleaseText(t);
    } else if (type == L"SMultiLineEditableText") {
        OptionalText o{};
        ((void* (*)(void*, OptionalText*, int))(*(void***)w)[layout::GetDefaultAccessibleText])(w, &o, 0);
        if (o.isSet && o.text.textData) { s = textToString_(&o.text); if (s && s->data && s->num > 0) r.assign(s->data, s->num - 1); }
        if (o.isSet) ReleaseText(o.text);
    }
    return r;
}

void* Engine::UserWidget(SWidget* w) {
    if (TypeName(w) != L"SObjectWidget") return nullptr;
    return *(void**)((uint8_t*)w + layout::ObjectWidgetObject);
}

std::wstring Engine::ObjectName(void* o) {
    if (!o) return L"";
    return NameOf(*(FName*)((uint8_t*)o + layout::ObjectName));
}

std::wstring Engine::ClassName(void* o) {
    if (!o) return L"";
    void* cls = *(void**)((uint8_t*)o + layout::ObjectClass);
    return cls ? ObjectName(cls) : L"";
}

int Engine::CheckState(SWidget* w) { return checkState_ ? checkState_(w) : -1; }
float Engine::SliderValue(SWidget* w) { return sliderValue_ ? sliderValue_(w) : -1.f; }

std::vector<SWidget*> Engine::Windows() {
    std::vector<SWidget*> out;
    if (!Ready()) return out;
    uint8_t* app = *(uint8_t**)app_;
    auto* data = *(SharedPtr**)(app + layout::AppSlateWindows);
    int n = *(int*)(app + layout::AppSlateWindows + 8);
    if (!data || n < 0 || n > 64) return out;
    for (int i = 0; i < n; i++) if (data[i].object) out.push_back(data[i].object);
    return out;
}

// ---------------------------------------------------------------------------
// Reflection
// ---------------------------------------------------------------------------
std::wstring Engine::TextOf(const void* ftext) {
    const FString* s = textToString_((const FText*)ftext);
    return (s && s->data && s->num > 0) ? std::wstring(s->data, s->num - 1) : L"";
}

void* Engine::FindProperty(void* object, const std::wstring& name) {
    if (!object) return nullptr;
    void* cls = *(void**)((uint8_t*)object + layout::ObjectClass);
    for (int depth = 0; cls && depth < 32; depth++) {
        void* f = *(void**)((uint8_t*)cls + layout::StructChildProps);
        for (int i = 0; f && i < 2000; i++) {
            if (NameOf(*(FName*)((uint8_t*)f + layout::FieldName)) == name) return f;
            f = *(void**)((uint8_t*)f + layout::FieldNext);
        }
        cls = *(void**)((uint8_t*)cls + layout::StructSuper);
    }
    return nullptr;
}

std::wstring Engine::PropertyType(void* prop) {
    void* fc = *(void**)((uint8_t*)prop + layout::FieldClass);
    return fc ? NameOf(*(FName*)fc) : L"";
}

static uint8_t* PropAddr(void* object, void* prop) {
    return (uint8_t*)object + *(int32_t*)((uint8_t*)prop + layout::PropOffset);
}

bool Engine::ReadBool(void* object, const std::wstring& name, bool& out) {
    void* p = FindProperty(object, name);
    if (!p || PropertyType(p) != L"BoolProperty") return false;
    uint8_t* a = PropAddr(object, p) + ((uint8_t*)p)[layout::BoolByteOffset];
    out = (*a & ((uint8_t*)p)[layout::BoolFieldMask]) != 0;
    return true;
}

bool Engine::ReadInt(void* object, const std::wstring& name, int& out) {
    void* p = FindProperty(object, name);
    if (!p) return false;
    std::wstring t = PropertyType(p);
    uint8_t* a = PropAddr(object, p);
    if (t == L"IntProperty") { out = *(int32_t*)a; return true; }
    if (t == L"ByteProperty" || t == L"EnumProperty") { out = *a; return true; }
    return false;
}

bool Engine::ReadText(void* object, const std::wstring& name, std::wstring& out) {
    void* p = FindProperty(object, name);
    if (!p) return false;
    std::wstring t = PropertyType(p);
    uint8_t* a = PropAddr(object, p);
    if (t == L"TextProperty") { out = TextOf(a); return true; }
    if (t == L"StrProperty") { auto* s = (FString*)a; out = (s->data && s->num > 0) ? std::wstring(s->data, s->num - 1) : L""; return true; }
    if (t == L"NameProperty") { out = NameOf(*(FName*)a); return true; }
    return false;
}

void* Engine::ReadObject(void* object, const std::wstring& name) {
    void* p = FindProperty(object, name);
    if (!p || PropertyType(p) != L"ObjectProperty") return nullptr;
    return *(void**)PropAddr(object, p);
}

std::wstring Engine::PropertyValue(void* object, void* p) {
    std::wstring t = PropertyType(p);
    uint8_t* a = PropAddr(object, p);
    wchar_t buf[64];
    if (t == L"BoolProperty") return (*(a + ((uint8_t*)p)[layout::BoolByteOffset]) & ((uint8_t*)p)[layout::BoolFieldMask]) ? L"true" : L"false";
    if (t == L"IntProperty") return std::to_wstring(*(int32_t*)a);
    if (t == L"FloatProperty") { swprintf_s(buf, L"%g", *(float*)a); return buf; }
    if (t == L"DoubleProperty") { swprintf_s(buf, L"%g", *(double*)a); return buf; }
    if (t == L"ByteProperty" || t == L"EnumProperty") return std::to_wstring(*a);
    if (t == L"TextProperty") return L"\"" + TextOf(a) + L"\"";
    if (t == L"StrProperty") { auto* s = (FString*)a; return L"\"" + ((s->data && s->num > 0) ? std::wstring(s->data, s->num - 1) : L"") + L"\""; }
    if (t == L"NameProperty") return NameOf(*(FName*)a);
    if (t == L"StructProperty") {
        // Members, one level down: { a = 1, b = "x" }.
        void* st = *(void**)((uint8_t*)p + layout::ObjectPropClass);
        static int nesting = 0;
        if (!st || nesting >= 3) return L"";
        struct Guard { Guard() { nesting++; } ~Guard() { nesting--; } } guard;
        std::wstring r = L"{";
        void* f = *(void**)((uint8_t*)st + layout::StructChildProps);
        for (int i = 0; f && i < 40; i++) {
            std::wstring ft = PropertyType(f);
            std::wstring v = PropertyValue(a, f);
            if (r.size() > 1) r += L", ";
            r += NameOf(*(FName*)((uint8_t*)f + layout::FieldName)) + L" = " + v;
            f = *(void**)((uint8_t*)f + layout::FieldNext);
        }
        return r + L"}";
    }
    if (t == L"ObjectProperty") {
        void* o = *(void**)a;
        return o ? ClassName(o) + L" " + ObjectName(o) : L"null";
    }
    return L"";
}

std::wstring Engine::DescribeProperties(void* object) {
    std::wstring r;
    if (!object) return r;
    void* cls = *(void**)((uint8_t*)object + layout::ObjectClass);
    for (int depth = 0; cls && depth < 32; depth++) {
        std::wstring cname = ObjectName(cls);
        if (cname == L"UserWidget" || cname == L"Widget" || cname == L"Visual" || cname == L"Object") break;
        r += L"  [" + cname + L"]\n";
        void* f = *(void**)((uint8_t*)cls + layout::StructChildProps);
        for (int i = 0; f && i < 2000; i++) {
            r += L"    " + NameOf(*(FName*)((uint8_t*)f + layout::FieldName)) + L" : " + PropertyType(f);
            std::wstring v = PropertyValue(object, f);
            if (!v.empty()) r += L" = " + v;
            r += L"\n";
            f = *(void**)((uint8_t*)f + layout::FieldNext);
        }
        cls = *(void**)((uint8_t*)cls + layout::StructSuper);
    }
    return r;
}

std::wstring Engine::ValueAt(void* object, const std::wstring& path) {
    if (!object) return L"";
    uint8_t* base = (uint8_t*)object;
    void* prop = nullptr;
    size_t start = 0;
    while (start <= path.size()) {
        size_t dot = path.find(L'.', start);
        std::wstring part = path.substr(start, dot == std::wstring::npos ? std::wstring::npos : dot - start);
        if (!prop) prop = FindProperty(object, part);
        else {
            // Inside the struct the previous property holds.
            void* st = *(void**)((uint8_t*)prop + layout::ObjectPropClass);
            base = base + *(int32_t*)((uint8_t*)prop + layout::PropOffset);
            prop = nullptr;
            for (void* f = st ? *(void**)((uint8_t*)st + layout::StructChildProps) : nullptr; f; f = *(void**)((uint8_t*)f + layout::FieldNext))
                if (NameOf(*(FName*)((uint8_t*)f + layout::FieldName)) == part) { prop = f; break; }
        }
        if (!prop) return L"";
        if (dot == std::wstring::npos) break;
        if (PropertyType(prop) != L"StructProperty") return L"";
        start = dot + 1;
    }
    std::wstring v = PropertyValue(base, prop);
    if (v.size() >= 2 && v.front() == L'"' && v.back() == L'"') v = v.substr(1, v.size() - 2);
    return v;
}
