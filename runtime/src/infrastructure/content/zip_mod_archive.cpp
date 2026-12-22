#include "infrastructure/content/zip_mod_archive.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <new>

namespace isaac::runtime::zipmod {
namespace {
std::uint16_t U16(const Byte* p) { return p[0] | (p[1] << 8); }
std::uint32_t U32(const Byte* p) { return U16(p) | (std::uint32_t(U16(p + 2)) << 16); }
int Fold(unsigned char c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
bool Prefix(View path, View prefix) {
    return path.size() >= prefix.size() && !Compare(path.substr(0, prefix.size()), prefix);
}
bool Safe(View path) {
    if (path.empty() || path.size() > 0x300 || path.find_first_of(":\\\0", 0, 3) != View::npos) return false;
    while (!path.empty()) {
        auto name = path.substr(0, path.find('/'));
        if (name.empty() || name == "." || name == "..") return false;
        path.remove_prefix(std::min(path.size(), name.size() + 1));
    }
    return true;
}
constexpr auto kCrc = [] {
    std::array<std::uint32_t, 256> table{};
    for (unsigned i = 0; i < 256; ++i) {
        auto v = i;
        for (int bit = 0; bit < 8; ++bit) v = (v >> 1) ^ ((v & 1) ? 0xedb88320u : 0);
        table[i] = v;
    }
    return table;
}();
} // namespace

int Compare(View a, View b) noexcept {
    for (std::size_t i = 0; i < std::min(a.size(), b.size()); ++i)
        if (int d = Fold(a[i]) - Fold(b[i])) return d;
    return (a.size() > b.size()) - (a.size() < b.size());
}

bool Archive::Read(std::uint64_t offset, void* data, std::size_t size) const noexcept {
    std::uint64_t got{};
    return offset <= tableOffset_ && size <= tableOffset_ - offset &&
           !read_(&got, handle_, offset, data, size) && got == size;
}

bool Archive::Load(Handle handle, ReadAt read, std::uint64_t length, View stem,
                   std::size_t budget) noexcept {
    if (length < 22 || length > UINT32_MAX || !read) return false;
    handle_ = handle;
    read_ = read;
    tableOffset_ = length;
    const auto n = std::min<std::size_t>(length, 65535 + 22);
    std::unique_ptr<Byte[]> tail(new (std::nothrow) Byte[n]);
    if (!tail || !Read(length - n, tail.get(), n)) return false;
    auto end = tail.get() + n - 22;
    while (U32(end) != 0x06054b50 || U16(end + 20) != tail.get() + n - 22 - end) {
        if (end == tail.get()) return false;
        --end;
    }
    const auto entries = U16(end + 10);
    const auto size = U32(end + 12), offset = U32(end + 16);
    bytes = size + entries * sizeof(Member);
    if (U32(end + 4) || U16(end + 8) != entries || !entries || entries == 65535 ||
        size < entries * 46u || bytes > budget ||
        std::uint64_t(offset) + size != length - n + (end - tail.get())) return false;
    tail.reset();
    table_.reset(new (std::nothrow) Byte[size]);
    files_.reset(new (std::nothrow) Member[entries]);
    if (!files_ || !table_ || !Read(offset, table_.get(), size)) return false;
    tableOffset_ = offset;
    std::size_t pos = 0, depth = View::npos;
    View prefix;
    bool ambiguous = false;
    for (unsigned i = 0; i < entries; ++i) {
        auto p = table_.get() + pos;
        if (size - pos < 46 || U32(p) != 0x02014b50) return false;
        const auto len = U16(p + 28), method = U16(p + 10);
        pos += 46u + len + U16(p + 30) + U16(p + 32);
        if (pos > size || U16(p + 34) || (U16(p + 8) & ~0x80e) || (method && method != 8)) return false;
        auto text = reinterpret_cast<char*>(p + 46);
        std::replace(text, text + len, '\\', '/');
        View path(text, len);
        if (!Safe(path)) return false;
        if (path.back() == '/' || path.starts_with("__MACOSX/")) continue;
        Member m{path, U32(p + 42), U32(p + 20), U32(p + 24), U32(p + 16), method, len};
        if (m.size > (256u << 20) || (!method && m.size != m.compressed) ||
            std::uint64_t(m.offset) + 30 + len + m.compressed > offset) return false;
        files_[count_++] = m;
        // A nested script can itself be named main.lua. Prefer the shallowest mod root.
        std::size_t level = 0;
        for (std::size_t at = 0; at < path.size(); ++level) {
            auto part = path.substr(at, path.find('/', at) - at);
            const bool leaf = at + part.size() == path.size();
            if (leaf ? (!Compare(part, "main.lua") || !Compare(part, "metadata.xml")) :
                       (!Compare(part, "resources") || !Compare(part, "resources-dlc3") || !Compare(part, "content"))) {
                if (level < depth) { prefix = path.substr(0, at); depth = level; ambiguous = false; }
                else if (level == depth && Compare(prefix, path.substr(0, at))) ambiguous = true;
                break;
            }
            at += part.size() + 1;
        }
    }
    if (pos != size || depth == View::npos || ambiguous) return false;
    root = prefix.empty() ? stem : prefix.substr(0, prefix.size() - 1);
    root.remove_prefix(root.rfind('/') + 1);
    if (root.size() >= 256 || !Safe(root)) return false;
    std::size_t kept = 0;
    for (std::size_t i = 0; i < count_; ++i) {
        auto m = files_[i];
        if (!Prefix(m.path, prefix)) continue;
        m.path.remove_prefix(prefix.size());
        files_[kept++] = m;
    }
    count_ = kept;
    std::sort(files_.get(), files_.get() + count_, [](const Member& a, const Member& b) {
        return Compare(a.path, b.path) < 0;
    });
    for (std::size_t i = 1; i < count_; ++i)
        if (!Compare(files_[i - 1].path, files_[i].path)) return false;
    return count_ != 0;
}

std::size_t Archive::Lower(View path) const noexcept {
    return std::lower_bound(files_.get(), files_.get() + count_, path,
        [](const Member& m, View p) { return Compare(m.path, p) < 0; }) - files_.get();
}
const Member* Archive::Find(View path) const noexcept {
    auto i = Lower(path);
    return i < count_ && !Compare(files_[i].path, path) ? &files_[i] : nullptr;
}
bool Archive::Open(View path, int mode, Directory& dir) const noexcept {
    char key[0x301];
    if (path.size() >= sizeof(key)) return false;
    if (!path.empty()) {
        std::memcpy(key, path.data(), path.size());
        key[path.size()] = '/';
        path = View(key, path.size() + 1);
    }
    auto i = Lower(path);
    if (i == count_ || !Prefix(files_[i].path, path)) return false;
    dir = {files_[i].path.substr(0, path.size()), i, mode};
    return true;
}
bool Archive::Next(Directory& dir, View& name, bool& folder, std::uint32_t& size) const noexcept {
    while (dir.cursor < count_) {
        const auto& m = files_[dir.cursor];
        if (!Prefix(m.path, dir.prefix)) break;
        ++dir.cursor;
        const auto rest = m.path.substr(dir.prefix.size());
        name = rest.substr(0, rest.find('/'));
        folder = name.size() != rest.size();
        size = folder ? 0 : m.size;
        if (folder) {
            const auto sub = m.path.substr(0, dir.prefix.size() + name.size() + 1);
            while (dir.cursor < count_ && Prefix(files_[dir.cursor].path, sub)) ++dir.cursor;
        }
        if (dir.mode & (folder ? 1 : 2)) return true;
    }
    return false;
}

struct Reader::Decoder {
    // LP64 z_stream layout used by the game's image decoder.
    struct Stream {
        Byte* input; std::uint32_t available; std::uint64_t totalIn;
        Byte* output; std::uint32_t remaining; std::uint64_t totalOut;
        std::uint64_t reserved[8];
    } stream{};
    static_assert(sizeof(Stream) == 112);
    Codec codec{};
    std::uint32_t loaded{};
    Byte buffer[32768];
    Byte discard[4096];
};
Reader::~Reader() { Reset(); }
void Reader::Reset() noexcept {
    if (decoder_) {
        decoder_->codec.end(&decoder_->stream);
        delete decoder_;
        decoder_ = nullptr;
    }
    start_ = position_ = 0;
    crc_ = ~0u;
    sequential_ = true;
}

bool Reader::Consume(const Archive& a, const Member& m, Byte* out, std::size_t length) noexcept {
    if (!decoder_) {
        if (!a.Read(start_ + position_, out, length)) return false;
    } else {
        auto& d = *decoder_;
        auto& s = d.stream;
        s.output = out;
        s.remaining = length;
        Byte extra{};
        // At EOF require both the exact uncompressed length and a complete raw stream.
        const bool last = position_ + length == m.size;
        while (s.remaining || last) {
            if (!s.available && d.loaded < m.compressed) {
                s.available = std::min<std::size_t>(sizeof(d.buffer), m.compressed - d.loaded);
                if (!a.Read(start_ + d.loaded, d.buffer, s.available)) return false;
                s.input = d.buffer;
                d.loaded += s.available;
            }
            if (!s.remaining) { s.output = &extra; s.remaining = 1; }
            const auto before = s.available;
            const auto remaining = s.remaining;
            const int rc = d.codec.inflate(&s, 0);
            if (s.totalOut > m.size) return false;
            if (rc == 1) {
                if (!last || s.totalOut != m.size || s.totalIn != m.compressed) return false;
                break;
            }
            if (rc || (before == s.available && remaining == s.remaining)) return false;
        }
    }
    if (sequential_)
        for (std::size_t i = 0; i < length; ++i) crc_ = (crc_ >> 8) ^ kCrc[(crc_ ^ out[i]) & 255];
    position_ += length;
    return !sequential_ || position_ != m.size || ~crc_ == m.crc;
}

bool Reader::Read(const Archive& a, const Member& m, const Codec& codec, std::uint32_t offset,
                  void* data, std::size_t length) noexcept {
    if (offset > m.size || length > m.size - offset || (!data && length)) return false;
    if (!length) return true;
    if (offset < position_) Reset();
    if (!start_) {
        Byte header[30];
        if (!a.Read(m.offset, header, sizeof(header)) || U32(header) != 0x04034b50 ||
            U16(header + 8) != m.method || (U16(header + 6) & ~0x80e) ||
            U16(header + 26) != m.nameLength) return false;
        const auto start = std::uint64_t(m.offset) + 30 + m.nameLength + U16(header + 28);
        if (m.method) {
            auto d = new (std::nothrow) Decoder;
            if (!d || !codec.init || !codec.inflate || !codec.end ||
                codec.init(&d->stream, -15, "1.1.4", sizeof(d->stream))) { delete d; return false; }
            d->codec = codec;
            decoder_ = d;
        }
        start_ = start;
    }
    if (!decoder_ && offset != position_) { position_ = offset; sequential_ = false; }
    while (position_ < offset) {
        auto chunk = std::min<std::size_t>(sizeof(decoder_->discard), offset - position_);
        if (!Consume(a, m, decoder_->discard, chunk)) { Reset(); return false; }
    }
    if (!Consume(a, m, static_cast<Byte*>(data), length)) { Reset(); return false; }
    return true;
}
} // namespace isaac::runtime::zipmod
