// Access to the game's Slate UI through the engine DLLs' exports.
// Offsets and virtual slots come from the shipped PDBs (tools\symtool.exe),
// for game build 520140 (Satisfactory 1.2.5.1, UE 5.3 based). They are
// checked at start: see Engine::Bind.
#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include <cstdint>

namespace layout {
    // SWidget virtual slots
    constexpr int GetChildren = 48;
    constexpr int SupportsKeyboardFocus = 50;
    constexpr int IsInteractable = 53;
    constexpr int GetDefaultAccessibleText = 57;
    // SWidget fields
    constexpr int Visibility = 0x39;      // EVisibility value; bit 1 = visible
    constexpr int EnabledState = 0x3a;    // bool
    constexpr int ParentWidget = 0x1c0;   // TWeakPtr<SWidget>
    constexpr int TypeOfWidget = 0x1d8;   // FName
    // FChildren virtual slots
    constexpr int ChildrenNum = 0;
    constexpr int ChildrenGetChildAt = 1;
    // STextBlock
    constexpr int TextBlockText = 0x1e0;  // TSlateAttribute<FText>, value first
    // SObjectWidget (UMG's Slate side of a UUserWidget)
    constexpr int ObjectWidgetObject = 0x278;
    // UObjectBase
    constexpr int ObjectClass = 0x10;
    constexpr int ObjectName = 0x18;
    constexpr int ObjectOuter = 0x20;
    // FSlateApplication
    constexpr int AppSlateWindows = 0x200; // TArray<TSharedRef<SWindow>>
    // Reflection
    constexpr int StructSuper = 0x40;      // UStruct::SuperStruct
    constexpr int StructChildProps = 0x50; // UStruct::ChildProperties (FField*)
    constexpr int FieldClass = 0x08;       // FField::ClassPrivate (FFieldClass*, Name first)
    constexpr int FieldNext = 0x18;
    constexpr int FieldName = 0x20;
    constexpr int PropElementSize = 0x34;
    constexpr int PropOffset = 0x44;
    constexpr int BoolByteOffset = 0x71;
    constexpr int BoolFieldMask = 0x73;
    constexpr int ObjectPropClass = 0x70;
    constexpr int EnumPropEnum = 0x78;
    constexpr int BytePropEnum = 0x70;
    constexpr int EnumNames = 0x40;        // UEnum::Names TArray<TPair<FName,int64>>
}

struct FString { wchar_t* data; int32_t num; int32_t max; };
struct FName { uint32_t index; uint32_t number; };
struct RefController { void** vtable; volatile long shared; volatile long weak; };
struct SharedPtr { void* object; RefController* controller; };
struct FText { void* textData; uint32_t flags; uint32_t pad; };
struct OptionalText { FText text; bool isSet; char pad[7]; };

using SWidget = void;

class Engine {
public:
    bool Bind(std::wstring& error);
    bool Ready() const;            // Slate exists
    // The widget with the first user's focus (keyboard and controller), held.
    SharedPtr Focused() const;
    static void Release(SharedPtr& p);

    std::wstring TypeName(SWidget* w);                 // "SButton"
    std::wstring NameOf(const FName& n);
    static bool Visible(SWidget* w) { return (((uint8_t*)w)[layout::Visibility] & 1) != 0; }
    static bool Enabled(SWidget* w) { return ((uint8_t*)w)[layout::EnabledState] != 0; }
    bool Focusable(SWidget* w);
    SWidget* Parent(SWidget* w);                       // raw; valid while the tree lives
    std::vector<SWidget*> Children(SWidget* w);        // raw, visible or not
    std::wstring Text(SWidget* w);                     // text of a text widget, or ""
    void* UserWidget(SWidget* w);                      // the UUserWidget of an SObjectWidget
    std::wstring ObjectName(void* object);
    std::wstring ClassName(void* object);
    int CheckState(SWidget* w);                        // SCheckBox: 0 off, 1 on, 2 mixed
    float SliderValue(SWidget* w);
    std::vector<SWidget*> Windows();                   // top-level SWindows

    // Reflection: properties of UObjects (Blueprint variables included).
    void* FindProperty(void* object, const std::wstring& name);
    std::wstring PropertyType(void* prop);             // "BoolProperty"
    bool ReadBool(void* object, const std::wstring& name, bool& out);
    bool ReadInt(void* object, const std::wstring& name, int& out);
    bool ReadText(void* object, const std::wstring& name, std::wstring& out);
    void* ReadObject(void* object, const std::wstring& name);
    std::wstring PropertyValue(void* object, void* prop); // for dumps
    std::wstring DescribeProperties(void* object);      // every property, for dumps
    std::wstring TextOf(const void* ftext);
    // A value by path through struct members ("mKeyHint.Key.KeyName"),
    // as text (strings without quotes); "" when absent.
    std::wstring ValueAt(void* object, const std::wstring& path);

private:
    void* app_ = nullptr;          // &FSlateApplication::CurrentApplication
    void* (*getUserFocused_)(void* app, SharedPtr* ret, uint32_t user) = nullptr;
    void (*nameToString_)(const FName* name, FString* out) = nullptr;
    const FString* (*textToString_)(const FText* text) = nullptr;
    void (*free_)(void* p) = nullptr;
    uint8_t (*checkState_)(const void* checkbox) = nullptr;
    float (*sliderValue_)(const void* slider) = nullptr;
    void* (*editableGetText_)(const void* w, FText* ret) = nullptr;
    struct NameCache;
    NameCache* names_ = nullptr;
};
