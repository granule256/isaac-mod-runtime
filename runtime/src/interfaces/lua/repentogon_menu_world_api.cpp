#include "interfaces/lua/repentogon_menu_world_api.hpp"

#include "infrastructure/call/engine_call_access.hpp"
#include "infrastructure/memory/engine_field_access.hpp"
#include "interfaces/lua/owner_binding.hpp"
#include "interfaces/lua/remaining_api.hpp"
#include "interfaces/lua/repentogon_callbacks.hpp"
#include "interfaces/lua/repentogon_color_modifier_api.hpp"
#include "interfaces/lua/repentogon_entity_config_api.hpp"
#include "interfaces/lua/api100_native.hpp"
#include "interfaces/lua/sprite_api.hpp"
#include "interfaces/lua/vector_api.hpp"
#include "lua_object_handles.hpp"
#include "lua_runtime.hpp"
#include "runtime_constants.hpp"
#include "room_descriptor_layout.hpp"
#include "interfaces/lua/json_api.hpp"
#include "ports/save_file_port.hpp"
#include "program/xml_data_store.hpp"
#include "interfaces/lua/repentogon_persistent_api.hpp"

#include <array>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <limits>
#include <map>
#include <memory>
#include <new>
#include <set>
#include <string>
#include <string_view>

extern "C" {
#include "lauxlib.h"
}

namespace isaac::runtime {
namespace {

// All offsets below were independently checked against the pinned Switch NRO
// (build ID 91C73FDD575061318D68886316AFEAC72388B2AB).
constexpr std::uintptr_t kMenuManagerSlot = 0xAAD1B0;
constexpr std::uintptr_t kMenuManagerState = 0x38;
constexpr std::uintptr_t kMenuManagerViewPosition = 0x3C;
// MenuManager::Init loads MenuShadow.anm2 into the ANM2 at this offset.
constexpr std::uintptr_t kMenuManagerShadowSprite = 0x48;
char g_CustomActiveMenuKey{};
constexpr std::uintptr_t kMenuManagerViewPositionSet = 0x1AFF08;
constexpr std::uintptr_t kMenuSavePage = 0x7D8;
constexpr std::uintptr_t kMenuSaveDeletePopupSprite = 0x6E0;
constexpr std::uintptr_t kMenuGamePage = 0x813A0;
// Menu_Game::Update reads the selected row and Render draws the ANM2.
constexpr std::uintptr_t kMenuGameSelectedElement = 0x4;
constexpr std::uintptr_t kMenuGameSprite = 0x10;
constexpr std::uintptr_t kMenuGameContinueWidgetSprite = 0x168;
constexpr std::uintptr_t kMenuCollectionPage = 0x1A3DA8;
constexpr std::uintptr_t kMenuCollectionSelectedPage = 0x04;
constexpr std::uintptr_t kMenuCollectionSelectedElement = 0x10;

constexpr std::uintptr_t kGameRoomTransition = 0x25810;
constexpr std::uintptr_t kRoomTransitionVersusSprite = 0x48;
constexpr std::uintptr_t kRoomTransitionRoomIndex = 0x14;
constexpr std::uintptr_t kRoomTransitionBossIntroFlag = 0x3E8;
constexpr std::uintptr_t kGameStartingRoomIndex = 0x21514;
constexpr std::uintptr_t kGameAmbush = 0x26FAA8;
constexpr std::uintptr_t kAmbushCurrentWave = 0x3C;
// LoadConfig @ 0x42813c parses progressAnm2, loaded into this ANM2 @ 0x4285f0.
constexpr std::uintptr_t kNightmareProgressBarSprite = 0x2E8;
// NightmareScene::Render +0x84 forms this ANM2 and reads its animation state.
constexpr std::uintptr_t kNightmareBackgroundSprite = 0x38;
// Game::Render forms this PauseScreen; Show/Update write its leading state.
constexpr std::uintptr_t kGamePauseScreen = 0x1AE128;
// PauseScreen::ProcessInput changes the highlighted menu row at 0x431830.
constexpr std::uintptr_t kPauseSelectedElement = 0x8;
constexpr std::uintptr_t kPauseMainSprite = 0x30;
constexpr std::uintptr_t kPauseStatsSprite = 0x188;
// PauseScreen::Render uses the My Stuff ANM2 at 0x433138.
constexpr std::uintptr_t kPauseMyStuffSprite = 0x2E0;
// PauseScreen::Render forms the widget offset from (8 << 16) | 0xB90.
constexpr std::uintptr_t kPauseCompletionSprite = 0x80B90 + 8;
constexpr std::uintptr_t kCompletionCounterId = 0x439844;
constexpr std::array<std::uint8_t, 16> kCompletionCounterIdGuard = {
    0x3f,0xa0,0x00,0x71,0x6d,0x00,0x00,0x54,
    0xe0,0x03,0x1f,0x2a,0xc0,0x03,0x5f,0xd6,
};
api100_native::Cache g_CompletionCounterIdCache{};

using CompletionMap = std::map<std::string, completion_marks::Marks, std::less<>>;
constexpr std::size_t kCompletionFileLimit = 1024 * 1024;
constexpr std::size_t kCompletionKeyLimit = 4096;
struct CompletionOwner {
    CompletionMap marks;
    std::set<std::string, std::less<>> checkedNames;
    ISaveFilePort* files{};
    unsigned slot{};
    std::uint64_t generation{};
    bool loaded{}, dirty{};
    Status status{};
} g_CompletionOwner;

struct CompletionIdentity {
    std::array<char, kCompletionKeyLimit> key{};
    std::size_t size{};
    bool tainted{};
    std::string_view rawName;
    std::string_view View() const noexcept { return {key.data(), size}; }
};

std::string_view Attribute(const xml_data::XmlRecord& record, const char* name) noexcept {
    const auto* value = record.FindAttribute(name);
    return value ? std::string_view(value->value) : std::string_view{};
}

Status CompletionIdentityFor(int player, CompletionIdentity& out,
                             bool translated = false,
                             std::string_view alternate = {}) noexcept {
    using namespace xml_data;
    if (player <= 40) return Status{StatusCode::InvalidArgument};
    const auto* record = FindEntryById(XmlNodeType::Player, player);
    if (!record) return Status{StatusCode::NotFound};
    const auto parent = Attribute(*record, "completionparent");
    if (!parent.empty()) {
        const auto source = Attribute(*record, "sourceid");
        const XmlRecord* local{};
        const XmlRecord* global{};
        for (std::size_t order = 1; order <= CountEntries(XmlNodeType::Player); ++order) {
            const auto* candidate = FindEntryByOrder(XmlNodeType::Player, static_cast<int>(order));
            if (!candidate || (Attribute(*candidate, "name") != parent &&
                Attribute(*candidate, "untranslatedname") != parent)) continue;
            global = candidate;
            if (Attribute(*candidate, "sourceid") == source) local = candidate;
        }
        if (local || global) record = local ? local : global;
    }
    const auto source = Attribute(*record, "sourceid");
    auto name = Attribute(*record, translated ? "name" : "untranslatedname");
    if (name.empty()) name = Attribute(*record, "name");
    out.rawName = name;
    if (!alternate.empty()) name = alternate;
    out.tainted = record->FindAttribute("bskinparent") != nullptr;
    const std::string_view suffix = out.tainted ? "-Tainted-" : "";
    if (name.empty() || source.find('\0') != source.npos || name.find('\0') != name.npos ||
        source.size() + 1 + name.size() + suffix.size() > out.key.size())
        return Status{StatusCode::InvalidArgument};
    auto append = [&](std::string_view part) {
        if (!part.empty()) std::memcpy(out.key.data() + out.size, part.data(), part.size());
        out.size += part.size();
    };
    append(source); append("-"); append(name); append(suffix);
    return Status::Ok();
}

Status CompletionSession(ISaveFilePort** files, unsigned* slot) noexcept {
    if (!LuaRuntime::IsOnGameThread()) return Status{StatusCode::InvalidState};
    *files = SessionSaveFilePort();
    if (!*files) return Status{StatusCode::Unsupported};
    auto result = (*files)->GetSaveSlot(slot);
    if (!result.ok()) return result;
    if (*slot > 3) return Status{StatusCode::InvalidState};
    if (*slot == 0) *slot = 1;
    return Status::Ok();
}

void CompletionFile(unsigned slot, char (&path)[32]) noexcept {
    std::snprintf(path, sizeof(path), "completionmarks%u.json", slot);
}

// Reuse the existing JSON implementation in a short-lived parsing VM. Mods
// cannot replace its functions/metatables. No VM is created on cached reads or
// writes; only a file load decodes JSON. The temporary table is not a store.
int DecodeCompletionFile(lua_State* state) {
    auto* parsed = static_cast<CompletionMap*>(lua_touserdata(state, 2));
    RegisterJsonModule(state);
    lua_getglobal(state, "json"); lua_getfield(state, -1, "decode");
    lua_pushvalue(state, 1); lua_call(state, 1, 1);
    if (!lua_istable(state, -1)) return luaL_error(state, "Invalid completion file");
    lua_getfield(state, -1, "CompletionMarks");
    if (!lua_istable(state, -1)) return luaL_error(state, "Missing CompletionMarks");
    lua_pushnil(state);
    while (lua_next(state, -2)) {
        std::size_t size{};
        const auto* key = lua_type(state, -2) == LUA_TSTRING
            ? lua_tolstring(state, -2, &size) : nullptr;
        if (!key || size == 0 || size > kCompletionKeyLimit ||
            std::memchr(key, 0, size) || !lua_istable(state, -1) ||
            lua_rawlen(state, -1) != 15 || parsed->size() >= 4096)
            return luaL_error(state, "Invalid completion record");
        completion_marks::Marks marks{};
        for (int index = 1; index <= 15; ++index) {
            lua_rawgeti(state, -1, index);
            const auto value = lua_tointeger(state, -1);
            if (!lua_isinteger(state, -1) || value < 0 || value > 2)
                return luaL_error(state, "Invalid completion value");
            marks[index - 1] = static_cast<std::int32_t>(value);
            lua_pop(state, 1);
        }
        (*parsed)[std::string(key, size)] = marks;
        lua_pop(state, 1);
    }
    return 0;
}

Status LoadCompletionOwner(ISaveFilePort* files, unsigned slot) noexcept {
    auto& owner = g_CompletionOwner;
    if (owner.loaded && owner.files == files && owner.slot == slot) return owner.status;
    // A failed save or an interrupted record transaction must not be silently
    // discarded by a reentrant read from another slot/profile.
    if (owner.dirty) return Status{StatusCode::InvalidState};
    owner.marks.clear(); owner.checkedNames.clear(); owner.files = files; owner.slot = slot;
    owner.loaded = true; ++owner.generation;
    char path[32]{}; CompletionFile(slot, path);
    std::size_t capacity{};
    owner.status = files->GetSize(path, &capacity);
    if (owner.status.code() == StatusCode::NotFound) return owner.status = Status::Ok();
    if (owner.status.code() == StatusCode::Unsupported) capacity = kCompletionFileLimit;
    else if (!owner.status.ok()) return owner.status;
    if (capacity > kCompletionFileLimit) return owner.status = Status{StatusCode::CapacityExceeded};
    if (capacity == 0) return owner.status = Status{StatusCode::Corrupted};
    std::unique_ptr<char[]> bytes(new (std::nothrow) char[capacity]);
    if (!bytes) return owner.status = Status{StatusCode::CapacityExceeded};
    std::size_t size{};
    owner.status = files->Read(path, bytes.get(), capacity, &size);
    if (owner.status.code() == StatusCode::NotFound) return owner.status = Status::Ok();
    if (!owner.status.ok()) return owner.status;
    if (size > capacity) return owner.status = Status{StatusCode::Corrupted};
    auto* state = luaL_newstate();
    if (!state) return owner.status = Status{StatusCode::CapacityExceeded};
    CompletionMap parsed;
    lua_pushcfunction(state, DecodeCompletionFile);
    lua_pushlstring(state, bytes.get(), size); lua_pushlightuserdata(state, &parsed);
    const auto result = lua_pcall(state, 2, 0, 0);
    lua_close(state);
    if (result != LUA_OK) return owner.status = Status{StatusCode::Corrupted};
    owner.marks = std::move(parsed);
    return owner.status = Status::Ok();
}

bool TranslateCompletionName(int language, const char* key, char* out, std::size_t* size) noexcept;

CompletionMap::const_iterator FindCompletion(const CompletionIdentity& identity, int player) noexcept {
    auto& owner = g_CompletionOwner;
    auto& marks = owner.marks;
    auto found = marks.find(identity.View());
    // Existing translated-name progress is readable until the next mutation
    // writes its stable raw-name key. Keep old entries so no progress is lost.
    if (found == marks.end()) {
        CompletionIdentity translated;
        if (CompletionIdentityFor(player, translated, true).ok()) found = marks.find(translated.View());
    }
    if (found == marks.end() && !marks.empty() && !identity.rawName.empty() &&
        identity.rawName.front() == '#' && owner.checkedNames.find(identity.View()) == owner.checkedNames.end()) {
        owner.checkedNames.emplace(identity.View());
        // PC TryImportNonLocalizedCompletionData probes all 14 languages.
        for (int language = 0; language <= 13; ++language) {
            std::array<char, kCompletionKeyLimit> name{}; std::size_t size{};
            if (!TranslateCompletionName(language, identity.rawName.data() + 1, name.data(), &size)) continue;
            CompletionIdentity translated;
            if (!CompletionIdentityFor(player, translated, false, {name.data(), size}).ok()) continue;
            found = marks.find(translated.View());
            if (found != marks.end()) break;
        }
    }
    if (found != marks.end() && found->first != identity.View() && marks.size() < 4096) {
        // Copy durable legacy progress into the SAME owner, as PC does. This
        // is not new progress/dirty data; the legacy key remains on disk until
        // the next normal save persists both keys.
        found = marks.emplace(std::string(identity.View()), found->second).first;
    }
    return found;
}

Status SaveCompletionOwner() noexcept {
    auto& owner = g_CompletionOwner;
    std::string bytes = "{\"CompletionMarks\":{";
    bool first = true;
    constexpr char hex[] = "0123456789abcdef";
    for (const auto& entry : owner.marks) {
        if (!first) bytes += ',';
        first = false; bytes += '"';
        for (unsigned char character : entry.first) {
            if (character == '"' || character == '\\') { bytes += '\\'; bytes += character; }
            else if (character < 32) {
                bytes += "\\u00"; bytes += hex[character >> 4]; bytes += hex[character & 15];
            } else bytes += character;
        }
        bytes += "\":[";
        for (std::size_t i = 0; i < entry.second.size(); ++i) {
            if (i) bytes += ',';
            bytes += static_cast<char>('0' + entry.second[i]);
        }
        bytes += ']';
        if (bytes.size() + 3 > kCompletionFileLimit) return Status{StatusCode::CapacityExceeded};
    }
    bytes += "}}\n";
    char path[32]{}; CompletionFile(owner.slot, path);
    const auto result = owner.files->Write(path, bytes);
    if (result.ok()) owner.dirty = false;
    return result;
}

constexpr std::array<std::int32_t, 12> kRenderedCompletionMarks = {
    12, 0, 1, 2, 3, 4, 5, 6, 7, 9, 13, 14};

[[nodiscard]] int CompletionMarkIndex(const char* key) noexcept {
    if (std::strcmp(key, "MOMS_HEART") == 0 ||
        std::strcmp(key, "MomsHeart") == 0)
        return 0;
    if (std::strcmp(key, "ISAAC") == 0 || std::strcmp(key, "Isaac") == 0)
        return 1;
    if (std::strcmp(key, "SATAN") == 0 || std::strcmp(key, "Satan") == 0)
        return 2;
    if (std::strcmp(key, "BOSS_RUSH") == 0 ||
        std::strcmp(key, "BossRush") == 0)
        return 3;
    if (std::strcmp(key, "BLUE_BABY") == 0 ||
        std::strcmp(key, "BlueBaby") == 0 ||
        std::strcmp(key, "???") == 0 || std::strcmp(key, "????") == 0)
        return 4;
    if (std::strcmp(key, "LAMB") == 0 || std::strcmp(key, "Lamb") == 0)
        return 5;
    if (std::strcmp(key, "MEGA_SATAN") == 0 ||
        std::strcmp(key, "MegaSatan") == 0)
        return 6;
    if (std::strcmp(key, "ULTRA_GREED") == 0 ||
        std::strcmp(key, "UltraGreed") == 0 ||
        std::strcmp(key, "Greed") == 0 || std::strcmp(key, "GREED") == 0)
        return 7;
    if (std::strcmp(key, "HUSH") == 0 || std::strcmp(key, "Hush") == 0)
        return 9;
    if (std::strcmp(key, "ULTRA_GREEDIER") == 0 ||
        std::strcmp(key, "UltraGreedier") == 0 ||
        std::strcmp(key, "GREEDIER") == 0 ||
        std::strcmp(key, "Greedier") == 0)
        return 11;
    if (std::strcmp(key, "DELIRIUM") == 0 ||
        std::strcmp(key, "Delirium") == 0)
        return 12;
    if (std::strcmp(key, "MOTHER") == 0 || std::strcmp(key, "Mother") == 0)
        return 13;
    if (std::strcmp(key, "BEAST") == 0 || std::strcmp(key, "Beast") == 0)
        return 14;
    return -1;
}

constexpr std::uintptr_t kRoomDescriptorDimension = 0x0C;
constexpr std::uintptr_t kRoomDescriptorTaintedKeeperCoinSpawns = 0x5E;

constexpr std::int32_t kMinimumMainMenu = 1;
constexpr std::int32_t kMaximumMainMenu = 22;

constexpr std::uintptr_t kStartBossIntroOffset = 0x4984c4;
constexpr std::array<std::uint8_t, 16> kStartBossIntroGuard = {
    0xff, 0x03, 0x03, 0xd1, 0xe8, 0x2b, 0x00, 0xfd,
    0xfd, 0x7b, 0x06, 0xa9, 0xfd, 0x83, 0x01, 0x91,
};
api100_native::Cache g_StartBossIntroCache{};

#if defined(__SWITCH__)
constexpr std::array<std::uint8_t, 16> kIsRenderingBossIntroGuard = {
    0x08, 0xA0, 0x4F, 0x39, 0xA8, 0x00, 0x00, 0x34,
    0x08, 0x00, 0x40, 0xB9, 0x1F, 0x09, 0x00, 0x71,
};
#else
RepentogonMenuWorldNativeTestBindings g_TestBindings{};
#endif

struct Vector2 {
    float x{};
    float y{};
};

[[nodiscard]] std::uintptr_t TryReadSingleton(std::uintptr_t slotOffset) noexcept {
    const auto base = LuaRuntime::EngineModuleBase();
    std::uintptr_t slot{};
    std::uintptr_t object{};
    if (base == 0 || base > UINTPTR_MAX - slotOffset ||
        !engine_memory::ReadField(base, slotOffset, &slot,
                                  engine_memory::EngineMemoryReadable) ||
        slot == 0 ||
        !engine_memory::ReadAt(slot, &object,
                               engine_memory::EngineMemoryReadable) ||
        object == 0) {
        return 0;
    }
    return object;
}

[[nodiscard]] std::uintptr_t TryCurrentGame() noexcept {
    const auto slot = LuaRuntime::GameOwnerSlot();
    std::uintptr_t ownerSlot{};
    std::uintptr_t game{};
    if (slot == 0 ||
        !engine_memory::ReadAt(slot, &ownerSlot,
                               engine_memory::EngineMemoryReadable) ||
        ownerSlot == 0 ||
        !engine_memory::ReadAt(ownerSlot, &game,
                               engine_memory::EngineMemoryReadable)) {
        return 0;
    }
    return game;
}

void RequireGameThread(lua_State* state, const char* api) {
    if (!LuaRuntime::IsOnGameThread()) {
        luaL_error(state, "%s requires the game thread", api);
    }
}

void RequireNoArguments(lua_State* state, const char* api) {
    if (lua_gettop(state) != 0) {
        luaL_error(state, "%s accepts no arguments", api);
    }
}

[[nodiscard]] std::uintptr_t RequireGame(lua_State* state) {
    const auto game = TryCurrentGame();
    if (game == 0) {
        luaL_error(state, "Game is unavailable");
    }
    return game;
}

[[nodiscard]] std::uintptr_t RequireMenuManager(lua_State* state) {
    const auto menu = TryReadSingleton(kMenuManagerSlot);
    if (menu == 0) {
        luaL_error(state, "MenuManager is unavailable");
    }
    return menu;
}

[[nodiscard]] std::uintptr_t RequireManager(lua_State* state) {
    const auto manager = TryReadSingleton(kGameManagerGlobalSlotOffset);
    if (manager == 0) {
        luaL_error(state, "Manager is unavailable");
    }
    return manager;
}

template <class T>
[[nodiscard]] T ReadField(lua_State* state, std::uintptr_t object,
                          std::uintptr_t offset, const char* message) {
    T value{};
    if (!engine_memory::ReadField(object, offset, &value,
                                  engine_memory::EngineMemoryReadable)) {
        luaL_error(state, "%s", message);
    }
    return value;
}

[[nodiscard]] std::uintptr_t RequireRoomTransition(lua_State* state) {
    const auto game = RequireGame(state);
    if (game > UINTPTR_MAX - kGameRoomTransition) {
        luaL_error(state, "RoomTransition is unavailable");
    }
    const auto transition = game + kGameRoomTransition;
    if (!engine_memory::EngineMemoryReadable(
            transition, kRoomTransitionBossIntroFlag + sizeof(std::uint8_t))) {
        luaL_error(state, "RoomTransition is unavailable");
    }
    return transition;
}

void PushSceneSprite(lua_State* state, std::uintptr_t sprite,
                     const char* api) {
    if (sprite == 0 ||
        !engine_memory::EngineMemoryReadable(sprite, kSpriteObjectSize)) {
        luaL_error(state, "%s sprite is unavailable", api);
    }
    if (!repentogon::HasSpriteValidator()) {
        luaL_error(state, "%s sprite lifetime validation is unavailable", api);
    }
    if (!repentogon::CallbackSpriteAlive(sprite)) {
        luaL_error(state, "%s sprite owner is no longer alive", api);
    }
    PushCallbackSpriteHandle(state, sprite, LUA_NOREF);
    if (lua_isnil(state, -1)) {
        luaL_error(state, "%s sprite owner is no longer alive", api);
    }
}

void CreateGlobalOwnerTable(lua_State* state, const char* owner) {
    lua_getglobal(state, owner);
    if (!lua_istable(state, -1)) {
        lua_pop(state, 1);
        lua_newtable(state);
    }
    static_cast<void>(AttachOwnerMethods(state, owner, nullptr, 0));
    lua_setglobal(state, owner);
}

}  // namespace

int RepentogonMenuManagerGetActiveMenu(lua_State* state) {
    RequireGameThread(state, "MenuManager.GetActiveMenu");
    // Upstream ignores the argument stack, including a colon-call's self.
    const auto menu = RequireMenuManager(state);
    const auto current = ReadField<std::int32_t>(
        state, menu, kMenuManagerState, "MenuManager state is unavailable");
    if (current == 0) {
        lua_rawgetp(state, LUA_REGISTRYINDEX, &g_CustomActiveMenuKey);
        const auto requested = lua_tointeger(state, -1);
        lua_pop(state, 1);
        lua_pushinteger(state, requested);
    } else {
        lua_pushnil(state);
        lua_rawsetp(state, LUA_REGISTRYINDEX, &g_CustomActiveMenuKey);
        lua_pushinteger(state, current);
    }
    return 1;
}

int RepentogonMenuManagerSetActiveMenu(lua_State* state) {
    RequireGameThread(state, "MenuManager.SetActiveMenu");
    const auto menu = RequireMenuManager(state);
    const auto target = static_cast<std::int32_t>(luaL_checkinteger(state, 1));
    const bool native = target >= kMinimumMainMenu && target <= kMaximumMainMenu;
    const std::int32_t current = native ? target : 0;
    if (!engine_memory::WriteField(menu, kMenuManagerState, current,
                                   engine_memory::EngineMemoryWritable)) {
        return luaL_error(state, "MenuManager state is not writable");
    }
    if (native) lua_pushnil(state);
    else lua_pushinteger(state, target);
    lua_rawsetp(state, LUA_REGISTRYINDEX, &g_CustomActiveMenuKey);
    return 1;
}

int RepentogonMenuManagerGetShadowSprite(lua_State* state) {
    RequireGameThread(state, "MenuManager.GetShadowSprite");
    const auto menu = RequireMenuManager(state);
    PushSceneSprite(state, menu + kMenuManagerShadowSprite,
                    "MenuManager.GetShadowSprite");
    return 1;
}

int RepentogonMenuManagerIsActive(lua_State* state) {
    RequireGameThread(state, "MenuManager.IsActive");
    RequireNoArguments(state, "MenuManager.IsActive");
    lua_pushboolean(state, TryReadSingleton(kMenuManagerSlot) != 0);
    return 1;
}

int RepentogonMenuManagerGetViewPosition(lua_State* state) {
    RequireGameThread(state, "MenuManager.GetViewPosition");
    const auto menu = RequireMenuManager(state);
    const auto position = ReadField<Vector2>(
        state, menu, kMenuManagerViewPosition,
        "MenuManager view position is unavailable");
    PushLuaVector(state, position.x, position.y);
    return 1;
}

int RepentogonCollectionMenuGetSelectedPage(lua_State* state) {
    RequireGameThread(state, "CollectionMenu.GetSelectedPage");
    RequireNoArguments(state, "CollectionMenu.GetSelectedPage");
    const auto menu = RequireMenuManager(state);
    lua_pushinteger(
        state,
        static_cast<lua_Integer>(ReadField<std::int32_t>(
            state, menu, kMenuCollectionPage + kMenuCollectionSelectedPage,
            "CollectionMenu selected page is unavailable")));
    return 1;
}

int RepentogonCollectionMenuGetSelectedElement(lua_State* state) {
    RequireGameThread(state, "CollectionMenu.GetSelectedElement");
    RequireNoArguments(state, "CollectionMenu.GetSelectedElement");
    const auto menu = RequireMenuManager(state);
    lua_pushinteger(
        state,
        static_cast<lua_Integer>(ReadField<std::int32_t>(
            state, menu, kMenuCollectionPage + kMenuCollectionSelectedElement,
            "CollectionMenu selected element is unavailable")));
    return 1;
}

int RepentogonSaveMenuGetDeletePopupSprite(lua_State* state) {
    RequireGameThread(state, "SaveMenu.GetDeletePopupSprite");
    RequireNoArguments(state, "SaveMenu.GetDeletePopupSprite");
    const auto menu = RequireMenuManager(state);
    PushSceneSprite(state,
                    menu + kMenuSavePage + kMenuSaveDeletePopupSprite,
                    "SaveMenu.GetDeletePopupSprite");
    return 1;
}

int RepentogonMainMenuGetContinueWidgetSprite(lua_State* state) {
    RequireGameThread(state, "MainMenu.GetContinueWidgetSprite");
    RequireNoArguments(state, "MainMenu.GetContinueWidgetSprite");
    const auto menu = RequireMenuManager(state);
    PushSceneSprite(state,
                    menu + kMenuGamePage + kMenuGameContinueWidgetSprite,
                    "MainMenu.GetContinueWidgetSprite");
    return 1;
}

int RepentogonMainMenuGetGameMenuSprite(lua_State* state) {
    RequireGameThread(state, "MainMenu.GetGameMenuSprite");
    const auto menu = RequireMenuManager(state);
    PushSceneSprite(state, menu + kMenuGamePage + kMenuGameSprite,
                    "MainMenu.GetGameMenuSprite");
    return 1;
}

int RepentogonMainMenuGetSelectedElement(lua_State* state) {
    RequireGameThread(state, "MainMenu.GetSelectedElement");
    lua_pushinteger(state, ReadField<std::int32_t>(state, RequireMenuManager(state),
        kMenuGamePage + kMenuGameSelectedElement, "MainMenu selection is unavailable"));
    return 1;
}

int RepentogonMainMenuSetSelectedElement(lua_State* state) {
    RequireGameThread(state, "MainMenu.SetSelectedElement");
    const auto value = static_cast<std::int32_t>(luaL_checkinteger(state, 1));
    if (!engine_memory::WriteField(RequireMenuManager(state),
            kMenuGamePage + kMenuGameSelectedElement, value,
            engine_memory::EngineMemoryWritable)) {
        return luaL_error(state, "MainMenu selection is not writable");
    }
    return 0;
}

int RepentogonMenuManagerSetViewPosition(lua_State* state) {
    RequireGameThread(state, "MenuManager.SetViewPosition");
    const auto* position = RequireVectorArgument(state, 1);
    if (!position) return luaL_argerror(state, 1, "Vector expected");
    if (!engine_memory::WriteField(RequireMenuManager(state),
            kMenuManagerViewPosition, Vector2{position->x, position->y},
            engine_memory::EngineMemoryWritable)) {
        return luaL_error(state, "MenuManager view position is not writable");
    }
    return 0;
}

// MenuManager::SetColorModifier uses the same three packed float states as Game.
int RepentogonMenuGetCurrentColorModifier(lua_State* state) {
    RequireGameThread(state, "MenuManager.GetCurrentColorModifier");
    return PushRepentogonColorModifierSnapshot(state, RequireMenuManager(state), 0x1aff94);
}

int RepentogonMenuGetTargetColorModifier(lua_State* state) {
    RequireGameThread(state, "MenuManager.GetTargetColorModifier");
    return PushRepentogonColorModifierSnapshot(state, RequireMenuManager(state), 0x1affac);
}

int RepentogonMenuGetColorModifierLerpAmount(lua_State* state) {
    RequireGameThread(state, "MenuManager.GetColorModifierLerpAmount");
    return PushRepentogonColorModifierSnapshot(state, RequireMenuManager(state), 0x1affc4);
}

int RepentogonWorldToMenuPosition(lua_State* state) {
    RequireGameThread(state, "Isaac.WorldToMenuPosition");
    if (lua_gettop(state) != 2) {
        luaL_error(state,
                   "Isaac.WorldToMenuPosition expects menu id and position");
    }
    const auto rawMenuId = static_cast<std::int32_t>(luaL_checkinteger(state, 1));
    if (rawMenuId < kMinimumMainMenu || rawMenuId > kMaximumMainMenu) {
        luaL_error(state, "Invalid Menu Id %d",
                   static_cast<int>(rawMenuId));
    }
    const auto menuId = static_cast<std::uint32_t>(rawMenuId);
    const auto* position = RequireVectorArgument(state, 2);
    if (position == nullptr) {
        return luaL_error(state,
                          "Isaac.WorldToMenuPosition expects a Vector");
    }
    const auto menu = RequireMenuManager(state);
    const auto current = ReadField<Vector2>(
        state, menu, kMenuManagerViewPosition,
        "MenuManager view position is unavailable");
    const auto target = ReadField<Vector2>(
        state, menu,
        kMenuManagerViewPositionSet +
            static_cast<std::uintptr_t>(menuId) * sizeof(Vector2),
        "Menu target position is unavailable");
    PushLuaVector(state,
                  current.x + 39.0F - target.x + position->x,
                  current.y + 15.0F - target.y + position->y);
    return 1;
}

int RepentogonRoomTransitionIsRenderingBossIntro(lua_State* state) {
    RequireGameThread(state, "RoomTransition.IsRenderingBossIntro");
    RequireNoArguments(state, "RoomTransition.IsRenderingBossIntro");
    const auto transition = RequireRoomTransition(state);
#if defined(__SWITCH__)
    const auto base = LuaRuntime::EngineModuleBase();
    constexpr std::uintptr_t kMethod = 0x49AE7C;
    if (base == 0 || base > UINTPTR_MAX - kMethod ||
        !engine_call::VerifyEntryBytes(
            base + kMethod, kIsRenderingBossIntroGuard.data(),
            kIsRenderingBossIntroGuard.size(),
            engine_memory::EngineMemoryReadable)) {
        return luaL_error(state,
                          "RoomTransition.IsRenderingBossIntro native binding is unavailable");
    }
    using Fn = bool (*)(const void*);
    lua_pushboolean(
        state,
        engine_call::AsFunction<Fn>(base + kMethod)(
            engine_memory::AsObject(transition)));
#else
    if (!g_TestBindings.isRenderingBossIntro) {
        return luaL_error(
            state, "RoomTransition.IsRenderingBossIntro host binding is unavailable");
    }
    lua_pushboolean(
        state,
        g_TestBindings.isRenderingBossIntro(
            engine_memory::AsObject(transition)));
#endif
    return 1;
}

int RepentogonRoomTransitionStartBossIntro(lua_State* state) {
    RequireGameThread(state, "RoomTransition.StartBossIntro");
    const auto bossId1 = static_cast<std::uint32_t>(
        luaL_checkinteger(state, 1));
    const auto bossId2 = static_cast<std::uint32_t>(
        luaL_optinteger(state, 2, 0));
    const auto transition = RequireRoomTransition(state);
    const auto game = RequireGame(state);
    const auto startingRoom = ReadField<std::uint32_t>(
        state, game, kGameStartingRoomIndex,
        "Game starting room index is unavailable");
    if (!engine_memory::WriteField(
            transition, kRoomTransitionRoomIndex, startingRoom,
            engine_memory::EngineMemoryWritable)) {
        return luaL_error(state, "RoomTransition room index is not writable");
    }
    std::uintptr_t host{};
#if !defined(__SWITCH__)
    if (!g_TestBindings.startBossIntro) {
        return luaL_error(state,
                          "RoomTransition.StartBossIntro host binding is unavailable");
    }
    host = engine_call::AddressOfFunction(g_TestBindings.startBossIntro);
#endif
    using StartBossIntro = void (*)(void*, std::uint32_t, std::uint32_t);
    const auto start = engine_call::AsFunction<StartBossIntro>(
        api100_native::Resolve(state,
                               {kStartBossIntroOffset,
                                kStartBossIntroGuard.data()},
                               g_StartBossIntroCache, host));
    start(engine_memory::AsObject(transition), bossId1, bossId2);
    return 0;
}

int RepentogonRoomTransitionGetVersusScreenSprite(lua_State* state) {
    RequireGameThread(state, "RoomTransition.GetVersusScreenSprite");
    RequireNoArguments(state, "RoomTransition.GetVersusScreenSprite");
    const auto transition = RequireRoomTransition(state);
    PushSceneSprite(state, transition + kRoomTransitionVersusSprite,
                    "RoomTransition.GetVersusScreenSprite");
    return 1;
}

int RepentogonAmbushGetCurrentWave(lua_State* state) {
    RequireGameThread(state, "Ambush.GetCurrentWave");
    RequireNoArguments(state, "Ambush.GetCurrentWave");
    const auto game = RequireGame(state);
    lua_pushinteger(
        state,
        static_cast<lua_Integer>(ReadField<std::int32_t>(
            state, game, kGameAmbush + kAmbushCurrentWave,
            "Ambush current wave is unavailable")));
    return 1;
}

int RepentogonNightmareSceneIsDogmaNightmare(lua_State* state) {
    RequireGameThread(state, "NightmareScene.IsDogmaNightmare");
    RequireNoArguments(state, "NightmareScene.IsDogmaNightmare");
    const auto manager = RequireManager(state);
    const auto value = ReadField<std::uint8_t>(
        state, manager, kManagerNightmareSceneOffset + 0x5E8,
        "NightmareScene Dogma state is unavailable");
    lua_pushboolean(state, value != 0);
    return 1;
}

int RepentogonNightmareSceneGetBackgroundSprite(lua_State* state) {
    RequireGameThread(state, "NightmareScene.GetBackgroundSprite");
    RequireNoArguments(state, "NightmareScene.GetBackgroundSprite");
    const auto manager = RequireManager(state);
    PushSceneSprite(state, manager + kManagerNightmareSceneOffset +
                        kNightmareBackgroundSprite,
                    "NightmareScene.GetBackgroundSprite");
    return 1;
}

int RepentogonGameIsPauseMenuOpen(lua_State* state) {
    RequireGameThread(state, "Game:IsPauseMenuOpen");
    luaL_checkudata(state, 1, LuaRuntime::kGameMetatable);
    if (lua_gettop(state) != 1)
        return luaL_error(state, "Game:IsPauseMenuOpen accepts no arguments");
    lua_pushboolean(state, ReadField<std::int32_t>(state, RequireGame(state),
        kGamePauseScreen, "PauseScreen state is unavailable") != 0);
    return 1;
}

int RepentogonGameGetPauseMenuState(lua_State* state) {
    RequireGameThread(state, "Game:GetPauseMenuState");
    luaL_checkudata(state, 1, LuaRuntime::kGameMetatable);
    lua_pushinteger(state, ReadField<std::int32_t>(state, RequireGame(state),
        kGamePauseScreen, "PauseScreen state is unavailable"));
    return 1;
}

int RepentogonPauseMenuGetState(lua_State* state) {
    RequireGameThread(state, "PauseMenu.GetState");
    lua_pushinteger(state, ReadField<std::int32_t>(state, RequireGame(state),
        kGamePauseScreen, "PauseScreen state is unavailable"));
    return 1;
}

int RepentogonPauseMenuSetState(lua_State* state) {
    RequireGameThread(state, "PauseMenu.SetState");
    const auto value = static_cast<std::int32_t>(luaL_checkinteger(state, 1));
    if (!engine_memory::WriteField(RequireGame(state), kGamePauseScreen, value,
                                   engine_memory::EngineMemoryWritable)) {
        return luaL_error(state, "PauseScreen state is not writable");
    }
    return 0;
}

int RepentogonPauseMenuGetSelectedElement(lua_State* state) {
    RequireGameThread(state, "PauseMenu.GetSelectedElement");
    lua_pushinteger(state, ReadField<std::int32_t>(state, RequireGame(state),
        kGamePauseScreen + kPauseSelectedElement, "PauseScreen selection is unavailable"));
    return 1;
}

int RepentogonPauseMenuSetSelectedElement(lua_State* state) {
    RequireGameThread(state, "PauseMenu.SetSelectedElement");
    const auto value = static_cast<std::int32_t>(luaL_checkinteger(state, 1));
    if (!engine_memory::WriteField(RequireGame(state), kGamePauseScreen + kPauseSelectedElement,
                                   value, engine_memory::EngineMemoryWritable)) {
        return luaL_error(state, "PauseScreen selection is not writable");
    }
    return 0;
}

namespace {

int PauseMenuSprite(lua_State* state, std::uintptr_t offset, const char* api) {
    RequireGameThread(state, api);
    RequireNoArguments(state, api);
    const auto game = RequireGame(state);
    if (game > UINTPTR_MAX - kGamePauseScreen - offset)
        return luaL_error(state, "%s sprite is unavailable", api);
    PushSceneSprite(state, game + kGamePauseScreen + offset, api);
    return 1;
}

}

int RepentogonPauseMenuGetSprite(lua_State* state) {
    return PauseMenuSprite(state, kPauseMainSprite, "PauseMenu.GetSprite");
}

int RepentogonPauseMenuGetStatsSprite(lua_State* state) {
    return PauseMenuSprite(state, kPauseStatsSprite, "PauseMenu.GetStatsSprite");
}

int RepentogonPauseMenuGetMyStuffSprite(lua_State* state) {
    return PauseMenuSprite(state, kPauseMyStuffSprite, "PauseMenu.GetMyStuffSprite");
}

int RepentogonPauseMenuGetCompletionMarksSprite(lua_State* state) {
    return PauseMenuSprite(state, kPauseCompletionSprite, "PauseMenu.GetCompletionMarksSprite");
}

namespace {

bool TranslateString(const char* category, int language, const char* key, char* out, std::size_t* size) noexcept {
    constexpr std::uintptr_t offset = 0x525710;
    constexpr std::uint8_t guard[] = {
        0xfd,0x7b,0xbb,0xa9,0xf9,0x0b,0x00,0xf9,
        0xfd,0x03,0x00,0x91,0xf8,0x5f,0x02,0xa9};
    const auto base = LuaRuntime::EngineModuleBase();
    const auto manager = TryReadSingleton(kGameManagerGlobalSlotOffset);
    if (!base || base > UINTPTR_MAX - offset - sizeof(guard) || !manager ||
        manager > UINTPTR_MAX - 0x36cc0 ||
        !engine_call::VerifyEntryBytes(base + offset, guard, sizeof(guard),
                                      engine_memory::EngineMemoryReadable)) return false;
    using GetString = const char* (*)(void*, const char*, int, const char*, bool*);
    auto function = engine_call::AsFunction<GetString>(base + offset);
#if !defined(__SWITCH__)
    if (!g_TestBindings.completionPlayerName) return false;
    function = g_TestBindings.completionPlayerName;
#endif
    bool failed{};
    const bool current = language == -1;
    if (current && !engine_memory::ReadField(manager, 0x36cc0, &language, engine_memory::EngineMemoryReadable))
        return false;
    const auto* result = function(engine_memory::AsObject(manager + 0x36cc0), category, language, key, &failed);
    if ((!current && failed) || !result) return false;
    const auto address = engine_memory::AddressOf(result);
    for (std::size_t index = 0; index < kCompletionKeyLimit; ++index) {
        if (address > UINTPTR_MAX - index || !engine_memory::ReadAt(address + index, out + index,
                engine_memory::EngineMemoryReadable)) return false;
        if (!out[index]) { *size = index; return current || index != 0; }
    }
    return false;
}

bool TranslateCompletionName(int language, const char* key, char* out, std::size_t* size) noexcept {
    return TranslateString("Players", language, key, out, size);
}

[[nodiscard]] std::int32_t ResolveCompletionCounterId(
    lua_State* state, std::int32_t event, std::int32_t player) {
    std::uintptr_t host{};
#if !defined(__SWITCH__)
    if (!g_TestBindings.completionCounterId)
        luaL_error(state, "Completion counter host binding is unavailable");
    host = engine_call::AddressOfFunction(g_TestBindings.completionCounterId);
#endif
    using CounterId = std::int32_t (*)(std::int32_t, std::int32_t);
    const auto counterId = engine_call::AsFunction<CounterId>(
        api100_native::Resolve(state, {kCompletionCounterId,
            kCompletionCounterIdGuard.data()}, g_CompletionCounterIdCache, host))(
                event, player);
    if (counterId <= 0 || counterId > 522)
        luaL_error(state, "Completion event counter is invalid");
    return counterId;
}

std::int32_t ReadNativeMark(void* context, int mark, int player) noexcept {
    auto* state = static_cast<lua_State*>(context);
    const auto counter = ResolveCompletionCounterId(state, mark, player);
    return ReadField<std::int32_t>(state, RequireManager(state),
        0x18 + 0x2a8 + static_cast<std::uintptr_t>(counter) * 4,
        "Completion event counter is unavailable");
}

using CompletionIncrease = void (*)(void*, std::int32_t, std::int32_t);
struct NativeCompletionWrite {
    lua_State* state{};
    CompletionIncrease increase{};
    std::uintptr_t pgd{};
    std::int32_t counter{};
};
NativeCompletionWrite PrepareNativeCompletionWrite(lua_State* state) {
    // Call the unchanged PLT entry, which forwards into the installed hook.
    // Resolve before entering a NativeCompletionScope: Lua errors use longjmp
    // and cannot unwind the producer context guard.
    constexpr std::uintptr_t counterEntry = 0x437604;
    constexpr std::uint8_t counterGuard[] = {
        0xff,0x43,0x02,0xd1,0xfd,0x7b,0x03,0xa9,
        0xfd,0xc3,0x00,0x91,0xfc,0x6f,0x04,0xa9};
    const auto base = LuaRuntime::EngineModuleBase();
    // VerifyEntryBytes accepts original code or this installer's exact owned
    // relay/fallback image. An arbitrary jump or a corrupted relay is rejected.
    if (!base || base > UINTPTR_MAX - counterEntry - sizeof(counterGuard) ||
        !engine_call::VerifyEntryBytes(base + counterEntry, counterGuard,
            sizeof(counterGuard), engine_memory::EngineMemoryReadable))
        luaL_error(state, "Completion increment entry guard mismatch");
    constexpr std::uintptr_t offset = 0x674bb0;
    constexpr std::uint8_t guard[] = {
        0x70,0x21,0x00,0x90,0x11,0xa2,0x42,0xf9,
        0x10,0x02,0x15,0x91,0x20,0x02,0x1f,0xd6};
    static api100_native::Cache cache{};
    std::uintptr_t host{};
#if !defined(__SWITCH__)
    if (!g_TestBindings.increaseEventCounter)
        luaL_error(state, "Completion increment host binding is unavailable");
    host = engine_call::AddressOfFunction(g_TestBindings.increaseEventCounter);
#endif
    return {state, engine_call::AsFunction<CompletionIncrease>(
        api100_native::Resolve(state, {offset, guard}, cache, host)), 0, 0};
}
std::int32_t ReadNativeWriteMark(void* context, int mark, int player) noexcept {
    auto& write = *static_cast<NativeCompletionWrite*>(context);
    write.counter = ResolveCompletionCounterId(write.state, mark, player);
    write.pgd = RequireManager(write.state) + 0x18;
    return ReadField<std::int32_t>(write.state, write.pgd,
        0x2a8 + static_cast<std::uintptr_t>(write.counter) * 4,
        "Completion event counter is unavailable");
}
void IncreaseNativeMark(void* context, int, int, std::int32_t delta) noexcept {
    const auto& write = *static_cast<NativeCompletionWrite*>(context);
    // Every transaction reads its counter before these two native delta calls.
    // No fallible Lua work remains inside the producer context scope.
    write.increase(engine_memory::AsObject(write.pgd), write.counter, delta);
}

bool CompletionListening(void*, std::uint32_t id) noexcept { return repentogon::Listening(id); }
completion_marks::Decision CompletionDispatch(void*, std::uint32_t id, int mark, int player) noexcept {
    repentogon::NativeCallbackArguments arguments;
    arguments.filterByFirst = true;
    arguments.AddInteger(mark); arguments.AddInteger(player);
    repentogon::Event event{id, repentogon::EventKind::NativeBatch2};
    event.first = player; event.nativeArguments = &arguments;
    const auto result = repentogon::Dispatch(event);
    return {result.failed, result.hasBoolean, result.boolean};
}
completion_marks::Callbacks CompletionCallbacks() noexcept {
    return {nullptr, CompletionListening, CompletionDispatch, RepentogonTrackCompletionMark};
}

int CompletionOutcome(lua_State* state, completion_marks::Outcome result,
                      const RepentogonCompletionMarkStore* transaction = nullptr) {
    using completion_marks::Outcome;
    if (result == Outcome::Applied || result == Outcome::Vetoed || result == Outcome::Unchanged) return 0;
    return luaL_error(state, "Completion marks operation failed (%d, storage %d)",
        static_cast<int>(result), transaction ? static_cast<int>(transaction->status().code()) : 0);
}
int CompletionPlayer(lua_State* state) {
    const auto player = luaL_checkinteger(state, 1);
    if (player < 0 || player > std::numeric_limits<std::int32_t>::max())
        luaL_error(state, "Completion player type is invalid");
    return static_cast<int>(player);
}
} // namespace

int RepentogonIsaacGetString(lua_State* state) {
    if (!LuaRuntime::IsOnGameThread()) return luaL_error(state, "Isaac.GetString requires the game thread");
    const char* category = luaL_checkstring(state, 1);
    const char* key = luaL_checkstring(state, 2);
    if (*key == '#') ++key;
    std::array<char, kCompletionKeyLimit> text{};
    std::size_t size{};
    if (!TranslateString(category, -1, key, text.data(), &size)) return luaL_error(state, "String table unavailable");
    lua_pushlstring(state, text.data(), size);
    return 1;
}

Status RepentogonCompletionMarkStore::Begin() noexcept {
    status_ = CompletionSession(&files_, &slot_);
    if (status_.ok()) status_ = LoadCompletionOwner(files_, slot_);
    generation_ = g_CompletionOwner.generation;
    return status_;
}
bool RepentogonCompletionMarkStore::Current() noexcept {
    if (!status_.ok()) return false;
    ISaveFilePort* files{}; unsigned slot{};
    status_ = CompletionSession(&files, &slot);
    if (!status_.ok()) return false;
    const auto& owner = g_CompletionOwner;
    if (files != files_ || slot != slot_ || owner.files != files_ ||
        owner.slot != slot_ || owner.generation != generation_ || !owner.loaded)
        status_ = Status{StatusCode::InvalidState};
    return status_.ok();
}
bool RepentogonCompletionMarkStore::Read(void* context, int player, completion_marks::Marks& marks) noexcept {
    auto& transaction = *static_cast<RepentogonCompletionMarkStore*>(context);
    if (!transaction.Current()) return false;
    CompletionIdentity identity;
    transaction.status_ = CompletionIdentityFor(player, identity);
    if (!transaction.status_.ok()) return false;
    const auto found = FindCompletion(identity, player);
    marks = found == g_CompletionOwner.marks.end() ? completion_marks::Marks{} : found->second;
    return true;
}
bool RepentogonCompletionMarkStore::Write(void* context, int player, const completion_marks::Marks& marks) noexcept {
    auto& transaction = *static_cast<RepentogonCompletionMarkStore*>(context);
    if (!transaction.Current()) return false;
    for (auto value : marks) if (value < 0 || value > 2) {
        transaction.status_ = Status{StatusCode::InvalidArgument}; return false;
    }
    CompletionIdentity identity;
    transaction.status_ = CompletionIdentityFor(player, identity);
    if (!transaction.status_.ok()) return false;
    auto& owner = g_CompletionOwner;
    const auto found = owner.marks.find(identity.View());
    if (found == owner.marks.end() && owner.marks.size() >= 4096) {
        transaction.status_ = Status{StatusCode::CapacityExceeded}; return false;
    }
    owner.marks[std::string(identity.View())] = marks;
    owner.dirty = true;
    return true;
}
bool RepentogonCompletionMarkStore::Persist(void* context) noexcept {
    auto& transaction = *static_cast<RepentogonCompletionMarkStore*>(context);
    if (!transaction.Current()) return false;
    transaction.status_ = SaveCompletionOwner();
    return transaction.status_.ok();
}
completion_marks::CustomStore RepentogonCompletionMarkStore::Store() noexcept {
    return {this, Read, Write, Persist};
}

bool RepentogonGetCustomCompletionMarks(int playerType,
    std::array<std::uint8_t, 15>* marks, bool* tainted) noexcept {
    if (!marks || !tainted || playerType <= 40) return false;
    RepentogonCompletionMarkStore transaction;
    if (!transaction.Begin().ok()) return false;
    completion_marks::Marks raw{};
    const auto store = transaction.Store();
    if (!store.read(store.context, playerType, raw)) return false;
    CompletionIdentity identity;
    if (!CompletionIdentityFor(playerType, identity).ok()) return false;
    completion_marks::NormalizeGreed(raw);
    for (std::size_t i = 0; i < raw.size(); ++i) (*marks)[i] = static_cast<std::uint8_t>(raw[i]);
    *tainted = identity.tainted;
    return true;
}

void ResetRepentogonCustomCompletionMarks() noexcept {
    const auto generation = g_CompletionOwner.generation + 1;
    g_CompletionOwner = {};
    g_CompletionOwner.generation = generation;
}

bool RepentogonApplyCustomCompletionMarks(int playerType, std::uintptr_t sprite) noexcept {
    std::array<std::uint8_t, 15> marks{}; bool tainted{};
    if (!sprite || !RepentogonGetCustomCompletionMarks(playerType, &marks, &tainted)) return false;
    const auto setLayerFrame = LuaRuntime::SpriteSetLayerFrameThunk();
    if (!setLayerFrame) return false;
    for (std::size_t layer = 0; layer < kRenderedCompletionMarks.size(); ++layer) {
        auto frame = static_cast<int>(marks[kRenderedCompletionMarks[layer]]);
        if (layer == 0 && tainted) frame += 5;
        setLayerFrame(engine_memory::AsObject(sprite), static_cast<int>(layer), frame);
    }
    return true;
}

static completion_marks::Marks ReadCustomMarks(lua_State* state, int player) {
    RepentogonCompletionMarkStore transaction;
    if (!transaction.Begin().ok()) luaL_error(state, "Completion marks storage unavailable (%d)",
        static_cast<int>(transaction.status().code()));
    completion_marks::Marks marks{};
    const auto store = transaction.Store();
    if (!store.read(store.context, player, marks) && transaction.status().code() != StatusCode::NotFound)
        luaL_error(state, "Completion marks read failed (%d)", static_cast<int>(transaction.status().code()));
    completion_marks::NormalizeGreed(marks);
    return marks;
}

int RepentogonIsaacGetCompletionMarks(lua_State* state) {
    RequireGameThread(state, "Isaac.GetCompletionMarks");
    const auto player = CompletionPlayer(state);
    constexpr const char* names[] = {"MomsHeart", "Isaac", "Satan", "BossRush", "BlueBaby",
        "Lamb", "MegaSatan", "UltraGreed", nullptr, "Hush", nullptr, "UltraGreedier",
        "Delirium", "Mother", "Beast"};
    auto marks = player > 40 ? ReadCustomMarks(state, player) : completion_marks::Marks{};
    lua_createtable(state, 0, 14);
    lua_pushinteger(state, player);
    lua_setfield(state, -2, "PlayerType");
    for (int i = 0; i < 15; ++i) {
        if (!names[i]) continue;
        // The PC table uses UltraGreed for both native difficulties, leaving Greedier at zero.
        if (player <= 40 && i != 11) marks[i] = ReadNativeMark(state, i, player) & 3;
        lua_pushinteger(state, marks[i]);
        lua_setfield(state, -2, names[i]);
    }
    return 1;
}

int RepentogonIsaacGetCompletionMark(lua_State* state) {
    RequireGameThread(state, "Isaac.GetCompletionMark");
    const auto player = CompletionPlayer(state);
    const auto mark = luaL_checkinteger(state, 2);
    if (mark < 0 || mark > 14 || mark == 8 || mark == 10)
        return luaL_error(state, "Unsupported CompletionType");
    if (player > 40) {
        lua_pushinteger(state, ReadCustomMarks(state, player)[mark]); return 1;
    }
    lua_pushinteger(state, static_cast<std::uint32_t>(ReadNativeMark(state, mark == 11 ? 7 : static_cast<int>(mark), player)) & 3U);
    return 1;
}

int RepentogonIsaacSetCompletionMarks(lua_State* state) {
    RequireGameThread(state, "Isaac.SetCompletionMarks");
    luaL_checktype(state, 1, LUA_TTABLE);
    completion_marks::Marks marks{};
    std::int32_t playerType{};
    lua_pushnil(state);
    while (lua_next(state, 1)) {
        if (lua_type(state, -2) == LUA_TSTRING) {
            const auto* key = lua_tostring(state, -2);
            const auto value = luaL_checkinteger(state, -1);
            if (std::strcmp(key, "PlayerType") == 0) {
                if (value < 0 || value > std::numeric_limits<std::int32_t>::max())
                    return luaL_error(state, "Invalid Player Type");
                playerType = static_cast<int>(value);
            } else {
                const auto mark = CompletionMarkIndex(key);
                if (mark < 0) return luaL_error(state, "Invalid Completion Marks table index: %s", key);
                if (value < 0 || value > 2) return luaL_error(state, "Invalid Completion Marks value for %s", key);
                marks[mark] = static_cast<int>(value);
            }
        }
        lua_pop(state, 1);
    }
    if (playerType > 40) {
        RepentogonCompletionMarkStore transaction;
        if (!transaction.Begin().ok()) return CompletionOutcome(state, completion_marks::Outcome::Unavailable, &transaction);
        return CompletionOutcome(state, completion_marks::SetCustomMarks(
            playerType, marks, transaction.Store(), CompletionCallbacks()), &transaction);
    }
    auto write = PrepareNativeCompletionWrite(state);
    return CompletionOutcome(state, completion_marks::SetNativeMarks(playerType, marks,
        {&write, ReadNativeWriteMark, IncreaseNativeMark}, CompletionCallbacks()));
}

int RepentogonIsaacSetCompletionMark(lua_State* state) {
    RequireGameThread(state, "Isaac.SetCompletionMark");
    const auto player = CompletionPlayer(state);
    const auto mark = luaL_checkinteger(state, 2), value = luaL_checkinteger(state, 3);
    if (mark < 0 || mark >= 15 || mark == 8 || mark == 10 || value < 0 || value > 2)
        return luaL_error(state, "Invalid completion mark or value");
    if (player > 40) {
        RepentogonCompletionMarkStore transaction;
        if (!transaction.Begin().ok()) return CompletionOutcome(state, completion_marks::Outcome::Unavailable, &transaction);
        return CompletionOutcome(state, completion_marks::SetCustomMark(player,
            static_cast<int>(mark), static_cast<int>(value), transaction.Store(), CompletionCallbacks()), &transaction);
    }
    auto write = PrepareNativeCompletionWrite(state);
    return CompletionOutcome(state, completion_marks::SetNativeMark(player, static_cast<int>(mark),
        static_cast<int>(value), {&write, ReadNativeWriteMark, IncreaseNativeMark}, CompletionCallbacks()));
}

int RepentogonIsaacFillCompletionMarks(lua_State* state) {
    RequireGameThread(state, "Isaac.FillCompletionMarks");
    const auto player = CompletionPlayer(state);
    completion_marks::Outcome result{};
    if (player > 40) {
        RepentogonCompletionMarkStore transaction;
        if (!transaction.Begin().ok()) return CompletionOutcome(state, completion_marks::Outcome::Unavailable, &transaction);
        result = completion_marks::FillCustomMarks(player, transaction.Store(), CompletionCallbacks());
        CompletionOutcome(state, result, &transaction);
    } else {
        auto write = PrepareNativeCompletionWrite(state);
        result = completion_marks::FillNativeMarks(player, {&write, ReadNativeWriteMark, IncreaseNativeMark}, CompletionCallbacks());
        CompletionOutcome(state, result);
    }
    lua_pushinteger(state, 2); return 1;
}

int RepentogonIsaacClearCompletionMarks(lua_State* state) {
    RequireGameThread(state, "Isaac.ClearCompletionMarks");
    const auto player = CompletionPlayer(state);
    if (player > 40) {
        RepentogonCompletionMarkStore transaction;
        if (!transaction.Begin().ok()) return CompletionOutcome(state, completion_marks::Outcome::Unavailable, &transaction);
        return CompletionOutcome(state, completion_marks::ClearCustomMarks(player, transaction.Store()), &transaction);
    }
    auto write = PrepareNativeCompletionWrite(state);
    return CompletionOutcome(state, completion_marks::ClearNativeMarks(player,
        {&write, ReadNativeWriteMark, IncreaseNativeMark}));
}

int RepentogonNightmareSceneGetProgressBarSprite(lua_State* state) {
    RequireGameThread(state, "NightmareScene.GetProgressBarSprite");
    const auto manager = RequireManager(state);
    if (manager > UINTPTR_MAX - kManagerNightmareSceneOffset - kNightmareProgressBarSprite) {
        return luaL_error(state, "NightmareScene progress sprite is unavailable");
    }
    PushSceneSprite(state, manager + kManagerNightmareSceneOffset + kNightmareProgressBarSprite,
                    "NightmareScene.GetProgressBarSprite");
    return 1;
}

int RepentogonIsaacGetCurrentStageConfigId(lua_State* state) {
    RequireGameThread(state,"Isaac.GetCurrentStageConfigId");
    const auto game=RequireGame(state);
    const auto stage=ReadField<int>(state,game,kLevelStageOffset,"Stage unavailable");
    const auto type=ReadField<int>(state,game,kLevelStageTypeOffset,"Stage type unavailable");
    static constexpr std::uint8_t guard[]={0x5f,0x04,0x00,0x31,0x80,0x00,0x00,0x54,0x5f,0x04,0x00,0x71,0xc0,0x01,0x00,0x54};
    static api100_native::Cache cache{};
    const auto getId=engine_call::AsFunction<int(*)(int,int,int)>(
        api100_native::Resolve(state,{0x49447c,guard},cache));
    lua_pushinteger(state,getId(stage,type,-1));
    return 1;
}

int RepentogonRoomDescriptorGetNeighboringRooms(lua_State* state) {
    RequireGameThread(state,"RoomDescriptor.GetNeighboringRooms");
    const auto desc=ResolveRoomDescriptorArgument(state,1);
    if(!desc)return luaL_error(state,"RoomDescriptor reference is no longer available");
    const auto grid=ReadField<int>(state,desc,layout::kRoomDescriptorGridIndexOffset,"Grid index unavailable");
    const auto dim=ReadField<int>(state,desc,kRoomDescriptorDimension,"Dimension unavailable");
    const auto data=ReadField<std::uintptr_t>(state,desc,layout::kRoomDescriptorDataOffset,"Room data unavailable");
    lua_createtable(state,8,0);
    if(!data||grid<0||grid>=169)return 1;
    auto shape=ReadField<int>(state,data,layout::kRoomDescriptorDataShapeOffset,"Room shape unavailable");
    if(shape<1||shape>12)return 1;
    if(shape==2||shape==3)shape=1;
    if(shape==5||shape==7)--shape;
    // LevelGenerator returns a non-trivial XY through the indirect result register.
    struct XY {int x,y; ~XY(){}};
    using Position=XY(*)(const XY&,int,int,bool);
    static constexpr std::uint8_t src[]={0xfd,0x7b,0xbd,0xa9,0xf6,0x57,0x01,0xa9,0xfd,0x03,0x00,0x91,0xf4,0x4f,0x02,0xa9};
    static constexpr std::uint8_t dst[]={0xff,0x43,0x06,0xd1,0xfd,0x7b,0x14,0xa9,0xfd,0x03,0x05,0x91,0xfc,0xab,0x00,0xf9};
    static api100_native::Cache sources{},targets{};
    const auto source=engine_call::AsFunction<Position>(api100_native::Resolve(state,{0x3f1588,src},sources));
    const auto target=engine_call::AsFunction<Position>(api100_native::Resolve(state,{0x3ef770,dst},targets));
    const XY origin{grid%13,grid/13};
    const auto valid=[](const XY& v){return v.x>=0&&v.x<13&&v.y>=0&&v.y<13;};
    for(int slot=0;slot<8;++slot){
        const auto a=source(origin,shape,slot,false),b=target(origin,shape,slot,false);
        if(!valid(a)||!valid(b)||(a.x-b.x)*(a.x-b.x)+(a.y-b.y)*(a.y-b.y)!=1)continue;
        if(TryPushGridRoom(state,b.x+13*b.y,dim))lua_rawseti(state,-2,slot);
    }
    return 1;
}

int RepentogonRoomDescriptorGetDimension(lua_State* state) {
    RequireGameThread(state, "RoomDescriptor.GetDimension");
    if (lua_gettop(state) != 1) {
        return luaL_error(
            state, "RoomDescriptor.GetDimension accepts no arguments");
    }
    const auto descriptor = ResolveRoomDescriptorArgument(state, 1);
    if (descriptor == 0) {
        return luaL_error(
            state, "RoomDescriptor reference is no longer available");
    }
    lua_pushinteger(
        state,
        static_cast<lua_Integer>(ReadField<std::int32_t>(
            state, descriptor, kRoomDescriptorDimension,
            "RoomDescriptor dimension is unavailable")));
    return 1;
}

int RepentogonRoomDescriptorGetTaintedKeeperCoinSpawns(lua_State* state) {
    RequireGameThread(state,
                      "RoomDescriptor.GetTaintedKeeperCoinSpawns");
    if (lua_gettop(state) != 1) {
        return luaL_error(
            state,
            "RoomDescriptor.GetTaintedKeeperCoinSpawns accepts no arguments");
    }
    const auto descriptor = ResolveRoomDescriptorArgument(state, 1);
    if (descriptor == 0) {
        return luaL_error(
            state, "RoomDescriptor reference is no longer available");
    }
    lua_pushinteger(
        state,
        static_cast<lua_Integer>(ReadField<std::int16_t>(
            state, descriptor, kRoomDescriptorTaintedKeeperCoinSpawns,
            "RoomDescriptor Tainted Keeper coin counter is unavailable")));
    return 1;
}

int RepentogonRoomDescriptorSetTaintedKeeperCoinSpawns(lua_State* state) {
    RequireGameThread(state,
                      "RoomDescriptor.SetTaintedKeeperCoinSpawns");
    if (lua_gettop(state) != 2) {
        return luaL_error(
            state,
            "RoomDescriptor.SetTaintedKeeperCoinSpawns expects one integer");
    }
    const auto descriptor = ResolveRoomDescriptorArgument(state, 1);
    if (descriptor == 0) {
        return luaL_error(
            state, "RoomDescriptor reference is no longer available");
    }
    const auto value =
        static_cast<std::int16_t>(luaL_checkinteger(state, 2));
    if (!engine_memory::WriteField(
            descriptor, kRoomDescriptorTaintedKeeperCoinSpawns, value,
            engine_memory::EngineMemoryWritable)) {
        return luaL_error(
            state, "RoomDescriptor Tainted Keeper coin counter is not writable");
    }
    return 0;
}

bool RepentogonMenuWorldSpriteAlive(std::uintptr_t sprite) noexcept {
    if (sprite == 0 ||
        !engine_memory::EngineMemoryReadable(sprite, kSpriteObjectSize)) {
        return false;
    }
    const auto manager = TryReadSingleton(kGameManagerGlobalSlotOffset);
    if (manager && manager<=UINTPTR_MAX-0x2d338-0x40 &&
        sprite==manager+0x2d338+0x40) return true;
    if (manager != 0 && manager <= UINTPTR_MAX - kManagerNightmareSceneOffset -
        kNightmareProgressBarSprite &&
        (sprite == manager + kManagerNightmareSceneOffset + kNightmareProgressBarSprite ||
         sprite == manager + kManagerNightmareSceneOffset + kNightmareBackgroundSprite)) {
        return true;
    }
    const auto menu = TryReadSingleton(kMenuManagerSlot);
    if (menu != 0) {
        if (menu <= UINTPTR_MAX - kMenuManagerShadowSprite &&
            sprite == menu + kMenuManagerShadowSprite) {
            return true;
        }
        if (menu <= UINTPTR_MAX - kMenuSavePage -
                        kMenuSaveDeletePopupSprite &&
            sprite == menu + kMenuSavePage +
                          kMenuSaveDeletePopupSprite) {
            return true;
        }
        if (menu <= UINTPTR_MAX - kMenuGamePage -
                        kMenuGameContinueWidgetSprite &&
            (sprite == menu + kMenuGamePage + kMenuGameContinueWidgetSprite ||
             sprite == menu + kMenuGamePage + kMenuGameSprite)) {
            return true;
        }
    }
    const auto game = TryCurrentGame();
    if (game && game <= UINTPTR_MAX - kGamePauseScreen - kPauseCompletionSprite) {
        const auto pause = game + kGamePauseScreen;
        if (sprite == pause + kPauseMainSprite || sprite == pause + kPauseStatsSprite ||
            sprite == pause + kPauseMyStuffSprite || sprite == pause + kPauseCompletionSprite) return true;
    }
    if (game && game<=UINTPTR_MAX-0x25db0-0x1488 &&
        (sprite==game+0x25db0+8 || sprite==game+0x25db0+0x1488)) return true;
    return game != 0 &&
           game <= UINTPTR_MAX - kGameRoomTransition -
                       kRoomTransitionVersusSprite &&
           sprite == game + kGameRoomTransition +
                         kRoomTransitionVersusSprite;
}

int RegisterRepentogonMenuWorldApi(lua_State* state) {
    if (state == nullptr) {
        return 0;
    }
    PrepareRepentogonCompletionTracker(state);
    for (const auto* owner :
         {"MenuManager", "CollectionMenu", "SaveMenu", "MainMenu",
          "RoomTransition", "Ambush", "NightmareScene", "PauseMenu"}) {
        CreateGlobalOwnerTable(state, owner);
    }
    return 0;
}

#if !defined(__SWITCH__)
void SetRepentogonMenuWorldNativeTestBindings(
    RepentogonMenuWorldNativeTestBindings bindings) noexcept {
    g_TestBindings = bindings;
}
#endif

}  // namespace isaac::runtime
