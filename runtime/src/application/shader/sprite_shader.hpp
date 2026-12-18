#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace isaac::runtime::sprite_shader {
inline bool Normalize(std::string_view input, char* result, std::size_t capacity) noexcept {
    std::size_t used=0, start=0;
    const auto validPart=[&]{
        const auto n=used-start;
        return n && !(result[start]=='.' && (n==1 || (n==2 && result[start+1]=='.')));
    };
    for (char c:input) {
        if (c=='\\') c='/';
        if (c=='/') {
            if (used && result[used-1]=='/') continue;
            if (!validPart()) return false;
            start=used+1;
        }
        if (used+1>=capacity || c==':' || static_cast<unsigned char>(c)<32) return false;
        result[used++]=c>='A'&&c<='Z' ? c+('a'-'A') : c;
    }
    if (!validPart()) return false;
    result[used]=0;
    return true;
}

// Layer -1 is the sprite default. A layer query, unlike a draw, never inherits it.
struct Program {
    char path[256]{};
    void* compiled{};
    Program* next{};
};
struct Binding {
    const void* sprite;
    int layer;
    Program* program;
    Binding* next;
};
struct Registry {
    Binding* buckets[256]{};
    std::size_t count{};
    Binding*& Bucket(const void* sprite) {
        const auto key=reinterpret_cast<std::uintptr_t>(sprite);
        return buckets[((key>>4)^(key>>12))&255];
    }
    Program* Find(const void* sprite,int layer,bool inherit=false) {
        if (!count) return nullptr;
        Program* fallback=nullptr;
        for (auto* entry=Bucket(sprite);entry;entry=entry->next) {
            if (entry->sprite!=sprite) continue;
            if (entry->layer==layer) return entry->program;
            if (inherit && entry->layer==-1) fallback=entry->program;
        }
        return fallback;
    }
    bool Set(const void* sprite,int layer,Program* program);
    void Clear(const void* sprite,int layer,bool all=false);
    void Reset();
};
bool Set(const void* sprite,int layer,const char* path);
bool Has(const void* sprite,int layer,const char* path);
void Clear(const void* sprite,int layer);
void ResetSprite(const void* sprite);
void Unload();
bool SelectIcon(const char* path,int builtin,bool uncapped);
}
