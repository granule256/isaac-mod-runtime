#include "entity_init_hook.hpp"
#if defined(EXL_LAYERED_RUNTIME)
#include "mod_resource_redirect.hpp"
#endif
#include "interfaces/lua/entity_lifetime.hpp"
#include "infrastructure/memory/engine_field_access.hpp"

namespace isaac::runtime {
// Every native reinitialization goes through the base Init, including Morph.
// Clear at its return, before the derived initializer can notify Lua consumers.
void RunNativeEntityInit(const EntityInitNativeBindings* native, NativeEntityInitKind kind,
    void* entity, std::uint32_t type, std::uint32_t variant,
    std::uint32_t subtype, std::uint32_t seed) noexcept {
    if (native == nullptr || native->init == nullptr) __builtin_trap();
#if defined(EXL_LAYERED_RUNTIME)
    if (kind == NativeEntityInitKind::Effect && type == 1000 && variant == 99) {
        bridge::ScopedSplashRedirectMisses misses;
        native->init(entity, type, variant, subtype, seed);
    } else
#endif
    {
        native->init(entity, type, variant, subtype, seed);
    }
    const auto address = engine_memory::AddressOf(entity);
    switch (kind) {
        case NativeEntityInitKind::Base:
            ReinitializeEntityLifetime(address);
            // NPC types exclude the built-in projectile/tear families and 1000
            // effects. Reset only at native Init, never at a late observation.
            if (IsNpcInitializationType(static_cast<std::int32_t>(type)))
                LuaRuntime::ResetNpcInitialization(address);
            break;
        case NativeEntityInitKind::Tear: LuaRuntime::DispatchNativeTearInit(address); break;
        case NativeEntityInitKind::Effect: LuaRuntime::DispatchNativeEffectInit(address); break;
        case NativeEntityInitKind::Familiar: LuaRuntime::DispatchNativeFamiliarInit(address); break;
        case NativeEntityInitKind::Pickup: LuaRuntime::DispatchNativePickupInit(address); break;
    }
}
}
