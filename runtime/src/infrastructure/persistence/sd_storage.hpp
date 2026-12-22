#pragma once

#include "infrastructure/persistence/sd_save_file_adapter.hpp"

namespace isaac::runtime {

// Call only from an engine-owned thread, before Mod discovery and Lua startup.
// Initialisation is attempted once; failure stays visible through the SD port.
[[nodiscard]] Status InitializeSdStorage(SdSaveFileAdapter&) noexcept;

// Graphics starts before the session selects a profile. Do not open account
// services or publish a save port when reading these machine-wide settings.
[[nodiscard]] Status ReadDisplaySettings(char* data, std::size_t capacity, std::size_t* size) noexcept;
[[nodiscard]] Status WriteDisplaySettings(std::string_view data) noexcept;

// Game-thread read of a global runtime file, not a game save or per-user file.
[[nodiscard]] Status ReadRuntimeSdFile(std::string_view name, char* out,
                                       std::size_t capacity, std::size_t* size) noexcept;

struct SdStorageState {
    std::uint64_t magic{0x31524f5453445341ULL};
    std::uint32_t version{1}, stage{}, result{}, reserved{};
    std::uint64_t sdkBase{}, ownerThread{};
};
extern SdStorageState g_SdStorageState;

} // namespace isaac::runtime
