#include "infrastructure/content/zip_mod_fs.hpp"
#include "infrastructure/content/zip_mod_archive.hpp"
#include "game_script_directory.hpp"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <new>

namespace isaac::runtime::zipmod {
namespace {
using Dir = GameFileReader::GameScriptDirectory;
using Entry = Dir::Entry;
using Result = std::uint32_t;
using Size = Result (*)(std::int64_t*, Handle);
constexpr Result kMissing = 0x202, kError = 0x402;
constexpr View kRoot = "rom:/isaac_mods/mods";
struct Native {
    Dir dirs;
    Size count;
    Dir::OpenFn open;
    Dir::CloseFn close;
    Size size;
    ReadAt read;
    int (*mode)(Handle);
};
Native native{};
Codec codec{};
void* (*allocatePath)(std::size_t){};
struct MountPoint {
    Archive archive;
    Handle handle;
    char name[256];
    MountPoint* next;
};
MountPoint* mounts{};
std::size_t mounted{};
struct Name { char value[256]; };

// Record physical names first: a directory must win regardless of SDK iteration order.
bool Scan() {
    Handle dir{};
    if (native.dirs.open(&dir, kRoot.data(), 3)) return false;
    std::int64_t count{};
    if (native.count(&count, dir) || count <= 0 || count > 4096) {
        native.dirs.close(dir);
        return false;
    }
    std::unique_ptr<Name[]> names(new (std::nothrow) Name[count]);
    std::int64_t zips = 0, folders = count;
    bool valid = names != nullptr;
    for (std::int64_t i = 0; valid && i < count; ++i) {
        Entry e{};
        std::int64_t got{};
        if (native.dirs.read(&got, &e, dir, 1) || got != 1) { valid = false; break; }
        const View name(e.name, strnlen(e.name, sizeof(e.name)));
        if (name.size() >= sizeof(Name) || name.empty() || name.find_first_of("/\\:") != View::npos) continue;
        if (e.type && (name.size() <= 4 || Compare(name.substr(name.size() - 4), ".zip"))) continue;
        std::memcpy(names[e.type ? zips++ : --folders].value, e.name, name.size() + 1);
    }
    native.dirs.close(dir);
    if (!valid || !zips) return false;
    std::sort(names.get(), names.get() + zips, [](const Name& a, const Name& b) {
        return std::strcmp(a.value, b.value) < 0;
    });
    auto exists = [&](View root) {
        for (auto i = folders; i < count; ++i) if (!Compare(root, names[i].value)) return true;
        for (auto p = mounts; p; p = p->next) if (!Compare(root, p->archive.root)) return true;
        return false;
    };
    std::size_t budget = 32u << 20;
    for (std::int64_t i = 0; i < zips && mounted < 128; ++i) {
        auto p = new (std::nothrow) MountPoint{};
        if (!p) break;
        const View name = names[i].value;
        std::memcpy(p->name, name.data(), name.size() - 4);
        char path[320];
        std::snprintf(path, sizeof(path), "%s/%s", kRoot.data(), name.data());
        if (native.open(&p->handle, path, 1)) { delete p; continue; }
        std::int64_t size{};
        if (native.size(&size, p->handle) || size < 0 ||
            !p->archive.Load(p->handle, native.read, size, p->name, budget) || exists(p->archive.root)) {
            native.close(p->handle);
            delete p;
            continue;
        }
        budget -= p->archive.bytes;
        p->next = mounts;
        mounts = p;
        ++mounted;
    }
    return mounted != 0;
}

// Only file opens in the mod namespace enter the index. Other mounts, including
// saves, pass through without a lookup or allocation.
const Archive* Lookup(const char* path, View& relative, bool& parent) {
    if (!path || std::strncmp(path, "rom:/", 5)) return nullptr;
    View tail(path + 5);
    while (tail.starts_with('/')) tail.remove_prefix(1);
    const auto base = kRoot.substr(5);
    if (Compare(tail.substr(0, base.size()), base)) return nullptr;
    tail.remove_prefix(base.size());
    if (!tail.empty() && tail.front() != '/') return nullptr;
    while (tail.starts_with('/')) tail.remove_prefix(1);
    if (tail.empty()) { parent = true; return nullptr; }
    auto name = tail.substr(0, tail.find('/'));
    for (auto p = mounts; p; p = p->next) {
        if (Compare(name, p->archive.root)) continue;
        tail.remove_prefix(name.size());
        while (tail.starts_with('/')) tail.remove_prefix(1);
        while (tail.ends_with('/')) tail.remove_suffix(1);
        relative = tail;
        return &p->archive;
    }
    return nullptr;
}

struct File {
    const Archive* archive;
    const Member* member;
    Reader reader;
};
struct Listing {
    const Archive* archive;
    Directory dir;
    Handle parent;
    MountPoint* next;
    std::size_t first;
};
// A handle can outlive its opening thread. Keep cursors per handle and publish
// only after all native consumers of the corresponding handle type are bound.
template<class T> struct Pool {
    struct Slot { alignas(T) Byte data[sizeof(T)]; std::atomic<bool> busy; } slots[128];
    T* Get(Handle h) {
        const auto index = h - reinterpret_cast<Handle>(slots);
        if (index >= sizeof(slots) || index % sizeof(Slot)) return nullptr;
        return reinterpret_cast<T*>(h);
    }
    template<class... Args> Result Add(Handle* out, Args... args) {
        for (auto& slot : slots) {
            if (slot.busy.exchange(true, std::memory_order_acquire)) continue;
            auto p = new (slot.data) T{args...};
            *out = reinterpret_cast<Handle>(p);
            return 0;
        }
        return kError;
    }
    void Remove(T* p) {
        p->~T();
        reinterpret_cast<Slot*>(p)->busy.store(false, std::memory_order_release);
    }
};
Pool<File> files{};
Pool<Listing> listings{};

Result OpenFile(Handle* out, const char* path, int mode) {
    View relative;
    bool parent{};
    auto a = Lookup(path, relative, parent);
    if (!a) return native.open(out, path, mode);
    const auto m = a->Find(relative);
    return out && mode == 1 && m ? files.Add(out, a, m) : kMissing;
}
void CloseFile(Handle h) {
    if (auto f = files.Get(h)) files.Remove(f);
    else native.close(h);
}
int OpenMode(Handle h) { return files.Get(h) ? 1 : native.mode(h); }
Result FileSize(std::int64_t* size, Handle h) {
    auto f = files.Get(h);
    if (!f) return native.size(size, h);
    *size = f->member->size;
    return 0;
}
Result ReadFile(std::uint64_t* got, Handle h, std::int64_t pos, void* data, std::size_t size) {
    auto f = files.Get(h);
    if (!f) return native.read(got, h, pos, data, size);
    *got = 0;
    if (pos < 0) return kError;
    if (pos >= f->member->size) return 0;
    size = std::min<std::size_t>(size, f->member->size - pos);
    if (!f->reader.Read(*f->archive, *f->member, codec, pos, data, size)) return kError;
    *got = size;
    return 0;
}
Result OpenDir(Handle* out, const char* path, int mode) {
    View relative;
    bool parent{};
    auto a = Lookup(path, relative, parent);
    if (!a && (!parent || !(mode & 1))) return native.dirs.open(out, path, mode);
    Directory d{};
    Handle real{};
    if (a) {
        if (!a->Open(relative, mode, d)) return kMissing;
    } else if (auto rc = native.dirs.open(&real, path, mode)) return rc;
    auto rc = listings.Add(out, a, d, real, parent ? mounts : nullptr, d.cursor);
    if (rc && parent) native.dirs.close(real);
    return rc;
}
void CloseDir(Handle h) {
    if (auto l = listings.Get(h)) {
        if (!l->archive) native.dirs.close(l->parent);
        listings.Remove(l);
    } else native.dirs.close(h);
}
Result Count(std::int64_t* count, Handle h) {
    auto l = listings.Get(h);
    if (!l) return native.count(count, h);
    if (!l->archive) {
        if (auto rc = native.count(count, l->parent)) return rc;
        *count += mounted;
    } else {
        Directory d = l->dir;
        View name;
        bool folder;
        std::uint32_t size;
        d.cursor = l->first;
        *count = 0;
        while (l->archive->Next(d, name, folder, size)) ++*count;
    }
    return 0;
}
Result ReadDir(std::int64_t* count, Entry* out, Handle h, std::int64_t max) {
    auto l = listings.Get(h);
    if (!l) return native.dirs.read(count, out, h, max);
    *count = 0;
    if (!l->archive && max > 0) {
        if (auto rc = native.dirs.read(count, out, l->parent, max)) return rc;
    }
    while (*count < max) {
        View name;
        bool folder = true;
        std::uint32_t size{};
        if (l->archive) {
            if (!l->archive->Next(l->dir, name, folder, size)) break;
        } else {
            if (!l->next) break;
            name = l->next->archive.root;
            l->next = l->next->next;
        }
        auto& e = out[(*count)++];
        e = {};
        std::memcpy(e.name, name.data(), name.size());
        e.type = folder ? 0 : 1;
        e.fileSize = size;
    }
    return 0;
}
} // namespace

const Archive* ResourceRoot(View root) noexcept {
    constexpr auto base = kRoot.substr(5);
    if (!mounts || root.size() <= base.size() || root[base.size()] != '/' ||
        Compare(root.substr(0, base.size()), base)) return nullptr;
    root.remove_prefix(base.size() + 1);
    for (auto p = mounts; p; p = p->next)
        if (!Compare(p->archive.root, root)) return &p->archive;
    return nullptr;
}

char* ResolveModFile(View path) noexcept {
    if (!mounts) return nullptr;
    if (path.starts_with("rom:/")) path.remove_prefix(5);
    constexpr auto base = kRoot.substr(5);
    if (path.size() <= base.size() || path[base.size()] != '/' ||
        Compare(path.substr(0, base.size()), base)) return nullptr;
    const auto slash = path.find('/', base.size() + 1);
    if (slash == View::npos) return nullptr;
    const auto archive = ResourceRoot(path.substr(0, slash));
    return archive ? ResolveResource(*archive, path, slash + 1) : nullptr;
}

char* ResolveResource(const Archive& archive, View candidate, std::size_t relativeOffset) noexcept {
    if (!allocatePath || relativeOffset >= candidate.size() ||
        !archive.Find(candidate.substr(relativeOffset))) return nullptr;
    auto path = static_cast<char*>(allocatePath(5 + candidate.size() + 1));
    if (!path) return nullptr;
    std::memcpy(path, "rom:/", 5);
    std::memcpy(path + 5, candidate.data(), candidate.size());
    path[5 + candidate.size()] = '\0';
    return path;
}
} // namespace isaac::runtime::zipmod

#ifndef ZIP_MOD_HOST_TEST
#include "game_file_reader.hpp"
#include "infrastructure/call/engine_call_access.hpp"
#include "infrastructure/persistence/sdk_image.hpp"
#include "infrastructure/persistence/sd_storage.hpp"
#include "lib/util/sys/rw_pages.hpp"

namespace isaac::runtime::zipmod {
namespace {
constexpr std::array<u8, 16> kCountCode{
    0x30,0x21,0x00,0xd0,0x11,0xa6,0x47,0xf9,0x10,0x22,0x3d,0x91,0x20,0x02,0x1f,0xd6};
constexpr std::array<u8, 16> kModeCode{
    0x30,0x21,0x00,0xb0,0x11,0xbe,0x47,0xf9,0x10,0xe2,0x3d,0x91,0x20,0x02,0x1f,0xd6};
struct Import {
    std::uintptr_t slot, original, replacement;
    template<class Fn>
    bool Bind(const TargetModule& m, std::uintptr_t offset, const std::array<u8, 16>& code,
              Fn& saved, Fn hook) {
        const auto pc = m.base + offset;
        if (!m.Contains(pc, code.size()) ||
            std::memcmp(engine_memory::AsObject(pc), code.data(), code.size())) return false;
        std::uint32_t words[4];
        std::memcpy(words, code.data(), sizeof(words));
        slot = SdkImage::ImportSlot(pc, words);
        if (!slot || (slot & 7) || slot < m.base || slot + 8 > m.base + m.size ||
            !engine_memory::EngineMemoryReadable(slot, 8)) return false;
        original = __atomic_load_n(static_cast<std::uintptr_t*>(engine_memory::AsObject(slot)), __ATOMIC_ACQUIRE);
        MemoryInfo info{};
        u32 page{};
        if (!original || R_FAILED(svcQueryMemory(&info, &page, original)) ||
            info.addr != g_SdStorageState.sdkBase || info.perm != Perm_Rx) return false;
        saved = engine_call::AsFunction<Fn>(original);
        replacement = engine_call::AddressOfFunction(hook);
        return true;
    }
};
} // namespace

void Mount(const TargetModule& m) noexcept {
    static bool attempted{};
    if (attempted || m.buildId != kTargetBuildId || !g_SdStorageState.sdkBase) return;
    attempted = true;
    Import imports[9]{};
    // Bind consumers first, opens last. With no usable ZIP, leave every slot untouched.
    if (!imports[0].Bind(m, kFilesysReadFileThunkOffset, kFilesysReadFileThunkExpectedBytes, native.read, ReadFile) ||
        !imports[1].Bind(m, kFilesysGetFileSizeThunkOffset, kFilesysGetFileSizeThunkExpectedBytes, native.size, FileSize) ||
        !imports[2].Bind(m, kFilesysCloseFileThunkOffset, kFilesysCloseFileThunkExpectedBytes, native.close, CloseFile) ||
        !imports[3].Bind(m, 0x680020, kModeCode, native.mode, OpenMode) ||
        !imports[4].Bind(m, kFilesysReadDirectoryThunkOffset, kFilesysReadDirectoryThunkExpectedBytes, native.dirs.read, ReadDir) ||
        !imports[5].Bind(m, 0x67ffc0, kCountCode, native.count, Count) ||
        !imports[6].Bind(m, kFilesysCloseDirectoryThunkOffset, kFilesysCloseDirectoryThunkExpectedBytes, native.dirs.close, CloseDir) ||
        !imports[7].Bind(m, kFilesysOpenFileThunkOffset, kFilesysOpenFileThunkExpectedBytes, native.open, OpenFile) ||
        !imports[8].Bind(m, kFilesysOpenDirectoryThunkOffset, kFilesysOpenDirectoryThunkExpectedBytes, native.dirs.open, OpenDir)) return;
    const auto page = imports[0].slot & ~std::uintptr_t{4095};
    for (const auto& i : imports) if (i.slot - page >= 4096) return;
    GameFileReader::ImagePcxBindings image{};
    if (!GameFileReader::VerifyImagePcxBindings(m, &image) || !Scan()) return;
    codec = {image.inflateInit2, image.inflate, image.inflateEnd};
    allocatePath = image.operatorNewArray;
    auto install = [&](std::uintptr_t writable) {
        for (const auto& i : imports) {
            auto slot = static_cast<std::uintptr_t*>(engine_memory::AsObject(writable + (i.slot - page)));
            __atomic_store_n(slot, i.replacement, __ATOMIC_RELEASE);
        }
    };
    if (engine_memory::EngineMemoryWritable(page, 4096)) install(page);
    else {
        exl::util::RwPages pages(page, 4096);
        install(pages.GetRw());
        pages.Flush();
    }
}
} // namespace isaac::runtime::zipmod
#endif
