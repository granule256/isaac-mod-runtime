#pragma once
#include <cstddef>
#include <cstdint>
struct lua_State;

namespace isaac::runtime {
struct RepentogonImageReference {
    std::uintptr_t pointer{},control{},module{};
    std::size_t textSize{};
};
struct RepentogonImageNativePort {
    bool (*ready)() noexcept{};
    bool (*load)(const char*,RepentogonImageReference*){};
    bool (*dimension)(const RepentogonImageReference&,bool,int*) noexcept{};
    void (*release)(RepentogonImageReference&) noexcept{};
    bool (*create)(unsigned,unsigned,const char*,RepentogonImageReference*){};
};
inline RepentogonImageNativePort g_RepentogonImageNativePort{};
inline void SetRepentogonImageNativePort(const RepentogonImageNativePort* port) noexcept {
    g_RepentogonImageNativePort=port?*port:RepentogonImageNativePort{};
}
void RegisterRepentogonImageApi(lua_State*);
int RepentogonRendererLoadImage(lua_State*);
int RepentogonRendererCreateImage(lua_State*);
int RepentogonImageGetWidth(lua_State*);
int RepentogonImageGetHeight(lua_State*);
void RequireRepentogonImage(lua_State*,int);
RepentogonImageReference ImageReferenceForRender(lua_State*,int,bool&);
int RepentogonRendererRenderToImage(lua_State*);
int RepentogonImageDimension(lua_State*,int,bool height);
}
