#pragma once

#include <string_view>

struct TargetModule;
namespace isaac::runtime::zipmod {
// Game thread, after native storage binding and before the first manifest scan.
void Mount(const TargetModule& module) noexcept;

class Archive;
const Archive* ResourceRoot(std::string_view root) noexcept;
// Explicit metadata and content paths bypass the resource override search.
char* ResolveModFile(std::string_view path) noexcept;
// Return an engine-owned path, just like the native content manager.
char* ResolveResource(const Archive& archive, std::string_view candidate,
                      std::size_t relativeOffset) noexcept;
}
