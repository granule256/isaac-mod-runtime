#pragma once
#include "interfaces/lua/repentogon_imgui_settings.hpp"

namespace isaac::runtime::imgui_identity {
// Pinned REPENTOGON requires Win32 (README build instructions). MSVC STL
// type_traits/xstring, VS 2019 and 2022: both string bytes and the four-byte
// enum representation use 32-bit FNV-1a. Do not use the host std::hash here.
inline std::uint32_t StringHash(std::string_view text) noexcept {
    std::uint32_t value=2166136261U;
    for(const auto byte:text){value^=static_cast<unsigned char>(byte);value*=16777619U;}
    return value;
}
inline std::uint32_t EnumHash(std::uint32_t type) noexcept {
    std::uint32_t value=2166136261U;
    for(unsigned i=0;i<4;++i){value^=(type>>(i*8))&255U;value*=16777619U;}
    return value;
}
inline std::uint32_t ElementHash(std::string_view name,std::string_view id,std::uint32_t type) noexcept {
    // CustomImGui.h Element::GetHash, including the constructor's empty-ID tag.
    return StringHash(name)^(StringHash(id.empty()?std::string_view{"IGNORE_THIS_ELEMENT"}:id)<<1)^(EnumHash(type)<<1);
}
inline std::uint32_t PushInteger(std::uint32_t scope,std::uint32_t value) noexcept {
    // ImGui::PushID(int) -> ImHashData(&n,4,IDStack.back()), little-endian Win32.
    std::uint32_t crc=~scope;
    for(unsigned i=0;i<4;++i){crc^=(value>>(8*i))&255U;for(unsigned b=0;b<8;++b)crc=(crc>>1)^((crc&1)?0x82f63b78U:0);}
    return ~crc;
}
struct Context {
    std::uint32_t window{},scope{};
    explicit Context(std::string_view name) noexcept :window(imgui_settings::WindowId(name)),scope(window){}
    void TabBar(std::string_view name,std::string_view id) noexcept {
        scope=PushInteger(scope,ElementHash(name,id,21));scope=imgui_settings::WindowId(id,scope);
    }
    void Tab(std::string_view name,std::string_view id) noexcept {
        scope=PushInteger(scope,ElementHash(name,id,22));scope=imgui_settings::WindowId(name,scope);
    }
    void Child(std::string_view name,std::string_view id) noexcept {
        const auto pushed=PushInteger(scope,ElementHash(name,id,0));
        const auto child=imgui_settings::WindowId(name,pushed);
        // BeginChildEx uses parent->Name/name_%08X; stream that full native
        // name without allocating or retaining any author labels/paths.
        char suffix[10]{};std::snprintf(suffix,sizeof(suffix),"_%08X",child);
        window=imgui_settings::AppendName(window,"/",0);
        window=imgui_settings::AppendName(window,name,0);
        window=imgui_settings::AppendName(window,suffix,0);scope=window;
    }
};
} // namespace isaac::runtime::imgui_identity
