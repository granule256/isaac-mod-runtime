#include "interfaces/lua/repentogon_save_state_api.hpp"
#include "interfaces/lua/repentogon_entity_state_data.hpp"
#include "application/repentogon/entity_save_state_ids.hpp"

#include "interfaces/lua/api100_native.hpp"
#include "infrastructure/call/engine_call_access.hpp"
#include "interfaces/lua/owner_binding.hpp"
#include "interfaces/lua/vector_api.hpp"
#include "infrastructure/memory/engine_field_access.hpp"
#include "lua_object_handles.hpp"
#include "lua_runtime.hpp"

#include <array>
#include <cstdint>
#include <cstring>
#include <type_traits>

extern "C" {
#include <lauxlib.h>
}

namespace isaac::runtime {
namespace {

constexpr std::uintptr_t kSavedGridEntitiesOffset = 0x78;
constexpr std::uintptr_t kSavedEntitiesOffset = 0x90;
constexpr std::uintptr_t kSavedEffectsOffset = 0xc0;
constexpr std::size_t kEntitySaveStateStride = 0x78;
constexpr std::size_t kGridEntityDescStride = 0x20;
constexpr std::uintptr_t kEntitySaveStateType = 0x00;
constexpr std::uintptr_t kEntitySaveStateVariant = 0x04;
constexpr std::uintptr_t kEntitySaveStateSubType = 0x08;
constexpr std::uintptr_t kEntitySaveStateI1 = 0x0c;
constexpr std::uintptr_t kEntitySaveStateI2 = 0x10;
constexpr std::uintptr_t kEntitySaveStateI3 = 0x14;
constexpr std::uintptr_t kEntitySaveStateI4 = 0x18;
constexpr std::uintptr_t kEntitySaveStateI5 = 0x1c;
// Room::save_entity @ 0x4550c4--0x455118 copies these fields from Entity;
// restore_entity @ 0x4556b8 sign-extends the saved grid index.
constexpr std::uintptr_t kEntitySaveStateGridSpawnIdx = 0x20;
constexpr std::uintptr_t kEntitySaveStateB1 = 0x22;
constexpr std::uintptr_t kEntitySaveStateB2 = 0x23;
constexpr std::uintptr_t kEntitySaveStateI6 = 0x24;
constexpr std::uintptr_t kEntitySaveStatePosition = 0x28;
// Native pickup options index: save_entity 0x455350..0x455354 and
// restore_entity 0x455930..0x455934. Slots use this same word for prize ID
// (0x455480..0x455484, 0x455b58..0x455b60). An installed ESSM port exposes
// original words to Lua rather than its private ID and marker.
constexpr std::uintptr_t kEntitySaveStateI7 = 0x30;
constexpr std::uintptr_t kEntitySaveStateInitSeed = 0x34;
constexpr std::uintptr_t kEntitySaveStateDropSeed = 0x38;
constexpr std::uintptr_t kEntitySaveStateSpawnerType = 0x3c;
constexpr std::uintptr_t kEntitySaveStateSpawnerVariant = 0x40;
// The ARM64 NRO keeps the float/byte storage at 0x44/0x48/0x4c/0x50
// (Room::save_entity @ 0x4554a0 and GameState::read/write_EntitySaveState).
constexpr std::uintptr_t kEntitySaveStateF1 = 0x44;
constexpr std::uintptr_t kEntitySaveStateF2 = 0x48;
constexpr std::uintptr_t kEntitySaveStateI8 = 0x4c;
constexpr std::uintptr_t kEntitySaveStateU1 = 0x50;
constexpr std::uintptr_t kGridDescType = 0x00;
constexpr std::uintptr_t kGridDescVariant = 0x04;
constexpr std::uintptr_t kGridDescSpawnCount = 0x0c;
constexpr std::uintptr_t kGridDescState = 0x10;
constexpr std::uintptr_t kGridDescVarData = 0x14;
constexpr std::uintptr_t kGridDescInitialized = 0x18;

constexpr char kEntityVectorMetatable[] = "IsaacRuntime.EntitiesSaveStateVector";
constexpr char kGridVectorMetatable[] = "IsaacRuntime.GridEntitiesSaveStateVector";
constexpr char kEntityStateMetatable[] = "IsaacRuntime.EntitiesSaveState";
constexpr char kGridDescMetatable[] = "IsaacRuntime.GridEntityDescSaveState";

// `std::vector<EntitySaveState>::assign(first, last)` on the pinned NRO.
// The empty self-range is std::vector's own destroy-all path: its inline
// EntitySaveState teardown decrements both SmartPointer references; any
// reallocation remains on the game's native allocator path. An installed ESSM
// native vector hook owns clearing tracked IDs before this teardown.
constexpr std::uintptr_t kEntitySaveStateVectorAssignOffset = 0x360fdc;
constexpr std::array<std::uint8_t, 16> kEntitySaveStateVectorAssignGuard = {
    0xfd, 0x7b, 0xba, 0xa9, 0xfc, 0x6f, 0x01, 0xa9,
    0xfd, 0x03, 0x00, 0x91, 0xfa, 0x67, 0x02, 0xa9,
};
api100_native::Cache g_EntitySaveStateAssignCache{};

#if !defined(__SWITCH__)
void (*g_EntitySaveStateAssignHost)(void*, const void*, const void*){};
#endif

enum class VectorKind : std::uint32_t { Entity = 1, Grid = 2 };

struct VectorHandle {
    void* descriptor;
    void* vector;
    std::uint32_t kind;
    std::uint32_t reserved;
};

struct EntityStateHandle {
    void* vector;
    void* element;
    std::uint32_t index;
    std::uint32_t reserved;
};

struct GridDescHandle {
    void* vector;
    void* element;
    std::uint32_t index;
    std::uint32_t reserved;
};

template <class T>
T Read(lua_State* state, std::uintptr_t object, std::uintptr_t offset,
       const char* name) {
    T value{};
    if (!engine_memory::ReadField(object, offset, &value,
                                  engine_memory::EngineMemoryReadable)) {
        luaL_error(state, "%s is not readable", name);
    }
    return value;
}

template <class T>
void Write(lua_State* state, std::uintptr_t object, std::uintptr_t offset,
           T value, const char* name) {
    if (!engine_memory::WriteField(object, offset, value,
                                   engine_memory::EngineMemoryWritable)) {
        luaL_error(state, "%s is not writable", name);
    }
}

std::uintptr_t Descriptor(lua_State* state) {
    if (!LuaRuntime::IsOnGameThread()) {
        luaL_error(state, "REPENTOGON save-state access requires the game thread");
    }
    luaL_checkudata(state, 1, LuaRuntime::kRoomDescriptorMetatable);
    if (lua_rawlen(state, 1) != sizeof(LuaRuntime::RoomDescriptorHandle)) {
        luaL_error(state, "RoomDescriptor reference is invalid");
    }
    const auto* handle = static_cast<const LuaRuntime::RoomDescriptorHandle*>(
        lua_touserdata(state, 1));
    if (!handle || !handle->descriptor ||
        handle->moduleBase != LuaRuntime::EngineModuleBase()) {
        luaL_error(state, "RoomDescriptor reference is no longer available");
    }
    return engine_memory::AddressOf(handle->descriptor);
}

struct VectorView {
    std::uintptr_t begin{};
    std::uintptr_t end{};
    std::size_t stride{};
};

VectorView ReadVector(lua_State* state, std::uintptr_t vector,
                      std::size_t stride, const char* name) {
    VectorView view{
        Read<std::uintptr_t>(state, vector, 0, name),
        Read<std::uintptr_t>(state, vector, sizeof(std::uintptr_t), name),
        stride,
    };
    if ((!view.begin && view.end) || view.end < view.begin ||
        (view.end - view.begin) % view.stride != 0 ||
        (view.end - view.begin) / view.stride > 0x10000) {
        luaL_error(state, "%s vector is invalid", name);
    }
    return view;
}

std::uintptr_t PushVector(lua_State* state, std::uintptr_t descriptor,
                          std::uintptr_t offset, VectorKind kind) {
    const auto vector = descriptor + offset;
    auto* handle = static_cast<VectorHandle*>(
        lua_newuserdata(state, sizeof(VectorHandle)));
    *handle = {engine_memory::AsObject(descriptor),
               engine_memory::AsObject(vector),
               static_cast<std::uint32_t>(kind), 0};
    luaL_getmetatable(state, kind == VectorKind::Grid ? kGridVectorMetatable
                                                       : kEntityVectorMetatable);
    lua_setmetatable(state, -2);
    return vector;
}

template <class Handle>
std::uintptr_t LiveVectorElement(lua_State* state, Handle* handle,
                                 char const* name) {
    if (!handle || !handle->vector) {
        luaL_error(state, "%s is no longer available", name);
    }
    const auto vector = engine_memory::AddressOf(handle->vector);
    const auto stride = std::is_same_v<Handle, GridDescHandle>
                            ? kGridEntityDescStride
                            : kEntitySaveStateStride;
    const auto begin = Read<std::uintptr_t>(state, vector, 0, name);
    const auto end = Read<std::uintptr_t>(state, vector, sizeof(std::uintptr_t),
                                          name);
    if (begin == 0 && end == 0) {
        luaL_error(state, "%s is no longer available", name);
    }
    if (!begin || end < begin || (end - begin) % stride != 0 ||
        (end - begin) / stride > 0x10000) {
        luaL_error(state, "%s vector is invalid", name);
    }
    if (handle->index >= (end - begin) / stride) {
        luaL_error(state, "%s is no longer available", name);
    }
    const auto element = begin + handle->index * stride;
    if (element != engine_memory::AddressOf(handle->element)) {
        luaL_error(state, "%s is no longer available", name);
    }
    return element;
}

int EntityVectorIndex(lua_State* state) {
    const auto* key = luaL_checkstring(state, 2);
    if (!std::strcmp(key, "Get")) {
        lua_pushcfunction(state, RepentogonEntitiesSaveStateVectorGet);
    } else if (!std::strcmp(key, "GetByType")) {
        lua_pushcfunction(state, RepentogonEntitiesSaveStateVectorGetByType);
    } else if (!std::strcmp(key, "Clear")) {
        lua_pushcfunction(state, RepentogonEntitiesSaveStateVectorClear);
    } else {
        luaL_getmetatable(state, kEntityVectorMetatable);
        lua_getfield(state, -1, key);
        lua_remove(state, -2);
    }
    return 1;
}

int GridVectorIndex(lua_State* state) {
    const auto* key = luaL_checkstring(state, 2);
    if (!std::strcmp(key, "Get")) {
        lua_pushcfunction(state, RepentogonGridEntitiesSaveStateVectorGet);
    } else if (!std::strcmp(key, "GetByType")) {
        lua_pushcfunction(state, RepentogonGridEntitiesSaveStateVectorGetByType);
    } else if (!std::strcmp(key, "Clear")) {
        lua_pushcfunction(state, RepentogonGridEntitiesSaveStateVectorClear);
    } else {
        luaL_getmetatable(state, kGridVectorMetatable);
        lua_getfield(state, -1, key);
        lua_remove(state, -2);
    }
    return 1;
}

std::uintptr_t EntityStateElement(lua_State* state) {
    return ResolveRepentogonEntitySaveState(state, 1);
}

template <std::uintptr_t Offset, class T = std::uint32_t>
int GetEntityStateInteger(lua_State* state) {
    const auto element = EntityStateElement(state);
    if constexpr (Offset == kEntitySaveStateI7 || Offset == kEntitySaveStateGridSpawnIdx) {
        save_state_ids::Words original{};
        const auto status = RepentogonEntityStateOriginal(element, &original);
        if (status == RepentogonEntityStateLookup::Invalid)
            return luaL_error(state, "EntitiesSaveState tracking ID is no longer available");
        if (status == RepentogonEntityStateLookup::Tracked) {
            lua_pushinteger(state, Offset == kEntitySaveStateI7
                ? static_cast<lua_Integer>(original.id) : original.marker);
            return 1;
        }
    }
    lua_pushinteger(state, Read<T>(state, element, Offset,
                                   "EntitiesSaveState field"));
    return 1;
}

template <std::uintptr_t Offset>
int SetEntityStateInteger(lua_State* state) {
    const auto element = EntityStateElement(state);
    const auto value = static_cast<std::uint32_t>(
        luaL_checkinteger(state, 2));
    if constexpr (Offset == kEntitySaveStateI7) {
        save_state_ids::Words original{};
        const auto status = RepentogonEntityStateOriginal(element, &original);
        if (status == RepentogonEntityStateLookup::Invalid)
            return luaL_error(state, "EntitiesSaveState tracking ID is no longer available");
        if (status == RepentogonEntityStateLookup::Tracked) {
            original.id = value;
            if (!RepentogonUpdateEntityStateOriginal(element, original))
                return luaL_error(state, "EntitiesSaveState original fields are not writable");
            return 0;
        }
    }
    Write(state, element, Offset, value, "EntitiesSaveState field");
    return 0;
}

template <std::uintptr_t Offset>
int GetEntityStateSignedInteger(lua_State* state) {
    lua_pushinteger(state, Read<std::int32_t>(
                               state, EntityStateElement(state), Offset,
                               "EntitiesSaveState field"));
    return 1;
}

template <std::uintptr_t Offset>
int SetEntityStateSignedInteger(lua_State* state) {
    const auto element = EntityStateElement(state);
    const auto value = static_cast<std::int32_t>(
        luaL_checkinteger(state, 2));
    Write(state, element, Offset, value, "EntitiesSaveState field");
    return 0;
}

int GetEntityStateI1(lua_State* state) {
    const auto element = EntityStateElement(state);
    const auto type = Read<std::uint32_t>(
        state, element, kEntitySaveStateType, "EntitiesSaveState Type");
    const auto bits = Read<std::uint32_t>(
        state, element, kEntitySaveStateI1, "EntitiesSaveState I1");
    if (type == 4 || type == 33 || type == 292) {
        float value{};
        std::memcpy(&value, &bits, sizeof(value));
        lua_pushnumber(state, value);
    } else {
        lua_pushinteger(state, bits);
    }
    return 1;
}

int SetEntityStateI1(lua_State* state) {
    const auto element = EntityStateElement(state);
    const auto type = Read<std::uint32_t>(
        state, element, kEntitySaveStateType, "EntitiesSaveState Type");
    if (type == 4 || type == 33 || type == 292) {
        const auto value = static_cast<float>(luaL_checknumber(state, 2));
        // Match GetI1's float view. The upstream setter omits '&' before
        // intStorage1; write the field itself, never the address in its value.
        // Both PC and Switch native save/restore use the same uint32 encoding
        // for types 33/292, so this API must not invent a new disk format.
        Write(state, element, kEntitySaveStateI1, value, "EntitiesSaveState I1");
    } else {
        Write(state, element, kEntitySaveStateI1,
              static_cast<std::uint32_t>(luaL_checkinteger(state, 2)),
              "EntitiesSaveState I1");
    }
    return 0;
}

template <std::uintptr_t Offset>
int GetEntityStateBoolean(lua_State* state) {
    lua_pushboolean(state, Read<std::uint8_t>(
                               state, EntityStateElement(state), Offset,
                               "EntitiesSaveState field") != 0);
    return 1;
}

template <std::uintptr_t Offset>
int SetEntityStateBoolean(lua_State* state) {
    if (lua_isnoneornil(state, 2)) {
        return luaL_error(state, "EntitiesSaveState field expects a boolean");
    }
    Write(state, EntityStateElement(state), Offset,
          static_cast<std::uint8_t>(lua_toboolean(state, 2) != 0),
          "EntitiesSaveState field");
    return 0;
}

template <std::uintptr_t Offset>
int GetEntityStateFloat(lua_State* state) {
    lua_pushnumber(state, Read<float>(
                              state, EntityStateElement(state), Offset,
                              "EntitiesSaveState field"));
    return 1;
}

template <std::uintptr_t Offset>
int SetEntityStateFloat(lua_State* state) {
    const auto element = EntityStateElement(state);
    const auto value = static_cast<float>(luaL_checknumber(state, 2));
    Write(state, element, Offset, value, "EntitiesSaveState field");
    return 0;
}

int GetEntityStateU1(lua_State* state) {
    const auto element = EntityStateElement(state);
    const auto type = Read<std::uint32_t>(
        state, element, kEntitySaveStateType, "EntitiesSaveState Type");
    if (type == 5) {
        lua_pushboolean(state, Read<std::uint8_t>(
                                    state, element, kEntitySaveStateU1,
                                    "EntitiesSaveState U1") != 0);
    } else {
        lua_pushinteger(state, Read<std::int8_t>(
                                   state, element, kEntitySaveStateU1,
                                   "EntitiesSaveState U1"));
    }
    return 1;
}

int SetEntityStateU1(lua_State* state) {
    const auto element = EntityStateElement(state);
    const auto type = Read<std::uint32_t>(
        state, element, kEntitySaveStateType, "EntitiesSaveState Type");
    if (type == 5) {
        if (lua_isnoneornil(state, 2)) {
            return luaL_error(
                state, "EntitiesSaveState U1 expects a boolean");
        }
        Write(state, element, kEntitySaveStateU1,
              static_cast<std::uint8_t>(lua_toboolean(state, 2) != 0),
              "EntitiesSaveState U1");
    } else {
        Write(state, element, kEntitySaveStateU1,
              static_cast<std::int8_t>(luaL_checkinteger(state, 2)),
              "EntitiesSaveState U1");
    }
    return 0;
}

int GetEntityStatePosition(lua_State* state) {
    const auto pos = Read<LuaRuntime::VectorHandle>(state, EntityStateElement(state),
        kEntitySaveStatePosition, "EntitiesSaveState position");
    PushLuaVector(state, pos.x, pos.y);
    return 1;
}

int SetEntityStatePosition(lua_State* state) {
    const auto element = EntityStateElement(state);
    const auto pos = *RequireVectorArgument(state, 2);
    Write(state, element, kEntitySaveStatePosition, pos, "EntitiesSaveState position");
    return 0;
}

constexpr luaL_Reg kEntityStateMembers[] = {
    {"GetI1", GetEntityStateI1},
    {"SetI1", SetEntityStateI1},
    {"GetI2", GetEntityStateInteger<kEntitySaveStateI2>},
    {"SetI2", SetEntityStateInteger<kEntitySaveStateI2>},
    {"GetI4", GetEntityStateSignedInteger<kEntitySaveStateI4>},
    {"SetI4", SetEntityStateSignedInteger<kEntitySaveStateI4>},
    {"GetI5", GetEntityStateSignedInteger<kEntitySaveStateI5>},
    {"SetI5", SetEntityStateSignedInteger<kEntitySaveStateI5>},
    {"GetB1", GetEntityStateBoolean<kEntitySaveStateB1>},
    {"SetB1", SetEntityStateBoolean<kEntitySaveStateB1>},
    {"GetB2", GetEntityStateBoolean<kEntitySaveStateB2>},
    {"SetB2", SetEntityStateBoolean<kEntitySaveStateB2>},
    {"GetI6", GetEntityStateInteger<kEntitySaveStateI6>},
    {"SetI6", SetEntityStateInteger<kEntitySaveStateI6>},
    {"GetI7", GetEntityStateInteger<kEntitySaveStateI7>},
    {"SetI7", SetEntityStateInteger<kEntitySaveStateI7>},
    {"GetGridSpawnIdx", GetEntityStateInteger<kEntitySaveStateGridSpawnIdx, std::int16_t>},
    {"GetInitSeed", GetEntityStateInteger<kEntitySaveStateInitSeed>},
    {"GetDropSeed", GetEntityStateInteger<kEntitySaveStateDropSeed>},
    {"GetSpawnerType", GetEntityStateInteger<kEntitySaveStateSpawnerType>},
    {"GetSpawnerVariant", GetEntityStateInteger<kEntitySaveStateSpawnerVariant>},
    {"GetF1", GetEntityStateFloat<kEntitySaveStateF1>},
    {"SetF1", SetEntityStateFloat<kEntitySaveStateF1>},
    {"GetF2", GetEntityStateFloat<kEntitySaveStateF2>},
    {"SetF2", SetEntityStateFloat<kEntitySaveStateF2>},
    {"GetI8", GetEntityStateInteger<kEntitySaveStateI8>},
    {"SetI8", SetEntityStateInteger<kEntitySaveStateI8>},
    {"GetU1", GetEntityStateU1},
    {"SetU1", SetEntityStateU1},
    {"GetPos", GetEntityStatePosition},
    {"SetPos", SetEntityStatePosition},
    {"SetType", SetEntityStateInteger<kEntitySaveStateType>},
    {"SetVariant", SetEntityStateInteger<kEntitySaveStateVariant>},
    {"SetSubType", SetEntityStateInteger<kEntitySaveStateSubType>},
    {"SetI3", SetEntityStateInteger<kEntitySaveStateI3>},
    {nullptr, nullptr},
};

int EntityStateIndex(lua_State* state) {
    const auto* key = luaL_checkstring(state, 2);
    const struct {
        const char* name;
        lua_CFunction function;
    } functions[] = {
        {"GetType", RepentogonEntitiesSaveStateGetType},
        {"GetVariant", RepentogonEntitiesSaveStateGetVariant},
        {"GetSubType", RepentogonEntitiesSaveStateGetSubType},
        {"GetI3", RepentogonEntitiesSaveStateGetI3},
    };
    for (const auto& function : functions) {
        if (!std::strcmp(key, function.name)) {
            lua_pushcfunction(state, function.function);
            return 1;
        }
    }
    luaL_getmetatable(state, kEntityStateMetatable);
    lua_getfield(state, -1, "__methods");
    lua_pushvalue(state, 2);
    lua_rawget(state, -2);
    return 1;
}

int GridDescIndex(lua_State* state) {
    auto* handle = static_cast<GridDescHandle*>(lua_touserdata(state, 1));
    const auto element = LiveVectorElement(state, handle, "GridEntityDesc");
    const auto* key = luaL_checkstring(state, 2);
    if (!std::strcmp(key, "Initialized")) {
        lua_pushboolean(state, Read<std::uint8_t>(
                                  state, element, kGridDescInitialized,
                                  "GridEntityDesc Initialized") != 0);
    } else if (!std::strcmp(key, "SpawnCount")) {
        lua_pushinteger(state, Read<std::int32_t>(
                                   state, element, kGridDescSpawnCount,
                                   "GridEntityDesc SpawnCount"));
    } else if (!std::strcmp(key, "State")) {
        lua_pushinteger(state, Read<std::int32_t>(
                                   state, element, kGridDescState,
                                   "GridEntityDesc State"));
    } else if (!std::strcmp(key, "Type")) {
        lua_pushinteger(state, Read<std::int32_t>(
                                   state, element, kGridDescType,
                                   "GridEntityDesc Type"));
    } else if (!std::strcmp(key, "Variant")) {
        lua_pushinteger(state, Read<std::int32_t>(
                                   state, element, kGridDescVariant,
                                   "GridEntityDesc Variant"));
    } else if (!std::strcmp(key, "VarData")) {
        lua_pushinteger(state, Read<std::int32_t>(
                                   state, element, kGridDescVarData,
                                   "GridEntityDesc VarData"));
    } else {
        lua_pushnil(state);
    }
    return 1;
}

int GridDescNewIndex(lua_State* state) {
    auto* handle = static_cast<GridDescHandle*>(lua_touserdata(state, 1));
    const auto element = LiveVectorElement(state, handle, "GridEntityDesc");
    const auto* key = luaL_checkstring(state, 2);
    if (!std::strcmp(key, "Initialized")) {
        Write<std::uint8_t>(state, element, kGridDescInitialized,
                            lua_toboolean(state, 3) != 0,
                            "GridEntityDesc Initialized");
    } else if (!std::strcmp(key, "SpawnCount")) {
        Write<std::int32_t>(state, element, kGridDescSpawnCount,
                            static_cast<std::int32_t>(luaL_checkinteger(state, 3)),
                            "GridEntityDesc SpawnCount");
    } else if (!std::strcmp(key, "State")) {
        Write<std::int32_t>(state, element, kGridDescState,
                            static_cast<std::int32_t>(luaL_checkinteger(state, 3)),
                            "GridEntityDesc State");
    } else if (!std::strcmp(key, "Type")) {
        Write<std::int32_t>(state, element, kGridDescType,
                            static_cast<std::int32_t>(luaL_checkinteger(state, 3)),
                            "GridEntityDesc Type");
    } else if (!std::strcmp(key, "Variant")) {
        Write<std::int32_t>(state, element, kGridDescVariant,
                            static_cast<std::int32_t>(luaL_checkinteger(state, 3)),
                            "GridEntityDesc Variant");
    } else if (!std::strcmp(key, "VarData")) {
        Write<std::int32_t>(state, element, kGridDescVarData,
                            static_cast<std::int32_t>(luaL_checkinteger(state, 3)),
                            "GridEntityDesc VarData");
    } else {
        luaL_error(state, "unknown GridEntityDesc field");
    }
    return 0;
}

void NewMetatable(lua_State* state, const char* name, lua_CFunction index,
                  lua_CFunction newIndex, lua_CFunction length) {
    luaL_newmetatable(state, name);
    lua_pushcfunction(state, index);
    lua_setfield(state, -2, "__index");
    if (newIndex) {
        lua_pushcfunction(state, newIndex);
        lua_setfield(state, -2, "__newindex");
    }
    if (length) {
        lua_pushcfunction(state, length);
        lua_setfield(state, -2, "__len");
    }
    lua_pop(state, 1);
}

}  // namespace

std::uintptr_t ResolveRepentogonEntitySaveState(lua_State* state, int index) {
    if (!LuaRuntime::IsOnGameThread()) {
        luaL_error(state, "REPENTOGON save-state access requires the game thread");
    }
    index = lua_absindex(state, index);
    auto* handle = static_cast<EntityStateHandle*>(
        luaL_checkudata(state, index, kEntityStateMetatable));
    luaL_argcheck(state,
                  lua_rawlen(state, index) == sizeof(EntityStateHandle),
                  index, "invalid EntitiesSaveState view");
    return LiveVectorElement(state, handle, "EntitiesSaveState");
}

void RegisterRepentogonSaveStateViews(lua_State* state) {
    if (!state) return;
    luaL_getmetatable(state, LuaRuntime::kRoomDescriptorMetatable);
    if (!lua_istable(state, -1)) {
        luaL_error(state, "RoomDescriptor metatable is unavailable");
    }
    lua_getfield(state, -1, "__methods");
    if (!lua_istable(state, -1)) {
        luaL_error(state, "RoomDescriptor method table is unavailable");
    }
    static_cast<void>(AttachOwnerMethods(state, "RoomDescriptor", nullptr, 0));
    lua_pop(state, 2);

    NewMetatable(state, kEntityVectorMetatable, EntityVectorIndex, nullptr,
                 RepentogonEntitiesSaveStateVectorLen);
    NewMetatable(state, kGridVectorMetatable, GridVectorIndex, nullptr,
                 RepentogonGridEntitiesSaveStateVectorLen);
    NewMetatable(state, kEntityStateMetatable, EntityStateIndex, nullptr,
                 nullptr);
    NewMetatable(state, kGridDescMetatable, GridDescIndex, GridDescNewIndex,
                 nullptr);
    luaL_getmetatable(state, kEntityVectorMetatable);
    static_cast<void>(AttachOwnerMethods(state, "EntitiesSaveStateVector", nullptr, 0));
    lua_pop(state, 1);
    luaL_getmetatable(state, kGridVectorMetatable);
    static_cast<void>(AttachOwnerMethods(state, "GridEntitiesSaveStateVector", nullptr, 0));
    lua_pop(state, 1);
    luaL_getmetatable(state, kEntityStateMetatable);
    static_cast<void>(AttachOwnerMethods(state, "EntitiesSaveState", nullptr, 0));
    lua_createtable(state, 0, std::size(kEntityStateMembers) - 1);
    luaL_setfuncs(state, kEntityStateMembers, 0);
    lua_setfield(state, -2, "__methods");
    lua_pop(state, 1);
}

int RepentogonRoomDescriptorGetEntitiesSaveState(lua_State* state) {
    const auto descriptor = Descriptor(state);
    if (lua_gettop(state) != 1) return luaL_error(state, "accepts no arguments");
    PushVector(state, descriptor, kSavedEntitiesOffset, VectorKind::Entity);
    return 1;
}

int RepentogonRoomDescriptorGetDecoSaveState(lua_State* state) {
    const auto descriptor = Descriptor(state);
    if (lua_gettop(state) != 1) return luaL_error(state, "accepts no arguments");
    PushVector(state, descriptor, kSavedEffectsOffset, VectorKind::Entity);
    return 1;
}

int RepentogonRoomDescriptorGetGridEntitiesSaveState(lua_State* state) {
    const auto descriptor = Descriptor(state);
    if (lua_gettop(state) != 1) return luaL_error(state, "accepts no arguments");
    PushVector(state, descriptor, kSavedGridEntitiesOffset, VectorKind::Grid);
    return 1;
}

int RepentogonEntitiesSaveStateVectorGet(lua_State* state) {
    auto* handle = static_cast<VectorHandle*>(luaL_checkudata(
        state, 1, kEntityVectorMetatable));
    const auto index = static_cast<std::uint32_t>(luaL_checkinteger(state, 2));
    const auto vector = engine_memory::AddressOf(handle->vector);
    const auto view = ReadVector(state, vector, kEntitySaveStateStride,
                                 "EntitiesSaveStateVector");
    const auto count = (view.end - view.begin) / view.stride;
    if (index >= count) return luaL_argerror(state, 2, "index out of range");
    auto* element = static_cast<EntityStateHandle*>(
        lua_newuserdata(state, sizeof(EntityStateHandle)));
    *element = {handle->vector,
                engine_memory::AsObject(view.begin + index * view.stride),
                index, 0};
    luaL_getmetatable(state, kEntityStateMetatable);
    lua_setmetatable(state, -2);
    return 1;
}

int RepentogonEntitiesSaveStateVectorGetByType(lua_State* state) {
    auto* handle = static_cast<VectorHandle*>(luaL_checkudata(
        state, 1, kEntityVectorMetatable));
    const auto type = static_cast<std::int32_t>(
        luaL_checkinteger(state, 2));
    const auto variant = static_cast<std::int32_t>(
        luaL_optinteger(state, 3, 0));
    const auto subtype = static_cast<std::int32_t>(
        luaL_optinteger(state, 4, 0));
    const auto vector = engine_memory::AddressOf(handle->vector);
    const auto view = ReadVector(state, vector, kEntitySaveStateStride,
                                 "EntitiesSaveStateVector");
    lua_newtable(state);
    lua_Integer outputIndex = 1;
    for (auto element = view.begin; element != view.end;
         element += view.stride) {
        if (Read<std::uint32_t>(state, element, kEntitySaveStateType,
                                "EntitiesSaveState Type") !=
            static_cast<std::uint32_t>(type)) {
            continue;
        }
        if (variant != -1 &&
            Read<std::uint32_t>(state, element, kEntitySaveStateVariant,
                                "EntitiesSaveState Variant") !=
                static_cast<std::uint32_t>(variant)) {
            continue;
        }
        if (subtype != -1 &&
            Read<std::uint32_t>(state, element, kEntitySaveStateSubType,
                                "EntitiesSaveState SubType") !=
                static_cast<std::uint32_t>(subtype)) {
            continue;
        }
        auto* result = static_cast<EntityStateHandle*>(
            lua_newuserdata(state, sizeof(EntityStateHandle)));
        *result = {
            handle->vector,
            engine_memory::AsObject(element),
            static_cast<std::uint32_t>((element - view.begin) / view.stride),
            0,
        };
        luaL_getmetatable(state, kEntityStateMetatable);
        lua_setmetatable(state, -2);
        lua_rawseti(state, -2, outputIndex++);
    }
    return 1;
}

int RepentogonEntitiesSaveStateVectorLen(lua_State* state) {
    auto* handle = static_cast<VectorHandle*>(luaL_checkudata(
        state, 1, kEntityVectorMetatable));
    const auto vector = engine_memory::AddressOf(handle->vector);
    const auto begin = Read<std::uintptr_t>(state, vector, 0,
                                            "EntitiesSaveStateVector begin");
    const auto end = Read<std::uintptr_t>(state, vector, sizeof(std::uintptr_t),
                                          "EntitiesSaveStateVector end");
    if (begin == 0 && end == 0) {
        lua_pushinteger(state, 0);
        return 1;
    }
    if (!begin || end < begin || (end - begin) % kEntitySaveStateStride != 0 ||
        (end - begin) / kEntitySaveStateStride > 0x10000) {
        return luaL_error(state, "EntitiesSaveStateVector vector is invalid");
    }
    lua_pushinteger(state, static_cast<lua_Integer>(
                               (end - begin) / kEntitySaveStateStride));
    return 1;
}

int RepentogonEntitiesSaveStateVectorClear(lua_State* state) {
    if (lua_rawlen(state, 1) != sizeof(VectorHandle)) {
        return luaL_error(state, "EntitiesSaveStateVector reference is invalid");
    }
    auto* handle = static_cast<VectorHandle*>(luaL_checkudata(
        state, 1, kEntityVectorMetatable));
    if (!LuaRuntime::IsOnGameThread()) {
        return luaL_error(state, "REPENTOGON save-state access requires the game thread");
    }
    if (!handle || !handle->vector ||
        handle->kind != static_cast<std::uint32_t>(VectorKind::Entity)) {
        return luaL_error(state, "EntitiesSaveStateVector is no longer available");
    }
    const auto vector = engine_memory::AddressOf(handle->vector);
    if (!engine_memory::EngineMemoryWritable(vector, 0x18)) {
        return luaL_error(state, "EntitiesSaveStateVector is not writable");
    }
    const auto begin = Read<std::uintptr_t>(state, vector, 0,
                                            "EntitiesSaveStateVector begin");
    const auto end = Read<std::uintptr_t>(state, vector, sizeof(std::uintptr_t),
                                          "EntitiesSaveStateVector end");
    const auto capacity = Read<std::uintptr_t>(
        state, vector, 2 * sizeof(std::uintptr_t),
        "EntitiesSaveStateVector capacity");
    if (begin == 0 && end == 0) {
        if (capacity != 0) {
            return luaL_error(state, "EntitiesSaveStateVector is invalid");
        }
    } else if (!begin || !end || end < begin || capacity < end ||
               (begin & (alignof(std::uintptr_t) - 1)) != 0 ||
               (end - begin) % kEntitySaveStateStride != 0 ||
               (capacity - begin) % kEntitySaveStateStride != 0 ||
               (end - begin) / kEntitySaveStateStride > 0x10000 ||
               (capacity - begin) / kEntitySaveStateStride > 0x10000 ||
               (end != begin &&
                !engine_memory::EngineMemoryWritable(begin, end - begin))) {
        return luaL_error(state, "EntitiesSaveStateVector is invalid");
    }
    std::uintptr_t host{};
#if !defined(__SWITCH__)
    if (!g_EntitySaveStateAssignHost) {
        return luaL_error(state,
                          "EntitiesSaveStateVector clear host binding is unavailable");
    }
    host = engine_call::AddressOfFunction(g_EntitySaveStateAssignHost);
#endif
    using Assign = void (*)(void*, const void*, const void*);
    const auto assign = engine_call::AsFunction<Assign>(
        api100_native::Resolve(state,
                               {kEntitySaveStateVectorAssignOffset,
                                kEntitySaveStateVectorAssignGuard.data()},
                               g_EntitySaveStateAssignCache, host));
    const auto first = engine_memory::AsObject(begin);
    assign(engine_memory::AsObject(vector), first, first);
    return 0;
}

int RepentogonEntitiesSaveStateGetType(lua_State* state) {
    auto* handle = static_cast<EntityStateHandle*>(
        luaL_checkudata(state, 1, kEntityStateMetatable));
    const auto element = LiveVectorElement(state, handle, "EntitiesSaveState");
    lua_pushinteger(state, Read<std::uint32_t>(
                               state, element, kEntitySaveStateType,
                               "EntitiesSaveState Type"));
    return 1;
}

int RepentogonEntitiesSaveStateGetVariant(lua_State* state) {
    auto* handle = static_cast<EntityStateHandle*>(
        luaL_checkudata(state, 1, kEntityStateMetatable));
    const auto element = LiveVectorElement(state, handle, "EntitiesSaveState");
    lua_pushinteger(state, Read<std::uint32_t>(
                               state, element, kEntitySaveStateVariant,
                               "EntitiesSaveState Variant"));
    return 1;
}

int RepentogonEntitiesSaveStateGetSubType(lua_State* state) {
    auto* handle = static_cast<EntityStateHandle*>(
        luaL_checkudata(state, 1, kEntityStateMetatable));
    const auto element = LiveVectorElement(state, handle, "EntitiesSaveState");
    lua_pushinteger(state, Read<std::uint32_t>(
                               state, element, kEntitySaveStateSubType,
                               "EntitiesSaveState SubType"));
    return 1;
}

int RepentogonEntitiesSaveStateGetI3(lua_State* state) {
    auto* handle = static_cast<EntityStateHandle*>(
        luaL_checkudata(state, 1, kEntityStateMetatable));
    const auto element = LiveVectorElement(state, handle, "EntitiesSaveState");
    lua_pushinteger(state, Read<std::int32_t>(
                               state, element, kEntitySaveStateI3,
                               "EntitiesSaveState I3"));
    return 1;
}

int RepentogonGridEntitiesSaveStateVectorGet(lua_State* state) {
    auto* handle = static_cast<VectorHandle*>(luaL_checkudata(
        state, 1, kGridVectorMetatable));
    const auto index = static_cast<std::uint32_t>(luaL_checkinteger(state, 2));
    const auto vector = engine_memory::AddressOf(handle->vector);
    const auto view = ReadVector(state, vector, kGridEntityDescStride,
                                 "GridEntitiesSaveStateVector");
    const auto count = (view.end - view.begin) / view.stride;
    if (index >= count) return luaL_argerror(state, 2, "index out of range");
    auto* element = static_cast<GridDescHandle*>(
        lua_newuserdata(state, sizeof(GridDescHandle)));
    *element = {handle->vector,
                engine_memory::AsObject(view.begin + index * view.stride),
                index, 0};
    luaL_getmetatable(state, kGridDescMetatable);
    lua_setmetatable(state, -2);
    return 1;
}

int RepentogonGridEntitiesSaveStateVectorGetByType(lua_State* state) {
    auto* handle = static_cast<VectorHandle*>(luaL_checkudata(
        state, 1, kGridVectorMetatable));
    const auto type = static_cast<std::int32_t>(
        luaL_checkinteger(state, 2));
    const auto vector = engine_memory::AddressOf(handle->vector);
    const auto view = ReadVector(state, vector, kGridEntityDescStride,
                                 "GridEntitiesSaveStateVector");
    lua_newtable(state);
    lua_Integer outputIndex = 1;
    for (auto element = view.begin; element != view.end;
         element += view.stride) {
        if (Read<std::int32_t>(state, element, kGridDescType,
                               "GridEntityDesc Type") != type) {
            continue;
        }
        auto* result = static_cast<GridDescHandle*>(
            lua_newuserdata(state, sizeof(GridDescHandle)));
        *result = {
            handle->vector,
            engine_memory::AsObject(element),
            static_cast<std::uint32_t>((element - view.begin) / view.stride),
            0,
        };
        luaL_getmetatable(state, kGridDescMetatable);
        lua_setmetatable(state, -2);
        lua_rawseti(state, -2, outputIndex++);
    }
    return 1;
}

int RepentogonGridEntitiesSaveStateVectorLen(lua_State* state) {
    auto* handle = static_cast<VectorHandle*>(luaL_checkudata(
        state, 1, kGridVectorMetatable));
    const auto vector = engine_memory::AddressOf(handle->vector);
    const auto view = ReadVector(state, vector, kGridEntityDescStride,
                                 "GridEntitiesSaveStateVector");
    lua_pushinteger(state, static_cast<lua_Integer>(
                               (view.end - view.begin) / view.stride));
    return 1;
}

int RepentogonGridEntitiesSaveStateVectorClear(lua_State* state) {
    if (lua_rawlen(state, 1) != sizeof(VectorHandle)) {
        return luaL_error(state, "GridEntitiesSaveStateVector reference is invalid");
    }
    auto* handle = static_cast<VectorHandle*>(luaL_checkudata(
        state, 1, kGridVectorMetatable));
    if (!LuaRuntime::IsOnGameThread()) {
        return luaL_error(state, "REPENTOGON save-state access requires the game thread");
    }
    if (!handle || !handle->vector ||
        handle->kind != static_cast<std::uint32_t>(VectorKind::Grid)) {
        return luaL_error(state, "GridEntitiesSaveStateVector is no longer available");
    }
    const auto vector = engine_memory::AddressOf(handle->vector);
    const auto begin = Read<std::uintptr_t>(state, vector, 0,
                                            "GridEntitiesSaveStateVector begin");
    const auto end = Read<std::uintptr_t>(state, vector, sizeof(std::uintptr_t),
                                          "GridEntitiesSaveStateVector end");
    if (begin == 0 && end == 0) {
        return 0;
    }
    if (!begin || end < begin || (end - begin) % kGridEntityDescStride != 0 ||
        (end - begin) / kGridEntityDescStride > 0x10000 ||
        (end != begin &&
         !engine_memory::EngineMemoryWritable(begin, end - begin))) {
        return luaL_error(state, "GridEntitiesSaveStateVector is invalid");
    }
    for (auto element = begin; element != end; element += kGridEntityDescStride) {
        Write<std::int32_t>(state, element, kGridDescType, 0,
                            "GridEntityDesc Type");
    }
    return 0;
}

#if !defined(__SWITCH__)
void SetRepentogonSaveStateNativeTestBindings(
    RepentogonSaveStateNativeTestBindings bindings) noexcept {
    g_EntitySaveStateAssignHost = bindings.entityAssign;
}
#endif

}
