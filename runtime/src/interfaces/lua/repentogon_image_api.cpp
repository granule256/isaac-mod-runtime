#include "interfaces/lua/repentogon_image_api.hpp"
#include "interfaces/lua/repentogon_environment.hpp"
#include "application/shader/native_shader_backend.hpp"
#include "infrastructure/memory/engine_field_access.hpp"
#include "lua_runtime.hpp"
#include <initializer_list>
extern "C" {
#include <lauxlib.h>
}

namespace isaac::runtime {
namespace {
constexpr char kImageMeta[]="IsaacRuntime.Image";
struct Image {
    RepentogonImageReference reference{};
    RepentogonImageNativePort port{};
    bool closed{};
    bool procedural{};
    unsigned active{};
};
Image* Check(lua_State* state,int index,bool allowClosed=false) {
    auto* value=static_cast<Image*>(luaL_checkudata(state,index,kImageMeta));
    if(lua_rawlen(state,index)!=sizeof(Image))luaL_argerror(state,index,"Image expected");
    if(!allowClosed&&(value->closed||!value->reference.pointer))
        luaL_error(state,"Image has been released");
    return value;
}
void Close(Image& image) noexcept {
    if(image.closed)return;
    image.closed=true;
    auto reference=image.reference;image.reference={};
    if((reference.pointer||reference.control)&&image.port.release)image.port.release(reference);
}
int Collect(lua_State* state) {
    auto* image=Check(state,1,true);
    if (!image->active) Close(*image);
    return 0;
}
#if defined(__SWITCH__)
struct Controller {Controller* previous;};
Controller* current{};
constexpr char kController[]="IsaacRuntime.SurfaceController";
int ClearSurface(lua_State* state) {
    auto* token=luaL_checkudata(state,1,kController);
    if (token!=current) return luaL_error(state,"Inactive render controller");
    NativeShaderBackend().clear();
    return 0;
}
#endif
bool Relative(const char* path) noexcept {
    if(path[0]=='/'||path[0]=='\\')return false;
    const auto c=path[0];
    return !(((c>='a'&&c<='z')||(c>='A'&&c<='Z'))&&path[1]==':');
}
void Add(lua_State* state,const char* name,lua_CFunction function) {
    lua_pushcfunction(state,function);lua_setfield(state,-2,name);
}
}
void RequireRepentogonImage(lua_State* state,int index) {static_cast<void>(Check(state,index));}
RepentogonImageReference ImageReferenceForRender(lua_State* state,int index,bool& procedural) {
    if (!LuaRuntime::IsOnGameThread()) luaL_error(state,"Image requires the game thread");
    const auto* image=Check(state,index);
    procedural=image->procedural;
    return image->reference;
}
int RepentogonRendererRenderToImage(lua_State* state) {
    if (!LuaRuntime::IsOnGameThread()) return luaL_error(state,"Rendering requires the game thread");
    auto* image=Check(state,1);
    luaL_checktype(state,2,LUA_TFUNCTION);
    if (!image->procedural || image->active)
        return luaL_error(state,"Expected an inactive procedural image");
#if defined(__SWITCH__)
    lua_pushvalue(state,2);
    auto* token=static_cast<Controller*>(lua_newuserdata(state,sizeof(Controller)));
    token->previous=current;
    luaL_setmetatable(state,kController);
    ImageSurfaceState saved{};
    if (!BeginImageSurface(engine_memory::AsObject(image->reference.pointer),saved))
        return luaL_error(state,"Image surface is unavailable");
    ++image->active;
    current=token;
    auto* previous=token->previous;
    const int result=lua_pcall(state,1,0,0);
    current=previous;
    --image->active;
    EndImageSurface(saved);
    return result==LUA_OK ? 0 : lua_error(state);
#else
    return luaL_error(state,"Native image surface unavailable");
#endif
}
int RepentogonImageDimension(lua_State* state,int index,bool height) {
    if(!LuaRuntime::IsOnGameThread())return luaL_error(state,"Image requires the game thread");
    const auto* image=Check(state,index);
    int value{};
    if(!image->port.dimension||!image->port.dimension(image->reference,height,&value))
        return luaL_error(state,"Image dimensions are unavailable");
    return value;
}
int RepentogonImageGetWidth(lua_State* state) {
    lua_pushinteger(state,RepentogonImageDimension(state,1,false));return 1;
}
int RepentogonImageGetHeight(lua_State* state) {
    lua_pushinteger(state,RepentogonImageDimension(state,1,true));return 1;
}
int RepentogonRendererCreateImage(lua_State* state) {
    if(!LuaRuntime::IsOnGameThread())return luaL_error(state,"Renderer.CreateImage requires the game thread");
    const auto width=luaL_checkinteger(state,1),height=luaL_checkinteger(state,2);
    const auto* name=luaL_checkstring(state,3);
    if(width<0||height<0||width>4096||height>4096||width*height>4194304)
        return luaL_error(state,"Invalid image dimensions");
    const auto port=g_RepentogonImageNativePort;
    if(!port.ready||!port.create||!port.dimension||!port.release||!port.ready())
        return luaL_error(state,"Renderer.CreateImage native support is unavailable");
    const auto* key=lua_pushfstring(state,"%s.procedural",name);
    auto* image=static_cast<Image*>(lua_newuserdata(state,sizeof(Image)));
    *image={};image->port=port;luaL_setmetatable(state,kImageMeta);
    image->procedural=true;
    if(!port.create(static_cast<unsigned>(width),static_cast<unsigned>(height),key,&image->reference)||
       !image->reference.pointer) {
        Close(*image);return luaL_error(state,"Unable to create Image");
    }
    return 1;
}
int RepentogonRendererLoadImage(lua_State* state) {
    if(!LuaRuntime::IsOnGameThread())return luaL_error(state,"Renderer.LoadImage requires the game thread");
    const auto* path=luaL_checkstring(state,1);
    if(!Relative(path))return luaL_error(state,"Image %s does not exist",path);
    const auto port=g_RepentogonImageNativePort;
    if(!port.ready||!port.load||!port.dimension||!port.release||!port.ready())
        return luaL_error(state,"Renderer.LoadImage native support is unavailable");
    // Allocate the final owner before acquiring a native reference. Lua OOM
    // cannot strand an already acquired image between two userdata allocations.
    auto* image=static_cast<Image*>(lua_newuserdata(state,sizeof(Image)));
    *image={};image->port=port;luaL_setmetatable(state,kImageMeta);
    if(!port.load(path,&image->reference)||!image->reference.pointer) {
        Close(*image);return luaL_error(state,"Image %s does not exist",path);
    }
    return 1;
}
void RegisterRepentogonImageApi(lua_State* state) {
#if defined(__SWITCH__)
    luaL_newmetatable(state,kController);
    Add(state,"Clear",ClearSurface);
    lua_pushvalue(state,-1);lua_setfield(state,-2,"__index");
    lua_pop(state,1);
#endif
    luaL_newmetatable(state,kImageMeta);const auto meta=lua_gettop(state);
    lua_newtable(state);
    if(AttachRepentogonOwnerMethods(state,"Image")==0) {
        Add(state,"GetWidth",RepentogonImageGetWidth);Add(state,"GetHeight",RepentogonImageGetHeight);
    }
    lua_pushvalue(state,-1);lua_setfield(state,meta,"__index");
    lua_setfield(state,meta,"__methods");
    for(const char* field:{"__name","__type","__class"}) {
        lua_pushliteral(state,"Image");lua_setfield(state,meta,field);
    }
    Add(state,"__gc",Collect);lua_pop(state,1);
    lua_getglobal(state,"Renderer");
    if(!lua_istable(state,-1)){lua_pop(state,1);lua_newtable(state);}
    if(AttachRepentogonOwnerMethods(state,"Renderer")==0) {
        Add(state,"LoadImage",RepentogonRendererLoadImage);
        Add(state,"CreateImage",RepentogonRendererCreateImage);
    }
    lua_setglobal(state,"Renderer");
}
}
