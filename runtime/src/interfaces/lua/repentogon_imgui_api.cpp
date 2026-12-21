#include "interfaces/lua/repentogon_imgui_text_editor.hpp"
#include "interfaces/lua/repentogon_imgui_api.hpp"
#include "interfaces/lua/repentogon_imgui_style.hpp"
#include "interfaces/lua/repentogon_imgui_settings.hpp"
#include "interfaces/lua/repentogon_imgui_identity.hpp"
#include "interfaces/lua/repentogon_imgui_docking.hpp"
#include "interfaces/lua/repentogon_imgui_settings_timer.hpp"

#include "interfaces/lua/font_api.hpp"
#include "interfaces/lua/remaining_api.hpp"
#include "interfaces/lua/vector_api.hpp"
#include "interfaces/lua/touch_pointer.hpp"
#include "runtime_constants.hpp"
#include "game_observer.hpp"
#include "interfaces/lua/field_api.hpp"
#include "interfaces/lua/runtime_perf.hpp"
#include "lua_object_handles.hpp"
#include "lua_runtime.hpp"
#include "lua_runtime_state.hpp"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <climits>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

extern "C" {
#include <lauxlib.h>
#include <lualib.h>
}

namespace isaac::runtime {
namespace {
namespace color_slot=imgui_style;

constexpr std::size_t kMaxElements = 256;
constexpr std::size_t kMaxWindowDepth = 16;
constexpr std::size_t kMaxCallbacks = 11;
constexpr std::size_t kMaxNotifications = 16;
constexpr std::size_t kNotificationBytes = 128;
constexpr std::size_t kFrameLines = 96;
constexpr std::size_t kLineBytes = 256;

enum class ElementKind : std::uint8_t {
    Invalid,
    Menu,
    MenuItem,
    Window,
    TabBar,
    Tab,
    Text,
    TextWrapped,
    Separator,
    SeparatorText,
    SameLine,
    Button,
    Checkbox,
    Combobox,
    SliderInteger,
    InputController,
    InputKeyboard,
    InputFloat,
    InputInteger,
    DragInteger,
    DragFloat,
    SliderFloat,
    RadioButtons,
    InputColor,
    InputText,
    InputTextMultiline,
    ProgressBar,
    PlotLines,
    PlotHistogram,
};

enum class CallbackKind : std::uint8_t {
    Clicked = 0,
    Visible = 4,
    Edited = 5,
    Render = 10,
};

enum class LineStyle : std::uint8_t {
    Title,
    Header,
    Normal,
    Selected,
    Help,
    Info,
    Success,
    Warning,
    Error,
};

struct Element {
    Element() { callbackRefs.fill(LUA_NOREF); }

    std::string id;
    std::string label;
    std::string help;
    std::string tooltip;
    std::string hint;
    imgui_text::Session editor;
    bool editingText{},extendingText{};
    std::size_t textRows{1};
    std::vector<float> plotValues;
    float plotMinimum{FLT_MAX},plotMaximum{-FLT_MAX};
    float width{},height{};
    bool sizeRequested{};
    unsigned autoFitFrames{};
    float autoWidth{},autoHeight{};
    struct Style {int type;std::array<float,4> color;};
    std::vector<Style> colors;
    ElementKind kind{ElementKind::Invalid};
    int parent{-1};
    int linkedWindow{-1};
    bool visible{};
    bool evaluatedVisible{},pinned{},positionSet{};
    float windowX{},windowY{};
    int windowTab{},windowSelection{-1};
    std::uint32_t windowFlags{},childFlags{1};
    bool capturingKey{},collapsed{},appeared{},popupOpen{},geometryObserved{},observedCollapsed{};
    bool positionRequested{},sizePending{};
    float requestedX{},requestedY{},requestedWidth{},requestedHeight{};
    std::uint32_t settingsKey{},reachedWindowFlags{};
    std::uint64_t identityRevision{};
    ImGuiViewport controlArea{};
    float scrollX{},scrollY{},contentWidth{},contentHeight{};
    ImGuiViewport lastArea{};
    std::uint64_t focusOrder{};
    bool scrollToSelection{};
    std::uint64_t generation{};
    bool checked{};
    int selectedIndex{};
    int intValue{};
    float floatValue{};
    float minimum{-FLT_MAX};
    float maximum{FLT_MAX};
    float step{1.0F};
    float stepFast{100.0F};
    double dragRemainder{};
    std::string numberFormat;
    bool numberUnsigned{};
    bool horizontalOptions{true};
    bool colorAlpha{};
    unsigned colorChannel{};
    std::array<float,4> colorValue{0,0,0,1};
    std::vector<std::string> options;
    std::size_t optionCount{};
    std::array<int, kMaxCallbacks> callbackRefs{};
    std::uint32_t clickCount{};
    bool hasTextColor{};
    std::array<float,4> textColor{};
    bool active{};
};

struct Notification {
    std::array<char, kNotificationBytes> text{};
    std::uint32_t remainingMilliseconds{};
    std::uint8_t severity{};
};

struct FrameLine {
    std::array<char, kLineBytes> text{};
    LineStyle style{LineStyle::Normal};
    int focusElement{-1};
    int colorElement{-1};
    int widgetElement{-1};
    int editorRow{-1};
};

struct Frame {
    std::array<FrameLine, kFrameLines> lines{};
    std::size_t count{};
};

lua_State* g_state{};
ImGuiGraphicsPort g_graphics{};
imgui_settings::Store g_windowSettings;
imgui_docking::Model g_docking;
std::array<char,imgui_settings::kMaximumBytes> g_dockIniScratch{};
bool g_dockShift{};
imgui_settings::DirtyTimer g_settingsTimer;
ImGuiClockReader g_clockReader{};
std::uint64_t g_settingsLastClock{};
bool g_settingsClockPrimed{};
void MarkSettingsDirty() noexcept {if(SessionSaveFilePort())g_settingsTimer.Mark();}
void AdvanceSettings(std::uint64_t milliseconds) noexcept {
    g_settingsTimer.Advance(milliseconds);
    if(g_settingsTimer.Due())static_cast<void>(FlushRepentogonImGuiSettings());
}
void AdvanceSettingsClock() noexcept {
#if !defined(__SWITCH__)
    if(!g_clockReader)return;
#endif
    const auto now=g_clockReader?g_clockReader():imgui_settings::MonotonicMilliseconds();
    const auto elapsed=g_settingsClockPrimed&&now>=g_settingsLastClock?now-g_settingsLastClock:0;
    g_settingsLastClock=now;g_settingsClockPrimed=true;AdvanceSettings(elapsed);
}
namespace docking_ui {void Reset() noexcept;}
// Native ImGui windows outlive a temporary Lua title/identity change, including
// NoSavedSettings windows. Keep that session state separate from disk settings.
struct ReachedWindow {
    std::uint32_t key{};imgui_settings::Geometry geometry{};bool persist{};
};
std::array<ReachedWindow,kMaxElements> g_reachedWindows{};
std::size_t g_reachedWindowCount{};
std::uint64_t g_identityRevision{1};
const imgui_settings::Geometry* ReachedWindowGeometry(std::uint32_t key) noexcept {
    for(std::size_t i=0;i<g_reachedWindowCount;++i)if(g_reachedWindows[i].key==key)return &g_reachedWindows[i].geometry;
    return g_windowSettings.Find(key);
}
ImGuiPointerReader g_pointerReader{};
ImGuiKeyReader g_keyReader{};
ImGuiMouseReader g_mouseReader{};
ImGuiMouseSample g_readMouse{};
bool g_usingMouse{},g_mouseWheelPrimed{};
std::int64_t g_mouseWheelX{},g_mouseWheelY{};
ImGuiPointerSample g_framePointer{};
ImGuiViewport g_screenViewport{};
bool g_pointerHeld{},g_pointerEdge{};
imgui_input::ClickTracker g_clickTracker{};
int g_pointerWindow{-1},g_pointerDrag{-1},g_dragMode{},g_dragAxes{},g_wheelWindow{-1};
float g_dragX{},g_dragY{},g_dragWidth{},g_dragHeight{};
std::uint64_t g_focusOrder{};
int g_focusedRenderWindow{-1};
bool g_windowing{},g_ctrlTabHeld{};
std::array<Element, kMaxElements> g_elements{};
std::size_t g_elementCount{};
bool g_visible{};
// Public bits match the fixed PC ImGuiWindowFlags/ImGuiChildFlags.
enum WindowFlag : std::uint32_t {
    NoTitleBar=1U<<0,NoResize=1U<<1,NoMove=1U<<2,NoScrollbar=1U<<3,
    NoScrollWithMouse=1U<<4,NoCollapse=1U<<5,AlwaysAutoResize=1U<<6,
    NoBackground=1U<<7,NoSavedSettings=1U<<8,NoMouseInputs=1U<<9,
    MenuBar=1U<<10,HorizontalScrollbar=1U<<11,NoFocusOnAppearing=1U<<12,
    NoBringToFrontOnFocus=1U<<13,AlwaysVerticalScrollbar=1U<<14,
    AlwaysHorizontalScrollbar=1U<<15,NoNavInputs=1U<<16,NoNavFocus=1U<<17,
    UnsavedDocument=1U<<18,NoDocking=1U<<19
};
std::uint32_t WindowBits(int index) noexcept {
    if(index<0||static_cast<std::size_t>(index)>=g_elements.size())return 0;
    const auto& window=g_elements[static_cast<std::size_t>(index)];
    auto flags=window.windowFlags;
    if(window.parent<0&&g_docking.Chrome(index))flags|=NoTitleBar|NoResize|NoCollapse;
    if(window.parent>=0) {
        flags|=NoTitleBar|NoDocking;
        if(!((window.childFlags&4)&&!(window.childFlags&16))&&!((window.childFlags&8)&&!(window.childFlags&32)))flags|=NoResize|NoSavedSettings;
        if(window.childFlags&128)flags|=NoMove;
        auto parent=window.parent;
        for(std::size_t depth=0;depth<kMaxElements&&parent>=0&&static_cast<std::size_t>(parent)<g_elementCount;++depth) {
            const auto& owner=g_elements[static_cast<std::size_t>(parent)];
            if(owner.kind==ElementKind::Window)flags|=owner.windowFlags&NoMove;
            parent=owner.parent;
        }
    }
    if(!g_visible)flags|=NoMove|NoNavInputs|NoNavFocus|NoTitleBar|NoResize|NoScrollbar|NoCollapse|NoMouseInputs;
    return flags;
}

// Identity changes may be requested every frame. Preserve the old native
// window's reached geometry in memory; only explicit cold boundaries flush.
Status StageWindowGeometry(const Element& window) noexcept {
    if(!window.active||window.kind!=ElementKind::Window||!window.appeared)return Status::Ok();
    const auto& area=window.lastArea;
    if(!std::isfinite(area.x)||!std::isfinite(area.y)||!std::isfinite(area.width)||!std::isfinite(area.height))return Status{StatusCode::InvalidArgument};
    const auto integer=[](float value){return static_cast<int>(std::clamp(std::trunc(value),-32768.0F,32767.0F));};
    std::size_t index{};
    while(index<g_reachedWindowCount&&g_reachedWindows[index].key!=window.settingsKey)++index;
    if(index==g_reachedWindows.size())return Status{StatusCode::CapacityExceeded};
    if(index==g_reachedWindowCount)++g_reachedWindowCount;
    g_reachedWindows[index]={window.settingsKey,{integer(area.x),integer(area.y),integer(area.width),integer(area.height),window.collapsed},(window.reachedWindowFlags&NoSavedSettings)==0};
    return Status::Ok();
}

void ObserveSettingsGeometry(Element& window,const ImGuiViewport& area,std::uint32_t flags) noexcept {
    const auto integer=[](float value){return static_cast<int>(std::clamp(std::trunc(value),-32768.0F,32767.0F));};
    const bool finite=std::isfinite(area.x)&&std::isfinite(area.y)&&std::isfinite(area.width)&&std::isfinite(area.height);
    bool changed=false;
    if(finite&&!(flags&NoSavedSettings)) {
        if(window.geometryObserved) {
            const auto& old=window.lastArea;
            changed=integer(old.x)!=integer(area.x)||integer(old.y)!=integer(area.y)||integer(old.width)!=integer(area.width)||integer(old.height)!=integer(area.height)||window.observedCollapsed!=window.collapsed;
        } else {
            const auto* saved=g_windowSettings.Find(window.settingsKey);
            const imgui_settings::Geometry actual{integer(area.x),integer(area.y),integer(area.width),integer(area.height),window.collapsed};
            changed=!saved||*saved!=actual;
        }
    }
    window.geometryObserved=finite;window.observedCollapsed=window.collapsed;window.lastArea=area;window.reachedWindowFlags=flags;
    if(changed)MarkSettingsDirty();
}

void PrepareChildIdentity(int index) noexcept {
    auto& child=g_elements[static_cast<std::size_t>(index)];
    if(child.identityRevision==g_identityRevision)return;
    std::array<int,kMaxElements> chain{};std::size_t count{};int cursor=index;
    while(cursor>=0&&static_cast<std::size_t>(cursor)<g_elementCount&&count<chain.size()) {
        chain[count++]=cursor;cursor=g_elements[static_cast<std::size_t>(cursor)].parent;
    }
    if(cursor>=0||!count)return;
    const auto& root=g_elements[static_cast<std::size_t>(chain[count-1])];
    if(root.kind!=ElementKind::Window)return;
    imgui_identity::Context context(root.label);
    while(--count) {
        const auto& ancestor=g_elements[static_cast<std::size_t>(chain[count-1])];
        switch(ancestor.kind) {
            case ElementKind::Window:context.Child(ancestor.label,ancestor.id);break;
            case ElementKind::TabBar:context.TabBar(ancestor.label,ancestor.id);break;
            case ElementKind::Tab:context.Tab(ancestor.label,ancestor.id);break;
            default:return; // These containers cannot render a retained child.
        }
    }
    if(child.settingsKey!=context.window) {
        static_cast<void>(StageWindowGeometry(child));child.appeared=false;child.geometryObserved=false;
        child.settingsKey=context.window;
    }
    child.identityRevision=g_identityRevision;
}


bool g_visibilityDirty{},g_renderingWindows{};
std::size_t g_pinnedWindows{};
std::uint64_t g_elementGeneration{},g_pendingFocusGeneration{};
int g_pendingFocus{-2};
void RefreshWindowVisibility() noexcept {
    g_pinnedWindows=0;g_visibilityDirty=true;
    for(std::size_t i=0;i<g_elementCount;++i) {
        const auto& e=g_elements[i];
        if(e.active&&e.kind==ElementKind::Window&&e.parent<0&&e.visible&&e.pinned)++g_pinnedWindows;
    }
}
int g_openWindow{-1};
int g_selected{-1};
int g_activeTabIndex{};
std::array<Notification, kMaxNotifications> g_notifications{};
std::size_t g_notificationStart{};
std::size_t g_notificationCount{};
int g_fontRef{LUA_NOREF};
void* g_fontObject{};
bool g_fontAttempted{};
ImGuiRuntimeMetrics g_metrics{};

constexpr float kNormalScale = 0.86F;
constexpr float kTitleScale = 1.05F;
constexpr float kRowSpacing = 20.0F;

bool IsCallbackReference(int reference) noexcept {
    return reference != LUA_NOREF && reference != LUA_REFNIL;
}

void UnrefCallback(int* reference) noexcept {
    if (g_state != nullptr && reference != nullptr && IsCallbackReference(*reference)) {
        luaL_unref(g_state, LUA_REGISTRYINDEX, *reference);
    }
    if (reference != nullptr) {
        *reference = LUA_NOREF;
    }
}

void ClearRetainedState(bool releaseLuaReferences) noexcept {
    if(g_state)static_cast<void>(FlushRepentogonImGuiSettings());
    if(g_graphics.reset)g_graphics.reset();
    if(const auto port=imgui_text::Keyboard();port.reset)port.reset();
    for (std::size_t index = 0; index < g_elementCount; ++index) {
        Element& element = g_elements[index];
        if (releaseLuaReferences) {
            for (int& reference : element.callbackRefs) {
                UnrefCallback(&reference);
            }
        } else {
            element.callbackRefs.fill(LUA_NOREF);
        }
        element = Element{};
    }
    g_elementCount = 0;
    g_openWindow = -1;
    g_selected = -1;
    g_pointerHeld=false;g_mouseWheelPrimed=false;g_clickTracker={};g_pointerDrag=-1;g_pointerWindow=-1;g_focusOrder=0;g_windowing=false;g_ctrlTabHeld=false;
    docking_ui::Reset();
    g_activeTabIndex = 0;
    g_visible = false;
    g_pinnedWindows=0;g_visibilityDirty=false;g_pendingFocus=-1;
    g_notifications = {};
    g_notificationStart = 0;
    g_notificationCount = 0;
    if (releaseLuaReferences && g_state != nullptr && IsCallbackReference(g_fontRef)) {
        luaL_unref(g_state, LUA_REGISTRYINDEX, g_fontRef);
    }
    g_fontRef = LUA_NOREF;
    g_fontObject = nullptr;
    g_fontAttempted = false;
    g_metrics = {};
}

int FindElementById(std::string_view id) noexcept {
    if (id.empty()) {
        return -1;
    }
    for (std::size_t index = 0; index < g_elementCount; ++index) {
        if (g_elements[index].active && g_elements[index].id == id) {
            return static_cast<int>(index);
        }
    }
    return -1;
}

bool ValidElement(int index) noexcept {
    return index >= 0 && static_cast<std::size_t>(index) < g_elements.size() && static_cast<std::size_t>(index) < g_elementCount &&
           g_elements[static_cast<std::size_t>(index)].active;
}

Element* ElementAt(int index) noexcept {
    return ValidElement(index) ? &g_elements[static_cast<std::size_t>(index)] : nullptr;
}

int AddElementRecord(ElementKind kind, std::string id, std::string label, int parent) noexcept {
    if (g_elementCount >= g_elements.size()) {
        return -1;
    }
    const int index = static_cast<int>(g_elementCount++);
    Element& element = g_elements[static_cast<std::size_t>(index)];
    element = Element{};
    element.kind = kind;
    element.id = std::move(id);
    element.label = std::move(label);
    if(kind==ElementKind::Window)element.settingsKey=imgui_settings::WindowId(element.label);
    element.parent = parent;
    element.active = true;
    element.generation=++g_elementGeneration;
    return index;
}

bool IsControl(ElementKind kind) noexcept {
    switch (kind) {
        case ElementKind::Window:
        case ElementKind::Button:
        case ElementKind::Checkbox:
        case ElementKind::Combobox:
        case ElementKind::SliderInteger:
        case ElementKind::InputController:
        case ElementKind::InputKeyboard:
        case ElementKind::InputFloat:
        case ElementKind::InputInteger:
        case ElementKind::DragInteger:
        case ElementKind::DragFloat:
        case ElementKind::SliderFloat:
        case ElementKind::RadioButtons:
        case ElementKind::InputColor:
        case ElementKind::InputText:
        case ElementKind::InputTextMultiline:
            return true;
        default:
            return false;
    }
}

bool IsTextInput(ElementKind kind) noexcept {
    return kind==ElementKind::InputText||kind==ElementKind::InputTextMultiline;
}

bool IsTextLike(ElementKind kind) noexcept {
    return kind == ElementKind::Text || kind == ElementKind::TextWrapped;
}

std::string_view CheckText(lua_State* state, int index, const char* owner) {
    const char* text = luaL_checkstring(state, index);
    if (text == nullptr) {
        luaL_error(state, "%s expects a string", owner);
    }
    return std::string_view(text, std::strlen(text));
}

int RequireElementId(lua_State* state, int index, const char* owner) {
    const std::string_view id = CheckText(state, index, owner);
    if (id.empty()) {
        luaL_error(state, "%s requires a non-empty element id", owner);
    }
    const int element = FindElementById(id);
    if (element < 0) {
        luaL_error(state, "%s: no element '%s' exists", owner, std::string(id).c_str());
    }
    return element;
}

int RequireParent(lua_State* state, int index, const char* owner) {
    const std::string_view id = CheckText(state, index, owner);
    const int parent = FindElementById(id);
    if (parent < 0) {
        luaL_error(state, "%s: parent element '%s' does not exist", owner,
                   std::string(id).c_str());
    }
    return parent;
}

int CheckCallback(lua_State* state, int index, const char* owner) {
    if (lua_isnoneornil(state, index)) {
        return LUA_NOREF;
    }
    if (!lua_isfunction(state, index)) {
        luaL_error(state, "%s callback must be a function or nil", owner);
    }
    lua_pushvalue(state, index);
    return luaL_ref(state, LUA_REGISTRYINDEX);
}

void SetElementCallback(Element& element, CallbackKind kind, int reference) noexcept {
    int& slot = element.callbackRefs[static_cast<std::size_t>(kind)];
    if (slot == reference) {
        return;
    }
    UnrefCallback(&slot);
    slot = reference;
}

bool CallbackData(lua_State* state, const Element& element) {
    switch (element.kind) {
        case ElementKind::InputController:
        case ElementKind::InputKeyboard: {
            const auto* key=imgui_input::Find(element.intValue);
            if(!key||key->isaac<0)return false;
            lua_pushinteger(state,key->isaac);lua_pushstring(state,key->name);return true;
        }
        case ElementKind::InputText:
        case ElementKind::InputTextMultiline:
            lua_pushlstring(state,element.editor.Text().data(),element.editor.Text().size());return true;
        case ElementKind::InputColor:
            for(unsigned i=0;i<(element.colorAlpha?4U:3U);++i)lua_pushnumber(state,element.colorValue[i]);
            return true;
        case ElementKind::Checkbox:
            lua_pushboolean(state, element.checked ? 1 : 0);
            return true;
        case ElementKind::RadioButtons:
        case ElementKind::Combobox:
            lua_pushinteger(state, element.selectedIndex);
            if (element.selectedIndex >= 0 &&
                static_cast<std::size_t>(element.selectedIndex) < element.optionCount) {
                lua_pushstring(
                    state,
                    element.options[static_cast<std::size_t>(element.selectedIndex)].c_str());
            } else {
                lua_pushstring(state, "");
            }
            return true;
        case ElementKind::InputInteger:
        case ElementKind::DragInteger:
        case ElementKind::SliderInteger:
            lua_pushinteger(state, element.intValue);
            return true;
        case ElementKind::DragFloat:
        case ElementKind::SliderFloat:
        case ElementKind::InputFloat:
            lua_pushnumber(state, static_cast<lua_Number>(element.floatValue));
            return true;
        default:
            lua_pushnumber(state, static_cast<lua_Number>(element.clickCount));
            return true;
    }
}

void InvokeCallback(Element& element, CallbackKind kind) noexcept {
    if (g_state == nullptr) {
        return;
    }
    const std::size_t callbackIndex = static_cast<std::size_t>(kind);
    const int reference = element.callbackRefs[callbackIndex];
    if (!IsCallbackReference(reference)) {
        return;
    }
    const int base = lua_gettop(g_state);
    if (!lua_checkstack(g_state, 6)) {
        return;
    }
    lua_rawgeti(g_state, LUA_REGISTRYINDEX, reference);
    if (!lua_isfunction(g_state, -1)) {
        lua_settop(g_state, base);
        UnrefCallback(&element.callbackRefs[callbackIndex]);
        return;
    }

    int arguments = 0;
    if (kind == CallbackKind::Edited) {
        if(!CallbackData(g_state, element)) {
            constexpr char error[]="Pinned PC ImGui key has no imGuiToIsaacKey mapping (including GamepadL3/R3 and F13-F24)";
            LuaRuntime::RecordLuaErrorText(error,sizeof(error)-1);lua_settop(g_state,base);return;
        }
        arguments = element.kind == ElementKind::InputColor ? (element.colorAlpha?4:3) :
            element.kind == ElementKind::Combobox || element.kind == ElementKind::RadioButtons ||
            element.kind == ElementKind::InputController || element.kind == ElementKind::InputKeyboard ? 2 : 1;
    } else if (kind == CallbackKind::Clicked) {
        lua_pushnumber(g_state, static_cast<lua_Number>(element.clickCount));
        arguments = 1;
    }

    ++g_metrics.lastCallbackCalls;
    const int status = lua_pcallk(g_state, arguments, 0, 0, 0, nullptr);
    if (status != LUA_OK) {
        const char* error = lua_tostring(g_state, -1);
        if (error != nullptr) {
            LuaRuntime::RecordLuaErrorText(error, std::strlen(error));
        }
    }
    lua_settop(g_state, base);
}

void RequireSupportedCallbackType(lua_State* state, int type) {
    if (type != static_cast<int>(CallbackKind::Clicked) &&
        type != static_cast<int>(CallbackKind::Visible) &&
        type != static_cast<int>(CallbackKind::Edited) &&
        type != static_cast<int>(CallbackKind::Render)) {
        luaL_error(state,
                   "ImGui callback type %d is outside the retained MGO subset "
                   "(Clicked, Visible, Edited, Render)",
                   type);
    }
}

ElementKind MapElementType(lua_State* state, int type) {
    switch (type) {
        case 0:
            return ElementKind::Window;
        case 1:
            return ElementKind::Menu;
        case 2:
            return ElementKind::MenuItem;
        case 6:
            return ElementKind::Separator;
        case 7:
            return ElementKind::SeparatorText;
        case 8:
            return ElementKind::Text;
        case 9:
            return ElementKind::TextWrapped;
        case 11:
            return ElementKind::SameLine;
        default:
            luaL_error(state,
                       "ImGuiElement %d is outside the retained MGO subset "
                       "(MenuItem, Separator, SeparatorText, Text, TextWrapped, SameLine)",
                       type);
            return ElementKind::Invalid;
    }
}

int FindFirstChild(int parent, ElementKind kind) noexcept {
    for (std::size_t index = 0; index < g_elementCount; ++index) {
        const Element& element = g_elements[index];
        if (element.active && element.parent == parent && element.kind == kind) {
            return static_cast<int>(index);
        }
    }
    return -1;
}

int ActiveTabBar(int window) noexcept {
    return FindFirstChild(window, ElementKind::TabBar);
}

int TabAt(int tabBar, int ordinal) noexcept {
    if (ordinal < 0) {
        return -1;
    }
    int found = 0;
    for (std::size_t index = 0; index < g_elementCount; ++index) {
        const Element& element = g_elements[index];
        if (element.active && element.parent == tabBar && element.kind == ElementKind::Tab) {
            if (found == ordinal) {
                return static_cast<int>(index);
            }
            ++found;
        }
    }
    return -1;
}

int TabCount(int tabBar) noexcept {
    int count = 0;
    for (std::size_t index = 0; index < g_elementCount; ++index) {
        const Element& element = g_elements[index];
        if (element.active && element.parent == tabBar && element.kind == ElementKind::Tab) {
            ++count;
        }
    }
    return count;
}

int ContentParent(int window) noexcept {
    const int tabBar = ActiveTabBar(window);
    if (tabBar < 0) {
        return window;
    }
    const int count = TabCount(tabBar);
    if (count <= 0) {
        return window;
    }
    g_activeTabIndex = std::clamp(g_activeTabIndex, 0, count - 1);
    const int tab = TabAt(tabBar, g_activeTabIndex);
    return tab >= 0 ? tab : window;
}

bool InNavigationScope(int index,int content) noexcept {
    if(!ValidElement(index))return false;
    const auto& element=g_elements[static_cast<std::size_t>(index)];
    if(!IsControl(element.kind)||(element.kind==ElementKind::Window&&(element.childFlags&256)))return false;
    auto parent=element.parent;
    for(std::size_t depth=0;depth<kMaxElements&&ValidElement(parent);++depth) {
        if(parent==content)return true;
        const auto& owner=g_elements[static_cast<std::size_t>(parent)];
        if(owner.kind!=ElementKind::Window||!(owner.childFlags&256)||(owner.windowFlags&NoNavInputs))return false;
        parent=owner.parent;
    }
    return false;
}
int FirstControlIn(int parent) noexcept {
    for (std::size_t index = 0; index < g_elementCount; ++index) {
        const Element& element = g_elements[index];
        if (element.active && InNavigationScope(static_cast<int>(index),parent)) {
            return static_cast<int>(index);
        }
    }
    return -1;
}

void EnsureWindowSelection() noexcept {
    if (!ValidElement(g_openWindow)) {
        g_openWindow = -1;
        g_selected = -1;
        return;
    }
    const int content = ContentParent(g_openWindow);
    Element* selected = ElementAt(g_selected);
    if (selected == nullptr || !InNavigationScope(g_selected,content)) {
        g_selected = FirstControlIn(content);
    }
}

int NextControlIn(int content, int current, int direction) noexcept {
    const int count = static_cast<int>(g_elementCount);
    if (count == 0 || direction == 0) {
        return -1;
    }
    int cursor = current;
    for (int attempt = 0; attempt < count; ++attempt) {
        cursor += direction;
        if (cursor < 0) {
            cursor = count - 1;
        } else if (cursor >= count) {
            cursor = 0;
        }
        const Element& element = g_elements[static_cast<std::size_t>(cursor)];
        if (element.active && InNavigationScope(cursor,content)) {
            return cursor;
        }
    }
    return -1;
}

bool IsRootMenuItem(const Element& element) noexcept {
    const auto* parent=ElementAt(element.parent);
    return element.kind==ElementKind::MenuItem&&parent&&parent->kind==ElementKind::Menu&&parent->parent<0;
}
int RootMenuCount() noexcept {
    int count = 0;
    for (std::size_t index = 0; index < g_elementCount; ++index) {
        const Element& element = g_elements[index];
        if (element.active && IsRootMenuItem(element)) {
            ++count;
        }
    }
    return count;
}

int RootItemAt(int ordinal) noexcept {
    int found = 0;
    for (std::size_t index = 0; index < g_elementCount; ++index) {
        const Element& element = g_elements[index];
        if (element.active && IsRootMenuItem(element)) {
            if (found == ordinal) {
                return static_cast<int>(index);
            }
            ++found;
        }
    }
    return -1;
}

int RootSelectedOrdinal() noexcept {
    const int count = RootMenuCount();
    for (int ordinal = 0; ordinal < count; ++ordinal) {
        if (RootItemAt(ordinal) == g_selected) {
            return ordinal;
        }
    }
    return -1;
}

void EnsureRootSelection() noexcept {
    Element* selected = ElementAt(g_selected);
    if (selected != nullptr && selected->kind == ElementKind::MenuItem) {
        return;
    }
    g_selected = RootItemAt(0);
}

void MoveRootSelection(int direction) noexcept {
    const int count = RootMenuCount();
    if (count <= 0) {
        g_selected = -1;
        return;
    }
    int ordinal = RootSelectedOrdinal();
    if (ordinal < 0) {
        ordinal = 0;
    } else {
        ordinal = (ordinal + direction + count) % count;
    }
    g_selected = RootItemAt(ordinal);
}

int RootWindow(int index) noexcept {
    int root=index;
    for(std::size_t depth=0;depth<g_elements.size()&&ValidElement(index);++depth) {
        const auto& element=g_elements[static_cast<std::size_t>(index)];
        if(element.kind==ElementKind::Window)root=index;
        index=element.parent;
    }
    return root;
}
void FocusWindow(int index) noexcept {
    while(auto* window=ElementAt(index)) {
        if(window->kind!=ElementKind::Window||window->parent<0||!(window->childFlags&256))break;
        auto parent=window->parent;
        while(ValidElement(parent)&&g_elements[static_cast<std::size_t>(parent)].kind!=ElementKind::Window)parent=g_elements[static_cast<std::size_t>(parent)].parent;
        if(parent<0)break;
        index=parent;
    }
    if(auto* window=ElementAt(RootWindow(index));window&&!(window->windowFlags&NoBringToFrontOnFocus))window->focusOrder=++g_focusOrder;
    if(g_renderingWindows) {
        g_pendingFocus=index;
        g_pendingFocusGeneration=ValidElement(index)?g_elements[static_cast<std::size_t>(index)].generation:0;
        return;
    }
    if(auto* previous=ElementAt(g_openWindow);previous&&previous->kind==ElementKind::Window) {
        previous->windowTab=g_activeTabIndex;previous->windowSelection=g_selected;
    }
    auto* window=ElementAt(index);
    if(!window||window->kind!=ElementKind::Window){g_openWindow=-1;g_activeTabIndex=0;g_selected=-1;return;}
    g_openWindow=index;g_activeTabIndex=window->windowTab;g_selected=window->windowSelection;
    EnsureWindowSelection();
}
void OpenLinkedWindow(int menuIndex) noexcept {
    const auto* item=ElementAt(menuIndex);
    if(!item||item->kind!=ElementKind::MenuItem||!ValidElement(item->linkedWindow))return;
    const auto index=item->linkedWindow;
    g_elements[static_cast<std::size_t>(index)].visible=true;
    RefreshWindowVisibility();FocusWindow(index);
}
void CloseOpenWindow() noexcept {
    if(auto* window=ElementAt(g_openWindow);window&&window->parent>=0) {
        auto parent=window->parent;
        while(ValidElement(parent)&&g_elements[static_cast<std::size_t>(parent)].kind!=ElementKind::Window)parent=g_elements[static_cast<std::size_t>(parent)].parent;
        FocusWindow(parent);return;
    }
    static_cast<void>(FlushRepentogonImGuiSettings());
    if(auto* window=ElementAt(g_openWindow))window->visible=false;
    RefreshWindowVisibility();FocusWindow(-1);
}

void SwitchTab(int direction) noexcept {
    if (!ValidElement(g_openWindow)) {
        return;
    }
    const int tabBar = ActiveTabBar(g_openWindow);
    const int count = TabCount(tabBar);
    if (count <= 1) {
        return;
    }
    g_activeTabIndex = (g_activeTabIndex + direction + count) % count;
    g_selected = FirstControlIn(ContentParent(g_openWindow));
}

void SetCheckboxValue(Element& element, bool value) noexcept {
    if (element.checked == value) {
        return;
    }
    element.checked = value;
    InvokeCallback(element, CallbackKind::Edited);
}

void SetComboboxValue(Element& element, int value) noexcept {
    if (element.optionCount == 0) {
        return;
    }
    const int maximum = static_cast<int>(element.optionCount) - 1;
    value = std::clamp(value, 0, maximum);
    if (element.selectedIndex == value) {
        return;
    }
    element.selectedIndex = value;
    InvokeCallback(element, CallbackKind::Edited);
}

void SetSliderValue(Element& element, int value) noexcept {
    const int minimum = static_cast<int>(element.minimum);
    const int maximum = static_cast<int>(element.maximum);
    value = std::clamp(value, std::min(minimum, maximum), std::max(minimum, maximum));
    if (element.intValue == value) {
        return;
    }
    element.intValue = value;
    InvokeCallback(element, CallbackKind::Edited);
}

void SetFloatValue(Element& element, float value) noexcept {
    if (element.floatValue == value) {
        return;
    }
    element.floatValue = value;
    InvokeCallback(element, CallbackKind::Edited);
}

bool EditNumeric(Element& element, int direction, bool fast = false) noexcept {
    const auto kind=element.kind;
    if(kind==ElementKind::InputInteger||kind==ElementKind::DragInteger) {
        const double increment=direction*static_cast<double>(fast?element.stepFast:element.step);
        element.dragRemainder+=increment;
        const double integral=std::trunc(element.dragRemainder);
        element.dragRemainder-=integral;
        double candidate=static_cast<double>(element.intValue)+integral;
        if(kind==ElementKind::DragInteger&&element.minimum<element.maximum)
            candidate=std::clamp(candidate,static_cast<double>(element.minimum),static_cast<double>(element.maximum));
        candidate=std::clamp(candidate,static_cast<double>(INT_MIN),static_cast<double>(INT_MAX));
        if(!std::isfinite(candidate))return false;
        const auto value=static_cast<int>(candidate);
        if(value!=element.intValue){element.intValue=value;InvokeCallback(element,CallbackKind::Edited);}
        return true;
    }
    if(kind==ElementKind::DragFloat||kind==ElementKind::SliderFloat) {
        const float step=kind==ElementKind::SliderFloat?
            static_cast<float>((static_cast<double>(element.maximum)-element.minimum)/100.0):element.step;
        float value=element.floatValue+static_cast<float>(direction)*step;
        if(element.minimum<element.maximum)value=std::clamp(value,element.minimum,element.maximum);
        SetFloatValue(element,value);return true;
    }
    return false;
}

bool AdjustSelected(int direction) noexcept {
    Element* element = ElementAt(g_selected);
    if (element == nullptr) {
        return false;
    }
    switch (element->kind) {
        case ElementKind::InputColor: {
            auto& value=element->colorValue[element->colorChannel];
            const auto changed=std::clamp(value+static_cast<float>(direction)*0.01F,0.0F,1.0F);
            if(value!=changed){value=changed;InvokeCallback(*element,CallbackKind::Edited);}return true;
        }
        case ElementKind::Checkbox:
            SetCheckboxValue(*element, !element->checked);
            return true;
        case ElementKind::RadioButtons:
        case ElementKind::Combobox:
            SetComboboxValue(*element, element->selectedIndex + direction);
            return true;
        case ElementKind::SliderInteger:
            SetSliderValue(*element, element->intValue + direction);
            return true;
        case ElementKind::InputFloat:
            SetFloatValue(*element, element->floatValue +
                                        static_cast<float>(direction) * element->step);
            return true;
        default:
            return EditNumeric(*element,direction);
    }
}


void DrainTextKeyboard() {
    const auto port=imgui_text::Keyboard();
    imgui_text::KeyboardCompletion completion;
    if(!port.take||!port.take(completion))return;
    for(std::size_t i=0;i<g_elementCount;++i) {
        auto& e=g_elements[i];
        if(!e.active||!IsTextInput(e.kind)||!e.editor.Matches(completion.ticket))continue;
        const auto applied=e.editor.Apply(completion.ticket,
            completion.status==imgui_text::KeyboardResultStatus::Confirmed,completion.text);
        if(applied==imgui_text::ApplyResult::Changed)InvokeCallback(e,CallbackKind::Edited);
        break;
    }
}
bool OpenTextKeyboard(Element& element) {
    element.editingText=true;
    const auto port=imgui_text::Keyboard();
    if(!port.launch)return true;
    imgui_text::KeyboardRequest request;
    if(element.editor.BeginKeyboard(request)!=imgui_text::BeginResult::Ready)return true;
    if(port.launch(request)!=imgui_text::KeyboardLaunchResult::Opened)element.editor.CancelKeyboard();
    return true;
}

bool ActivateSelected() noexcept {
    Element* element = ElementAt(g_selected);
    if (element == nullptr) {
        return false;
    }
    switch (element->kind) {
        case ElementKind::Window:
            FocusWindow(g_selected);return true;
        case ElementKind::InputController:
        case ElementKind::InputKeyboard:
            element->capturingKey=true;return true;
        case ElementKind::InputText:
        case ElementKind::InputTextMultiline:
            return OpenTextKeyboard(*element);
        case ElementKind::InputColor:
            element->colorChannel=(element->colorChannel+1)%(element->colorAlpha?4U:3U);return true;
        case ElementKind::MenuItem:
            OpenLinkedWindow(g_selected);
            return true;
        case ElementKind::Button:
            ++element->clickCount;
            InvokeCallback(*element, CallbackKind::Clicked);
            return true;
        case ElementKind::Checkbox:
            SetCheckboxValue(*element, !element->checked);
            return true;
        case ElementKind::Combobox:
            element->popupOpen=!element->popupOpen;return true;
        case ElementKind::RadioButtons:
            if (element->optionCount > 0) {
                const int next =
                    (element->selectedIndex + 1) % static_cast<int>(element->optionCount);
                SetComboboxValue(*element, next);
            }
            return true;
        case ElementKind::SliderInteger:
            SetSliderValue(*element, element->intValue + 1);
            return true;
        case ElementKind::InputFloat:
            SetFloatValue(*element, element->floatValue + element->stepFast);
            return true;
        default:
            return EditNumeric(*element,1,element->kind==ElementKind::InputInteger);
    }
}

bool NextSiblingOfKind(int elementIndex, ElementKind* kind) noexcept {
    const Element* element = ElementAt(elementIndex);
    if (element == nullptr || kind == nullptr) {
        return false;
    }
    for (std::size_t index = static_cast<std::size_t>(elementIndex) + 1;
         index < g_elementCount; ++index) {
        const Element& candidate = g_elements[index];
        if (!candidate.active || candidate.parent != element->parent ||
            candidate.kind == ElementKind::SameLine) {
            continue;
        }
        *kind = candidate.kind;
        return true;
    }
    return false;
}

bool TextIsControlLabel(int elementIndex) noexcept {
    ElementKind next{ElementKind::Invalid};
    return NextSiblingOfKind(elementIndex, &next) && IsControl(next);
}

std::string_view PreviousTextLabel(int elementIndex) noexcept {
    const Element* element = ElementAt(elementIndex);
    if (element == nullptr) {
        return {};
    }
    for (int index = elementIndex - 1; index >= 0; --index) {
        const Element& candidate = g_elements[static_cast<std::size_t>(index)];
        if (!candidate.active || candidate.parent != element->parent ||
            candidate.kind == ElementKind::SameLine) {
            continue;
        }
        if (IsTextLike(candidate.kind)) {
            return candidate.label;
        }
        break;
    }
    return {};
}

std::size_t Utf8CodepointBytes(unsigned char lead) noexcept {
    if ((lead & 0x80U) == 0) {
        return 1;
    }
    if ((lead & 0xE0U) == 0xC0U) {
        return 2;
    }
    if ((lead & 0xF0U) == 0xE0U) {
        return 3;
    }
    if ((lead & 0xF8U) == 0xF0U) {
        return 4;
    }
    return 1;
}

std::string_view StripLeadingPrivateIcon(std::string_view text) noexcept {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) {
        text.remove_prefix(1);
    }
    if (text.size() >= 3) {
        const auto* bytes = reinterpret_cast<const unsigned char*>(text.data());
        const unsigned codepoint =
            ((static_cast<unsigned>(bytes[0]) & 0x0FU) << 12U) |
            ((static_cast<unsigned>(bytes[1]) & 0x3FU) << 6U) |
            (static_cast<unsigned>(bytes[2]) & 0x3FU);
        if (bytes[0] >= 0xE0U && codepoint >= 0xE000U && codepoint <= 0xF8FFU) {
            text.remove_prefix(3);
            while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) {
                text.remove_prefix(1);
            }
        }
    }
    return text;
}

void CopyClipped(std::string_view text, std::size_t maxCodepoints, char* out,
                 std::size_t capacity) noexcept {
    if (out == nullptr || capacity == 0) {
        return;
    }
    text = StripLeadingPrivateIcon(text);
    std::size_t written = 0;
    std::size_t codepoints = 0;
    while (!text.empty() && codepoints < maxCodepoints) {
        if (text.front() == '\n' || text.front() == '\r') {
            break;
        }
        const std::size_t bytes =
            std::min(Utf8CodepointBytes(static_cast<unsigned char>(text.front())), text.size());
        if (written + bytes + 1 >= capacity) {
            break;
        }
        std::memcpy(out + written, text.data(), bytes);
        written += bytes;
        text.remove_prefix(bytes);
        ++codepoints;
    }
    out[written] = '\0';
}

void AddFormattedLine(Frame& frame, LineStyle style, int focusElement, const char* format, ...) {
    if (frame.count >= frame.lines.size() || format == nullptr) {
        return;
    }
    FrameLine& line = frame.lines[frame.count++];
    line.style = style;
    line.focusElement = focusElement;
    va_list arguments;
    va_start(arguments, format);
    std::vsnprintf(line.text.data(), line.text.size(), format, arguments);
    va_end(arguments);
}

void AddTextLine(Frame& frame, LineStyle style, int focusElement, bool selected,
                 std::string_view text) {
    char clipped[kLineBytes]{};
    CopyClipped(text, 58, clipped, sizeof(clipped));
    AddFormattedLine(frame, style, focusElement, "%s%s", selected ? "> " : "  ", clipped);
}

void AddWrappedText(Frame& frame, LineStyle style, std::string_view text) {
    text = StripLeadingPrivateIcon(text);
    if (text.empty()) {
        return;
    }
    std::size_t lineStart = 0;
    int emitted = 0;
    while (lineStart < text.size() && emitted < 3 && frame.count < frame.lines.size()) {
        std::size_t cursor = lineStart;
        std::size_t codepoints = 0;
        while (cursor < text.size() && codepoints < 54 && text[cursor] != '\n' &&
               text[cursor] != '\r') {
            cursor += std::min(Utf8CodepointBytes(static_cast<unsigned char>(text[cursor])),
                               text.size() - cursor);
            ++codepoints;
        }
        AddTextLine(frame, style, -1, false, text.substr(lineStart, cursor - lineStart));
        ++emitted;
        lineStart = cursor;
        while (lineStart < text.size() &&
               (text[lineStart] == '\n' || text[lineStart] == '\r' ||
                text[lineStart] == ' ' || text[lineStart] == '\t')) {
            ++lineStart;
        }
    }
}

std::string_view ControlLabel(int elementIndex) noexcept {
    const Element& element = g_elements[static_cast<std::size_t>(elementIndex)];
    const std::string_view previous = PreviousTextLabel(elementIndex);
    if (!previous.empty()) {
        return previous;
    }
    return element.label;
}

// Parse once at registration. A trailing percent in upstream's default "%d%"
// is a literal suffix; never pass an unchecked conversion to variadic printf.
std::string NumberFormat(lua_State* state, int argument, bool integer, bool* unsignedFormat) {
    const std::string_view input=luaL_optstring(state,argument,integer?"%d%":"%.3f");
    std::string format;unsigned conversions{};
    for(std::size_t index=0;index<input.size();++index) {
        if(input[index]!='%'){format+=input[index];continue;}
        if(index+1==input.size()){format+="%%";continue;}
        if(input[index+1]=='%'){format+="%%";++index;continue;}
        const auto start=index++;
        while(index<input.size()&&std::strchr("-+ #0",input[index]))++index;
        while(index<input.size()&&input[index]>='0'&&input[index]<='9')++index;
        if(index<input.size()&&input[index]=='.') {
            ++index;while(index<input.size()&&input[index]>='0'&&input[index]<='9')++index;
        }
        const auto* allowed=integer?"diuxXo":"fFeEgGaA";
        if(index==input.size()||!std::strchr(allowed,input[index])||++conversions!=1)
            luaL_error(state,"ImGui numeric format expects one matching numeric conversion");
        *unsignedFormat=integer&&std::strchr("uoxX",input[index]);
        format.append(input.substr(start,index-start+1));
    }
    return format;
}

void NumericText(const Element& element,char* output,std::size_t capacity) {
    if(element.kind==ElementKind::InputInteger) {
        std::snprintf(output,capacity,"%d",element.intValue);return;
    }
    const auto& format=element.numberFormat;
    if(element.kind==ElementKind::DragInteger) {
        // The parser permits only int-width conversions for this widget.
        if(element.numberUnsigned)std::snprintf(output,capacity,format.c_str(),static_cast<unsigned>(element.intValue));
        else std::snprintf(output,capacity,format.c_str(),element.intValue);
    } else std::snprintf(output,capacity,format.c_str(),static_cast<double>(element.floatValue));
}

void AddControlLine(Frame& content, int elementIndex) {
    const Element& element = g_elements[static_cast<std::size_t>(elementIndex)];
    const bool selected = g_visible && elementIndex == g_selected;
    const LineStyle style = selected ? LineStyle::Selected : LineStyle::Normal;
    char body[kLineBytes]{};
    const std::string_view label = StripLeadingPrivateIcon(ControlLabel(elementIndex));

    switch (element.kind) {
        case ElementKind::InputController:
        case ElementKind::InputKeyboard: {
            const auto* key=imgui_input::Find(element.intValue);
            std::snprintf(body,sizeof(body),"[ %s ] %.*s: %s",element.capturingKey?"Press key (Esc cancels)":"Change",static_cast<int>(label.size()),label.data(),key?key->name:"None");
            break;
        }
        case ElementKind::InputText:
        case ElementKind::InputTextMultiline: {
            AddTextLine(content,style,elementIndex,selected,label);
            const auto& editor=element.editor;const auto& view=editor.View();
            const auto selection=editor.Selection();
            for(std::size_t row=0;row<view.visibleLines&&row+view.firstLine<editor.LineCount();++row) {
                const auto line=editor.VisibleLine(row);
                const auto start=std::min(line.begin+view.firstColumn,line.end);
                const auto end=std::min(start+view.visibleColumns,line.end);
                char text[kLineBytes]{};std::size_t at{};
                for(auto scalar=start;scalar<=end&&at+8<sizeof(text);++scalar) {
                    if(element.editingText&&scalar==selection.begin&&selection.begin!=selection.end)text[at++]='[';
                    if(element.editingText&&scalar==editor.Caret())text[at++]='|';
                    if(element.editingText&&scalar==selection.end&&selection.begin!=selection.end)text[at++]=']';
                    if(scalar==end)break;
                    const auto first=editor.ByteOffset(scalar),last=editor.ByteOffset(scalar+1);
                    const auto bytes=last-first;if(at+bytes+1>=sizeof(text))break;
                    std::memcpy(text+at,editor.Text().data()+first,bytes);at+=bytes;
                }
                if(editor.Text().empty()&&!element.hint.empty())CopyClipped(element.hint,view.visibleColumns,text,sizeof(text));
                AddTextLine(content,style,elementIndex,false,text);
                if(content.count)content.lines[content.count-1].editorRow=static_cast<int>(row);
            }
            if(element.editingText) {
                const auto position=editor.Position();
                AddFormattedLine(content,LineStyle::Help,elementIndex,"  %zu:%zu  %s  Accept: edit  Back: done",position.line+1,position.column+1,element.extendingText?"select":"caret");
            }
            return;
        }
        case ElementKind::ProgressBar:
        case ElementKind::PlotLines:
        case ElementKind::PlotHistogram:
            if(content.count==content.lines.size())return;
            AddFormattedLine(content,style,elementIndex,"%s",element.hint.c_str());
            content.lines[content.count-1].widgetElement=elementIndex;
            return;
        case ElementKind::InputColor:
            std::snprintf(body,sizeof(body),"%.*s: %c R %.3f  G %.3f  B %.3f",
                static_cast<int>(label.size()),label.data(),"RGBA"[element.colorChannel],
                static_cast<double>(element.colorValue[0]),static_cast<double>(element.colorValue[1]),
                static_cast<double>(element.colorValue[2]));
            if(element.colorAlpha) {
                const auto used=std::strlen(body);
                std::snprintf(body+used,sizeof(body)-used,"  A %.3f",static_cast<double>(element.colorValue[3]));
            }
            break;
        case ElementKind::Checkbox:
            std::snprintf(body, sizeof(body), "[%c] %.*s", element.checked ? 'x' : ' ',
                          static_cast<int>(label.size()), label.data());
            break;
        case ElementKind::Combobox: {
            const char* value =
                element.selectedIndex >= 0 &&
                        static_cast<std::size_t>(element.selectedIndex) < element.optionCount
                    ? element.options[static_cast<std::size_t>(element.selectedIndex)].c_str()
                    : "<unset>";
            std::snprintf(body, sizeof(body), "%.*s: %s", static_cast<int>(label.size()),
                          label.data(), value);
            break;
        }
        case ElementKind::SliderInteger: {
            const std::string_view suffix = StripLeadingPrivateIcon(element.label);
            std::snprintf(body, sizeof(body), "%.*s: %d%s%.*s",
                          static_cast<int>(label.size()), label.data(), element.intValue,
                          suffix.empty() ? "" : " ",
                          static_cast<int>(suffix.size()), suffix.data());
            break;
        }
        case ElementKind::InputInteger:
        case ElementKind::DragInteger:
        case ElementKind::DragFloat:
        case ElementKind::SliderFloat: {
            char number[kLineBytes]{};NumericText(element,number,sizeof(number));
            std::snprintf(body,sizeof(body),"%.*s: %s",static_cast<int>(label.size()),label.data(),number);
            break;
        }
        case ElementKind::RadioButtons: {
            char row[kLineBytes]{};std::size_t used{};
            for(std::size_t i=0;i<element.optionCount;++i) {
                char option[kLineBytes]{};
                std::snprintf(option,sizeof(option),"(%c) %s",static_cast<int>(i)==element.selectedIndex?'*':' ',element.options[i].c_str());
                if(!element.horizontalOptions)AddTextLine(content,style,elementIndex,selected,option);
                else {
                    const auto written=std::snprintf(row+used,sizeof(row)-used,"%s%s",used?"  ":"",option);
                    if(written>0)used+=std::min(static_cast<std::size_t>(written),sizeof(row)-used-1);
                }
            }
            if(element.horizontalOptions)AddTextLine(content,style,elementIndex,selected,row);
            return;
        }
        case ElementKind::InputFloat:
            std::snprintf(body, sizeof(body), "%.*s: %.3f", static_cast<int>(label.size()),
                          label.data(), static_cast<double>(element.floatValue));
            break;
        case ElementKind::Button: {
            const std::string_view button =
                label.empty() ? std::string_view{"Reset"} : label;
            std::snprintf(body, sizeof(body), "[ %.*s ]", static_cast<int>(button.size()),
                          button.data());
            break;
        }
        default:
            std::snprintf(body, sizeof(body), "%.*s", static_cast<int>(label.size()),
                          label.data());
            break;
    }
    AddTextLine(content, style, elementIndex, selected, body);
}

void BuildRootFrame(Frame& frame) {
    for (std::size_t index = 0; index < g_elementCount; ++index) {
        const Element& menu = g_elements[index];
        if (!menu.active || menu.kind != ElementKind::Menu || menu.parent>=0) {
            continue;
        }
        const std::string_view title = StripLeadingPrivateIcon(menu.label);
        char line[kLineBytes]{};
        std::snprintf(line, sizeof(line), "== %.*s ==", static_cast<int>(title.size()),
                      title.data());
        AddFormattedLine(frame, LineStyle::Title, -1, "%s", line);
        if(frame.count)frame.lines[frame.count-1].colorElement=static_cast<int>(index);
        for (std::size_t childIndex = 0; childIndex < g_elementCount; ++childIndex) {
            const Element& child = g_elements[childIndex];
            if (!child.active || child.parent != static_cast<int>(index) ||
                child.kind != ElementKind::MenuItem) {
                continue;
            }
            AddTextLine(frame, static_cast<int>(childIndex) == g_selected
                                   ? LineStyle::Selected
                                   : LineStyle::Normal,
                        static_cast<int>(childIndex), static_cast<int>(childIndex) == g_selected,
                        child.label);
        }
    }
    if (frame.count == 0) {
        AddFormattedLine(frame, LineStyle::Help, -1, "  No retained ImGui menus are registered.");
    }
}

void BuildTabHeader(Frame& frame, int window) {
    const int tabBar = ActiveTabBar(window);
    const int count = TabCount(tabBar);
    if (tabBar < 0 || count <= 0) {
        return;
    }
    char line[kLineBytes]{};
    std::size_t used = 0;
    const int written = std::snprintf(line, sizeof(line), "Tabs: ");
    if (written < 0) {
        return;
    }
    used = std::min(static_cast<std::size_t>(written), sizeof(line) - 1);
    for (int tabIndex = 0; tabIndex < count && used + 4 < sizeof(line); ++tabIndex) {
        const int tab = TabAt(tabBar, tabIndex);
        if (tab < 0) {
            continue;
        }
        const std::string_view label =
            StripLeadingPrivateIcon(g_elements[static_cast<std::size_t>(tab)].label);
        const bool active = tabIndex == g_activeTabIndex;
        const int appended = std::snprintf(line + used, sizeof(line) - used, "%s%.*s%s%s",
                                           active ? "[" : "", static_cast<int>(label.size()),
                                           label.data(), active ? "]" : "",
                                           tabIndex + 1 == count ? "" : "  ");
        if (appended < 0) {
            break;
        }
        used += std::min(static_cast<std::size_t>(appended), sizeof(line) - used - 1);
    }
    AddFormattedLine(frame, LineStyle::Header, tabBar, "%s", line);
}

void BuildWindowContent(Frame& content, int parent) {
    for (std::size_t index = 0; index < g_elementCount; ++index) {
        const Element& element = g_elements[index];
        if (!element.active || element.parent != parent) {
            continue;
        }
        const auto lineStart=content.count;
        switch (element.kind) {
            case ElementKind::Text:
            case ElementKind::TextWrapped:
                if (!TextIsControlLabel(static_cast<int>(index))) {
                    AddWrappedText(content, LineStyle::Normal, element.label);
                }
                break;
            case ElementKind::Separator:
                AddFormattedLine(content, LineStyle::Help, -1, "  --------------------------------");
                break;
            case ElementKind::SeparatorText:
                AddTextLine(content, LineStyle::Header, -1, false, element.label);
                break;
            case ElementKind::Window:
                if(content.count<content.lines.size()) {
                    AddFormattedLine(content,LineStyle::Normal,-1,"");
                    content.lines[content.count-1].widgetElement=static_cast<int>(index);
                    content.lines[content.count-1].focusElement=static_cast<int>(index);
                }
                break;
            case ElementKind::Menu:
                if(WindowBits(g_openWindow)&MenuBar)AddTextLine(content,LineStyle::Header,static_cast<int>(index),false,element.label);
                break;
            case ElementKind::SameLine:
            case ElementKind::MenuItem:
            case ElementKind::TabBar:
            case ElementKind::Tab:
            case ElementKind::Invalid:
                break;
            default:
                AddControlLine(content, static_cast<int>(index));
                break;
        }
        for(auto line=lineStart;line<content.count;++line)content.lines[line].colorElement=static_cast<int>(index);
    }
}

std::size_t SelectedContentLine(const Frame& content) noexcept {
    for (std::size_t index = 0; index < content.count; ++index) {
        if (content.lines[index].focusElement == g_selected) {
            return index;
        }
    }
    return 0;
}

void AppendVisibleContent(Frame& frame, const Frame& content, std::size_t) {
    const auto rows=std::min(content.count,frame.lines.size()-frame.count);
    for(std::size_t index=0;index<rows;++index)frame.lines[frame.count++]=content.lines[index];
}

void AppendSelectedHelp(Frame& frame) {
    const Element* selected = ElementAt(g_selected);
    if (selected == nullptr) {
        AddFormattedLine(frame, LineStyle::Help, -1,
                         "  Up/Down select  Left/Right edit  Accept activate  Back close");
        return;
    }
    const std::string_view text =
        !selected->help.empty() ? std::string_view(selected->help)
                                : std::string_view(selected->tooltip);
    if (text.empty()) {
        AddFormattedLine(frame, LineStyle::Help, -1,
                         "  Up/Down select  Left/Right edit  Accept activate  Back close");
        return;
    }
    char clipped[kLineBytes]{};
    CopyClipped(text, 72, clipped, sizeof(clipped));
    AddFormattedLine(frame, LineStyle::Help, -1, "  Help: %s", clipped);
}

LineStyle NotificationStyle(std::uint8_t severity) noexcept {
    switch (severity) {
        case 1:
            return LineStyle::Success;
        case 2:
            return LineStyle::Warning;
        case 3:
            return LineStyle::Error;
        default:
            return LineStyle::Info;
    }
}

const char* SeverityName(std::uint8_t severity) noexcept {
    switch (severity) {
        case 1:
            return "SUCCESS";
        case 2:
            return "WARNING";
        case 3:
            return "ERROR";
        default:
            return "INFO";
    }
}

void AppendNotifications(Frame& frame) {
    const std::size_t visible = std::min<std::size_t>(g_notificationCount, 4);
    for (std::size_t index = 0; index < visible && frame.count < frame.lines.size(); ++index) {
        const Notification& notification =
            g_notifications[(g_notificationStart + index) % kMaxNotifications];
        AddFormattedLine(frame, NotificationStyle(notification.severity), -1, "  [%s] %s",
                         SeverityName(notification.severity), notification.text.data());
    }
}

void InvokeRenderCallbacks(bool rootCallback=true) {
    const auto window=g_openWindow;
    if(!ValidElement(window))return;
    const auto generation=g_elements[static_cast<std::size_t>(window)].generation;
    const auto alive=[&] {return ValidElement(window)&&g_elements[static_cast<std::size_t>(window)].generation==generation;};
    if(rootCallback)InvokeCallback(g_elements[static_cast<std::size_t>(window)],CallbackKind::Render);
    if(!alive())return;
    const auto bar=ActiveTabBar(window);
    if(ValidElement(bar))InvokeCallback(g_elements[static_cast<std::size_t>(bar)],CallbackKind::Render);
    if(!alive())return;
    const auto tab=TabAt(ActiveTabBar(window),g_activeTabIndex);
    if(ValidElement(tab))InvokeCallback(g_elements[static_cast<std::size_t>(tab)],CallbackKind::Render);
    if(!alive())return;
    const auto content=ContentParent(window);
    const auto count=g_elementCount;
    for(std::size_t index=0;index<count&&index<g_elementCount;++index) {
        auto& element=g_elements[index];
        if(element.active&&element.kind!=ElementKind::Window&&element.parent==content&&static_cast<int>(index)!=bar)InvokeCallback(element,CallbackKind::Render);
        if(!alive())return;
    }
}

Frame BuildFrame(const ImGuiViewport& viewport, bool notifications = true) {
    Frame frame{};
    if (ValidElement(g_openWindow)) {
        EnsureWindowSelection();
        const std::string_view title =
            StripLeadingPrivateIcon(g_elements[static_cast<std::size_t>(g_openWindow)].label);
        char line[kLineBytes]{};
        std::snprintf(line, sizeof(line), "== %.*s ==", static_cast<int>(title.size()),
                      title.data());
        if(!(WindowBits(g_openWindow)&NoTitleBar)) {
            AddFormattedLine(frame, LineStyle::Title, -1, "%s%s", line,
                (WindowBits(g_openWindow)&UnsavedDocument)?" *":"");
        }
        if(g_elements[static_cast<std::size_t>(g_openWindow)].collapsed)return frame;
        BuildTabHeader(frame, g_openWindow);

        Frame content{};
        BuildWindowContent(content, ContentParent(g_openWindow));
        const float usableHeight = std::max(viewport.height - 112.0F, 120.0F);
        const std::size_t maximumRows = std::clamp<std::size_t>(
            static_cast<std::size_t>(usableHeight / (kRowSpacing * std::max(viewport.scale, 0.5F))),
            5, 24);
        AppendVisibleContent(frame, content, maximumRows);
        if (content.count == 0&&g_elements[static_cast<std::size_t>(g_openWindow)].parent<0) {
            AddFormattedLine(frame, LineStyle::Help, -1, "  This page has no controls.");
        }
        if(g_elements[static_cast<std::size_t>(g_openWindow)].parent<0)AppendSelectedHelp(frame);
        for(std::size_t index=0;index<frame.count;++index)
            if(frame.lines[index].colorElement<0)frame.lines[index].colorElement=g_openWindow;
    } else {
        EnsureRootSelection();
        BuildRootFrame(frame);
        AddFormattedLine(frame, LineStyle::Help, -1,
                         "  Up/Down select  Accept open  Back close");
    }
    if (notifications) AppendNotifications(frame);
    return frame;
}

void UpdateNotificationLifetimes(std::uint32_t elapsedMilliseconds) noexcept {
    std::size_t index = 0;
    while (index < g_notificationCount) {
        Notification& notification =
            g_notifications[(g_notificationStart + index) % kMaxNotifications];
        if (notification.remainingMilliseconds <= elapsedMilliseconds) {
            for (std::size_t move = index; move + 1 < g_notificationCount; ++move) {
                g_notifications[(g_notificationStart + move) % kMaxNotifications] =
                    g_notifications[(g_notificationStart + move + 1) % kMaxNotifications];
            }
            --g_notificationCount;
            continue;
        }
        notification.remainingMilliseconds -= elapsedMilliseconds;
        ++index;
    }
}

bool TextIsAscii(std::string_view text) noexcept {
    for (const unsigned char byte : text) {
        if (byte >= 0x80U) {
            return false;
        }
    }
    return true;
}

bool EnsureOverlayFont() noexcept {
    if (g_state == nullptr) {
        return false;
    }
    if (g_fontObject != nullptr) {
        return true;
    }
    if (g_fontAttempted) {
        return false;
    }
    if (LuaRuntime::FontCtorThunk() == nullptr || LuaRuntime::FontDestructorThunk() == nullptr ||
        LuaRuntime::FontLoadThunk() == nullptr ||
        LuaRuntime::FontDrawStringScaledUTF8Thunk() == nullptr ||
        LuaRuntime::FontDrawStringScaledThunk() == nullptr) {
        return false;
    }
    g_fontAttempted = true;
    if (lua_gettop(g_state) != 0) {
        return false;
    }

    lua_pushcfunction(g_state, CreateFontHandle);
    if (lua_pcallk(g_state, 0, 1, 0, 0, nullptr) != LUA_OK) {
        lua_settop(g_state, 0);
        return false;
    }
    auto* handle = static_cast<LuaRuntime::FontHandle*>(lua_touserdata(g_state, -1));
    if (handle == nullptr || handle->font == nullptr) {
        lua_settop(g_state, 0);
        return false;
    }
    const bool loaded =
        LuaRuntime::FontLoadThunk()(handle->font, "font/cjk/lanapixel.fnt", nullptr);
    if (!loaded) {
        lua_settop(g_state, 0);
        return false;
    }
    g_fontObject = handle->font;
    g_fontRef = luaL_ref(g_state, LUA_REGISTRYINDEX);
    return g_fontRef != LUA_NOREF;
}

bool DrawNativeText(const char* text, float x, float y, float scale, const float* rgba) noexcept {
    if (g_state == nullptr || text == nullptr || rgba == nullptr) {
        return false;
    }
    if (EnsureOverlayFont() && g_fontObject != nullptr) {
        if (TextIsAscii(text)) {
            LuaRuntime::FontDrawStringScaledThunk()(g_fontObject, text, x, y, scale, scale, rgba,
                                                    0, false);
        } else {
            LuaRuntime::FontDrawStringScaledUTF8Thunk()(g_fontObject, text, x, y, scale, scale,
                                                        rgba, 0, false);
        }
        return true;
    }
    if (!TextIsAscii(text)) {
        return false;
    }
    return DrawScaledTextWithDefaultFont(g_state, text, std::strlen(text), x, y, scale, scale,
                                         rgba[0], rgba[1], rgba[2], rgba[3]);
}

std::array<float, 4> ColorForStyle(LineStyle style) noexcept {
    switch (style) {
        case LineStyle::Title:
            return {1.00F, 0.82F, 0.30F, 1.0F};
        case LineStyle::Header:
            return {0.62F, 0.86F, 1.00F, 1.0F};
        case LineStyle::Selected:
            return {1.00F, 0.95F, 0.46F, 1.0F};
        case LineStyle::Help:
            return {0.66F, 0.74F, 0.82F, 1.0F};
        case LineStyle::Info:
            return {0.82F, 0.90F, 1.00F, 1.0F};
        case LineStyle::Success:
            return {0.45F, 1.00F, 0.55F, 1.0F};
        case LineStyle::Warning:
            return {1.00F, 0.78F, 0.30F, 1.0F};
        case LineStyle::Error:
            return {1.00F, 0.36F, 0.36F, 1.0F};
        default:
            return {0.92F, 0.94F, 0.96F, 1.0F};
    }
}

float ScaleForStyle(LineStyle style) noexcept {
    if (style == LineStyle::Title) {
        return kTitleScale;
    }
    if (style == LineStyle::Help) {
        return 0.72F;
    }
    return kNormalScale;
}


std::array<float,4> GraphicColor(int owner,int type,std::array<float,4> fallback) noexcept {
    for(std::size_t depth=0;depth<g_elements.size()&&ValidElement(owner);++depth) {
        const auto& element=g_elements[static_cast<std::size_t>(owner)];
        if(type==0&&element.hasTextColor)return element.textColor;
        for(const auto& color:element.colors)if(color.type==type)return color.color;
        owner=element.parent;
    }
    return fallback;
}
bool GraphicQuad(const ImGuiViewport& clip,std::array<float,8> xy,const std::array<float,4>& color) noexcept {
    if(!g_graphics.drawQuad)return false;
    // Widget geometry is already bounded by its frame; clip its edge pixels
    // against the render viewport without changing the retained data.
    for(unsigned i=0;i<8;i+=2) {
        xy[i]=std::clamp(xy[i],clip.x,clip.x+clip.width);
        xy[i+1]=std::clamp(xy[i+1],clip.y,clip.y+clip.height);
    }
    return g_graphics.drawQuad(xy.data(),color.data());
}
bool GraphicRect(const ImGuiViewport& clip,float x,float y,float width,float height,const std::array<float,4>& color) noexcept {
    if(width<=0||height<=0||x>=clip.x+clip.width||y>=clip.y+clip.height||x+width<=clip.x||y+height<=clip.y)return false;
    return GraphicQuad(clip,{x,y,x+width,y,x,y+height,x+width,y+height},color);
}

float ItemExtent(float requested,float available,float fallback) noexcept {
    if(requested>0)return requested;
    if(requested<0)return std::max(4.0F,available+requested);
    return fallback;
}


float TextExtent(const char*,float) noexcept;
void CopyPixelClipped(std::string_view,float,float,char*,std::size_t) noexcept;
struct GraphicDimensions {float width{},height{};};
float WidgetFontHeight(float scale) noexcept {
    if(EnsureOverlayFont())if(const auto height=LuaRuntime::FontGetLineHeightThunk()) {
        const auto pixels=height(g_fontObject);
        if(pixels)return static_cast<float>(pixels)*kNormalScale*scale;
    }
    return 13.0F*scale;
}
GraphicDimensions GraphicSize(const Element& element,const ImGuiViewport& clip,float scale,float y) noexcept {
    const auto available=std::max(clip.width-56*scale,4*scale);
    auto defaultWidth=std::max(std::floor(clip.width*0.65F),1.0F);
    if(element.kind!=ElementKind::ProgressBar&&ValidElement(element.parent)) {
        const auto& parent=g_elements[static_cast<std::size_t>(element.parent)];
        if(parent.kind!=ElementKind::Window)
            defaultWidth=ItemExtent(parent.width*scale,available,defaultWidth);
    }
    const auto defaultHeight=element.height==0?WidgetFontHeight(scale)+6*scale:kRowSpacing*scale;
    return {ItemExtent(element.width*scale,available,defaultWidth),
        ItemExtent(element.height*scale,clip.y+clip.height-y,defaultHeight)};
}

bool DrawGraphic(int index,const ImGuiViewport& clip,float x,float y,float scale,
                 const ImGuiDrawHooks& hooks,const ImGuiViewport* layout=nullptr,bool mouse=true) noexcept {
    const auto& element=g_elements[static_cast<std::size_t>(index)];
    const auto dimensions=GraphicSize(element,layout?*layout:clip,scale,y);
    const auto width=dimensions.width,height=dimensions.height;
    const bool hovered=mouse&&g_framePointer.valid&&g_framePointer.x>=x&&g_framePointer.x<x+width&&
        g_framePointer.y>=y&&g_framePointer.y<y+height;
    const auto background=GraphicColor(index,color_slot::FrameBg,{0.16F,0.29F,0.48F,0.54F});
    bool drawn=GraphicRect(clip,x,y,width,height,background);
    const float left=x+2*scale,top=y+2*scale;
    const float innerWidth=std::max(width-4*scale,0.0F),innerHeight=std::max(height-4*scale,0.0F);
    if(element.kind==ElementKind::ProgressBar) {
        const auto progress=std::clamp(element.floatValue,0.0F,1.0F);
        drawn=GraphicRect(clip,left,top,innerWidth*progress,innerHeight,
            GraphicColor(index,color_slot::PlotHistogram,{0.90F,0.70F,0,1}))||drawn;
        char percentage[32]{};std::snprintf(percentage,sizeof(percentage),"%d%%",static_cast<int>(progress*100+0.01F));
        const auto* rawOverlay=element.hint=="__DEFAULT__"?percentage:element.hint.c_str();
        char overlay[kLineBytes]{};CopyPixelClipped(rawOverlay,innerWidth,scale*kNormalScale,overlay,sizeof(overlay));
        const auto color=GraphicColor(index,color_slot::Text,ColorForStyle(LineStyle::Normal));
        if(hooks.drawText)hooks.drawText(hooks.user,overlay,left,top,scale*kNormalScale,color.data());
        else drawn=DrawNativeText(overlay,left,top,scale*kNormalScale,color.data())||drawn;
    } else if(!element.plotValues.empty()) {
        auto low=element.minimum,high=element.maximum;
        // ImGui's sentinel is FLT_MAX. FLT_MIN is the pinned Lua wrapper's
        // literal default and therefore remains a real positive lower bound.
        if(low==FLT_MAX||high==FLT_MAX) {
            if(low==FLT_MAX)low=element.plotMinimum;
            if(high==FLT_MAX)high=element.plotMaximum;
        }
        const auto inverseScale=high!=low?1.0F/(high-low):0.0F;
        const auto fraction=[low,inverseScale](float value){return std::clamp((value-low)*inverseScale,0.0F,1.0F);};
        const auto type=element.kind==ElementKind::PlotLines?color_slot::PlotLines:color_slot::PlotHistogram;
        const auto color=GraphicColor(index,type,type==color_slot::PlotLines?std::array<float,4>{0.61F,0.61F,0.61F,1}:std::array<float,4>{0.90F,0.70F,0,1});
        const auto hoverColor=GraphicColor(index,type+1,type==color_slot::PlotLines?std::array<float,4>{1,0.43F,0.35F,1}:std::array<float,4>{1,0.60F,0,1});
        const float hoverFraction=innerWidth>0?std::clamp((g_framePointer.x-left)/innerWidth,0.0F,0.999F):0;
        const auto count=element.plotValues.size();
        const auto samples=std::min(count,static_cast<std::size_t>(std::max(1.0F,
            std::min(std::floor(width),static_cast<float>(count)))));
        const auto itemCount=element.kind==ElementKind::PlotLines?count-1:count;
        const auto hoveredItem=static_cast<std::size_t>(hoverFraction*itemCount);
        if(element.kind==ElementKind::PlotHistogram) {
            const auto resolution=samples;
            const float cell=innerWidth/static_cast<float>(resolution);
            const float zeroFraction=low*high<0?1+low*inverseScale:(low<0?0.0F:1.0F);
            const float zero=top+innerHeight*zeroFraction;
            std::size_t valueIndex{};
            for(std::size_t i=0;i<resolution;++i) {
                const auto rawIndex=std::min(static_cast<std::size_t>(
                    static_cast<float>(i)/static_cast<float>(resolution)*static_cast<float>(itemCount)+0.5F),itemCount-1);
                const auto value=element.plotValues[valueIndex];valueIndex=(rawIndex+1)%count;
                if(!std::isfinite(value))continue;
                const float at=top+innerHeight*(1-fraction(value));
                drawn=GraphicRect(clip,left+static_cast<float>(i)*cell,std::min(at,zero),
                    std::max(cell-scale,scale),std::abs(at-zero),
                    hovered&&rawIndex==hoveredItem?hoverColor:color)||drawn;
            }
        } else if(count>1&&samples>1) {
            const auto segments=samples-1;
            const float cell=innerWidth/static_cast<float>(segments);
            std::size_t valueIndex{};
            for(std::size_t i=1;i<=segments;++i) {
                const auto rawIndex=std::min(static_cast<std::size_t>(
                    static_cast<float>(i-1)/static_cast<float>(segments)*static_cast<float>(itemCount)+0.5F),itemCount-1);
                const auto next=(rawIndex+1)%count;
                const auto first=element.plotValues[valueIndex],second=element.plotValues[next];valueIndex=next;
                if(!std::isfinite(first)||!std::isfinite(second))continue;
                const float ax=left+static_cast<float>(i-1)*cell,ay=top+innerHeight*(1-fraction(first));
                const float bx=left+static_cast<float>(i)*cell,by=top+innerHeight*(1-fraction(second));
                const float length=std::hypot(bx-ax,by-ay);
                const float dx=length>0?(by-ay)/length*scale*0.5F:0,dy=length>0?(bx-ax)/length*scale*0.5F:0;
                drawn=GraphicQuad(clip,{ax+dx,ay-dy,bx+dx,by-dy,ax-dx,ay+dy,bx-dx,by+dy},
                    hovered&&rawIndex==hoveredItem?hoverColor:color)||drawn;
            }
        }
        if(hovered&&(element.kind==ElementKind::PlotHistogram||count>1)) {
            const auto at=std::min(static_cast<std::size_t>(hoverFraction*(element.kind==ElementKind::PlotLines?count-1:count)),count-1);
            const auto lines=element.kind==ElementKind::PlotLines&&at+1<count?2U:1U;
            const auto tooltipColor=GraphicColor(index,color_slot::Text,ColorForStyle(LineStyle::Normal));
            char tooltipLines[2][96]{};float tooltipWidth{};
            for(unsigned line=0;line<lines;++line) {
                std::snprintf(tooltipLines[line],sizeof(tooltipLines[line]),"%zu: %8.4g",at+line,static_cast<double>(element.plotValues[at+line]));
                tooltipWidth=std::max(tooltipWidth,TextExtent(tooltipLines[line],scale*kNormalScale));
            }
            const float tx=g_framePointer.x+8,ty=g_framePointer.y+8,tw=tooltipWidth+8*scale,th=lines*kRowSpacing*scale+8*scale;
            const auto background=GraphicColor(index,color_slot::PopupBg,{0,0,0,0});
            if(background[3]>0)drawn=GraphicRect(g_screenViewport,tx,ty,tw,th,background)||drawn;
            const auto border=GraphicColor(index,color_slot::Border,{0,0,0,0});
            if(border[3]>0) {
                GraphicRect(g_screenViewport,tx,ty,tw,scale,border);GraphicRect(g_screenViewport,tx,ty+th-scale,tw,scale,border);
                GraphicRect(g_screenViewport,tx,ty,scale,th,border);GraphicRect(g_screenViewport,tx+tw-scale,ty,scale,th,border);
            }
            for(unsigned line=0;line<lines;++line) {
                const char* text=tooltipLines[line];
                if(hooks.drawText)hooks.drawText(hooks.user,text,g_framePointer.x+12,g_framePointer.y+12+line*kRowSpacing,scale*kNormalScale,tooltipColor.data());
                else drawn=DrawNativeText(text,g_framePointer.x+12,g_framePointer.y+12+line*kRowSpacing,scale*kNormalScale,tooltipColor.data())||drawn;
            }
        }
    }
    if(element.kind!=ElementKind::ProgressBar&&!element.hint.empty()) {
        char overlay[kLineBytes]{};CopyPixelClipped(element.hint,innerWidth,scale*kNormalScale,overlay,sizeof(overlay));
        const auto at=left+std::max((innerWidth-TextExtent(overlay,scale*kNormalScale))/2,0.0F);
        const auto color=GraphicColor(index,color_slot::Text,ColorForStyle(LineStyle::Normal));
        if(hooks.drawText)hooks.drawText(hooks.user,overlay,at,top,scale*kNormalScale,color.data());
        else drawn=DrawNativeText(overlay,at,top,scale*kNormalScale,color.data())||drawn;
    }
    return drawn;
}


float TextExtent(const char* text,float scale) noexcept {
    if(EnsureOverlayFont()) {
        const auto measure=TextIsAscii(text)?LuaRuntime::FontGetStringWidthThunk():LuaRuntime::FontGetStringWidthUTF8Thunk();
        if(measure)return static_cast<float>(measure(g_fontObject,text))*scale;
    }
    std::size_t points{};
    for(const auto* at=reinterpret_cast<const unsigned char*>(text);*at;++at)
        if((*at&0xc0)!=0x80)++points;
    return static_cast<float>(points)*7.0F*scale;
}

void CopyPixelClipped(std::string_view text,float available,float scale,char* output,std::size_t capacity) noexcept {
    CopyClipped(text,kLineBytes,output,capacity);
    if(available<=0){output[0]=0;return;}
    if(TextExtent(output,scale)<=available)return;
    std::array<std::size_t,kLineBytes> ends{};std::size_t points{},offset{};
    const auto bytes=std::strlen(output);
    while(offset<bytes&&points<ends.size()) {
        offset+=std::min(Utf8CodepointBytes(static_cast<unsigned char>(output[offset])),bytes-offset);
        ends[points++]=offset;
    }
    std::size_t low{},high=points;
    while(low<high) {
        const auto middle=(low+high+1)/2,at=ends[middle-1];const auto saved=output[at];output[at]=0;
        const bool fits=TextExtent(output,scale)<=available;output[at]=saved;
        if(fits)low=middle;else high=middle-1;
    }
    output[low?ends[low-1]:0]=0;
}

void ApplyWindowSize(Element& window,ImGuiViewport& area,bool explicitRequest=false) {
    const bool child=window.parent>=0;
    const bool always=(window.windowFlags&AlwaysAutoResize)!=0&&!explicitRequest&&!window.collapsed;
    const bool autoX=always||(child&&(window.childFlags&(1U<<4)));
    const bool autoY=always||(child&&(window.childFlags&(1U<<5)));
    if(!window.sizeRequested&&!autoX&&!autoY)return;
    if(autoX||autoY)window.autoFitFrames=2;
    const float scale=std::max(area.scale,0.25F);
    const float limitWidth=area.width,limitHeight=area.height;
    if(window.width>0)area.width=window.width;
    else if(window.autoWidth>0)area.width=window.autoWidth;
    if(window.height>0)area.height=window.height;
    else if(window.autoHeight>0)area.height=window.autoHeight;
    if(window.autoFitFrames&&(autoX||autoY||window.width<=0||window.height<=0)) {
        // Measure retained content before clipping it to the current window.
        // Only the two auto-fit frames following an explicit request do this.
        Frame content{};BuildWindowContent(content,ContentParent(g_openWindow));
        float width=child?0:TextExtent(window.label.c_str(),scale*kTitleScale),height=0;
        for(std::size_t i=0;i<content.count;++i) {
            const auto& line=content.lines[i];
            const auto* element=ElementAt(line.widgetElement>=0?line.widgetElement:line.focusElement);
            float rowWidth=TextExtent(line.text.data(),scale*kNormalScale),rowHeight=kRowSpacing*scale;
            if(element) {
                if(line.widgetElement>=0) {
                    const auto dimensions=GraphicSize(*element,area,scale,area.y+height);
                    rowWidth=dimensions.width+
                        (element->label.empty()?0:TextExtent(element->label.c_str(),scale*kNormalScale)+4*scale);
                    rowHeight=dimensions.height+4*scale;
                }
                if(line.widgetElement<0&&element->width>0)rowWidth=element->width*scale;
                if(line.widgetElement<0&&element->kind==ElementKind::Button)
                    if(element->height>0)rowHeight=element->height*scale;
            }
            width=std::max(width,rowWidth);height+=rowHeight;
        }
        const float padding=child?((window.childFlags&128)?8.0F:(window.childFlags&(1U|2U))?16.0F:0.0F):56.0F;
        const float verticalPadding=child&&(window.childFlags&128)?6.0F:padding;
        const float minimum=child?4.0F:64.0F;
        window.autoWidth=std::clamp(width+padding*scale,minimum*scale,std::max(minimum*scale,limitWidth));
        window.autoHeight=std::clamp(height+(child?verticalPadding:88.0F)*scale,(child?4.0F:108.0F)*scale,std::max((child?4.0F:108.0F)*scale,limitHeight));
        --window.autoFitFrames;
    }
    area.width=autoX?window.autoWidth:(window.width>0?window.width:window.autoWidth);
    area.height=autoY?window.autoHeight:(window.height>0?window.height:window.autoHeight);
}

bool Hit(float x,float y,float width,float height) noexcept {
    return g_framePointer.valid&&g_framePointer.x>=g_screenViewport.x&&g_framePointer.y>=g_screenViewport.y&&
        g_framePointer.x<g_screenViewport.x+g_screenViewport.width&&g_framePointer.y<g_screenViewport.y+g_screenViewport.height&&
        g_framePointer.x>=x&&g_framePointer.y>=y&&
        g_framePointer.x<x+width&&g_framePointer.y<y+height;
}
bool GraphicBorder(const ImGuiViewport& clip,float x,float y,float width,float height,
                   float thickness,const std::array<float,4>& color) noexcept {
    if(color[3]<=0)return false;
    bool drawn=GraphicRect(clip,x,y,width,thickness,color);
    drawn=GraphicRect(clip,x,y+height-thickness,width,thickness,color)||drawn;
    drawn=GraphicRect(clip,x,y,thickness,height,color)||drawn;
    return GraphicRect(clip,x+width-thickness,y,thickness,height,color)||drawn;
}
void DrawTooltip(int owner,const ImGuiViewport& clip,const ImGuiDrawHooks& hooks,float scale) {
    const auto* element=ElementAt(owner);if(!element||element->tooltip.empty())return;
    const float x=g_framePointer.x+12*scale,y=g_framePointer.y+12*scale;
    const float width=TextExtent(element->tooltip.c_str(),scale*kNormalScale)+8*scale;
    GraphicRect(clip,x-4*scale,y-4*scale,width,kRowSpacing*scale+8*scale,GraphicColor(owner,color_slot::PopupBg,{0,0,0,0.9F}));
    GraphicBorder(clip,x-4*scale,y-4*scale,width,kRowSpacing*scale+8*scale,scale,GraphicColor(owner,color_slot::Border,{0,0,0,0}));
    const auto color=GraphicColor(owner,color_slot::Text,ColorForStyle(LineStyle::Normal));
    if(hooks.drawText)hooks.drawText(hooks.user,element->tooltip.c_str(),x,y,scale*kNormalScale,color.data());
    else DrawNativeText(element->tooltip.c_str(),x,y,scale*kNormalScale,color.data());
}
void InteractWindow(Element& window,ImGuiViewport& area,float scale) noexcept {
    const auto flags=WindowBits(g_openWindow);
    if(flags&NoMouseInputs)return;
    const bool child=window.parent>=0;
    const bool target=g_pointerWindow<0||g_pointerWindow==g_openWindow||child;
    const bool resizeX=child?(window.childFlags&4)&&!(window.childFlags&16)&&!(flags&NoResize):!(flags&(NoResize|AlwaysAutoResize));
    const bool resizeY=child?(window.childFlags&8)&&!(window.childFlags&32)&&!(flags&NoResize):!(flags&(NoResize|AlwaysAutoResize));
    if(g_pointerEdge&&target&&Hit(area.x,area.y,area.width,area.height)) {
        FocusWindow(g_openWindow);
        if((resizeX&&Hit(area.x+area.width-10*scale,area.y,10*scale,area.height))||
           (resizeY&&Hit(area.x,area.y+area.height-10*scale,area.width,10*scale))) {
            g_pointerDrag=g_openWindow;g_dragMode=2;
            g_dragAxes=(resizeX&&Hit(area.x+area.width-10*scale,area.y,10*scale,area.height)?1:0)|
                (resizeY&&Hit(area.x,area.y+area.height-10*scale,area.width,10*scale)?2:0);
        } else if(!(flags&NoTitleBar)&&Hit(area.x,area.y,area.width,44*scale)) {
            if(g_framePointer.doubleClicked&&!(flags&NoCollapse))window.collapsed=!window.collapsed;
            else if(!(flags&NoMove)){g_pointerDrag=g_openWindow;g_dragMode=1;}
        }
        g_dragX=g_framePointer.x;g_dragY=g_framePointer.y;
        g_dragWidth=area.width;g_dragHeight=area.height;
    }
    if(g_pointerDrag==g_openWindow&&g_pointerHeld) {
        if(g_dragMode==1&&!(flags&NoMove)) {
            window.windowX=area.x+g_framePointer.x-g_dragX;
            window.windowY=area.y+g_framePointer.y-g_dragY;window.positionSet=true;
            area.x=window.windowX;area.y=window.windowY;
            g_dragX=g_framePointer.x;g_dragY=g_framePointer.y;
        } else if(g_dragMode==2) {
            window.sizeRequested=true;
            if(resizeX&&(g_dragAxes&1))window.width=area.width=std::max(48*scale,g_dragWidth+g_framePointer.x-g_dragX);
            if(resizeY&&(g_dragAxes&2))window.height=area.height=std::max(48*scale,g_dragHeight+g_framePointer.y-g_dragY);
        }
    }
    if(g_wheelWindow==g_openWindow&&Hit(area.x,area.y,area.width,area.height)&&!(flags&NoScrollWithMouse)) {
        window.scrollY-=g_framePointer.wheelY*3*kRowSpacing*scale;
        if(flags&(HorizontalScrollbar|AlwaysHorizontalScrollbar))window.scrollX-=g_framePointer.wheelX*3*kRowSpacing*scale;
    }
}

bool DrawFrame(const ImGuiViewport& original, const Frame& frame,
               const ImGuiDrawHooks& hooks,const ImGuiViewport* parentClip=nullptr) noexcept {
    const auto viewport=original;
    auto clip=original;
    if(parentClip) {
        clip.x=std::max(original.x,parentClip->x);clip.y=std::max(original.y,parentClip->y);
        clip.width=std::max(0.0F,std::min(original.x+original.width,parentClip->x+parentClip->width)-clip.x);
        clip.height=std::max(0.0F,std::min(original.y+original.height,parentClip->y+parentClip->height)-clip.y);
    }
    const auto outerClip=clip;
    auto* window=ElementAt(g_openWindow);
    const float viewportScale=std::max(viewport.scale,0.25F);
    const auto flags=WindowBits(g_openWindow);
    const bool child=window&&window->parent>=0;
    const bool popupMouse=!(flags&NoMouseInputs)&&(g_pointerWindow<0||g_pointerWindow==g_openWindow||child);
    bool popupHit=false;
    for(std::size_t i=0;i<g_elementCount;++i) {
        const auto& element=g_elements[i];const auto& area=element.controlArea;
        if(element.active&&(element.kind==ElementKind::Combobox||element.kind==ElementKind::Menu)&&element.popupOpen&&element.parent==ContentParent(g_openWindow)&&
            Hit(area.x,area.y+area.height,area.width,(element.kind==ElementKind::Menu?12:std::min(element.optionCount,static_cast<std::size_t>(12)))*area.height))popupHit=true;
    }
    const bool mouse=popupMouse&&!popupHit;
    const float padding=child?((window->childFlags&128)?4.0F:(window->childFlags&(1U|2U))?8.0F:0.0F):28.0F;
    const float paddingY=child&&((window->childFlags&128)!=0)?3.0F:padding;
    float x=viewport.x+padding*viewportScale-(window?window->scrollX:0);
    float y=viewport.y+(child?paddingY:g_docking.Chrome(g_openWindow)?68.0F:24.0F)*viewportScale;
    std::uint32_t drawn{};
    const auto Paint=[&](float left,float top,float width,float height,int owner,int slot,
                         std::array<float,4> fallback=std::array<float,4>{0,0,0,0}) {
        const auto color=GraphicColor(owner,slot,fallback);
        if(color[3]>0&&GraphicRect(clip,left,top,width,height,color))++drawn;
    };
    if(window) {
        ObserveSettingsGeometry(*window,viewport,flags);
        const auto childFlags=window->childFlags;
        if(!(flags&NoBackground)) {
            Paint(viewport.x,viewport.y,viewport.width,window->collapsed?44*viewportScale:viewport.height,g_openWindow,
                child?((childFlags&128)?color_slot::FrameBg:color_slot::ChildBg):color_slot::WindowBg);
            if(!child||(childFlags&(1U|128U))) {
                GraphicBorder(clip,viewport.x+viewportScale,viewport.y+viewportScale,viewport.width,viewport.height,
                    viewportScale,GraphicColor(g_openWindow,color_slot::BorderShadow,{0,0,0,0}));
                GraphicBorder(clip,viewport.x,viewport.y,viewport.width,window->collapsed?44*viewportScale:viewport.height,
                    viewportScale,GraphicColor(g_openWindow,color_slot::Border,{0,0,0,0}));
            }
        }
        if(!(flags&NoTitleBar))Paint(viewport.x,viewport.y,viewport.width,44*viewportScale,g_openWindow,
            window->collapsed?color_slot::TitleBgCollapsed:(g_focusedRenderWindow==g_openWindow?color_slot::TitleBgActive:color_slot::TitleBg));
    }
    float totalHeight{},totalWidth{};
    for(std::size_t i=0;i<frame.count;++i) {
        const auto& line=frame.lines[i];const auto* element=ElementAt(line.widgetElement>=0?line.widgetElement:line.focusElement);
        float height=kRowSpacing*viewportScale;
        if(element&&line.widgetElement>=0)height=element->kind==ElementKind::Window
            ?ItemExtent(element->height*viewportScale,viewport.height,120*viewportScale):GraphicSize(*element,viewport,viewportScale,y+totalHeight).height+4*viewportScale;
        if(element&&element->kind==ElementKind::Button&&element->height>0)height=element->height*viewportScale;
        totalHeight+=height;
        totalWidth=std::max(totalWidth,TextExtent(line.text.data(),viewportScale*ScaleForStyle(line.style)));
    }
    if(window&&!window->collapsed) {
        window->contentHeight=totalHeight;window->contentWidth=totalWidth;
        window->scrollY=std::clamp(window->scrollY,0.0F,std::max(0.0F,totalHeight-viewport.height+48*viewportScale));
        window->scrollX=std::clamp(window->scrollX,0.0F,std::max(0.0F,totalWidth-viewport.width+2*padding*viewportScale));
        x=viewport.x+padding*viewportScale-window->scrollX;
        if(window->scrollToSelection) {
            const float selected=static_cast<float>(SelectedContentLine(frame))*kRowSpacing*viewportScale;
            const float available=std::max(viewport.height-72*viewportScale,kRowSpacing*viewportScale);
            if(selected<window->scrollY)window->scrollY=selected;
            if(selected>window->scrollY+available)window->scrollY=selected-available;
            window->scrollToSelection=false;
        }
    }
    bool passedTitle=false;
    for(std::size_t index=0;index<frame.count;++index) {
        const FrameLine& line=frame.lines[index];
        const bool title=line.style==LineStyle::Title;
        if(!title&&!passedTitle){
            if(window)y-=window->scrollY;
            const float top=viewport.y+((flags&NoTitleBar)?0:44*viewportScale);
            clip.y=std::max(outerClip.y,top);clip.height=std::max(0.0F,outerClip.y+outerClip.height-clip.y);
            passedTitle=true;
        }
        const auto* widget=ElementAt(line.widgetElement);
        const bool alwaysChild=widget&&widget->kind==ElementKind::Window&&(widget->childFlags&64);
        if(y>=viewport.y+viewport.height&&!alwaysChild) {
            y+=widget?(widget->kind==ElementKind::Window?ItemExtent(widget->height*viewportScale,viewport.height,120*viewportScale):GraphicSize(*widget,viewport,viewportScale,y).height+4*viewportScale):kRowSpacing*viewportScale;
            continue;
        }
        if(line.widgetElement>=0&&ValidElement(line.widgetElement)) {
            auto& element=g_elements[static_cast<std::size_t>(line.widgetElement)];
            if(element.kind==ElementKind::Window) {
                const auto previousWindow=g_openWindow,previousTab=g_activeTabIndex,previousSelection=g_selected;
                auto area=viewport;area.x=x;area.y=y;
                area.width=(element.childFlags&16)?viewport.x+viewport.width-x:
                    ItemExtent(element.width*viewportScale,viewport.x+viewport.width-x,viewport.width-2*padding*viewportScale);
                area.height=(element.childFlags&32)?viewport.height:
                    ItemExtent(element.height*viewportScale,viewport.y+viewport.height-y,120*viewportScale);
                g_openWindow=line.widgetElement;g_activeTabIndex=element.windowTab;
                g_selected=(element.childFlags&256)&&InNavigationScope(previousSelection,ContentParent(g_openWindow))?previousSelection:element.windowSelection;
                const auto generation=element.generation;InvokeRenderCallbacks();
                if(element.active&&element.generation==generation) {
                    PrepareChildIdentity(line.widgetElement);
                    ApplyWindowSize(element,area);InteractWindow(element,area,viewportScale);
                    const auto content=BuildFrame(area,false);
                    if(area.width>0&&area.height>0){drawn+=DrawFrame(area,content,hooks,&clip)?1:0;element.appeared=true;}
                    element.evaluatedVisible=true;element.windowSelection=g_selected;element.windowTab=g_activeTabIndex;
                }
                const auto childSelection=g_selected;
                g_openWindow=previousWindow;g_activeTabIndex=previousTab;
                g_selected=(element.childFlags&256)&&
                    (InNavigationScope(previousSelection,ContentParent(line.widgetElement))||g_pendingFocus==RootWindow(line.widgetElement))&&
                    InNavigationScope(childSelection,ContentParent(previousWindow))?childSelection:previousSelection;
                y+=area.height+4*viewportScale;continue;
            }
            if(y+GraphicSize(element,viewport,viewportScale,y).height<viewport.y){y+=GraphicSize(element,viewport,viewportScale,y).height+4*viewportScale;continue;}
            if(DrawGraphic(line.widgetElement,clip,x,y,viewportScale,hooks,&viewport,mouse))++drawn;
            const auto color=GraphicColor(line.widgetElement,color_slot::Text,ColorForStyle(LineStyle::Normal));
            const auto dimensions=GraphicSize(element,viewport,viewportScale,y);
            const auto labelX=x+dimensions.width+4*viewportScale;
            char clipped[kLineBytes]{};CopyPixelClipped(element.label,viewport.x+viewport.width-labelX-8*viewportScale,viewportScale*kNormalScale,clipped,sizeof(clipped));
            if(y>=clip.y&&y+kRowSpacing*viewportScale<=clip.y+clip.height) {
                if(hooks.drawText)hooks.drawText(hooks.user,clipped,labelX,y,viewportScale*kNormalScale,color.data());
                else if(clipped[0])DrawNativeText(clipped,labelX,y,viewportScale*kNormalScale,color.data());
            }
            y+=dimensions.height+4*viewportScale;continue;
        }
        auto* control=ElementAt(line.focusElement);
        const float available=std::max(viewport.x+viewport.width-x-8*viewportScale,4*viewportScale);
        float itemWidth=available,rowHeight=kRowSpacing*viewportScale;
        bool hovered=false,active=false;
        if(control&&IsControl(control->kind)) {
            const float defaultWidth=control->kind==ElementKind::Button?TextExtent(line.text.data(),viewportScale*kNormalScale)+8*viewportScale:std::max(std::floor(viewport.width*0.65F),1.0F);
            itemWidth=ItemExtent(control->width*viewportScale,available,defaultWidth);
            if(control->kind==ElementKind::Button)rowHeight=ItemExtent(control->height*viewportScale,viewport.y+viewport.height-y,rowHeight);
            hovered=mouse&&Hit(clip.x,clip.y,clip.width,clip.height)&&Hit(x,y,itemWidth,rowHeight);active=hovered&&g_framePointer.pressed;
            const bool keyInput=control->kind==ElementKind::InputController||control->kind==ElementKind::InputKeyboard;
            const int base=control->kind==ElementKind::Button?color_slot::Button:color_slot::FrameBg;
            Paint(x,y,itemWidth,rowHeight,line.focusElement,
                control->kind==ElementKind::Checkbox&&control->checked&&!hovered?color_slot::CheckboxSelectedBg:base+(active?2:hovered?1:0),
                GraphicColor(line.focusElement,base,{0,0,0,0}));
            control->controlArea={x,y,itemWidth,rowHeight,viewportScale};
            GraphicBorder(clip,x,y,itemWidth,rowHeight,viewportScale,GraphicColor(line.focusElement,color_slot::Border,{0,0,0,0}));
            GraphicBorder(clip,x+viewportScale,y+viewportScale,itemWidth,rowHeight,viewportScale,GraphicColor(line.focusElement,color_slot::BorderShadow,{0,0,0,0}));
            if(keyInput)Paint(x,y,60*viewportScale,rowHeight,line.focusElement,color_slot::Button+(active?2:hovered?1:0));
            if((control->kind==ElementKind::Checkbox&&control->checked)||control->kind==ElementKind::RadioButtons) {
                if(control->kind!=ElementKind::RadioButtons||control->selectedIndex>=0)
                    Paint(x+5*viewportScale,y+4*viewportScale,7*viewportScale,7*viewportScale,line.focusElement,color_slot::CheckMark);
            }
            if(control->kind==ElementKind::SliderInteger||control->kind==ElementKind::SliderFloat) {
                const double value=control->kind==ElementKind::SliderInteger?control->intValue:
                    control->kind==ElementKind::InputColor?control->colorValue[control->colorChannel]:control->floatValue;
                const double minimum=control->kind==ElementKind::InputColor?0:control->minimum;
                const double maximum=control->kind==ElementKind::InputColor?1:control->maximum;
                const float fraction=maximum>minimum?static_cast<float>(std::clamp((value-minimum)/(maximum-minimum),0.0,1.0)):0;
                Paint(x+fraction*std::max(0.0F,itemWidth-8*viewportScale),y+2*viewportScale,8*viewportScale,rowHeight-4*viewportScale,line.focusElement,active?color_slot::SliderGrabActive:color_slot::SliderGrab);
            }
            if((control->kind==ElementKind::InputInteger||control->kind==ElementKind::InputFloat)&&control->step>0) {
                for(int button=0;button<2;++button) {
                    const float at=x+itemWidth-(2-button)*16*viewportScale;
                    const bool over=mouse&&Hit(at,y,16*viewportScale,rowHeight);
                    Paint(at,y,16*viewportScale,rowHeight,line.focusElement,color_slot::Button+(over?(g_pointerHeld?2:1):0));
                }
            }
            if(line.focusElement==g_selected&&g_visible)GraphicBorder(clip,x-viewportScale,y-viewportScale,itemWidth+2*viewportScale,rowHeight+2*viewportScale,
                viewportScale,GraphicColor(line.focusElement,color_slot::NavCursor,{0,0,0,0}));
            if(hovered&&g_pointerEdge) {
                g_selected=line.focusElement;FocusWindow(g_openWindow);
                if(control->kind==ElementKind::SliderInteger||control->kind==ElementKind::SliderFloat) {
                    const float value=control->minimum+(control->maximum-control->minimum)*std::clamp((g_framePointer.x-x)/itemWidth,0.0F,1.0F);
                    if(control->kind==ElementKind::SliderInteger)SetSliderValue(*control,static_cast<int>(std::lround(value)));else SetFloatValue(*control,value);
                } else if((control->kind==ElementKind::InputInteger||control->kind==ElementKind::InputFloat)&&g_framePointer.x>=x+itemWidth-32*viewportScale)
                    EditNumeric(*control,g_framePointer.x<x+itemWidth-16*viewportScale?-1:1);
                else ActivateSelected();
                if(!ValidElement(line.focusElement))continue;
            }
        }
        if(y+rowHeight<clip.y){y+=rowHeight;continue;}
        auto owner=line.colorElement>=0?line.colorElement:line.focusElement;
        const auto* element=ElementAt(owner);
        if(element&&(element->kind==ElementKind::Separator||element->kind==ElementKind::SeparatorText)) {
            const float at=element->kind==ElementKind::SeparatorText?x+TextExtent(line.text.data(),viewportScale*kNormalScale)+4*viewportScale:x;
            Paint(at,y+rowHeight/2,std::max(0.0F,viewport.x+viewport.width-at-8*viewportScale),viewportScale,owner,color_slot::Separator);
        }
        if(element&&element->kind==ElementKind::Menu&&((flags&MenuBar)||!window)) {
            Paint(x,y,itemWidth,rowHeight,owner,color_slot::MenuBarBg);
            auto& menu=g_elements[static_cast<std::size_t>(owner)];menu.controlArea={x,y,itemWidth,rowHeight,viewportScale};
            const bool over=mouse&&Hit(clip.x,clip.y,clip.width,clip.height)&&Hit(x,y,itemWidth,rowHeight);
            if(over||menu.popupOpen)Paint(x,y,TextExtent(menu.label.c_str(),viewportScale*kNormalScale)+8*viewportScale,rowHeight,owner,
                menu.popupOpen?color_slot::HeaderActive:color_slot::HeaderHovered);
            if(over&&g_pointerEdge){menu.popupOpen=!menu.popupOpen;if(window)FocusWindow(g_openWindow);}
        }
        if(element&&element->kind==ElementKind::MenuItem) {
            const bool over=mouse&&Hit(x,y,itemWidth,rowHeight);
            if(over||owner==g_selected)Paint(x,y,itemWidth,rowHeight,owner,
                over?(g_pointerHeld?color_slot::HeaderActive:color_slot::HeaderHovered):color_slot::Header);
        }
        if(control&&control->kind==ElementKind::TabBar) {
            float at=x+TextExtent("Tabs: ",viewportScale*kNormalScale);
            const auto count=TabCount(line.focusElement);
            for(int tabIndex=0;tabIndex<count;++tabIndex) {
                const auto tab=TabAt(line.focusElement,tabIndex);const auto& tabElement=g_elements[static_cast<std::size_t>(tab)];
                const bool selected=tabIndex==g_activeTabIndex,focused=g_focusedRenderWindow==g_openWindow;
                const float width=TextExtent(tabElement.label.c_str(),viewportScale*kNormalScale)+(selected?4:2)*7*viewportScale*kNormalScale;
                const bool over=mouse&&Hit(at,y,width,rowHeight);
                Paint(at,y,width,rowHeight,tab,over?color_slot::TabHovered:
                    focused?(selected?color_slot::TabSelected:color_slot::Tab):(selected?color_slot::TabDimmedSelected:color_slot::TabDimmed));
                if(selected)Paint(at,y,width,viewportScale,tab,focused?color_slot::TabSelectedOverline:color_slot::TabDimmedSelectedOverline);
                if(over&&g_pointerEdge) {g_activeTabIndex=tabIndex;g_selected=FirstControlIn(ContentParent(g_openWindow));FocusWindow(g_openWindow);}
                at+=width;
            }
        }
        if(element&&IsTextInput(element->kind)&&element->editingText&&line.editorRow>=0) {
            const auto selection=element->editor.Selection();const auto& view=element->editor.View();
            const auto caretLine=element->editor.VisibleLine(static_cast<std::size_t>(line.editorRow));
            const auto begin=std::max(selection.begin,caretLine.begin+view.firstColumn),end=std::min(selection.end,caretLine.end);
            if(end>begin)Paint(x+static_cast<float>(begin-caretLine.begin-view.firstColumn)*7*viewportScale*kNormalScale,y,
                static_cast<float>(end-begin)*7*viewportScale*kNormalScale,rowHeight,owner,color_slot::TextSelectedBg);
            const auto caret=element->editor.Caret();
            if(caret>=caretLine.begin+view.firstColumn&&caret<=caretLine.end)
                Paint(x+static_cast<float>(caret-caretLine.begin-view.firstColumn)*7*viewportScale*kNormalScale,y,
                    viewportScale,rowHeight,owner,color_slot::InputTextCursor);
        }
        const float scale=ScaleForStyle(line.style)*viewportScale;
        const bool hint=line.editorRow>=0&&element&&IsTextInput(element->kind)&&element->editor.Text().empty()&&!element->hint.empty();
        auto color=GraphicColor(owner,line.style==LineStyle::Help||hint?color_slot::TextDisabled:color_slot::Text,ColorForStyle(line.style));
        char clipped[kLineBytes]{};const char* text=line.text.data();
        if(control&&control->width!=0) {CopyClipped(text,static_cast<std::size_t>(std::clamp(itemWidth/(7.0F*scale),1.0F,static_cast<float>(kLineBytes))),clipped,sizeof(clipped));text=clipped;}
        else {CopyPixelClipped(text,available,scale,clipped,sizeof(clipped));text=clipped;}
        float textX=x;
        if(textX<clip.x) {
            const auto skip=static_cast<std::size_t>(std::ceil((clip.x-textX)/(7.0F*scale)));
            const char* start=text;std::size_t removed{};
            while(*start&&removed<skip){start+=std::min(Utf8CodepointBytes(static_cast<unsigned char>(*start)),std::strlen(start));++removed;}
            text=start;textX+=static_cast<float>(removed)*7*scale;
        }
        if(y>=clip.y&&y+rowHeight<=clip.y+clip.height) {
            if(hooks.drawText){hooks.drawText(hooks.user,text,textX,y,scale,color.data());if(*text)++drawn;}
            else if(DrawNativeText(text,textX,y,scale,color.data()))++drawn;
        }
        if(title&&(flags&UnsavedDocument)) {
            const auto marker=GraphicColor(g_openWindow,color_slot::UnsavedMarker,color);
            const auto markerX=x+TextExtent(text,scale)-TextExtent("*",scale);
            if(hooks.drawText)hooks.drawText(hooks.user,"*",markerX,y,scale,marker.data());
            else DrawNativeText("*",markerX,y,scale,marker.data());
        }
        if(hovered)DrawTooltip(line.focusElement,original,hooks,viewportScale);
        if(control&&IsControl(control->kind)&&x<clip.x+clip.width&&x+itemWidth>clip.x&&
           y<clip.y+clip.height&&y+rowHeight>clip.y)
            InvokeCallback(*control,CallbackKind::Visible);
        y+=rowHeight;
    }
    for(std::size_t i=0;i<g_elementCount;++i) {
        auto& popup=g_elements[i];const bool menu=popup.kind==ElementKind::Menu;
        if(!popup.active||(!menu&&popup.kind!=ElementKind::Combobox)||!popup.popupOpen||
           (window?popup.parent!=ContentParent(g_openWindow):popup.parent>=0))continue;
        std::array<int,kMaxElements> menuItems{};std::size_t count=popup.optionCount;
        if(menu) {
            count=0;
            for(std::size_t childIndex=0;childIndex<g_elementCount;++childIndex)
                if(g_elements[childIndex].active&&g_elements[childIndex].kind==ElementKind::MenuItem&&g_elements[childIndex].parent==static_cast<int>(i))menuItems[count++]=static_cast<int>(childIndex);
        }
        const auto area=popup.controlArea;const auto rows=std::min(count,static_cast<std::size_t>(12));
        Paint(area.x,area.y+area.height,area.width,rows*area.height,static_cast<int>(i),color_slot::PopupBg);
        GraphicBorder(clip,area.x,area.y+area.height,area.width,rows*area.height,viewportScale,
            GraphicColor(static_cast<int>(i),color_slot::Border,{0,0,0,0}));
        for(std::size_t choice=0;choice<rows;++choice) {
            const float top=area.y+(choice+1)*area.height;
            const auto owner=menu?menuItems[choice]:static_cast<int>(i);
            const bool over=popupMouse&&Hit(clip.x,clip.y,clip.width,clip.height)&&Hit(area.x,top,area.width,area.height);
            if(over||(!menu&&static_cast<int>(choice)==popup.selectedIndex))Paint(area.x,top,area.width,area.height,owner,
                over?(g_pointerHeld?color_slot::HeaderActive:color_slot::HeaderHovered):color_slot::Header);
            const auto textColor=GraphicColor(owner,color_slot::Text,ColorForStyle(LineStyle::Normal));
            const char* text=menu?g_elements[static_cast<std::size_t>(owner)].label.c_str():popup.options[choice].c_str();
            if(hooks.drawText)hooks.drawText(hooks.user,text,area.x,top,viewportScale*kNormalScale,textColor.data());
            else DrawNativeText(text,area.x,top,viewportScale*kNormalScale,textColor.data());
            if(over&&g_pointerEdge) {
                if(menu){auto& entry=g_elements[static_cast<std::size_t>(owner)];++entry.clickCount;InvokeCallback(entry,CallbackKind::Clicked);if(ValidElement(owner))OpenLinkedWindow(owner);}
                else SetComboboxValue(popup,static_cast<int>(choice));
                if(ValidElement(static_cast<int>(i)))g_elements[i].popupOpen=false;
                break;
            }
        }
    }
    clip=outerClip;
    if(window&&g_windowing&&g_focusedRenderWindow==g_openWindow)
        GraphicBorder(clip,viewport.x,viewport.y,viewport.width,viewport.height,3*viewportScale,
            GraphicColor(g_openWindow,color_slot::NavWindowingHighlight,{0,0,0,0}));
    if(window&&!window->collapsed) {
        const bool vertical=!(flags&NoScrollbar)&&((flags&AlwaysVerticalScrollbar)||window->contentHeight>viewport.height);
        const bool horizontal=!(flags&NoScrollbar)&&((flags&AlwaysHorizontalScrollbar)||((flags&HorizontalScrollbar)&&window->contentWidth>viewport.width));
        for(int axis=0;axis<2;++axis)if(axis?horizontal:vertical) {
            const float length=axis?viewport.width:viewport.height;
            const float content=axis?window->contentWidth:window->contentHeight;
            const float scroll=axis?window->scrollX:window->scrollY;
            const float grip=std::clamp(length*length/std::max(content,length),12*viewportScale,length);
            const float offset=content>length?scroll/(content-length)*(length-grip):0;
            const float left=axis?viewport.x:viewport.x+viewport.width-8*viewportScale;
            const float top=axis?viewport.y+viewport.height-8*viewportScale:viewport.y;
            Paint(left,top,axis?length:8*viewportScale,axis?8*viewportScale:length,g_openWindow,14);
            const bool hovered=mouse&&Hit(left,top,axis?length:8*viewportScale,axis?8*viewportScale:length);
            Paint(left+(axis?offset:0),top+(axis?0:offset),axis?grip:8*viewportScale,axis?8*viewportScale:grip,g_openWindow,15+(hovered?(g_pointerHeld?2:1):0));
            if(hovered&&g_pointerHeld) {
                auto& position=axis?window->scrollX:window->scrollY;
                position=std::clamp(((axis?g_framePointer.x-left:g_framePointer.y-top)-grip/2)/std::max(length-grip,1.0F),0.0F,1.0F)*std::max(0.0F,content-length);
            }
        }
        const bool resizable=child?(window->childFlags&(4U|8U))&&!(flags&NoResize):!(flags&(NoResize|AlwaysAutoResize));
        if(resizable) {
            const bool right=mouse&&Hit(viewport.x+viewport.width-10*viewportScale,viewport.y,10*viewportScale,viewport.height);
            const bool bottom=mouse&&Hit(viewport.x,viewport.y+viewport.height-10*viewportScale,viewport.width,10*viewportScale);
            const bool dragging=g_pointerHeld&&g_pointerDrag==g_openWindow&&g_dragMode==2;
            const auto border=GraphicColor(g_openWindow,dragging?color_slot::SeparatorActive:color_slot::SeparatorHovered,{0,0,0,0});
            if(border[3]>0&&(right||(dragging&&(g_dragAxes&1))))GraphicRect(clip,viewport.x+viewport.width-viewportScale,viewport.y,viewportScale,viewport.height,border);
            if(border[3]>0&&(bottom||(dragging&&(g_dragAxes&2))))GraphicRect(clip,viewport.x,viewport.y+viewport.height-viewportScale,viewport.width,viewportScale,border);
            const bool hovered=mouse&&Hit(viewport.x+viewport.width-10*viewportScale,viewport.y+viewport.height-10*viewportScale,10*viewportScale,10*viewportScale);
            const auto color=GraphicColor(g_openWindow,color_slot::ResizeGrip+(hovered?(g_pointerHeld?2:1):0),{0,0,0,0});
            if(color[3]>0)GraphicQuad(clip,{viewport.x+viewport.width-3*viewportScale,viewport.y+viewport.height-10*viewportScale,
                viewport.x+viewport.width,viewport.y+viewport.height-10*viewportScale,
                viewport.x+viewport.width-10*viewportScale,viewport.y+viewport.height,
                viewport.x+viewport.width,viewport.y+viewport.height},color);
        }
    }
    g_metrics.lastTextCommands=drawn;return drawn!=0;
}

void InstallEnumTable(lua_State* state, const char* name,
                      std::initializer_list<std::pair<const char*, int>> values) {
    lua_newtable(state);
    for (const auto& [entryName, value] : values) {
        lua_pushinteger(state, value);
        lua_setfield(state, -2, entryName);
    }
    lua_setglobal(state, name);
}

#include "interfaces/lua/repentogon_imgui_docking_view.hpp"

int LuaCreateMenu(lua_State* state) {
    const std::string_view id = CheckText(state, 1, "ImGui.CreateMenu");
    if (id.empty()) {
        return luaL_error(state, "ImGui.CreateMenu requires a non-empty id");
    }
    if (FindElementById(id) >= 0) {
        return luaL_error(state, "ImGui.CreateMenu: element '%s' already exists",
                          std::string(id).c_str());
    }
    const std::string_view label = lua_isnoneornil(state, 2) ? id
                                                             : CheckText(state, 2,
                                                                         "ImGui.CreateMenu");
    if (AddElementRecord(ElementKind::Menu, std::string(id), std::string(label), -1) < 0) {
        return luaL_error(state, "ImGui element capacity is exhausted");
    }
    return 0;
}

void CheckWindowDepth(lua_State* state,int parent) {
    std::size_t depth=1;
    for(std::size_t i=0;i<kMaxElements&&ValidElement(parent);++i) {
        const auto& element=g_elements[static_cast<std::size_t>(parent)];
        if(element.kind==ElementKind::Window&&++depth>kMaxWindowDepth)
            luaL_error(state,"ImGui window nesting capacity is exhausted");
        parent=element.parent;
    }
}
int LuaCreateWindow(lua_State* state) {
    static_cast<void>(g_windowSettings.Load(SessionSaveFilePort()));
    const std::string_view id = CheckText(state, 1, "ImGui.CreateWindow");
    if (id.empty()) {
        return luaL_error(state, "ImGui.CreateWindow requires a non-empty id");
    }
    if (FindElementById(id) >= 0) {
        return luaL_error(state, "ImGui.CreateWindow: element '%s' already exists",
                          std::string(id).c_str());
    }
    const std::string_view title = lua_isnoneornil(state, 2)
                                       ? id
                                       : CheckText(state, 2, "ImGui.CreateWindow");
    const int parent = lua_isnoneornil(state, 3)
                           ? -1
                           : RequireParent(state, 3, "ImGui.CreateWindow");
    CheckWindowDepth(state,parent);
    const int window = AddElementRecord(ElementKind::Window, std::string(id),
                                        std::string(title), parent);
    if (window < 0) {
        return luaL_error(state, "ImGui element capacity is exhausted");
    }
    return 0;
}

int LuaLinkWindowToElement(lua_State* state) {
    const int window = RequireElementId(state, 1, "ImGui.LinkWindowToElement");
    const int trigger = RequireElementId(state, 2, "ImGui.LinkWindowToElement");
    Element& windowElement = g_elements[static_cast<std::size_t>(window)];
    if (windowElement.kind != ElementKind::Window) {
        return luaL_error(state, "ImGui.LinkWindowToElement: first argument is not a Window");
    }
    Element& triggerElement = g_elements[static_cast<std::size_t>(trigger)];
    if (triggerElement.kind != ElementKind::MenuItem &&
        triggerElement.kind != ElementKind::Button) {
        return luaL_error(state,
                          "ImGui.LinkWindowToElement: trigger must be a MenuItem or Button");
    }
    triggerElement.linkedWindow = window;
    windowElement.parent = triggerElement.kind == ElementKind::MenuItem ? -1
                                                                        : windowElement.parent;
    return 0;
}

int LuaAddElement(lua_State* state) {
    const int parent = RequireParent(state, 1, "ImGui.AddElement");
    const std::string_view id = CheckText(state, 2, "ImGui.AddElement");
    const int type = static_cast<int>(luaL_checkinteger(state, 3));
    const ElementKind kind = MapElementType(state, type);
    if(kind==ElementKind::Window)CheckWindowDepth(state,parent);
    const std::string_view label =
        lua_isnoneornil(state, 4) ? std::string_view{}
                                  : CheckText(state, 4, "ImGui.AddElement");
    if (!id.empty() && FindElementById(id) >= 0) {
        return luaL_error(state, "ImGui.AddElement: element '%s' already exists",
                          std::string(id).c_str());
    }
    if (AddElementRecord(kind, std::string(id), std::string(label), parent) < 0) {
        return luaL_error(state, "ImGui element capacity is exhausted");
    }
    return 0;
}

int LuaAddTabBar(lua_State* state) {
    const int parent = RequireParent(state, 1, "ImGui.AddTabBar");
    const std::string_view id = CheckText(state, 2, "ImGui.AddTabBar");
    if (id.empty() || FindElementById(id) >= 0) {
        return luaL_error(state, "ImGui.AddTabBar requires a new, non-empty id");
    }
    if (AddElementRecord(ElementKind::TabBar, std::string(id), {}, parent) < 0) {
        return luaL_error(state, "ImGui element capacity is exhausted");
    }
    return 0;
}

int LuaAddTab(lua_State* state) {
    const int parent = RequireParent(state, 1, "ImGui.AddTab");
    if (g_elements[static_cast<std::size_t>(parent)].kind != ElementKind::TabBar) {
        return luaL_error(state, "ImGui.AddTab parent must be a TabBar");
    }
    const std::string_view id = CheckText(state, 2, "ImGui.AddTab");
    const std::string_view label = CheckText(state, 3, "ImGui.AddTab");
    if (id.empty() || FindElementById(id) >= 0) {
        return luaL_error(state, "ImGui.AddTab requires a new, non-empty id");
    }
    if (AddElementRecord(ElementKind::Tab, std::string(id), std::string(label), parent) < 0) {
        return luaL_error(state, "ImGui element capacity is exhausted");
    }
    return 0;
}

int LuaAddCallback(lua_State* state) {
    const int elementIndex = RequireElementId(state, 1, "ImGui.AddCallback");
    const int type = static_cast<int>(luaL_checkinteger(state, 2));
    RequireSupportedCallbackType(state, type);
    const int reference = CheckCallback(state, 3, "ImGui.AddCallback");
    SetElementCallback(g_elements[static_cast<std::size_t>(elementIndex)],
                       static_cast<CallbackKind>(type), reference);
    return 0;
}

const float* ReadPlotValues(lua_State* state,int argument,std::size_t& count) {
    luaL_checktype(state,argument,LUA_TTABLE);count=lua_rawlen(state,argument);
    if(count>SIZE_MAX/sizeof(float))luaL_error(state,"ImGui plot is too large");
    auto* values=static_cast<float*>(lua_newuserdata(state,count*sizeof(float)));
    for(std::size_t i=0;i<count;++i) {
        lua_pushinteger(state,static_cast<lua_Integer>(i+1));lua_gettable(state,argument);
        values[i]=static_cast<float>(luaL_checknumber(state,-1));lua_pop(state,1);
    }
    return values;
}
void SetPlotValues(Element& element,const float* values,std::size_t count) {
    element.plotValues.assign(values,values+count);
    element.plotMinimum=FLT_MAX;element.plotMaximum=-FLT_MAX;
    for(float value:element.plotValues)if(std::isfinite(value)) {
        element.plotMinimum=std::min(element.plotMinimum,value);
        element.plotMaximum=std::max(element.plotMaximum,value);
    }
}

void ChangeWindowIdentity(Element& element,std::string_view label);
int LuaUpdateData(lua_State* state) {
    const int elementIndex = RequireElementId(state, 1, "ImGui.UpdateData");
    const int dataType = static_cast<int>(luaL_checkinteger(state, 2));
    Element& element = g_elements[static_cast<std::size_t>(elementIndex)];
    switch (dataType) {
        case 0:
            ChangeWindowIdentity(element,CheckText(state,3,"ImGui.UpdateData"));
            element.label = std::string(CheckText(state, 3, "ImGui.UpdateData"));
            return 0;
        case 1:
            switch (element.kind) {
                case ElementKind::InputText:
                case ElementKind::InputTextMultiline: {
                    std::size_t length{};const auto* text=luaL_checklstring(state,3,&length);
                    static_cast<void>(element.editor.SetText({text,length}));return 0;
                }
                case ElementKind::Checkbox:
                    element.checked = lua_toboolean(state, 3) != 0;
                    return 0;
                case ElementKind::RadioButtons:
                case ElementKind::Combobox:
                    element.selectedIndex = static_cast<int>(luaL_checkinteger(state, 3));
                    return 0;
                case ElementKind::InputController:
                case ElementKind::InputKeyboard:
                case ElementKind::DragInteger:
                case ElementKind::InputInteger:
                case ElementKind::SliderInteger:
                    element.dragRemainder=0;
                    element.intValue = static_cast<int>(luaL_checkinteger(state, 3));
                    return 0;
                case ElementKind::DragFloat:
                case ElementKind::SliderFloat:
                case ElementKind::InputFloat:
                case ElementKind::ProgressBar:
                    element.floatValue = static_cast<float>(luaL_checknumber(state, 3));
                    return 0;
                default:
                    return luaL_error(state,
                                      "ImGui.UpdateData(Value) is unsupported for this element");
            }
        case 2: {
            if (!lua_istable(state, 3)) {
                return luaL_error(state, "ImGui.UpdateData(ListValues) expects a table");
            }
            const auto length = lua_rawlen(state, 3);
            if(element.kind==ElementKind::PlotLines||element.kind==ElementKind::PlotHistogram) {
                std::size_t count{};const auto* values=ReadPlotValues(state,3,count);
                SetPlotValues(element,values,count);lua_pop(state,1);return 0;
            }
            element.optionCount = length;
            element.options.resize(length);
            for (std::size_t index = 0; index < element.optionCount; ++index) {
                lua_rawgeti(state, 3, static_cast<lua_Integer>(index + 1));
                const char* value = luaL_checkstring(state, -1);
                element.options[index] = value != nullptr ? value : "";
                lua_pop(state, 1);
            }
            return 0;
        }
        case 3:
            element.minimum = static_cast<float>(luaL_checknumber(state, 3));
            return 0;
        case 4:
            element.maximum = static_cast<float>(luaL_checknumber(state, 3));
            return 0;
        case 5:
            element.hint = std::string(CheckText(state, 3, "ImGui.UpdateData"));
            return 0;
        case 6:
            if(element.kind!=ElementKind::InputColor)return luaL_error(state,"ImGuiData.ColorValues requires a color input");
            luaL_checktype(state,3,LUA_TTABLE);
            for(unsigned i=0;i<(element.colorAlpha?4U:3U);++i) {
                lua_rawgeti(state,3,i+1);element.colorValue[i]=static_cast<float>(luaL_checknumber(state,-1));lua_pop(state,1);
            }
            return 0;
        default:
            return luaL_error(state, "ImGuiData %d is outside the retained MGO subset",
                              dataType);
    }
}

int LuaSetAuxiliaryText(lua_State* state, bool help) {
    const char* owner = help ? "ImGui.SetHelpmarker" : "ImGui.SetTooltip";
    const int elementIndex = RequireElementId(state, 1, owner);
    const std::string_view text = CheckText(state, 2, owner);
    Element& element = g_elements[static_cast<std::size_t>(elementIndex)];
    (help ? element.help : element.tooltip) = text;
    return 0;
}

int LuaSetHelpmarker(lua_State* state) {
    return LuaSetAuxiliaryText(state, true);
}

int LuaSetTooltip(lua_State* state) {
    return LuaSetAuxiliaryText(state, false);
}

int LuaPushNotification(lua_State* state) {
    const std::string_view text = CheckText(state, 1, "ImGui.PushNotification");
    const int severity = static_cast<int>(luaL_optinteger(state, 2, 0));
    if (severity < 0 || severity > 3) {
        return luaL_error(state, "ImGui.PushNotification severity must be 0..3");
    }
    const int lifetime = static_cast<int>(luaL_optinteger(state, 3, 5000));
    if (lifetime < 0) {
        return luaL_error(state, "ImGui.PushNotification lifetime must be non-negative");
    }
    std::size_t slot = 0;
    if (g_notificationCount < kMaxNotifications) {
        slot = (g_notificationStart + g_notificationCount) % kMaxNotifications;
        ++g_notificationCount;
    } else {
        slot = g_notificationStart;
        g_notificationStart = (g_notificationStart + 1) % kMaxNotifications;
    }
    Notification& notification = g_notifications[slot];
    std::snprintf(notification.text.data(), notification.text.size(), "%.*s",
                  static_cast<int>(text.size()), text.data());
    notification.remainingMilliseconds = static_cast<std::uint32_t>(lifetime);
    notification.severity = static_cast<std::uint8_t>(severity);
    return 0;
}

int LuaAddButton(lua_State* state) {
    const int parent = RequireParent(state, 1, "ImGui.AddButton");
    const std::string_view id = CheckText(state, 2, "ImGui.AddButton");
    if (id.empty() || FindElementById(id) >= 0) {
        return luaL_error(state, "ImGui.AddButton requires a new, non-empty id");
    }
    const std::string_view label = lua_isnoneornil(state, 3)
                                       ? std::string_view{}
                                       : CheckText(state, 3, "ImGui.AddButton");
    const int callback = CheckCallback(state, 4, "ImGui.AddButton");
    const bool small = lua_toboolean(state, 5) != 0;
    (void)small;
    const int element = AddElementRecord(ElementKind::Button, std::string(id),
                                         std::string(label), parent);
    if (element < 0) {
        return luaL_error(state, "ImGui element capacity is exhausted");
    }
    if (IsCallbackReference(callback)) {
        SetElementCallback(g_elements[static_cast<std::size_t>(element)],
                           CallbackKind::Clicked, callback);
    }
    return 0;
}

int LuaAddCheckbox(lua_State* state) {
    const int parent = RequireParent(state, 1, "ImGui.AddCheckbox");
    const std::string_view id = CheckText(state, 2, "ImGui.AddCheckbox");
    if (id.empty() || FindElementById(id) >= 0) {
        return luaL_error(state, "ImGui.AddCheckbox requires a new, non-empty id");
    }
    const std::string_view label = lua_isnoneornil(state, 3)
                                       ? std::string_view{}
                                       : CheckText(state, 3, "ImGui.AddCheckbox");
    const int callback = CheckCallback(state, 4, "ImGui.AddCheckbox");
    const bool value = lua_toboolean(state, 5) != 0;
    const int element =
        AddElementRecord(ElementKind::Checkbox, std::string(id), std::string(label), parent);
    if (element < 0) {
        return luaL_error(state, "ImGui element capacity is exhausted");
    }
    g_elements[static_cast<std::size_t>(element)].checked = value;
    if (IsCallbackReference(callback)) {
        SetElementCallback(g_elements[static_cast<std::size_t>(element)],
                           CallbackKind::Edited, callback);
    }
    return 0;
}

int LuaAddCombobox(lua_State* state) {
    const int parent = RequireParent(state, 1, "ImGui.AddCombobox");
    const std::string_view id = CheckText(state, 2, "ImGui.AddCombobox");
    if (id.empty() || FindElementById(id) >= 0) {
        return luaL_error(state, "ImGui.AddCombobox requires a new, non-empty id");
    }
    const std::string_view label = lua_isnoneornil(state, 3)
                                       ? std::string_view{}
                                       : CheckText(state, 3, "ImGui.AddCombobox");
    const int callback = CheckCallback(state, 4, "ImGui.AddCombobox");
    if (!lua_istable(state, 5)) {
        return luaL_error(state, "ImGui.AddCombobox options must be a table");
    }
    const int selected = static_cast<int>(luaL_optinteger(state, 6, 0));
    const int element =
        AddElementRecord(ElementKind::Combobox, std::string(id), std::string(label), parent);
    if (element < 0) {
        return luaL_error(state, "ImGui element capacity is exhausted");
    }
    Element& record = g_elements[static_cast<std::size_t>(element)];
    const auto length = lua_rawlen(state, 5);
    record.optionCount = length;
    record.options.resize(length);
    for (std::size_t index = 0; index < record.optionCount; ++index) {
        lua_rawgeti(state, 5, static_cast<lua_Integer>(index + 1));
        const char* value = luaL_checkstring(state, -1);
        record.options[index] = value != nullptr ? value : "";
        lua_pop(state, 1);
    }
    record.selectedIndex =
        record.optionCount > 0
            ? std::clamp(selected, 0, static_cast<int>(record.optionCount) - 1)
            : 0;
    if (IsCallbackReference(callback)) {
        SetElementCallback(record, CallbackKind::Edited, callback);
    }
    return 0;
}

int LuaAddSliderInteger(lua_State* state) {
    const int parent = RequireParent(state, 1, "ImGui.AddSliderInteger");
    const std::string_view id = CheckText(state, 2, "ImGui.AddSliderInteger");
    if (id.empty() || FindElementById(id) >= 0) {
        return luaL_error(state, "ImGui.AddSliderInteger requires a new, non-empty id");
    }
    const std::string_view label = lua_isnoneornil(state, 3)
                                       ? std::string_view{}
                                       : CheckText(state, 3,
                                                   "ImGui.AddSliderInteger");
    const int callback = CheckCallback(state, 4, "ImGui.AddSliderInteger");
    const int value = static_cast<int>(luaL_optinteger(state, 5, 0));
    const int minimum = static_cast<int>(luaL_optinteger(state, 6, 0));
    const int maximum = static_cast<int>(luaL_optinteger(state, 7, 100));
    const int element = AddElementRecord(ElementKind::SliderInteger, std::string(id),
                                         std::string(label), parent);
    if (element < 0) {
        return luaL_error(state, "ImGui element capacity is exhausted");
    }
    Element& record = g_elements[static_cast<std::size_t>(element)];
    record.minimum = static_cast<float>(minimum);
    record.maximum = static_cast<float>(maximum);
    record.intValue = std::clamp(value, std::min(minimum, maximum), std::max(minimum, maximum));
    if (IsCallbackReference(callback)) {
        SetElementCallback(record, CallbackKind::Edited, callback);
    }
    return 0;
}

int LuaAddInputFloat(lua_State* state) {
    const int parent = RequireParent(state, 1, "ImGui.AddInputFloat");
    const std::string_view id = CheckText(state, 2, "ImGui.AddInputFloat");
    if (id.empty() || FindElementById(id) >= 0) {
        return luaL_error(state, "ImGui.AddInputFloat requires a new, non-empty id");
    }
    const std::string_view label = lua_isnoneornil(state, 3)
                                       ? std::string_view{}
                                       : CheckText(state, 3, "ImGui.AddInputFloat");
    const int callback = CheckCallback(state, 4, "ImGui.AddInputFloat");
    const float value = static_cast<float>(luaL_optnumber(state, 5, 0));
    const float step = static_cast<float>(luaL_optnumber(state, 6, 1));
    const float fast = static_cast<float>(luaL_optnumber(state, 7, 100));
    const int element = AddElementRecord(ElementKind::InputFloat, std::string(id),
                                         std::string(label), parent);
    if (element < 0) {
        return luaL_error(state, "ImGui element capacity is exhausted");
    }
    Element& record = g_elements[static_cast<std::size_t>(element)];
    record.floatValue = value;
    record.step = step;
    record.stepFast = fast;
    if (IsCallbackReference(callback)) {
        SetElementCallback(record, CallbackKind::Edited, callback);
    }
    return 0;
}


int LuaAddInputTextKind(lua_State* state,bool multiline) {
    const char* owner=multiline?"ImGui.AddInputTextMultiline":"ImGui.AddInputText";
    const int parent=RequireParent(state,1,owner);const auto id=CheckText(state,2,owner);
    if(id.empty()||FindElementById(id)>=0)return luaL_error(state,"%s requires a new non-empty id",owner);
    const auto* label=luaL_optstring(state,3,"");
    if(!lua_isnoneornil(state,4))luaL_checktype(state,4,LUA_TFUNCTION);
    std::size_t bytes{};const auto* initial=luaL_optlstring(state,5,"",&bytes);
    const auto* hint=multiline?"":luaL_optstring(state,6,"");
    const auto rows=multiline?luaL_optnumber(state,6,6):1;
    if(!std::isfinite(rows)||rows<1||rows>1000000)return luaL_error(state,"invalid text line count");
    const int index=AddElementRecord(multiline?ElementKind::InputTextMultiline:ElementKind::InputText,std::string(id),label,parent);
    if(index<0)return luaL_error(state,"ImGui element capacity is exhausted");
    auto& e=g_elements[static_cast<std::size_t>(index)];
    if(!e.editor.Reset({initial,bytes},multiline)){e=Element{};--g_elementCount;return luaL_error(state,"text is not valid UTF-8 for this input");}
    e.hint=hint;e.textRows=std::min(static_cast<std::size_t>(rows),kFrameLines);e.editor.SetViewport(e.textRows,48);
    if(lua_isfunction(state,4)){lua_pushvalue(state,4);SetElementCallback(e,CallbackKind::Edited,luaL_ref(state,LUA_REGISTRYINDEX));}
    return 0;
}
int LuaAddInputText(lua_State* state){return LuaAddInputTextKind(state,false);}
int LuaAddInputTextMultiline(lua_State* state){return LuaAddInputTextKind(state,true);}

int LuaAddInputColor(lua_State* state) {
    const auto parent=RequireParent(state,1,"ImGui.AddInputColor");
    const auto id=CheckText(state,2,"ImGui.AddInputColor");
    if(id.empty()||FindElementById(id)>=0)return luaL_error(state,"ImGui.AddInputColor requires a new non-empty id");
    const auto label=luaL_optstring(state,3,"");
    const bool alpha=!lua_isnoneornil(state,8);
    std::array<float,4> color{};
    for(unsigned i=0;i<4;++i)color[i]=static_cast<float>(luaL_optnumber(state,i+5,i==3?1:0));
    const auto callback=CheckCallback(state,4,"ImGui.AddInputColor");
    const auto index=AddElementRecord(ElementKind::InputColor,std::string(id),label,parent);
    if(index<0){if(IsCallbackReference(callback))luaL_unref(state,LUA_REGISTRYINDEX,callback);return luaL_error(state,"ImGui element capacity is exhausted");}
    auto& element=g_elements[static_cast<std::size_t>(index)];element.colorValue=color;element.colorAlpha=alpha;
    if(IsCallbackReference(callback))SetElementCallback(element,CallbackKind::Edited,callback);
    return 0;
}

int LuaAddNumeric(lua_State* state,ElementKind kind,const char* owner) {
    const auto parent=RequireParent(state,1,owner);
    const auto id=CheckText(state,2,owner);
    if(id.empty()||FindElementById(id)>=0)return luaL_error(state,"%s requires a new non-empty id",owner);
    const auto label=luaL_optstring(state,3,"");
    const bool integer=kind==ElementKind::InputInteger||kind==ElementKind::DragInteger;
    const auto integerValue=integer?static_cast<int>(luaL_optinteger(state,5,0)):0;
    const auto value=integer?0.0F:static_cast<float>(luaL_optnumber(state,5,0));
    float step=1,fast=100,minimum=-FLT_MAX,maximum=FLT_MAX;
    std::string format;bool unsignedFormat{};
    if(kind==ElementKind::InputInteger) {
        step=static_cast<float>(luaL_optinteger(state,6,1));fast=static_cast<float>(luaL_optinteger(state,7,100));
    } else if(kind==ElementKind::SliderFloat) {
        minimum=static_cast<float>(luaL_optnumber(state,6,FLT_MIN));maximum=static_cast<float>(luaL_optnumber(state,7,FLT_MAX));
        format=NumberFormat(state,8,false,&unsignedFormat);
    } else {
        step=static_cast<float>(luaL_optnumber(state,6,1));
        if(integer) {
            minimum=static_cast<float>(luaL_optinteger(state,7,0));
            // MSVC converts the PC default FLT_MAX to INT_MIN, disabling the DragInt bounds.
            maximum=static_cast<float>(luaL_optinteger(state,8,INT_MIN));
        } else {
            minimum=static_cast<float>(luaL_optnumber(state,7,FLT_MIN));maximum=static_cast<float>(luaL_optnumber(state,8,FLT_MAX));
        }
        format=NumberFormat(state,9,integer,&unsignedFormat);
    }
    const auto callback=CheckCallback(state,4,owner);
    const auto index=AddElementRecord(kind,std::string(id),label,parent);
    if(index<0){if(IsCallbackReference(callback))luaL_unref(state,LUA_REGISTRYINDEX,callback);return luaL_error(state,"ImGui element capacity is exhausted");}
    auto& element=g_elements[static_cast<std::size_t>(index)];
    element.intValue=integerValue;element.floatValue=value;element.step=step;element.stepFast=fast;
    element.minimum=minimum;element.maximum=maximum;element.numberFormat=std::move(format);element.numberUnsigned=unsignedFormat;
    if(IsCallbackReference(callback))SetElementCallback(element,CallbackKind::Edited,callback);
    return 0;
}
int LuaAddInputInteger(lua_State* state){return LuaAddNumeric(state,ElementKind::InputInteger,"ImGui.AddInputInteger");}
int LuaAddDragInteger(lua_State* state){return LuaAddNumeric(state,ElementKind::DragInteger,"ImGui.AddDragInteger");}
int LuaAddDragFloat(lua_State* state){return LuaAddNumeric(state,ElementKind::DragFloat,"ImGui.AddDragFloat");}
int LuaAddSliderFloat(lua_State* state){return LuaAddNumeric(state,ElementKind::SliderFloat,"ImGui.AddSliderFloat");}
int LuaAddRadioButtons(lua_State* state) {
    const auto parent=RequireParent(state,1,"ImGui.AddRadioButtons");
    const auto id=CheckText(state,2,"ImGui.AddRadioButtons");
    if(id.empty()||FindElementById(id)>=0)return luaL_error(state,"ImGui.AddRadioButtons requires a new non-empty id");
    luaL_checktype(state,4,LUA_TTABLE);
    const auto selected=static_cast<int>(luaL_optinteger(state,5,0));
    if(!lua_isnoneornil(state,6))luaL_checktype(state,6,LUA_TBOOLEAN);
    std::vector<std::string> options;
    const auto count=lua_rawlen(state,4);options.reserve(count);
    for(std::size_t i=0;i<count;++i){lua_rawgeti(state,4,static_cast<lua_Integer>(i+1));options.emplace_back(luaL_checkstring(state,-1));lua_pop(state,1);}
    const auto callback=CheckCallback(state,3,"ImGui.AddRadioButtons");
    const auto index=AddElementRecord(ElementKind::RadioButtons,std::string(id),"",parent);
    if(index<0){if(IsCallbackReference(callback))luaL_unref(state,LUA_REGISTRYINDEX,callback);return luaL_error(state,"ImGui element capacity is exhausted");}
    auto& element=g_elements[static_cast<std::size_t>(index)];element.options=std::move(options);element.optionCount=count;element.selectedIndex=selected;
    element.horizontalOptions=lua_isnoneornil(state,6)||lua_toboolean(state,6)!=0;
    if(IsCallbackReference(callback))SetElementCallback(element,CallbackKind::Edited,callback);
    return 0;
}

int RequireWindow(lua_State* state,int argument,const char* name) {
    const auto index=RequireElementId(state,argument,name);
    if(g_elements[static_cast<std::size_t>(index)].kind!=ElementKind::Window)
        luaL_error(state,"%s expects a Window element",name);
    return index;
}
int LuaGetVisible(lua_State* state) {
    const auto& e=g_elements[static_cast<std::size_t>(RequireElementId(state,1,"ImGui.GetVisible"))];
    lua_pushboolean(state,(g_visible||e.pinned)&&e.evaluatedVisible);return 1;
}
int LuaSetVisible(lua_State* state) {
    const auto index=RequireElementId(state,1,"ImGui.SetVisible");luaL_checktype(state,2,LUA_TBOOLEAN);
    auto& e=g_elements[static_cast<std::size_t>(index)];
    if(e.kind==ElementKind::Window&&e.visible&&!lua_toboolean(state,2))static_cast<void>(FlushRepentogonImGuiSettings());
    e.visible=lua_toboolean(state,2)!=0;
    if(e.kind==ElementKind::Window){RefreshWindowVisibility();if(e.visible&&e.parent<0&&!(e.windowFlags&NoFocusOnAppearing))FocusWindow(index);else if(!e.visible&&g_openWindow==index)FocusWindow(-1);}
    return 0;
}
int LuaSetWindowPinned(lua_State* state) {
    const auto index=RequireWindow(state,1,"ImGui.SetWindowPinned");luaL_checktype(state,2,LUA_TBOOLEAN);
    g_elements[static_cast<std::size_t>(index)].pinned=lua_toboolean(state,2)!=0;RefreshWindowVisibility();return 0;
}
int LuaGetWindowPinned(lua_State* state) {
    // Fixed upstream C wrapper reads its ID from argument 2.
    const auto index=RequireWindow(state,2,"ImGui.GetWindowPinned");
    lua_pushboolean(state,g_elements[static_cast<std::size_t>(index)].pinned);return 1;
}
int LuaAddKeyInput(lua_State* state,ElementKind kind) {
    const char* owner=kind==ElementKind::InputKeyboard?"ImGui.AddInputKeyboard":"ImGui.AddInputController";
    const auto parent=RequireParent(state,1,owner);const auto id=CheckText(state,2,owner);
    if(id.empty()||FindElementById(id)>=0)return luaL_error(state,"%s requires a new non-empty id",owner);
    const auto label=luaL_optstring(state,3,"");
    const auto value=static_cast<int>(luaL_optinteger(state,5,0));
    const auto callback=CheckCallback(state,4,owner);
    const auto index=AddElementRecord(kind,std::string(id),label,parent);
    if(index<0){int ref=callback;UnrefCallback(&ref);return luaL_error(state,"ImGui element capacity is exhausted");}
    auto& element=g_elements[static_cast<std::size_t>(index)];element.intValue=value;
    SetElementCallback(element,CallbackKind::Edited,callback);return 1;
}
int LuaAddInputController(lua_State* state){return LuaAddKeyInput(state,ElementKind::InputController);}
int LuaAddInputKeyboard(lua_State* state){return LuaAddKeyInput(state,ElementKind::InputKeyboard);}
int LuaGetWindowFlags(lua_State* state) {
    lua_pushinteger(state,g_elements[static_cast<std::size_t>(RequireWindow(state,1,"ImGui.GetWindowFlags"))].windowFlags);return 1;
}
int LuaSetWindowFlags(lua_State* state) {
    const auto index=RequireWindow(state,1,"ImGui.SetWindowFlags");
    // Exact fixed-PC filter: strtol("0000000011111111111111111111111",...,2).
    g_elements[static_cast<std::size_t>(index)].windowFlags=static_cast<std::uint32_t>(luaL_checkinteger(state,2))&0x7fffffU;return 0;
}
int LuaGetWindowChildFlags(lua_State* state) {
    lua_pushinteger(state,static_cast<std::int32_t>(g_elements[static_cast<std::size_t>(RequireWindow(state,1,"ImGui.GetWindowChildFlags"))].childFlags));return 1;
}
int LuaSetWindowChildFlags(lua_State* state) {
    const auto index=RequireWindow(state,1,"ImGui.SetWindowChildFlags");
    g_elements[static_cast<std::size_t>(index)].childFlags=static_cast<std::uint32_t>(luaL_checkinteger(state,2));return 0;
}

int LuaSetWindowPosition(lua_State* state) {
    const auto index=RequireWindow(state,1,"ImGui.SetWindowPosition");
    const auto x=static_cast<float>(luaL_checknumber(state,2)),y=static_cast<float>(luaL_checknumber(state,3));
    auto& e=g_elements[static_cast<std::size_t>(index)];e.requestedX=x;e.requestedY=y;e.positionRequested=true;return 0;
}
int LuaSetTextColor(lua_State* state) {
    auto& element=g_elements[static_cast<std::size_t>(RequireElementId(state,1,"ImGui.SetTextColor"))];
    std::array<float,4> color{static_cast<float>(luaL_checknumber(state,2)),
        static_cast<float>(luaL_checknumber(state,3)),static_cast<float>(luaL_checknumber(state,4)),
        static_cast<float>(luaL_optnumber(state,5,1))};
    element.textColor=color;element.hasTextColor=true;return 0;
}
int LuaRemoveColor(lua_State* state) {
    auto& element=g_elements[static_cast<std::size_t>(RequireElementId(state,1,"ImGui.RemoveColor"))];
    const auto type=static_cast<std::int32_t>(luaL_checkinteger(state,2));
    if(type==0)element.hasTextColor=false;
    element.colors.erase(std::remove_if(element.colors.begin(),element.colors.end(),
        [type](const Element::Style& color){return color.type==type;}),element.colors.end());
    return 0;
}
int LuaSetColor(lua_State* state) {
    auto& element=g_elements[static_cast<std::size_t>(RequireElementId(state,1,"ImGui.SetColor"))];
    const auto type=static_cast<std::int32_t>(luaL_checkinteger(state,2));
    if(type<0||type>=color_slot::Count)return luaL_error(state,"ImGui.SetColor: invalid native ImGuiCol index");
    std::array<float,4> color{};
    for(unsigned i=0;i<4;++i)color[i]=static_cast<float>(i==3?luaL_optnumber(state,6,1):luaL_checknumber(state,3+i));
    if(type==0){element.hasTextColor=true;element.textColor=color;return 0;}
    for(auto& existing:element.colors)if(existing.type==type){existing.color=color;return 0;}
    element.colors.push_back({type,color});return 0;
}
int LuaSetSize(lua_State* state) {
    auto& element=g_elements[static_cast<std::size_t>(RequireElementId(state,1,"ImGui.SetSize"))];
    const auto width=static_cast<float>(luaL_checknumber(state,2)),height=static_cast<float>(luaL_checknumber(state,3));
    if(!std::isfinite(width)||!std::isfinite(height))return luaL_error(state,"ImGui size must be finite");
    if(element.kind==ElementKind::Window&&element.parent<0) {
        element.requestedWidth=width;element.requestedHeight=height;element.sizePending=true;return 0;
    }
    if(element.width>0)element.autoWidth=element.width;
    if(element.height>0)element.autoHeight=element.height;
    element.width=width;element.height=height;element.sizeRequested=true;element.sizePending=true;
    element.autoFitFrames=2;
    if(IsTextInput(element.kind)) {
        const auto columns=element.width>0?static_cast<std::size_t>(std::clamp(element.width/7,1.0F,static_cast<float>(kLineBytes))):48;
        element.editor.SetViewport(element.textRows,columns);
    }
    return 0;
}
int LuaAddGraphic(lua_State* state,ElementKind kind,const char* owner) {
    const auto parent=RequireParent(state,1,owner);
    const auto id=CheckText(state,2,owner);
    if(id.empty()||FindElementById(id)>=0)return luaL_error(state,"%s requires a new non-empty id",owner);
    const auto label=luaL_optstring(state,3,"");
    const auto progress=kind==ElementKind::ProgressBar?static_cast<float>(luaL_optnumber(state,4,0)):0;
    const auto hint=luaL_optstring(state,5,kind==ElementKind::ProgressBar?"__DEFAULT__":"");
    const auto minimum=kind==ElementKind::ProgressBar?0:static_cast<float>(luaL_optnumber(state,6,FLT_MIN));
    const auto maximum=kind==ElementKind::ProgressBar?1:static_cast<float>(luaL_optnumber(state,7,FLT_MAX));
    const auto height=kind==ElementKind::ProgressBar?0:static_cast<float>(luaL_optnumber(state,8,40));
    std::size_t count{};const auto* values=kind==ElementKind::ProgressBar?nullptr:ReadPlotValues(state,4,count);
    const auto index=AddElementRecord(kind,std::string(id),label,parent);
    if(index<0)return luaL_error(state,"ImGui element capacity is exhausted");
    auto& element=g_elements[static_cast<std::size_t>(index)];element.hint=hint;
    element.floatValue=progress;element.minimum=minimum;element.maximum=maximum;
    element.height=height;
    if(values){SetPlotValues(element,values,count);lua_pop(state,1);}return 0;
}
int LuaAddProgressBar(lua_State* state){return LuaAddGraphic(state,ElementKind::ProgressBar,"ImGui.AddProgressBar");}
int LuaAddPlotLines(lua_State* state){return LuaAddGraphic(state,ElementKind::PlotLines,"ImGui.AddPlotLines");}
int LuaAddPlotHistogram(lua_State* state){return LuaAddGraphic(state,ElementKind::PlotHistogram,"ImGui.AddPlotHistogram");}
ImGuiPointerSample ReadImGuiPointer() noexcept {
    g_usingMouse=false;g_readMouse={};
    if(g_pointerReader)return g_pointerReader();
    const auto& touch = g_visible ? g_OverlayMouse : g_TouchMouse;
    const auto& cursor = touch.state;
    if(g_mouseReader)g_readMouse=g_mouseReader();
    float width=1280,height=720;
    const bool dimensions=ReadFloatGlobalSlot(kIsaacScreenWidthSlotOffset,&width)&&
        ReadFloatGlobalSlot(kIsaacScreenHeightSlotOffset,&height)&&width>0&&height>0;
    if(g_readMouse.valid && !touch.tracking && !cursor.buttons && !cursor.wheelX && !cursor.wheelY) {
        g_usingMouse=true;
        // Same reference HID canvas as the existing touch-to-overlay conversion;
        // signed coordinates preserve the native mouse's off-screen positions.
        return {static_cast<float>(g_readMouse.x)*(dimensions?width:1280)/1280.0F,
            static_cast<float>(g_readMouse.y)*(dimensions?height:720)/720.0F,true,g_readMouse.pressed};
    }
    auto pointer = ImGuiPointerFromTouch(cursor.x, cursor.y, dimensions && touch.positioned,
                                         cursor.down(0), width, height);
    pointer.wheelX = static_cast<float>(cursor.wheelX);
    pointer.wheelY = static_cast<float>(cursor.wheelY);
    return pointer;
}

int LuaGetMousePosition(lua_State* state) {
    const auto pointer=ReadImGuiPointer();
    const auto invalid=g_visible&&!pointer.valid;
    PushLuaVector(state,invalid?-1:pointer.x,invalid?-1:pointer.y);return 1;
}
int LuaGetGameWindowRect(lua_State* state) {
    // Switch draws this overlay directly into the game's full-screen target.
    // Its origin is (0,0); its live extent uses the same WIDTH/HEIGHT globals
    // as the native overlay renderer, without desktop-window coordinates.
    float width{},height{};
    static_cast<void>(ReadFloatGlobalSlot(kIsaacScreenWidthSlotOffset,&width));
    static_cast<void>(ReadFloatGlobalSlot(kIsaacScreenHeightSlotOffset,&height));
    PushLuaVector(state,0,0);PushLuaVector(state,width,height);return 2;
}
int LuaElementExists(lua_State* state) {
    lua_pushboolean(state,FindElementById(CheckText(state,1,"ImGui.ElementExists"))>=0);return 1;
}
int LuaRemoveCallback(lua_State* state) {
    auto& e=g_elements[static_cast<std::size_t>(RequireElementId(state,1,"ImGui.RemoveCallback"))];
    const auto type=luaL_checkinteger(state,2);
    if(type>=0&&static_cast<std::size_t>(type)<e.callbackRefs.size())UnrefCallback(&e.callbackRefs[static_cast<std::size_t>(type)]);
    return 1;
}
void ChangeWindowIdentity(Element& element,std::string_view label) {
    ++g_identityRevision;
    if(element.kind!=ElementKind::Window||element.parent>=0)return;
    const auto key=imgui_settings::WindowId(label);
    if(key!=element.settingsKey) {
        static_cast<void>(StageWindowGeometry(element));
        element.settingsKey=key;element.appeared=false;element.geometryObserved=false;
        element.positionSet=false;element.sizeRequested=false;
    }
}
int LuaUpdateText(lua_State* state) {
    auto& e=g_elements[static_cast<std::size_t>(RequireElementId(state,1,"ImGui.UpdateText"))];
    const auto label=CheckText(state,2,"ImGui.UpdateText");ChangeWindowIdentity(e,label);e.label=std::string(label);return 1;
}
int LuaAddText(lua_State* state) {
    const auto parent=RequireParent(state,1,"ImGui.AddText");
    const auto text=lua_isnoneornil(state,2)?std::string_view{}:CheckText(state,2,"ImGui.AddText");
    const bool wrapped=lua_toboolean(state,3)!=0;
    const auto id=lua_isnoneornil(state,4)?std::string_view{}:CheckText(state,4,"ImGui.AddText");
    if(!id.empty()&&FindElementById(id)>=0)return luaL_error(state,"ImGui.AddText: duplicate id");
    if(AddElementRecord(wrapped?ElementKind::TextWrapped:ElementKind::Text,std::string(id),std::string(text),parent)<0)
        return luaL_error(state,"ImGui element capacity is exhausted");
    return 1;
}
int LuaRemoveElement(lua_State* state) {
    const auto index=FindElementById(CheckText(state,1,"ImGui.RemoveElement"));
    if(index<0)return 0;
    std::array<bool,kMaxElements> removed{};removed[static_cast<std::size_t>(index)]=true;
    bool changed=true;
    while(changed){changed=false;for(std::size_t i=0;i<g_elementCount;++i){
        const auto parent=g_elements[i].parent;
        if(!removed[i]&&parent>=0&&removed[static_cast<std::size_t>(parent)]){removed[i]=true;changed=true;}
    }}
    for(std::size_t i=0;i<g_elementCount;++i)if(removed[i]&&g_elements[i].kind==ElementKind::Window) {
        static_cast<void>(FlushRepentogonImGuiSettings());break;
    }
    for(std::size_t i=0;i<g_elementCount;++i){
        auto& e=g_elements[i];
        if(removed[i]){for(auto& ref:e.callbackRefs)UnrefCallback(&ref);e=Element{};}
        else if(e.linkedWindow>=0&&removed[static_cast<std::size_t>(e.linkedWindow)])e.linkedWindow=-1;
    }
    if(g_openWindow>=0&&removed[static_cast<std::size_t>(g_openWindow)]){g_openWindow=-1;g_activeTabIndex=0;}
    if(g_selected>=0&&removed[static_cast<std::size_t>(g_selected)])g_selected=-1;
    while(g_elementCount&&!g_elements[g_elementCount-1].active)--g_elementCount;
    RefreshWindowVisibility();
    return 0;
}
int LuaReset(lua_State*) {
    const bool shown=g_visible;ClearRetainedState(true);g_visible=shown;return 0;
}

int LuaShow(lua_State* state) {
    if (lua_gettop(state) > 1) {
        return luaL_error(state, "ImGui.Show accepts no arguments");
    }
    if(!g_visible)g_mouseWheelPrimed=false;
    g_visible = true;
    return 0;
}

int LuaHide(lua_State* state) {
    if (lua_gettop(state) != 0) {
        return luaL_error(state, "ImGui.Hide accepts no arguments");
    }
    if(g_visible)static_cast<void>(FlushRepentogonImGuiSettings());
    g_visible = false;
    return 0;
}

int LuaIsVisible(lua_State* state) {
    if (lua_gettop(state) != 0) {
        return luaL_error(state, "ImGui.IsVisible accepts no arguments");
    }
    lua_pushboolean(state, g_visible ? 1 : 0);
    return 1;
}

void InstallImGuiTable(lua_State* state) {
    lua_newtable(state);
    const luaL_Reg functions[] = {
        {"AddInputController",LuaAddInputController},
        {"AddInputKeyboard",LuaAddInputKeyboard},
        {"GetWindowFlags",LuaGetWindowFlags},
        {"SetWindowFlags",LuaSetWindowFlags},
        {"GetWindowChildFlags",LuaGetWindowChildFlags},
        {"SetWindowChildFlags",LuaSetWindowChildFlags},
        {"AddInputColor",LuaAddInputColor},
        {"AddInputText",LuaAddInputText},
        {"AddInputTextMultiline",LuaAddInputTextMultiline},
        {"GetMousePosition",LuaGetMousePosition},
        {"AddProgressBar",LuaAddProgressBar},
        {"AddPlotLines",LuaAddPlotLines},
        {"AddPlotHistogram",LuaAddPlotHistogram},
        {"SetColor",LuaSetColor},
        {"SetSize",LuaSetSize},
        {"SetWindowSize",LuaSetSize},
        {"AddInputInteger",LuaAddInputInteger},
        {"AddDragInteger",LuaAddDragInteger},
        {"AddDragFloat",LuaAddDragFloat},
        {"AddSliderFloat",LuaAddSliderFloat},
        {"AddRadioButtons",LuaAddRadioButtons},
        {"GetVisible",LuaGetVisible},
        {"SetVisible",LuaSetVisible},
        {"GetWindowPinned",LuaGetWindowPinned},
        {"SetWindowPinned",LuaSetWindowPinned},
        {"SetWindowPosition",LuaSetWindowPosition},
        {"SetTextColor",LuaSetTextColor},
        {"RemoveColor",LuaRemoveColor},
        {"GetGameWindowRect",LuaGetGameWindowRect},
        {"ElementExists",LuaElementExists},
        {"RemoveCallback",LuaRemoveCallback},
        {"UpdateText",LuaUpdateText},
        {"AddText",LuaAddText},
        {"RemoveElement",LuaRemoveElement},
        {"RemoveMenu",LuaRemoveElement},
        {"RemoveWindow",LuaRemoveElement},
        {"Reset",LuaReset},
        {"CreateMenu", LuaCreateMenu},
        {"CreateWindow", LuaCreateWindow},
        {"LinkWindowToElement", LuaLinkWindowToElement},
        {"AddElement", LuaAddElement},
        {"AddTabBar", LuaAddTabBar},
        {"AddTab", LuaAddTab},
        {"AddButton", LuaAddButton},
        {"AddCheckbox", LuaAddCheckbox},
        {"AddCombobox", LuaAddCombobox},
        {"AddSliderInteger", LuaAddSliderInteger},
        {"AddInputFloat", LuaAddInputFloat},
        {"AddCallback", LuaAddCallback},
        {"UpdateData", LuaUpdateData},
        {"SetHelpmarker", LuaSetHelpmarker},
        {"SetTooltip", LuaSetTooltip},
        {"PushNotification", LuaPushNotification},
        {"Show", LuaShow},
        {"Hide", LuaHide},
        {"IsVisible", LuaIsVisible},
    };
    for (const auto& entry : functions) {
        lua_pushcfunction(state, entry.func);
        lua_setfield(state, -2, entry.name);
    }
    lua_setglobal(state, "ImGui");
    constexpr char coordinates[]=R"lua(
ImGui.WorldToImGui=function(world_pos)
    local scr_xy=Isaac.WorldToScreen(world_pos)
    local _,imgui_wh=ImGui.GetGameWindowRect()
    return Vector(scr_xy.X*imgui_wh.X/Isaac.GetScreenWidth(),scr_xy.Y*imgui_wh.Y/Isaac.GetScreenHeight())
end
ImGui.ImGuiToWorld=function(imgui_pos)
    local _,imgui_wh=ImGui.GetGameWindowRect()
    return Isaac.RenderToWorld(Vector(imgui_pos.X*Isaac.GetScreenWidth()/imgui_wh.X,imgui_pos.Y*Isaac.GetScreenHeight()/imgui_wh.Y))
end
)lua";
    if(luaL_loadbuffer(state,coordinates,sizeof(coordinates)-1,"@imgui-coordinates.lua")!=LUA_OK)lua_error(state);
    lua_call(state,0,0);

    lua_getglobal(state, "Isaac");
    if (lua_istable(state, -1)) {
        lua_pushcfunction(state, LuaShow);
        lua_setfield(state, -2, "OpenConsole");
        lua_pushcfunction(state,RepentogonIsaacRenderToWorld);
        lua_setfield(state,-2,"RenderToWorld");
    }
    lua_pop(state, 1);
}

}  // namespace

int RepentogonIsaacRenderToWorld(lua_State* state) {
    const auto& input=*RequireVectorArgument(state,1);
    float width{},height{};GameRenderOffset offset{};
    if(!ReadFloatGlobalSlot(kIsaacScreenWidthSlotOffset,&width)||
       !ReadFloatGlobalSlot(kIsaacScreenHeightSlotOffset,&height)||
       ReadGameRenderOffset(LuaRuntime::GameOwnerSlot(),&offset)!=GameRoomObservation::Success)
        return luaL_error(state,"Isaac.RenderToWorld requires an active room and screen dimensions");
    // Pinned REPENTOGON LuaIsaac.cpp: render coordinates include both room
    // scroll and screen shake; unlike ScreenToWorld there is no POINTSCALE.
    PushLuaVector(state,((input.x-offset.x)-(width-338.0F)*0.5F)/0.65F+60.0F,
        ((input.y-offset.y)-(height-182.0F)*0.5F)/0.65F+140.0F);
    return 1;
}

int RegisterRepentogonImGuiApi(lua_State* state) noexcept {
    if (state == nullptr) {
        return 0;
    }
    if (g_state == state) {
        ClearRetainedState(true);
    } else {
        ClearRetainedState(false);
        g_state = state;
    }

    g_windowSettings.Reset();
    g_reachedWindowCount=0;
    g_docking.Reset();
    static_cast<void>(g_docking.TakeDirty());
    g_settingsTimer.Reset();g_settingsClockPrimed=false;
    static_cast<void>(g_windowSettings.Load(SessionSaveFilePort()));
    if(g_windowSettings.HasDocking())MarkSettingsDirty(); // orphan nodes lack PC Window DockId bindings
    InstallImGuiTable(state);
    InstallEnumTable(
        state, "ImGuiElement",
        {{"Window", 0},       {"Menu", 1},          {"MenuItem", 2},
         {"Popup", 3},        {"CollapsingHeader", 4}, {"TreeNode", 5},
         {"Separator", 6},    {"SeparatorText", 7}, {"Text", 8},
         {"TextWrapped", 9},  {"BulletText", 10},   {"SameLine", 11},
         {"Button", 12},      {"SmallButton", 13},  {"InputInt", 14},
         {"InputFloat", 15},  {"DragInt", 16},      {"DragFloat", 17},
         {"SliderInt", 18},   {"SliderFloat", 19},  {"ColorEdit", 20},
         {"TabBar", 21},      {"Tab", 22},          {"Checkbox", 23},
         {"RadioButton", 24}, {"Combobox", 25},     {"InputText", 26},
         {"InputTextWithHint", 27}, {"InputTextMultiline", 28},
         {"InputController", 29}, {"InputKeyboard", 30},
         {"PlotLines", 31},   {"PlotHistogram", 32}, {"ProgressBar", 33}});
    InstallEnumTable(state, "ImGuiCallback",
                     {{"Clicked", 0}, {"Hovered", 1}, {"Active", 2}, {"Focused", 3},
                      {"Visible", 4}, {"Edited", 5}, {"Activated", 6},
                      {"Deactivated", 7}, {"DeactivatedAfterEdit", 8},
                      {"ToggledOpen", 9}, {"Render", 10}});
    InstallEnumTable(state, "ImGuiData",
                     {{"Label", 0}, {"Value", 1}, {"ListValues", 2}, {"Min", 3},
                      {"Max", 4}, {"HintText", 5}, {"ColorValues", 6}});
    InstallEnumTable(state,"ImGuiColor",{{"Text",0},{"TextDisabled",1},{"WindowBg",2},{"ChildBg",3},{"PopupBg",4},{"Border",5},{"BorderShadow",6},{"FrameBg",7},{"FrameBgHovered",8},{"FrameBgActive",9},{"TitleBg",10},{"TitleBgActive",11},{"TitleBgCollapsed",12},{"MenuBarBg",13},{"ScrollbarBg",14},{"ScrollbarGrab",15},{"ScrollbarGrabHovered",16},{"ScrollbarGrabActive",17},{"CheckMark",18},{"SliderGrab",19},{"SliderGrabActive",20},{"Button",21},{"ButtonHovered",22},{"ButtonActive",23},{"Header",24},{"HeaderHovered",25},{"HeaderActive",26},{"Separator",27},{"SeparatorHovered",28},{"SeparatorActive",29},{"ResizeGrip",30},{"ResizeGripHovered",31},{"ResizeGripActive",32},{"Tab",33},{"TabHovered",34},{"TabActive",35},{"TabUnfocused",36},{"TabUnfocusedActive",37},{"PlotLines",38},{"PlotLinesHovered",39},{"PlotHistogram",40},{"PlotHistogramHovered",41},{"TableHeaderBg",42},{"TableBorderStrong",43},{"TableBorderLight",44},{"TableRowBg",45},{"TableRowBgAlt",46},{"TextSelectedBg",47},{"DragDropTarget",48},{"NavHighlight",49},{"NavWindowingHighlight",50},{"NavWindowingDimBg",51},{"ModalWindowDimBg",52}});
    InstallEnumTable(state,"ImGuiWindowFlags",{{"None",0},{"NoTitleBar",1},{"NoResize",2},{"NoMove",4},{"NoScrollbar",8},{"NoScrollWithMouse",16},{"NoCollapse",32},{"AlwaysAutoResize",64},{"NoBackground",128},{"NoSavedSettings",256},{"NoMouseInputs",512},{"MenuBar",1024},{"HorizontalScrollbar",2048},{"NoFocusOnAppearing",4096},{"NoBringToFrontOnFocus",8192},{"AlwaysVerticalScrollbar",16384},{"AlwaysHorizontalScrollbar",32768},{"NoNavInputs",65536},{"NoNavFocus",131072},{"UnsavedDocument",262144},{"NoDocking",524288},{"NoNav",196608},{"NoDecoration",43},{"NoInputs",197120}});
    InstallEnumTable(state,"ImGuiChildFlags",{{"None",0},{"Border",1},{"Borders",1},{"AlwaysUseWindowPadding",2},{"ResizeX",4},{"ResizeY",8},{"AutoResizeX",16},{"AutoResizeY",32},{"AlwaysAutoResize",64},{"FrameStyle",128},{"NavFlattened",256}});
    InstallEnumTable(state, "ImGuiNotificationType",
                     {{"INFO", 0}, {"SUCCESS", 1}, {"WARNING", 2}, {"ERROR", 3}});
    return 0;
}

void ResetRepentogonImGui(lua_State* state) noexcept {
    if (state != nullptr && g_state != nullptr && state != g_state) {
        return;
    }
    ClearRetainedState(state != nullptr && state == g_state);
    g_state = nullptr;
    g_windowSettings.Reset();
    g_reachedWindowCount=0;
    g_docking.Reset();
    static_cast<void>(g_docking.TakeDirty());
    g_settingsTimer.Reset();g_settingsClockPrimed=false;
}

bool FlushRepentogonImGuiSettings() noexcept {
    const auto report=[](Status status) noexcept {
        g_settingsTimer.Completed(status.ok());
        if(!status.ok()&&status.code()!=StatusCode::Unsupported) {
            char error[96]{};const int size=std::snprintf(error,sizeof(error),"ImGui settings persistence failed (status %u)",static_cast<unsigned>(status.code()));
            if(size>0)LuaRuntime::RecordLuaErrorText(error,std::min(static_cast<std::size_t>(size),sizeof(error)-1));
        }
        return status.ok();
    };
    auto* storage=SessionSaveFilePort();const auto loaded=g_windowSettings.Load(storage);
    if(!loaded.ok())return report(loaded);
    for(std::size_t i=0;i<g_elementCount;++i) {
        const auto changed=StageWindowGeometry(g_elements[i]);if(!changed.ok())return report(changed);
    }
    for(std::size_t i=0;i<g_reachedWindowCount;++i) {
        const auto& reached=g_reachedWindows[i];if(!reached.persist)continue;
        const auto changed=g_windowSettings.Put(reached.key,reached.geometry);if(!changed.ok())return report(changed);
    }
    std::size_t dockingBytes{};
    if(!g_docking.WriteIni(g_dockIniScratch.data(),g_dockIniScratch.size(),dockingBytes,
        [](std::uint32_t key){return imgui_settings::WindowId("#TAB",key);}))return report(Status{StatusCode::CapacityExceeded});
    const auto docking=g_windowSettings.SetDocking({g_dockIniScratch.data(),dockingBytes});if(!docking.ok())return report(docking);
    const auto flushed=g_windowSettings.Flush(storage);
    if(flushed.ok())static_cast<void>(g_docking.TakeDirty());
    return report(flushed);
}

void SetRepentogonImGuiVisible(bool visible) noexcept {
    if(g_visible&&!visible)static_cast<void>(FlushRepentogonImGuiSettings());
    if(!g_visible&&visible)g_mouseWheelPrimed=false;
    g_visible = visible;
    if (visible) {
        if (ValidElement(g_openWindow)) {
            EnsureWindowSelection();
        } else {
            EnsureRootSelection();
        }
    }
}

bool RepentogonImGuiNeedsRender() noexcept {
    return g_state&&(g_visible||g_pinnedWindows!=0||g_visibilityDirty||g_settingsTimer.Pending());
}

bool RepentogonImGuiVisible() noexcept {
    return g_visible;
}

bool RepentogonImGuiAvailable() noexcept {
    return g_state != nullptr && g_elementCount != 0;
}

bool UpdateRepentogonImGui(const ImGuiInputFrame& input) noexcept {
    if(g_clockReader)AdvanceSettingsClock();
#if defined(__SWITCH__)
    else AdvanceSettingsClock();
#else
    else AdvanceSettings(input.elapsedMilliseconds);
#endif
    DrainTextKeyboard();
    UpdateNotificationLifetimes(input.elapsedMilliseconds);
    const auto keys=g_visible&&g_keyReader?g_keyReader():imgui_input::Snapshot{};
    g_dockShift=keys.Down(528)||keys.Down(532);
    const bool ctrl=keys.Down(527)||keys.Down(531);
    const auto* capture=ElementAt(g_selected);
    const bool ctrlTab=ctrl&&keys.Down(512)&&!(capture&&capture->capturingKey);
    const bool switching=ctrlTab&&!g_ctrlTabHeld;
    if(switching) {
        const int direction=(keys.Down(528)||keys.Down(532))?-1:1;
        int cursor=g_openWindow;
        for(std::size_t i=0;i<g_elementCount;++i) {
            cursor=(cursor+direction+static_cast<int>(g_elementCount))%static_cast<int>(g_elementCount);
            const auto& candidate=g_elements[static_cast<std::size_t>(cursor)];
            if(candidate.active&&candidate.kind==ElementKind::Window&&candidate.parent<0&&candidate.visible&&!(candidate.windowFlags&NoNavFocus)) {FocusWindow(cursor);break;}
        }
        g_windowing=true;
    }
    g_ctrlTabHeld=ctrlTab;if(!ctrl)g_windowing=false;
    if(switching)return true;
    if(const auto* window=ElementAt(g_openWindow);window&&((WindowBits(g_openWindow)&NoNavInputs)||window->collapsed))return false;
    if(g_visible)if(auto* e=ElementAt(g_selected);e&&e->capturingKey) {
        const auto& raw=keys;
        const bool controller=e->kind==ElementKind::InputController;
        int chosen{};
        for(int key=512;key<=imgui_input::kGamepadLast;++key)if(raw.Down(key)) {
            if(key==imgui_input::kEscape){e->capturingKey=false;chosen=0;}
            else if(key>=(controller?imgui_input::kGamepadFirst:512)&&key<=(controller?imgui_input::kGamepadLast:imgui_input::kKeyboardLast)) {
                chosen=key;e->capturingKey=false;
            }
        }
        if(chosen){e->intValue=chosen;InvokeCallback(*e,CallbackKind::Edited);}
        return true;
    }

    if(g_visible)if(auto* e=ElementAt(g_selected);e&&IsTextInput(e->kind)&&e->editingText) {
        if(input.back){e->editingText=false;e->extendingText=false;e->editor.CancelKeyboard();return true;}
        if(input.nextTab)e->extendingText=!e->extendingText;
        if(input.left)e->editor.MoveHorizontal(-1,e->extendingText);
        if(input.right)e->editor.MoveHorizontal(1,e->extendingText);
        if(input.up)e->editor.MoveVertical(-1,e->extendingText);
        if(input.down)e->editor.MoveVertical(1,e->extendingText);
        const auto selected=g_selected;const auto generation=e->generation;
        if(input.previousTab&&e->editor.InsertNewline()) {
            InvokeCallback(*e,CallbackKind::Edited);
            if(!ValidElement(selected)||g_elements[static_cast<std::size_t>(selected)].generation!=generation||g_selected!=selected)return true;
        }
        if(input.accept)OpenTextKeyboard(*e);
        return input.back||input.nextTab||input.left||input.right||input.up||input.down||input.previousTab||input.accept;
    }
    if (!g_visible) {
        return false;
    }
    bool consumed = false;

    if (input.back) {
        if (ValidElement(g_openWindow)) {
            CloseOpenWindow();
            EnsureRootSelection();
        } else {
            static_cast<void>(FlushRepentogonImGuiSettings());g_visible = false;
        }
        consumed = true;
    } else if (ValidElement(g_openWindow)) {
        EnsureWindowSelection();
        if (input.previousTab) {
            SwitchTab(-1);
            consumed = true;
        }
        if (input.nextTab) {
            SwitchTab(1);
            consumed = true;
        }
        if (input.up) {
            const int next = NextControlIn(ContentParent(g_openWindow), g_selected, -1);
            if (next >= 0) {
                g_selected = next;
            }
            consumed = true;
        }
        if (input.down) {
            const int next = NextControlIn(ContentParent(g_openWindow), g_selected, 1);
            if (next >= 0) {
                g_selected = next;
            }
            if(auto* window=ElementAt(g_openWindow))window->scrollToSelection=true;
            consumed = true;
        }
        if (input.left) {
            consumed = AdjustSelected(-1) || consumed;
        }
        if (input.right) {
            consumed = AdjustSelected(1) || consumed;
        }
        if (input.accept) {
            consumed = ActivateSelected() || consumed;
        }
    } else {
        EnsureRootSelection();
        if (input.up || input.down) {
            MoveRootSelection(input.up ? -1 : 1);
            consumed = true;
        }
        if (input.accept) {
            Element* selected = ElementAt(g_selected);
            if (selected != nullptr && selected->kind == ElementKind::MenuItem) {
                OpenLinkedWindow(g_selected);
            }
            consumed = true;
        }
    }
    return consumed;
}

void SetRepentogonImGuiKeyReader(ImGuiKeyReader reader) noexcept {g_keyReader=reader;}
void SetRepentogonImGuiClockReader(ImGuiClockReader reader) noexcept {g_clockReader=reader;g_settingsClockPrimed=false;}
void SetRepentogonImGuiMouseReader(ImGuiMouseReader reader) noexcept {if(g_mouseReader!=reader){g_mouseReader=reader;g_mouseWheelPrimed=false;}}
void SetRepentogonImGuiPointerReader(ImGuiPointerReader reader) noexcept {g_pointerReader=reader;}

void SetRepentogonImGuiGraphicsPort(const ImGuiGraphicsPort* port) noexcept {
    if(g_graphics.reset)g_graphics.reset();
    g_graphics=port?*port:ImGuiGraphicsPort{};
}

bool DrawRepentogonImGui(const ImGuiViewport& viewport) noexcept {
    return DrawRepentogonImGui(viewport, ImGuiDrawHooks{});
}

bool DrawRepentogonImGui(const ImGuiViewport& viewport, const ImGuiDrawHooks& hooks) noexcept {
    if(!RepentogonImGuiNeedsRender()||viewport.width<=0||viewport.height<=0)return false;
    AdvanceSettingsClock();
    if(!g_visible&&!g_pinnedWindows&&!g_visibilityDirty)return false;
    const auto stackTop=lua_gettop(g_state);
    if(hooks.drawText==nullptr&&stackTop!=0)return false;
    const auto started=RuntimePerfTick();
    g_screenViewport=viewport;
    g_framePointer=ReadImGuiPointer();
    if(g_mouseReader&&!g_pointerReader) {
        if(g_mouseWheelPrimed&&g_usingMouse) {
            g_framePointer.wheelX=static_cast<float>(g_readMouse.wheelX-g_mouseWheelX);
            g_framePointer.wheelY=static_cast<float>(g_readMouse.wheelY-g_mouseWheelY);
        }
        g_mouseWheelX=g_readMouse.wheelX;g_mouseWheelY=g_readMouse.wheelY;g_mouseWheelPrimed=true;
    }
    g_pointerEdge=g_framePointer.valid&&g_framePointer.pressed&&!g_pointerHeld;
    if(g_pointerEdge)g_framePointer.doubleClicked=g_clickTracker.Observe(started,RuntimePerfTicksPerSecond(),
        g_framePointer.x,g_framePointer.y,6*std::max(viewport.scale,0.25F))||g_framePointer.doubleClicked;
    const bool released=g_pointerHeld&&(!g_framePointer.valid||!g_framePointer.pressed);
    g_pointerHeld=g_framePointer.valid&&g_framePointer.pressed;
    docking_ui::Sync(std::max(viewport.scale,0.25F));
    docking_ui::RefreshOrder();
    docking_ui::Input(std::max(viewport.scale,0.25F),released);
    docking_ui::RefreshOrder();
    g_pointerWindow=g_framePointer.valid?docking_ui::FrontWindow(g_framePointer.x,g_framePointer.y):-1;
    g_wheelWindow=g_pointerWindow;
    std::size_t wheelDepth{};
    for(std::size_t i=0;i<g_elementCount;++i) {
        const auto& window=g_elements[i];const auto& box=window.lastArea;
        if(!window.active||window.kind!=ElementKind::Window||window.parent<0||!window.evaluatedVisible||
           RootWindow(static_cast<int>(i))!=g_pointerWindow||(WindowBits(static_cast<int>(i))&NoMouseInputs)||!Hit(box.x,box.y,box.width,box.height))continue;
        std::size_t depth{};auto parent=window.parent;
        while(ValidElement(parent)&&depth<kMaxElements){++depth;parent=g_elements[static_cast<std::size_t>(parent)].parent;}
        if(depth>wheelDepth){g_wheelWindow=static_cast<int>(i);wheelDepth=depth;}
    }
    while(ValidElement(g_wheelWindow)&&(WindowBits(g_wheelWindow)&NoScrollWithMouse)) {
        const auto& window=g_elements[static_cast<std::size_t>(g_wheelWindow)];
        if(window.parent<0||(window.windowFlags&NoScrollbar)){g_wheelWindow=-1;break;}
        g_wheelWindow=window.parent;
        while(ValidElement(g_wheelWindow)&&g_elements[static_cast<std::size_t>(g_wheelWindow)].kind!=ElementKind::Window)
            g_wheelWindow=g_elements[static_cast<std::size_t>(g_wheelWindow)].parent;
    }
    g_metrics.lastCallbackCalls=0;g_metrics.lastTextCommands=0;
    g_focusedRenderWindow=RootWindow(g_openWindow);
    const auto savedWindow=g_openWindow,savedTab=g_activeTabIndex,savedSelection=g_selected;
    const auto savedGeneration=ValidElement(savedWindow)?g_elements[static_cast<std::size_t>(savedWindow)].generation:0;
    if(auto* focused=ElementAt(savedWindow)){focused->windowTab=savedTab;focused->windowSelection=savedSelection;}
    g_renderingWindows=true;g_pendingFocus=-2;g_visibilityDirty=false;
    // PC submits root PreRender/Begin in creation order, while final draw-list
    // composition uses focus order. Consume root callback flags before hiding
    // any dock-tab body, so an earlier tab can become visible in this frame.
    std::array<std::uint64_t,kMaxElements> rootCallbacks{};
    for(std::size_t i=0;i<g_elementCount&&i<g_elements.size();++i) {
        auto& root=g_elements[i];
        if(!root.active||root.kind!=ElementKind::Window||root.parent>=0||!root.visible||(!g_visible&&!root.pinned))continue;
        g_openWindow=static_cast<int>(i);g_activeTabIndex=root.windowTab;g_selected=root.windowSelection;
        rootCallbacks[i]=root.generation;InvokeCallback(root,CallbackKind::Render);
    }
    docking_ui::Sync(std::max(viewport.scale,0.25F),false);
    docking_ui::RefreshOrder();
    g_openWindow=ValidElement(savedWindow)&&g_elements[static_cast<std::size_t>(savedWindow)].generation==savedGeneration?savedWindow:-1;
    g_activeTabIndex=savedTab;g_selected=savedSelection;
    bool drawn=false;std::uint32_t commands{};std::size_t visibleOrdinal{};
    if(g_windowing)GraphicRect(viewport,viewport.x,viewport.y,viewport.width,viewport.height,
        GraphicColor(savedWindow,color_slot::NavWindowingDimBg,{0,0,0,0}));
    std::array<std::size_t,kMaxElements> order{};std::size_t windowCount{};
    for(std::size_t i=0;i<g_elementCount&&i<g_elements.size()&&windowCount<order.size();++i)
        if(g_elements[i].active&&g_elements[i].kind==ElementKind::Window&&g_elements[i].parent<0)order[windowCount++]=i;
    for(std::size_t i=1;i<windowCount;++i) {
        const auto index=order[i];auto j=i;
        while(j&&docking_ui::Order(order[j-1])>docking_ui::Order(index)){order[j]=order[j-1];--j;}
        order[j]=index;
    }
    if(g_visible&&!ValidElement(savedWindow)) {
        const auto frame=BuildFrame(viewport);drawn=DrawFrame(viewport,frame,hooks);commands+=g_metrics.lastTextCommands;
    }
    for(std::size_t ordinal=0;ordinal<windowCount;++ordinal) {
        const auto index=order[ordinal];if(index>=g_elements.size())continue;
        auto& initial=g_elements[index];
        if(!initial.active||initial.kind!=ElementKind::Window||initial.parent>=0)continue;
        initial.evaluatedVisible=initial.visible;
        if(!initial.evaluatedVisible||(!g_visible&&!initial.pinned))continue;
        const auto generation=initial.generation;
        const bool rootCallbackDone=rootCallbacks[index]==generation;
        g_openWindow=static_cast<int>(index);g_activeTabIndex=initial.windowTab;g_selected=initial.windowSelection;
        const bool hiddenDockTab=g_docking.Docked(static_cast<int>(index))&&!g_docking.Presented(static_cast<int>(index));
        if(hiddenDockTab) {
            if(!rootCallbackDone)InvokeCallback(initial,CallbackKind::Render);
            if(initial.active&&initial.generation==generation&&(initial.windowFlags&NoDocking)) {
                g_docking.Detach(static_cast<int>(index));docking_ui::Adopt(static_cast<int>(index),g_docking.Area(static_cast<int>(index)));
            }
        }
        if(hiddenDockTab&&g_docking.Docked(static_cast<int>(index))&&!g_docking.Presented(static_cast<int>(index))) {
            if(initial.active&&initial.generation==generation) {
                const auto area=g_docking.Area(static_cast<int>(index));docking_ui::Adopt(static_cast<int>(index),area);
                ObserveSettingsGeometry(initial,{area.x,area.y,area.width,area.height,viewport.scale},WindowBits(static_cast<int>(index)));
                initial.appeared=true;
            }
            continue;
        }
        InvokeRenderCallbacks(!rootCallbackDone&&!hiddenDockTab);
        if(!ValidElement(static_cast<int>(index))||g_elements[index].generation!=generation)continue;
        auto& window=g_elements[index];g_openWindow=static_cast<int>(index);
        if(g_docking.Docked(static_cast<int>(index))&&(window.windowFlags&NoDocking)) {
            g_docking.Detach(static_cast<int>(index));docking_ui::Adopt(static_cast<int>(index),g_docking.Area(static_cast<int>(index)));
        }
        const bool firstUse=!window.appeared;
        if(firstUse) {
            const auto* saved=ReachedWindowGeometry(window.settingsKey);
            window.windowX=saved?static_cast<float>(saved->x):viewport.x+60;
            window.windowY=saved?static_cast<float>(saved->y):viewport.y+60;window.positionSet=true;
            window.width=saved?static_cast<float>(saved->width):300;
            window.height=saved?static_cast<float>(saved->height):100;
            window.sizeRequested=true;window.autoFitFrames=0;
            window.collapsed=saved&&saved->collapsed;
            window.appeared=true;
        }
        if(!firstUse&&(WindowBits(static_cast<int>(index))&(NoTitleBar|NoCollapse)))window.collapsed=false;
        auto area=viewport;
        area.x=window.positionSet?window.windowX:viewport.x+static_cast<float>(visibleOrdinal)*20.0F;
        area.y=window.positionSet?window.windowY:viewport.y+static_cast<float>(visibleOrdinal)*20.0F;
        if(!window.positionSet){window.windowX=area.x;window.windowY=area.y;window.positionSet=true;}
        ApplyWindowSize(window,area);
        if(g_docking.Chrome(static_cast<int>(index))) {
            const auto docked=g_docking.Area(static_cast<int>(index));docking_ui::Adopt(static_cast<int>(index),docked);
            area.x=docked.x;area.y=docked.y;area.width=docked.width;area.height=docked.height;
        }
        InteractWindow(window,area,std::max(area.scale,0.25F));
        // PC consumes explicit setters only inside WindowBeginEx's open branch,
        // after restore/auto-size and native title-bar interaction.
        if(firstUse||!window.collapsed) {
            if(window.positionRequested) {
                area.x=window.windowX=std::trunc(window.requestedX);area.y=window.windowY=std::trunc(window.requestedY);
                window.positionSet=true;window.positionRequested=false;
            }
            if(window.sizePending) {
                if(window.width>0)window.autoWidth=window.width;
                if(window.height>0)window.autoHeight=window.height;
                window.width=std::trunc(window.requestedWidth);window.height=std::trunc(window.requestedHeight);
                window.sizeRequested=true;window.autoFitFrames=2;
                auto requestedArea=viewport;requestedArea.x=area.x;requestedArea.y=area.y;
                ApplyWindowSize(window,requestedArea,true);area.width=requestedArea.width;area.height=requestedArea.height;
                window.sizePending=false;
            }
        }
        ++visibleOrdinal;
        const auto frame=BuildFrame(area, !drawn);drawn=DrawFrame(area,frame,hooks)||drawn;commands+=g_metrics.lastTextCommands;
        docking_ui::DrawWindow(static_cast<int>(index),viewport,hooks,std::max(viewport.scale,0.25F));
        g_docking.Observe(static_cast<int>(index),{area.x,area.y,area.width,area.height});
        window.windowTab=g_activeTabIndex;window.windowSelection=g_selected;
    }
    docking_ui::DrawPreview(viewport,hooks,std::max(viewport.scale,0.25F));
    if(g_docking.TakeDirty())MarkSettingsDirty();
    g_renderingWindows=false;
    const auto validSaved=ValidElement(savedWindow)&&g_elements[static_cast<std::size_t>(savedWindow)].generation==savedGeneration;
    g_openWindow=validSaved?savedWindow:-1;
    g_activeTabIndex=validSaved?g_elements[static_cast<std::size_t>(savedWindow)].windowTab:0;
    g_selected=validSaved?g_elements[static_cast<std::size_t>(savedWindow)].windowSelection:-1;
    if(g_pendingFocus!=-2) {
        const auto validPending=ValidElement(g_pendingFocus)&&g_elements[static_cast<std::size_t>(g_pendingFocus)].generation==g_pendingFocusGeneration;
        FocusWindow(validPending?g_pendingFocus:-1);g_pendingFocus=-2;
    }
    g_metrics.lastTextCommands=commands;
    const auto finished=RuntimePerfTick();
    if(started&&finished>=started)g_metrics.lastBuildMicroseconds=static_cast<std::uint32_t>(std::min<std::uint64_t>((finished-started)*1000000ULL/RuntimePerfTicksPerSecond(),UINT32_MAX));
    return drawn;
}

ImGuiRuntimeMetrics RepentogonImGuiMetrics() noexcept {
    std::uint32_t callbacks = 0;
    for (std::size_t index = 0; index < g_elementCount; ++index) {
        for (const int reference : g_elements[index].callbackRefs) {
            if (IsCallbackReference(reference)) {
                ++callbacks;
            }
        }
    }
    g_metrics.elementCount = static_cast<std::uint32_t>(g_elementCount);
    g_metrics.callbackCount = callbacks;
    return g_metrics;
}

}  // namespace isaac::runtime
