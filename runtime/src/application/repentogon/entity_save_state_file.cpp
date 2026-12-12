#include "application/repentogon/entity_save_state_file.hpp"
#include <bit>

namespace isaac::runtime::save_state_ids {
namespace {
constexpr std::uint32_t kVersion=1,kStart=0x73454e54,kEnd=0x65454e54;
std::uint32_t Read(std::span<const std::uint8_t> bytes,std::size_t offset) noexcept {
    return std::uint32_t{bytes[offset]}|(std::uint32_t{bytes[offset+1]}<<8)|
        (std::uint32_t{bytes[offset+2]}<<16)|(std::uint32_t{bytes[offset+3]}<<24);
}
void Append(std::vector<std::uint8_t>& bytes,std::uint32_t word) {
    for(unsigned shift=0;shift<32;shift+=8)bytes.push_back(static_cast<std::uint8_t>(word>>shift));
}
}
EncodedFile EncodeFile(std::span<const Words> fields,std::uint32_t checksum) {
    if(fields.size()>kMaxFileStates)return {FileStatus::Count,{}};
    EncodedFile result;result.bytes.reserve(20+fields.size()*8);
    Append(result.bytes,kVersion);Append(result.bytes,checksum);Append(result.bytes,kStart);
    Append(result.bytes,static_cast<std::uint32_t>(fields.size()));
    for(const auto& field:fields) {
        Append(result.bytes,field.id);
        Append(result.bytes,std::bit_cast<std::uint32_t>(field.marker));
    }
    Append(result.bytes,kEnd);return result;
}
DecodedFile DecodeFile(std::span<const std::uint8_t> bytes,std::uint32_t checksum,
                       std::size_t minimumCount) {
    if(bytes.size()<20)return {FileStatus::Truncated,{}};
    if(Read(bytes,0)!=kVersion)return {FileStatus::Version,{}};
    if(Read(bytes,4)!=checksum)return {FileStatus::Checksum,{}};
    if(Read(bytes,8)!=kStart)return {FileStatus::Section,{}};
    const auto count=Read(bytes,12);
    if(count>kMaxFileStates||count<minimumCount)return {FileStatus::Count,{}};
    const auto footer=16+std::size_t{count}*8;
    if(bytes.size()<footer+4)return {FileStatus::Truncated,{}};
    if(Read(bytes,footer)!=kEnd)return {FileStatus::Section,{}};
    // File framing and count are checked before reserving any untrusted size.
    DecodedFile result;result.fields.reserve(count);
    for(std::size_t i=0;i<count;++i)
        result.fields.push_back({Read(bytes,16+i*8),
            std::bit_cast<std::int32_t>(Read(bytes,20+i*8))});
    return result;
}
}
