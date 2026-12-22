#include "infrastructure/persistence/sd_storage.hpp"
#include "infrastructure/persistence/sdk_image.hpp"
#include "module_finder.hpp"
#include "lib/nx/nx.h"

#include <cstdio>
#include <cstring>

namespace isaac::runtime {

SdStorageState g_SdStorageState{};

namespace {
SdFileApi g_api{};

bool Memory(std::uintptr_t address, std::size_t size, MemoryInfo* out = nullptr) noexcept {
    MemoryInfo info{}; u32 page{};
    if (!size || address > UINTPTR_MAX - size ||
        R_FAILED(svcQueryMemory(&info, &page, address)) || !info.size ||
        address < info.addr || address - info.addr > info.size ||
        size > info.size - (address - info.addr) || !(info.perm & Perm_R)) return false;
    if (out) *out = info;
    return true;
}

bool ModuleType(const MemoryInfo& info) noexcept {
    const auto type = info.type & MemState_Type;
    return type == MemType_CodeStatic || type == MemType_CodeMutable ||
        type == MemType_ModuleCodeStatic || type == MemType_ModuleCodeMutable;
}

bool ImageAt(std::uintptr_t anchor, SdkImage* out) noexcept {
    MemoryInfo text{};
    if (!Memory(anchor, 4, &text) || text.perm != Perm_Rx || !ModuleType(text) ||
        text.addr > UINTPTR_MAX - text.size || text.size > 0x10000000) return false;
    SdkImage image{}; image.base = text.addr;
    image.ranges[image.count++] = {text.addr, text.size, true};
    auto end = text.addr + text.size;
    // Only the first RX range followed by its RO/RW ranges is eligible. A new
    // executable mapping, unreadable gap or excessive span ends the module.
    for (unsigned i = 0; i < 7; ++i) {
        MemoryInfo next{};
        if (!Memory(end, 1, &next) || next.addr != end || !ModuleType(next) ||
            (next.perm & Perm_X) || next.size > 0x10000000 ||
            end - image.base > 0x10000000 - next.size) break;
        image.ranges[image.count++] = {next.addr, next.size, false};
        end += next.size;
    }
    if (!image.Parse()) return false;
    *out = image; return true;
}

template<std::size_t N>
bool Import(const TargetModule& module, std::uintptr_t offset, const std::array<u8, N>& expected,
            std::uintptr_t* slot, std::uintptr_t* target) noexcept {
    const auto entry = module.base + offset;
    if (N != 16 || !module.Contains(entry, N) || !Memory(entry, N) ||
        std::memcmp(reinterpret_cast<const void*>(entry), expected.data(), N)) return false;
    std::uint32_t instructions[4]{}; std::memcpy(instructions, expected.data(), 16);
    *slot = SdkImage::ImportSlot(entry, instructions);
    if (!*slot || (*slot & 7) || !Memory(*slot, 8)) return false;
    *target = __atomic_load_n(reinterpret_cast<const std::uintptr_t*>(*slot), __ATOMIC_ACQUIRE);
    return *target != 0;
}

bool Owner(void*) noexcept {
    u64 thread{};
    return R_SUCCEEDED(svcGetThreadId(&thread, CUR_THREAD_HANDLE)) &&
        thread == g_SdStorageState.ownerThread;
}
}

Status ReadRuntimeSdFile(std::string_view name, char* out, std::size_t capacity,
                         std::size_t* size) noexcept {
    if (!out || !size || name.empty() || name.size() > 64 || name == "." || name == "..")
        return Status{StatusCode::InvalidArgument};
    *size = 0;
    for (const char c : name)
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.'))
            return Status{StatusCode::InvalidArgument};
    if (g_SdStorageState.stage < 3 || !Owner(nullptr)) return Status{StatusCode::Unsupported};
    char path[128]{};
    std::snprintf(path, sizeof(path), "isaacsd:/switch/isaac-runtime/%.*s",
                  static_cast<int>(name.size()), name.data());
    std::uint64_t handle{};
    const auto opened = g_api.open(&handle, path, 1);
    if (opened) return Status{opened == 0x202 ? StatusCode::NotFound : StatusCode::IoFailure};
    alignas(4096) static char buffer[4096];
    std::int64_t length{};
    auto result = Status::Ok();
    if (g_api.size(&length, handle) || length < 0) result = Status{StatusCode::IoFailure};
    else if (static_cast<std::uint64_t>(length) > capacity ||
             static_cast<std::uint64_t>(length) > sizeof(buffer)) result = Status{StatusCode::CapacityExceeded};
    else if (length != 0) {
        std::uint64_t got{};
        if (g_api.read(&got, handle, 0, buffer, static_cast<std::size_t>(length)) ||
            got != static_cast<std::uint64_t>(length)) result = Status{StatusCode::IoFailure};
        else std::memcpy(out, buffer, static_cast<std::size_t>(length));
    }
    g_api.close(handle);
    if (result.ok()) *size = static_cast<std::size_t>(length);
    return result;
}

namespace {
constexpr char kDisplayFile[] = "display.txt";
Status MountRuntimeSd(SdkImage& sdk) noexcept {
    auto fail = [&](StatusCode code, std::uint32_t rc = 0) {
        g_SdStorageState.result = rc ? rc : 0x80000000u | static_cast<std::uint32_t>(code);
        return Status{code};
    };
    if (g_SdStorageState.stage >= 3)
        return Owner(nullptr) && ImageAt(g_SdStorageState.sdkBase, &sdk)
            ? Status::Ok() : Status{StatusCode::Unsupported};
    u64 thread{};
    if (R_FAILED(svcGetThreadId(&thread, CUR_THREAD_HANDLE))) return fail(StatusCode::Unsupported);
    g_SdStorageState.ownerThread = thread; g_SdStorageState.stage = 1;
    const auto module = FindTargetModule();
    std::uintptr_t slot{}, open{}, size{};
    if (!module || module->buildId != kTargetBuildId ||
        !Import(*module, kFilesysOpenFileThunkOffset, kFilesysOpenFileThunkExpectedBytes, &slot, &open) ||
        !Import(*module, kFilesysGetFileSizeThunkOffset, kFilesysGetFileSizeThunkExpectedBytes, &slot, &size))
        return fail(StatusCode::Unsupported);
    if (!ImageAt(open, &sdk) || sdk.FindFunction("_ZN2nn2fs8OpenFileEPNS0_10FileHandleEPKci") != open ||
        sdk.FindFunction("_ZN2nn2fs11GetFileSizeEPlNS0_10FileHandleE") != size) return fail(StatusCode::Rejected);
    g_SdStorageState.sdkBase = sdk.base; g_SdStorageState.stage = 2;
#define SD_BIND(field, symbol) g_api.field = reinterpret_cast<decltype(g_api.field)>(sdk.FindFunction(symbol)); if (!g_api.field) return fail(StatusCode::Unsupported)
    SD_BIND(create, "_ZN2nn2fs10CreateFileEPKcli");
    SD_BIND(open, "_ZN2nn2fs8OpenFileEPNS0_10FileHandleEPKci");
    SD_BIND(close, "_ZN2nn2fs9CloseFileENS0_10FileHandleE");
    SD_BIND(size, "_ZN2nn2fs11GetFileSizeEPlNS0_10FileHandleE");
    SD_BIND(read, "_ZN2nn2fs8ReadFileEPmNS0_10FileHandleElPvm");
    SD_BIND(write, "_ZN2nn2fs9WriteFileENS0_10FileHandleElPKvmRKNS0_11WriteOptionE");
    SD_BIND(flush, "_ZN2nn2fs9FlushFileENS0_10FileHandleE");
    SD_BIND(remove, "_ZN2nn2fs10DeleteFileEPKc");
    SD_BIND(rename, "_ZN2nn2fs10RenameFileEPKcS2_");
#undef SD_BIND
    const auto mount = reinterpret_cast<std::uint32_t (*)(const char*)>(sdk.FindFunction("_ZN2nn2fs11MountSdCardEPKc"));
    if (!mount) return fail(StatusCode::Unsupported);
    const auto rc = mount("isaacsd");
    if (rc) return fail(StatusCode::IoFailure, rc);
    g_SdStorageState.stage = 3;
    g_SdStorageState.result = 0;
    return Status::Ok();
}
}

Status ReadDisplaySettings(char* data, std::size_t capacity, std::size_t* size) noexcept {
    SdkImage sdk{};
    auto status = MountRuntimeSd(sdk);
    if (!status.ok()) return status;
    status = ReadRuntimeSdFile(kDisplayFile, data, capacity, size);
    if (status.code() == StatusCode::NotFound)
        return ReadRuntimeSdFile("display.txt.bak", data, capacity, size);
    return status;
}

Status WriteDisplaySettings(std::string_view data) noexcept {
    auto* session = SessionSaveFilePort();
    if (!session || g_SdStorageState.stage != 5 || !Owner(nullptr))
        return Status{StatusCode::Unsupported};
    // Use the same flush/rename recovery protocol, without legacy save reads.
    SdSaveFileAdapter global{*session};
    auto status = global.Configure(g_api, "isaacsd:/switch/isaac-runtime/", Owner, nullptr);
    return status.ok() ? global.Write(kDisplayFile, data) : status;
}

Status InitializeSdStorage(SdSaveFileAdapter& port) noexcept {
    static bool attempted = false;
    static Status result{StatusCode::Unsupported};
    if (attempted) return result;
    attempted = true;
    SdkImage sdk{};
    result = MountRuntimeSd(sdk);
    if (!result.ok()) return result;
    auto fail = [&](StatusCode code, std::uint32_t rc = 0) {
        g_SdStorageState.result = rc ? rc : 0x80000000u | static_cast<std::uint32_t>(code);
        result = Status{code}; return result;
    };
    const auto mkdir = reinterpret_cast<std::uint32_t (*)(const char*)>(sdk.FindFunction("_ZN2nn2fs15CreateDirectoryEPKc"));
    const auto type = reinterpret_cast<std::uint32_t (*)(std::int32_t*, const char*)>(sdk.FindFunction("_ZN2nn2fs12GetEntryTypeEPNS0_18DirectoryEntryTypeEPKc"));
    struct Uid { std::uint64_t low, high; };
    const auto user = reinterpret_cast<std::uint32_t (*)(Uid*)>(sdk.FindFunction("_ZN2nn7account17GetLastOpenedUserEPNS0_3UidE"));
    if (!mkdir || !type || !user) return fail(StatusCode::Unsupported);
    Uid uid{}; auto rc = user(&uid);
    if (rc || (!uid.low && !uid.high)) return fail(StatusCode::IoFailure, rc);
    char root[160]{};
    std::snprintf(root, sizeof(root), "isaacsd:/switch/isaac-runtime/users/%016llx%016llx/",
        static_cast<unsigned long long>(uid.high), static_cast<unsigned long long>(uid.low));
    for (std::size_t i = 9; root[i]; ++i) {
        if (root[i] != '/') continue;
        root[i] = '\0'; std::int32_t entryType{}; rc = type(&entryType, root);
        if (rc == 0x202) { rc = mkdir(root); entryType = 0; }
        root[i] = '/';
        if (rc || entryType != 0) return fail(StatusCode::IoFailure, rc);
    }
    result = port.Configure(g_api, root, Owner, nullptr);
    if (result.ok()) g_SdStorageState.stage = 5;
    return result;
}

} // namespace isaac::runtime
