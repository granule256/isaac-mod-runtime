#pragma once
#include "application/repentogon/entity_save_state_ids.hpp"
#include "application/repentogon/entity_save_state_file.hpp"
#include <optional>
#include <span>
#include <unordered_map>

namespace isaac::runtime::save_state_ids {
struct SerializedId {Kind kind{};Words original{};};
class Encoder {
public:
    explicit Encoder(const Store& store):store_(store){}
    Result Encode(Kind,const Words&);
    std::span<const SerializedId> Records() const noexcept {return records_;}
    std::span<const std::uint32_t> SourceIds() const noexcept {return sources_;}
    Status State() const noexcept {return error_;}
private:
    const Store& store_;
    std::vector<SerializedId> records_;
    std::vector<std::uint32_t> sources_;
    std::unordered_map<std::uint32_t,std::uint32_t> local_;
    Status error_{Status::Ok};
};
struct StateInput {Kind kind{};std::uintptr_t identity{};Words words{};};
struct DecodedId {
    Kind kind{};
    std::uint32_t id{};
    std::optional<std::uint32_t> sourceId;
    std::uintptr_t identity{};
};
struct DecodedStates {
    Status status{Status::Ok};
    std::vector<Words> states;
    std::vector<DecodedId> ids;
};
enum class ReadMode : std::uint8_t {Tagged,Legacy};
// Legacy must be selected only after the native file is identified as predating ESSM.
DecodedStates DecodeBatch(Store&,std::span<const StateInput>,std::span<const SerializedId>,
                          ReadMode=ReadMode::Tagged);
struct DecodedFileStates {
    FileStatus fileStatus{FileStatus::Ok};
    DecodedStates result;
};
DecodedFileStates DecodeFileBatch(Store&,std::span<const StateInput>,
    std::span<const std::uint8_t> bytes,std::uint32_t checksum);
}
