#include "interfaces/lua/repentogon_image_api.hpp"
#include "interfaces/lua/repentogon_environment.hpp"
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
int Collect(lua_State* state) {Close(*Check(state,1,true));return 0;}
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
