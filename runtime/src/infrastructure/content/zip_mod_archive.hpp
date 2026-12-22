#pragma once

#include <cstdint>
#include <memory>
#include <string_view>

namespace isaac::runtime::zipmod {
using View = std::string_view;
using Byte = std::uint8_t;
using Handle = std::uint64_t;
using ReadAt = std::uint32_t (*)(std::uint64_t*, Handle, std::int64_t, void*, std::size_t);
struct Codec {
    int (*init)(void*, int, const char*, int);
    int (*inflate)(void*, int);
    int (*end)(void*);
};
struct Member {
    View path;
    std::uint32_t offset, compressed, size, crc;
    std::uint16_t method, nameLength;
};
struct Directory {
    View prefix;
    std::size_t cursor;
    int mode;
};
int Compare(View a, View b) noexcept;

// The immutable index owns the name storage. Each open file has its own decoder.
class Archive {
    std::unique_ptr<Byte[]> table_;
    std::unique_ptr<Member[]> files_;
    std::size_t count_{};
    std::uint32_t tableOffset_{};
    ReadAt read_{};
    Handle handle_{};
    std::size_t Lower(View path) const noexcept;
public:
    View root;
    std::size_t bytes{};
    bool Load(Handle handle, ReadAt read, std::uint64_t length, View stem, std::size_t budget) noexcept;
    bool Read(std::uint64_t offset, void* data, std::size_t size) const noexcept;
    const Member* Find(View path) const noexcept;
    bool Open(View path, int mode, Directory& dir) const noexcept;
    bool Next(Directory& dir, View& name, bool& folder, std::uint32_t& size) const noexcept;
};

class Reader {
    struct Decoder;
    Decoder* decoder_{};
    std::uint64_t start_{};
    std::uint32_t position_{}, crc_{~0u};
    bool sequential_{true};
    bool Consume(const Archive&, const Member&, Byte*, std::size_t) noexcept;
public:
    Reader() = default;
    Reader(const Reader&) = delete;
    ~Reader();
    void Reset() noexcept;
    bool Read(const Archive&, const Member&, const Codec&, std::uint32_t offset,
              void* data, std::size_t length) noexcept;
};
} // namespace isaac::runtime::zipmod
