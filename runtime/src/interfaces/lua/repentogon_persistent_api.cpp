#include "interfaces/lua/repentogon_persistent_api.hpp"

#include "interfaces/lua/repentogon_achievement_notification.hpp"
#include "interfaces/lua/repentogon_callbacks.hpp"
#include "interfaces/lua/isaac_api.hpp"
#include "interfaces/lua/lua_integer_argument.hpp"
#include "infrastructure/memory/engine_field_access.hpp"
#include "lua_runtime.hpp"
#include "application/repentogon/achievement_state.hpp"
#include "application/repentogon/completion_achievement_tracker.hpp"
#include "application/callback/extended_callback_runtime.hpp"
#include "interfaces/lua/repentogon_environment.hpp"
#include "lua_runtime_state.hpp"
#include "interfaces/lua/api100_native.hpp"
#include "infrastructure/call/engine_call_access.hpp"
#include "program/xml_data_store.hpp"
#include "runtime_constants.hpp"

#include <cstdint>
#include <charconv>
#include <cstdio>
#include <limits>

extern "C" {
#include <lauxlib.h>
}

namespace isaac::runtime {
namespace {
constexpr std::uint32_t kPersistentGameDataCounterOffset = 0x2a8;
constexpr std::uint32_t kPersistentGameDataCollectionOffset = 0xa68;
constexpr std::uint32_t kEventCounterMax = 522;
constexpr std::uint32_t kCollectibleMax = 732;
completion_achievements::Tracker g_CompletionTracker;
lua_State* g_CompletionTrackerState{};
char g_CompletionPgdGetterKey;
void TrackUnlockedAchievement(int id) noexcept;
api100_native::Cache g_UnlockedEntry{}, g_TryUnlockEntry{};
#if !defined(__SWITCH__)
RepentogonAchievementNativeTestBindings g_AchievementNativeTest{};
#endif
constexpr std::uint8_t kTryUnlockGuard[16] = {
    0xfd,0x7b,0xbd,0xa9,0xf5,0x0b,0x00,0xf9,
    0xfd,0x03,0x00,0x91,0xf4,0x4f,0x02,0xa9};

const char* Attribute(const xml_data::XmlRecord& record, const char* key) noexcept {
    const auto* value = record.FindAttribute(key);
    return value ? value->value.c_str() : "";
}

std::uintptr_t PersistentObject(lua_State* state) {
    if (!LuaRuntime::IsOnGameThread())
        luaL_error(state, "PersistentGameData access requires the game thread");
    const auto object = PersistentGameDataObjectArgument(state, 1);
    if (object == 0) luaL_error(state, "PersistentGameData is no longer available");
    return object;
}

using NativeTryUnlock = bool (*)(std::uintptr_t, int);

bool CallNativeUnlock(std::uintptr_t object, std::uintptr_t popupFlag,
                      int id, bool force, NativeTryUnlock call,
                      bool* unlocked) {
    std::uint8_t readonly{}, popupEnabled{};
    if (force &&
        (!engine_memory::ReadField(object, 1, &readonly,
                                    engine_memory::EngineMemoryReadable) ||
         !engine_memory::EngineMemoryWritable(object + 1, 1))) return false;
    if (popupFlag &&
        (!engine_memory::ReadAt(popupFlag, &popupEnabled,
                                engine_memory::EngineMemoryReadable) ||
         !engine_memory::EngineMemoryWritable(popupFlag, 1))) return false;

    if (force && !engine_memory::WriteField(
            object, 1, std::uint8_t{0}, engine_memory::EngineMemoryWritable))
        return false;
    if (popupFlag && !engine_memory::WriteAt(
            popupFlag, std::uint8_t{0}, engine_memory::EngineMemoryWritable)) {
        if (force) static_cast<void>(engine_memory::WriteField(
            object, 1, readonly, engine_memory::EngineMemoryWritable));
        return false;
    }

    *unlocked = call(object, id);
    bool restored = true;
    if (popupFlag) restored = engine_memory::WriteAt(
        popupFlag, popupEnabled, engine_memory::EngineMemoryWritable);
    if (force) restored = engine_memory::WriteField(
        object, 1, readonly, engine_memory::EngineMemoryWritable) && restored;
    return restored;
}

int UnlockNativeAchievement(lua_State* state, std::uintptr_t object,
                            int id, bool force) {
    auto entry = api100_native::Resolve(
        state, {0x4393d0, kTryUnlockGuard}, g_TryUnlockEntry
#if !defined(__SWITCH__)
        , g_AchievementNativeTest.tryUnlock
#endif
    );
#if defined(__SWITCH__)
    // Call the verified original so 1476 is delivered after flags are restored.
    entry = repentogon::OriginalAchievementTryUnlockEntry();
#endif
    if (!entry) return luaL_error(state, "Native achievement unlock is unavailable");

    const bool skipPopup = lua_isboolean(state, 3) && lua_toboolean(state, 3);
    std::uintptr_t popupFlag{};
    if (skipPopup) {
        std::uintptr_t manager{};
#if defined(__SWITCH__)
        std::uintptr_t slot{};
        const auto base = LuaRuntime::EngineModuleBase();
        if (!base || !engine_memory::ReadField(
                base, kGameManagerGlobalSlotOffset, &slot,
                engine_memory::EngineMemoryReadable) || !slot ||
            !engine_memory::ReadAt(slot, &manager,
                                  engine_memory::EngineMemoryReadable))
            return luaL_error(state, "Achievement popup manager is unavailable");
#else
        manager = g_AchievementNativeTest.manager;
#endif
        // Manager::ShowAchievement @0x3fa150 tests this byte before enqueuing.
        constexpr std::uintptr_t popupEnabledOffset = 0x36509;
        if (!manager || manager > UINTPTR_MAX - popupEnabledOffset)
            return luaL_error(state, "Achievement popup manager is unavailable");
        popupFlag = manager + popupEnabledOffset;
    }

    bool unlocked{};
    const bool restored = CallNativeUnlock(
        object, popupFlag, id, force,
        engine_call::AsFunction<NativeTryUnlock>(entry), &unlocked);
    if (!restored)
        return luaL_error(state, "Native achievement unlock flags are unavailable");
    if (unlocked) repentogon::DispatchAchievementUnlocked(id);
    lua_pushboolean(state, unlocked);
    return 1;
}

int UnlockCustomAchievement(lua_State* state, int id,
                            const xml_data::XmlRecord& record) {
    bool unlocked{};
    auto status = SessionAchievementState().Unlocked(SessionSaveFilePort(),
        Attribute(record, "name"), Attribute(record, "sourceid"), &unlocked);
    if (!status.ok()) return luaL_error(state, "Custom achievement state read failed (%d)",
                                        static_cast<int>(status.code()));
    if (unlocked) {
        lua_pushboolean(state, false);
        return 1;
    }
    const bool skipPopup = lua_isboolean(state, 3) && lua_toboolean(state, 3);
    const auto* hidden = record.FindAttribute("hidden");
    const bool visible = !hidden || hidden->value == "false";
    bool changed{};
    status = SessionAchievementState().Unlock(SessionSaveFilePort(), Attribute(record, "name"),
                                   Attribute(record, "sourceid"), &changed);
    if (!status.ok()) return luaL_error(state, "Custom achievement state write failed (%d)",
                                        static_cast<int>(status.code()));
    if (changed) TrackUnlockedAchievement(id);
    if (changed && !skipPopup && visible) {
        // Persistence succeeded first. The native overlay may be busy, in which
        // case Pump keeps this notification queued for the protected frame hook.
        static_cast<void>(QueueRepentogonAchievementNotification(id));
        if (PumpRepentogonAchievementNotifications(state) < 0) {
            // Pump has returned, so its std::string locals are already gone.
            // The error object is the only extra value on the Lua stack.
            repentogon::DispatchAchievementUnlocked(id);
            return lua_error(state);
        }
    }
    if (changed) repentogon::DispatchAchievementUnlocked(id);
    lua_pushboolean(state, changed);
    return 1;
}

using TrackerNodes=std::vector<completion_achievements::Node>;
std::string AchievementKey(const xml_data::XmlRecord& record) {
    std::string key(Attribute(record,"name"));key.push_back('\0');key+=Attribute(record,"sourceid");return key;
}
std::string_view Field(std::span<const xml_data::XmlAttribute> attributes,const char* name) {
    for(auto i=attributes.rbegin();i!=attributes.rend();++i)if(i->name==name)return i->value;
    return {};
}
bool Integer(std::string_view text,int& out) noexcept {
    if(text.empty())return false;
    const auto result=std::from_chars(text.data(),text.data()+text.size(),out);
    return result.ec==std::errc{} && result.ptr==text.data()+text.size();
}
int TrackerMark(std::string_view name) noexcept {
    constexpr std::pair<std::string_view,int> names[]={
        {"MOMS_HEART",0},{"ISAAC",1},{"SATAN",2},{"BOSS_RUSH",3},{"BLUE_BABY",4},
        {"LAMB",5},{"MEGA_SATAN",6},{"ULTRA_GREED",7},{"HUSH",9},{"ULTRA_GREEDIER",11},
        {"DELIRIUM",12},{"MOTHER",13},{"BEAST",14},{"MomsHeart",0},{"Isaac",1},{"Satan",2},
        {"BossRush",3},{"BlueBaby",4},{"???",4},{"????",4},{"Lamb",5},{"MegaSatan",6},
        {"UltraGreed",7},{"Greed",7},{"GREED",7},{"Hush",9},{"UltraGreedier",11},
        {"Greedier",11},{"GREEDIER",11},{"Delirium",12},{"Mother",13},{"Beast",14}};
    for(const auto& [key,value]:names)if(key==name)return value;
    return 0; // PC reversemarksenum[name] value-initializes missing keys.
}
bool TrackerCondition(completion_achievements::Node& node,
                      std::span<const xml_data::XmlAttribute> attributes,
                      std::string_view value) {
    int count=1;
    if(!Field(attributes,"count").empty() && (!Integer(Field(attributes,"count"),count)||count<1))return false;
    node.initial=1-count;
    const auto character=Field(attributes,"conditioncharacter");
    if(!character.empty()) {
        bool found{};
        for(std::size_t i=1;i<=xml_data::CountEntries(xml_data::XmlNodeType::Player);++i) {
            const auto* player=xml_data::FindEntryByOrder(xml_data::XmlNodeType::Player,static_cast<int>(i));
            if(player && Field(player->attributes,"name")==character){node.character=player->id;found=true;}
        }
        if(!found)return false;
    }
    const auto type=Field(attributes,"conditiontype");
    if(type=="completionmark") {node.mark=TrackerMark(value);return node.mark>=0;}
    if(type!="achievement" || value.empty())return false;
    std::size_t start{};
    while(start<value.size()) {
        const auto end=value.find(',',start);
        const auto token=value.substr(start,end==value.npos?value.size()-start:end-start);
        int id{};const xml_data::XmlRecord* dependency{};
        if(Integer(token,id))dependency=xml_data::FindEntryById(xml_data::XmlNodeType::Achievement,id);
        else {const std::string name(token);dependency=xml_data::FindAchievementByName(name.c_str());}
        if(!dependency)return false;
        node.dependencies.push_back(AchievementKey(*dependency));
        if(end==value.npos)break;
        start=end+1;if(start==value.size())return false;
    }
    if(node.dependencies.empty() || node.dependencies.size()>static_cast<std::size_t>(INT32_MAX))return false;
    const auto initial=std::int64_t(node.initial)-static_cast<std::int64_t>(node.dependencies.size()-1);
    if(initial<INT32_MIN)return false;
    node.initial=static_cast<std::int32_t>(initial);return true;
}
TrackerNodes BuildTrackerNodes() {
    TrackerNodes nodes;
    const auto count=xml_data::CountEntries(xml_data::XmlNodeType::Achievement);
    for(std::size_t i=1;i<=count;++i) {
        const auto* record=xml_data::FindEntryByOrder(xml_data::XmlNodeType::Achievement,static_cast<int>(i));
        if(!record || record->id<xml_data::kFirstCustomAchievementId ||
           !*Attribute(*record,"name") || !*Attribute(*record,"sourceid"))continue;
        completion_achievements::Node root;root.id=record->id;root.key=AchievementKey(*record);
        const auto* children=record->FindChildren("condition");
        if(children && !children->entries.empty()) {
            int countValue=1;
            const auto raw=Field(record->attributes,"count");
            bool valid=raw.empty() || (Integer(raw,countValue)&&countValue>0);
            for(const auto& child:children->entries) {
                completion_achievements::Node condition;
                condition.key=root.key;condition.key.append("\0condition\0",11);
                for(const char* field:{"conditiontype","conditionvalue","conditioncharacter"}) {
                    condition.key+=Field(child.attributes,field);condition.key.push_back('\0');
                }
                root.dependencies.push_back(condition.key);
                if(!TrackerCondition(condition,child.attributes,Field(child.attributes,"conditionvalue"))) {condition.mark=-1;condition.dependencies.clear();}
                nodes.push_back(std::move(condition));
            }
            const auto initial=2LL-countValue-static_cast<std::int64_t>(root.dependencies.size());
            if(!valid || initial<INT32_MIN){root.dependencies.clear();root.mark=-1;}
            else root.initial=static_cast<std::int32_t>(initial);
        // InitAchievs always overwrites the root conditionvalue with the child
        // dependency list, which is empty when no condition children exist.
        } else if(!TrackerCondition(root,record->attributes,{})) {root.mark=-1;root.dependencies.clear();}
        nodes.push_back(std::move(root));
    }
    return nodes;
}
bool TrackerEnabled() noexcept {
    return g_CompletionTrackerState && LuaRuntime::IsOnGameThread() &&
        RepentogonEnvironmentActive() && g_ExtendedCallbackDelivery;
}
void TrackerError(Status status) noexcept {
    if(status.ok())return;
    char text[96]{};const auto n=std::snprintf(text,sizeof(text),"Completion achievement tracker failed (%u)",static_cast<unsigned>(status.code()));
    if(n>0)LuaRuntime::RecordLuaErrorText(text,static_cast<std::size_t>(n));
}
int TrackerWritable(lua_State* state) {
    lua_settop(state,0);lua_rawgetp(state,LUA_REGISTRYINDEX,&g_CompletionPgdGetterKey);lua_call(state,0,1);
    const auto object=PersistentObject(state);std::uint8_t readonly{};
    if(!engine_memory::ReadField(object,1,&readonly,engine_memory::EngineMemoryReadable))
        return luaL_error(state,"Achievement tracker readonly flag unavailable");
    lua_pushboolean(state,!readonly);return 1;
}
bool TrackerCanWrite() noexcept {
    auto* state=g_CompletionTrackerState;const int top=lua_gettop(state);
    lua_pushcfunction(state,TrackerWritable);
    const int result=lua_pcall(state,0,1,0);
    const bool allowed=result==LUA_OK && lua_toboolean(state,-1);
    if(result!=LUA_OK)LuaRuntime::ReportCallbackError(state);
    lua_settop(state,top);return allowed;
}
int UnlockTracked(lua_State* state) {
    const int id=static_cast<int>(lua_tointeger(state,1));lua_settop(state,0);
    lua_rawgetp(state,LUA_REGISTRYINDEX,&g_CompletionPgdGetterKey);lua_call(state,0,1);lua_pushinteger(state,id);
    return RepentogonPersistentGameDataTryUnlock(state);
}
completion_achievements::Port TrackerPort() noexcept {
    return {nullptr,[](void*,int id,bool* value) noexcept {
        const auto* record=xml_data::FindEntryById(xml_data::XmlNodeType::Achievement,id);
        return record?SessionAchievementState().Unlocked(SessionSaveFilePort(),Attribute(*record,"name"),Attribute(*record,"sourceid"),value)
                     :Status{StatusCode::NotFound};
    },[](void*,int id) noexcept {
        auto* state=g_CompletionTrackerState;const int top=lua_gettop(state);
        lua_pushcfunction(state,UnlockTracked);lua_pushinteger(state,id);
        const int result=lua_pcall(state,1,1,0);
        if(result!=LUA_OK)LuaRuntime::ReportCallbackError(state);
        lua_settop(state,top);
        return result==LUA_OK?Status::Ok():Status{StatusCode::IoFailure};
    }};
}
void TrackUnlockedAchievement(int id) noexcept {
    if(!TrackerEnabled() || !TrackerCanWrite())return;
    const auto* record=xml_data::FindEntryById(xml_data::XmlNodeType::Achievement,id);
    if(!record)return;
    const auto key=AchievementKey(*record);const auto nodes=BuildTrackerNodes();
    TrackerError(g_CompletionTracker.Achievement(SessionSaveFilePort(),nodes,key,TrackerPort()));
}
}

void ResetRepentogonAchievementState() noexcept {
    SessionAchievementState().Reset();
    g_CompletionTracker.Reset();g_CompletionTrackerState=nullptr;
    ResetRepentogonAchievementNotifications();
}
void PrepareRepentogonCompletionTracker(lua_State* state) noexcept {
    if(g_CompletionTrackerState!=state)g_CompletionTracker.Reset();
    if(!state){g_CompletionTrackerState=nullptr;return;}
    // Cache the registered engine facade, rather than consulting a mod-replaced
    // global when a native completion arrives later. Registry ownership is VM-local.
    lua_getglobal(state,"Isaac");lua_getfield(state,-1,"GetPersistentGameData");
    if(!lua_isfunction(state,-1))luaL_error(state,"Achievement tracker PGD getter unavailable");
    lua_rawsetp(state,LUA_REGISTRYINDEX,&g_CompletionPgdGetterKey);lua_pop(state,1);
    g_CompletionTrackerState=state;
}
void RepentogonTrackCompletionMark(void*,int mark,int player) noexcept {
    if(!TrackerEnabled() || mark<0 || mark>=15 || player< -1 || !TrackerCanWrite())return;
    const auto nodes=BuildTrackerNodes();
    TrackerError(g_CompletionTracker.Mark(SessionSaveFilePort(),nodes,mark,player,TrackerPort()));
}
#if !defined(__SWITCH__)
void SetRepentogonAchievementNativeTestBindings(RepentogonAchievementNativeTestBindings value) noexcept {
    g_AchievementNativeTest = value;
    g_UnlockedEntry = {};
    g_TryUnlockEntry = {};
}
#endif

int RepentogonPersistentGameDataUnlocked(lua_State* state) {
    const auto object = PersistentObject(state);
    const int id = static_cast<int>(luaL_checkinteger(state, 2));
    if (id >= kFirstOnlineSecret && id <= 640) {
        bool unlocked{};
        const auto status = ReadOnlineSecret(id, &unlocked);
        if (!status.ok()) return luaL_error(state, "Online achievement read failed (%d)",
                                            static_cast<int>(status.code()));
        lua_pushboolean(state, unlocked);
        return 1;
    }
    if (id < xml_data::kFirstCustomAchievementId) {
        const auto entry = api100_native::Resolve(state,
            {kPersistentGameDataUnlockedOffset, kPersistentGameDataUnlockedExpectedBytes.data()},
            g_UnlockedEntry
#if !defined(__SWITCH__)
            , g_AchievementNativeTest.unlocked
#endif
        );
        const auto call = engine_call::AsFunction<bool (*)(std::uintptr_t, int)>(entry);
        lua_pushboolean(state, call(object, id));
        return 1;
    }
    const auto* record = xml_data::FindEntryById(xml_data::XmlNodeType::Achievement, id);
    bool unlocked{};
    if (record) {
        const auto status = SessionAchievementState().Unlocked(SessionSaveFilePort(),
            Attribute(*record, "name"), Attribute(*record, "sourceid"), &unlocked);
        if (!status.ok()) return luaL_error(state, "Custom achievement state read failed (%d)",
                                            static_cast<int>(status.code()));
    }
    lua_pushboolean(state, unlocked);
    return 1;
}

int RepentogonPersistentGameDataTryUnlock(lua_State* state) {
    const auto object = PersistentObject(state);
    const int id = static_cast<int>(luaL_checkinteger(state, 2));
    if (id <= 0 || (id > 637 && id < xml_data::kFirstCustomAchievementId)) {
        lua_pushboolean(state, false);
        return 1;
    }
    if (id < xml_data::kFirstCustomAchievementId) {
        return UnlockNativeAchievement(state, object, id, false);
    }
    const auto* record = xml_data::FindEntryById(xml_data::XmlNodeType::Achievement, id);
    std::uint8_t readonly{};
    if (!engine_memory::ReadField(object, 1, &readonly, engine_memory::EngineMemoryReadable))
        return luaL_error(state, "PersistentGameData readonly flag is unavailable");
    if (!record || readonly) {
        lua_pushboolean(state, false);
        return 1;
    }
    return UnlockCustomAchievement(state, id, *record);
}

int RepentogonPersistentGameDataUnlock(lua_State* state) {
    const auto object = PersistentObject(state);
    const int id = static_cast<int>(luaL_checkinteger(state, 2));
    if (id >= 1 && id <= 637) {
        return UnlockNativeAchievement(state, object, id, true);
    }
    if (id < xml_data::kFirstCustomAchievementId) {
        lua_pushboolean(state, false);
        return 1;
    }
    const auto* record = xml_data::FindEntryById(xml_data::XmlNodeType::Achievement, id);
    if (!record) {
        lua_pushboolean(state, false);
        return 1;
    }

    return UnlockCustomAchievement(state, id, *record);
}

int RepentogonPersistentGameDataGetEventCounter(lua_State* state) {
    const auto object = PersistentObject(state);
    lua_Integer requested = 0;
    if (lua_gettop(state) != 2 || !IntegerArgumentAt(state, 2, &requested) ||
        requested < 0 || static_cast<std::uint64_t>(requested) > kEventCounterMax)
        return luaL_argerror(state, 2, "EventCounter must be between 0 and 522");
    std::int32_t value = 0;
    if (!engine_memory::ReadField(
            object,
            kPersistentGameDataCounterOffset + static_cast<std::uintptr_t>(requested) * 4,
            &value, engine_memory::EngineMemoryReadable))
        return luaL_error(state, "PersistentGameData event counter is not readable");
    lua_pushinteger(state, value);
    return 1;
}

int RepentogonPersistentGameDataIsItemInCollection(lua_State* state) {
    const auto object = PersistentObject(state);
    lua_Integer requested = 0;
    if (lua_gettop(state) != 2 || !IntegerArgumentAt(state, 2, &requested) ||
        requested < 0 || static_cast<std::uint64_t>(requested) > kCollectibleMax)
        return luaL_argerror(state, 2, "CollectibleType must be between 0 and 732");
    std::uint8_t present = 0;
    if (!engine_memory::ReadField(
            object,
            kPersistentGameDataCollectionOffset + static_cast<std::uintptr_t>(requested),
            &present, engine_memory::EngineMemoryReadable))
        return luaL_error(state, "PersistentGameData collection is not readable");
    lua_pushboolean(state, requested != 0 && present != 0);
    return 1;
}
}
