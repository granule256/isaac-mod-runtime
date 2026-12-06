#pragma once

struct lua_State;

namespace isaac::runtime {

struct RepentogonBatch;

// REPENTOGON GridEntity downcasts that are not part of the vanilla API.
// The handlers only inspect the live GridEntity type and exact Switch vtable;
// they do not call engine methods.
extern const RepentogonBatch kRepentogonGridEntityBatch;

[[nodiscard]] const RepentogonBatch& GridEntityBatch() noexcept;

}  // namespace isaac::runtime
