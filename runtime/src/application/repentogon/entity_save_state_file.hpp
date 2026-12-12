#pragma once
#include "application/repentogon/entity_save_state_ids.hpp"
#include <span>

namespace isaac::runtime::save_state_ids {
inline constexpr std::size_t kMaxFileStates=0x1ffff;
enum class FileStatus : std::uint8_t {Ok,Truncated,Version,Checksum,Section,Count};
struct EncodedFile {
    FileStatus status{FileStatus::Ok};
    std::vector<std::uint8_t> bytes;
};
struct DecodedFile {
    FileStatus status{FileStatus::Ok};
    std::vector<Words> fields;
};
// Pinned PC v1 format: checksum, sENT, count, original word pairs, eENT.
EncodedFile EncodeFile(std::span<const Words>,std::uint32_t checksum);
DecodedFile DecodeFile(std::span<const std::uint8_t>,std::uint32_t checksum,
                       std::size_t minimumCount=0);
}
