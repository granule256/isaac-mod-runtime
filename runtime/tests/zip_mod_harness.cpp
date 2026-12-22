#define ZIP_MOD_HOST_TEST 1
#include "infrastructure/content/zip_mod_fs.cpp"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <vector>
#include <zlib.h>

using namespace isaac::runtime::zipmod;
namespace fs = std::filesystem;
namespace {
std::vector<Entry> entries;
std::size_t cursor;
Result List(Handle* h, const char* path, int mode) {
    assert(View(path) == kRoot && mode == 3);
    *h = 77;
    cursor = 0;
    return 0;
}
Result Enumerate(std::int64_t* n, Entry* out, Handle h, std::int64_t max) {
    assert(h == 77);
    *n = 0;
    while (cursor < entries.size() && *n < max) out[(*n)++] = entries[cursor++];
    return 0;
}
Result Open(Handle* h, const char* path, int mode) {
    if (!View(path).starts_with(kRoot) || mode != 1) return 19;
    auto file = std::fopen(path + kRoot.size() + 1, "rb");
    if (!file) return kMissing;
    *h = reinterpret_cast<Handle>(file);
    return 0;
}
Result SizeOf(std::int64_t* n, Handle h) {
    auto f = reinterpret_cast<FILE*>(h);
    std::fseek(f, 0, SEEK_END);
    *n = std::ftell(f);
    return 0;
}
Result ReadBytes(std::uint64_t* n, Handle h, std::int64_t pos, void* data, std::size_t size) {
    auto f = reinterpret_cast<FILE*>(h);
    if (std::fseek(f, pos, SEEK_SET)) return kError;
    *n = std::fread(data, 1, size, f);
    return 0;
}
void Add(const char* name, bool file) {
    Entry e{};
    std::strcpy(e.name, name);
    e.type = file;
    entries.push_back(e);
}
void Test() {
    Add("Loose", false);
    assert(!Scan());
    for (auto& p : fs::directory_iterator("."))
        if (p.path().extension() == ".zip") Add(p.path().filename().c_str(), true);
    assert(Scan() && mounted == 3);
    allocatePath = [](std::size_t n) -> void* { return new char[n]; };
    for (auto path : {"isaac_mods/mods/Wrapped/metadata.xml",
                      "isaac_mods/mods/Wrapped/content/items.xml",
                      "isaac_mods/mods/Wrapped/content-repentogon/items.xml"}) {
        auto expected = std::string("rom:/") + path;
        auto relative = ResolveModFile(path);
        auto absolute = ResolveModFile(expected);
        assert(relative && absolute && expected == relative && expected == absolute);
        delete[] relative;
        delete[] absolute;
    }
    assert(!ResolveModFile("isaac_mods/mods/Wrapped/content/absent.xml"));
    assert(!ResolveModFile("isaac_mods/mods/Loose/main.lua"));
    assert(!ResolveModFile("save:/isaac_mods/mods/Wrapped/main.lua"));
    assert(!ResourceRoot("isaac_mods/mods/Loose"));
    auto root = ResourceRoot("isaac_mods/mods/Flat");
    assert(root);
    constexpr View prefix = "isaac_mods/mods/Flat/";
    assert(!ResolveResource(*root, "isaac_mods/mods/Flat/resources-dlc3/gfx/test.png", prefix.size()));
    auto hit = ResolveResource(*root, "isaac_mods/mods/Flat/resources/gfx/test.png", prefix.size());
    assert(hit && View(hit) == "rom:/isaac_mods/mods/Flat/resources/gfx/test.png");
    delete[] hit;
    Handle h{}, other{};
    assert(OpenFile(&h, "save:/slot", 2) == 19);
    assert(!OpenFile(&h, "rom:/isaac_mods/mods/Loose/main.lua", 1));
    assert(OpenMode(h) == 7);
    CloseFile(h);
    assert(!OpenDir(&h, kRoot.data(), 3));
    std::int64_t total{}, n{};
    assert(!Count(&total, h) && total == std::int64_t(entries.size() + mounted));
    Entry e{};
    for (int i = 0; i < total; ++i) assert(!ReadDir(&n, &e, h, 1) && n == 1);
    assert(!ReadDir(&n, &e, h, 1) && !n);
    CloseDir(h);
    assert(!OpenDir(&h, "rom:/isaac_mods/mods/Wrapped/Scripts/", 3));
    assert(!ReadDir(&n, &e, h, 1) && n == 1);
    assert(!Count(&total, h) && total == 2);
    CloseDir(h);
    assert(!OpenDir(&h, "rom:/isaac_mods/mods/Wrapped/scripts", 1));
    assert(!ReadDir(&n, &e, h, 1) && n == 1 && !e.type && View(e.name) == "nested");
    assert(!ReadDir(&n, &e, h, 1) && !n);
    CloseDir(h);
    const char* main = "rom:/isaac_mods/mods/wrapped/MAIN.lua";
    assert(!OpenFile(&h, main, 1) && OpenMode(h) == 1);
    assert(!OpenFile(&other, main, 1) && h != other);
    assert(!FileSize(&n, h) && n == 256000);
    Byte buf[8192];
    std::uint64_t got{};
    for (auto offset : {135, 75843, 0, 8192, 255992, 256000}) {
        assert(!ReadFile(&got, h, offset, buf, sizeof(buf)));
        assert(got == std::min<std::size_t>(sizeof(buf), 256000 - offset));
        for (std::size_t i = 0; i < got; ++i) assert(buf[i] == Byte(i + offset));
    }
    assert(!ReadFile(&got, other, 1, buf, 1) && got == 1 && *buf == 1);
    CloseFile(h);
    CloseFile(other);
    assert(!OpenFile(&h, "rom:/isaac_mods/mods/Flat/resources/gfx/test.png", 1));
    assert(!ReadFile(&got, h, 0, buf, sizeof(buf)) && got == 3 && !std::memcmp(buf, "png", 3));
    CloseFile(h);
    assert(!OpenFile(&h, "rom:/isaac_mods/mods/Corrupt/main.lua", 1));
    assert(ReadFile(&got, h, 0, buf, sizeof(buf)) != 0 && !got);
    CloseFile(h);
}
void CompareTree(const char* path, const char* tree) {
    Handle h{};
    auto file = std::fopen(path, "rb");
    assert(file);
    h = reinterpret_cast<Handle>(file);
    std::int64_t length{};
    SizeOf(&length, h);
    Archive a;
    assert(a.Load(h, ReadBytes, length, "sample", 32u << 20));
    std::size_t count = 0;
    for (auto& entry : fs::recursive_directory_iterator(tree)) {
        if (!entry.is_regular_file()) continue;
        auto path = entry.path().lexically_relative(tree).generic_string();
        auto m = a.Find(path);
        if (!m) std::cerr << path << '\n';
        assert(m && m->size == entry.file_size());
        std::ifstream expected(entry.path(), std::ios::binary);
        Reader reader;
        Byte buf[16384], original[16384];
        for (unsigned pos = 0; pos < m->size;) {
            auto n = std::min<std::size_t>(sizeof(buf), m->size - pos);
            assert(reader.Read(a, *m, codec, pos, buf, n));
            assert(expected.read(reinterpret_cast<char*>(original), n) && !std::memcmp(original, buf, n));
            pos += n;
        }
        ++count;
    }
    std::cout << a.root << ": " << count << " files, " << a.bytes << " index bytes\n";
    std::fclose(file);
}
}
int main(int argc, char** argv) {
    native = {{List, Enumerate, [](Handle){}},
              [](std::int64_t* n, Handle) -> Result { *n = entries.size(); return 0; }, Open,
              [](Handle h) { std::fclose(reinterpret_cast<FILE*>(h)); }, SizeOf, ReadBytes,
              [](Handle) { return 7; }};
    codec = {[](void* s, int w, const char* v, int n) { return inflateInit2_(static_cast<z_stream*>(s), w, v, n); },
             [](void* s, int f) { return inflate(static_cast<z_stream*>(s), f); },
             [](void* s) { return inflateEnd(static_cast<z_stream*>(s)); }};
    if (argc == 3) CompareTree(argv[1], argv[2]);
    else Test();
}
