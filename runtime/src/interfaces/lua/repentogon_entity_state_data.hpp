#pragma once
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
struct lua_State;

namespace isaac::runtime {
namespace save_state_ids {struct Words;}
enum class RepentogonEntityStateLookup {Untracked, Tracked, Invalid};
struct RepentogonEntityStateDataPort {
    bool (*stateId)(std::uintptr_t state, std::uint32_t* id) noexcept{};
    RepentogonEntityStateLookup (*original)(std::uintptr_t, save_state_ids::Words*) noexcept{};
    bool (*updateOriginal)(std::uintptr_t, const save_state_ids::Words&) noexcept{};
};
void SetRepentogonEntityStateDataPort(const RepentogonEntityStateDataPort*) noexcept;
// Internal persistence owner exists even while public extensions are OFF.
// It publishes no API table, enum or callback capability.
void PrepareRepentogonEntityStateData(lua_State*);
void RegisterRepentogonEntityStateData(lua_State*);
void ResetRepentogonEntityStateData() noexcept;
bool RepentogonEntityStateDataReady() noexcept;
RepentogonEntityStateLookup RepentogonEntityStateOriginal(
    std::uintptr_t, save_state_ids::Words*) noexcept;
bool RepentogonUpdateEntityStateOriginal(std::uintptr_t, const save_state_ids::Words&) noexcept;
bool RepentogonStoreEntityStateData(std::uintptr_t entity, std::uint32_t id) noexcept;
bool RepentogonRestoreEntityStateData(std::uintptr_t entity, std::uint32_t id) noexcept;
bool RepentogonClearEntityStateData(std::span<const std::uint32_t> ids) noexcept;
bool RepentogonCopyEntityStateData(std::span<const std::uint32_t> sources,
                                   std::span<const std::uint32_t> targets) noexcept;
bool RepentogonExportEntityStateData(std::span<const std::uint32_t> ids,
                                     std::uint32_t checksum, std::string* output) noexcept;
bool RepentogonImportEntityStateData(std::span<const std::uint32_t> sources,
                                     std::span<const std::uint32_t> targets,
                                     std::string_view text, std::uint32_t checksum) noexcept;
int RepentogonEntityStateGetEntityData(lua_State*);
int RepentogonEntityStateTryGetEntityData(lua_State*);
int RepentogonEntityStateGetSavedData(lua_State*);
int RepentogonEntityStateTryGetSavedData(lua_State*);
}
