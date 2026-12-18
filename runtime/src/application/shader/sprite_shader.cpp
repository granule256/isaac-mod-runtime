#include "application/shader/sprite_shader.hpp"
#include <cstdlib>
#include <new>

namespace isaac::runtime::sprite_shader {
bool Registry::Set(const void* sprite,int layer,Program* program) {
    auto& head=Bucket(sprite);
    for (auto* item=head;item;item=item->next) {
        if (item->sprite==sprite && item->layer==layer) {
            item->program=program;
            return true;
        }
    }
    auto* storage=std::malloc(sizeof(Binding));
    if (!storage) return false;
    head=new(storage) Binding{sprite,layer,program,head};
    ++count;
    return true;
}
void Registry::Clear(const void* sprite,int layer,bool all) {
    for (auto** link=&Bucket(sprite);*link;) {
        auto* item=*link;
        if (item->sprite==sprite && (all || item->layer==layer)) {
            *link=item->next;
            std::free(item);
            --count;
        } else link=&item->next;
    }
}
void Registry::Reset() {
    for (auto& head:buckets) {
        while (head) {
            auto* item=head;
            head=head->next;
            std::free(item);
        }
    }
    count=0;
}
}

#if defined(__SWITCH__)
#include "application/shader/mod_shader_loader.hpp"
#include "application/shader/native_shader_backend.hpp"
#include "infrastructure/memory/engine_field_access.hpp"
#include "infrastructure/call/engine_call_access.hpp"
#include "lib/util/sys/rw_pages.hpp"
#include "lua_runtime.hpp"
#include "runtime_constants.hpp"
#include <atomic>
#include <array>
#include <cstdio>

namespace isaac::runtime::sprite_shader {
namespace {
Registry bindings{};
Program* programs{};
std::atomic<std::uintptr_t> installedBase{};
void* layerShader{};
struct Icon {
    char path[256];
    unsigned char* file;
    std::size_t bytes;
    int builtin;
    bool uncapped;
};
Icon icon{};

// Intercept only the normal ColorOffset path. The other native shaders use
// different vertex layouts and must not receive a 22-float sprite program.
void Load(unsigned kind) {
    const auto base=installedBase.load(std::memory_order_acquire);
    if (kind==1 && LuaRuntime::IsOnGameThread() && layerShader) {
        void* graphics{};
        std::memcpy(&graphics,engine_memory::AsObject(base+0xaac6e8),sizeof(graphics));
        engine_call::AsFunction<void(*)(void*,void*)>(base+0x4ef8a8)(graphics,layerShader);
        return;
    }
    engine_call::AsFunction<void(*)(unsigned)>(base+0x36cd0)(kind);
}
void Frame(const void* layer,const void* pos,int frame,const void* top,const void* bottom,const void* sprite) {
    const auto base=installedBase.load(std::memory_order_acquire);
    const auto render=engine_call::AsFunction<decltype(&Frame)>(base+0x87dc);
    if (!LuaRuntime::IsOnGameThread() || !bindings.count) {
        render(layer,pos,frame,top,bottom,sprite);
        return;
    }
    int id{};
    std::memcpy(&id,layer,sizeof(id));
    auto* program=bindings.Find(sprite,id,true);
    auto* previous=layerShader;
    layerShader=program ? NativeShaderObject(program->compiled) : nullptr;
    render(layer,pos,frame,top,bottom,sprite);
    layerShader=previous;
}
void Reset(void* sprite) {
    const auto base=installedBase.load(std::memory_order_acquire);
    if (LuaRuntime::IsOnGameThread() && bindings.count) bindings.Clear(sprite,-1,true);
    engine_call::AsFunction<void(*)(void*)>(base+0x65b8)(sprite);
}
struct Hook {
    std::uintptr_t slot,entry,callback;
    std::array<unsigned char,16> guard;
};
bool Install() {
    const auto base=LuaRuntime::EngineModuleBase();
    if (!base || (installedBase.load() && installedBase.load()!=base)) return false;
    const Hook hooks[]={
        {0xa9dff0,0x65b8,engine_call::AddressOfFunction(&Reset),
            {0xfd,0x7b,0xbc,0xa9,0xf8,0x5f,0x01,0xa9,0xfd,0x03,0x00,0x91,0xf6,0x57,0x02,0xa9}},
        {0xa9e0d0,0x36cd0,engine_call::AddressOfFunction(&Load),
            {0xe8,0x4f,0x00,0xd0,0x08,0x01,0x0e,0x91,0x01,0x59,0x60,0xf8,0xa0,0x53,0x00,0xd0}},
        {0xa9e138,0x87dc,engine_call::AddressOfFunction(&Frame),
            {0xe8,0x0f,0x19,0xfc,0xfd,0x7b,0x01,0xa9,0xfd,0x43,0x00,0x91,0xfc,0x6f,0x02,0xa9}}
    };
    constexpr unsigned char setGuard[]={0x01,0x0c,0x00,0xf9,0xc0,0x03,0x5f,0xd6};
    if (!engine_call::VerifyEntryBytes(base+0x4ef8a8,setGuard,sizeof(setGuard),
                                        engine_memory::EngineMemoryReadable)) return false;
    for (const auto& h:hooks) {
        if (!engine_call::VerifyEntryBytes(base+h.entry,h.guard.data(),h.guard.size(),
                                           engine_memory::EngineMemoryReadable) ||
            !engine_memory::EngineMemoryReadable(base+h.slot,8)) return false;
        const auto value=__atomic_load_n(static_cast<std::uintptr_t*>(engine_memory::AsObject(base+h.slot)),__ATOMIC_ACQUIRE);
        if (value!=h.callback && value!=base+h.entry && value!=base+kPltResolverOffset) return false;
    }
    installedBase.store(base,std::memory_order_release);
    for (const auto& h:hooks) {
        auto* slot=static_cast<std::uintptr_t*>(engine_memory::AsObject(base+h.slot));
        auto value=__atomic_load_n(slot,__ATOMIC_ACQUIRE);
        if (value==h.callback) continue;
        if (value!=base+h.entry && value!=base+kPltResolverOffset) return false;
        exl::util::RwPages page(base+h.slot,8);
        auto* writable=static_cast<std::uintptr_t*>(engine_memory::AsObject(page.GetRw()));
        if (!__atomic_compare_exchange_n(writable,&value,h.callback,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED)) return false;
        page.Flush();
        if (__atomic_load_n(slot,__ATOMIC_ACQUIRE)!=h.callback) return false;
    }
    return true;
}
char* Source(const char* path,bool vertex) {
    char file[264];
    std::snprintf(file,sizeof(file),"%s.%s",path,vertex?"vs":"fs");
    std::size_t length{};
    auto* bytes=ReadMountedGraphicsAsset(file,&length);
    if (!bytes) return nullptr;
    char* text=TranslateShaderSource({reinterpret_cast<char*>(bytes),length},vertex);
    std::free(bytes);
    return text;
}
Program* Compile(const char* path) {
    static constexpr ShaderAttribute attributes[]={
        {"Position",3,0},{"Color",4,0},{"TexCoord",2,0},{"ColorizeIn",4,0},
        {"ColorOffsetIn",3,0},{"TextureSize",2,0},{"PixelationAmount",1,0},{"ClipPlane",3,0},{}
    };
    auto* vertex=Source(path,true);
    if (!vertex) return nullptr;
    auto* fragment=Source(path,false);
    auto* storage=std::malloc(sizeof(Program));
    auto* p=storage ? new(storage) Program{} : nullptr;
    const ShaderProgramView desc{"Sprite",path,vertex,fragment,attributes,nullptr,8,0,22};
    const bool ok=p && fragment && Install() && NativeShaderBackend().compile(desc,&p->compiled);
    std::free(vertex);
    std::free(fragment);
    if (!ok) {std::free(p);return nullptr;}
    std::strcpy(p->path,path);
    p->next=programs;
    programs=p;
    return p;
}
}
bool Set(const void* sprite,int layer,const char* path) {
    char key[256];
    if (!Normalize(path,key,sizeof(key))) return false;
    auto* p=programs;
    while (p && std::strcmp(p->path,key)) p=p->next;
    if (!p) p=Compile(key);
    return p && bindings.Set(sprite,layer,p);
}
bool Has(const void* sprite,int layer,const char* path) {
    auto* p=bindings.Find(sprite,layer);
    if (!p || !*path) return p!=nullptr;
    char key[256];
    return Normalize(path,key,sizeof(key)) && !std::strcmp(p->path,key);
}
void Clear(const void* sprite,int layer) {bindings.Clear(sprite,layer);}
void ResetSprite(const void* sprite) {bindings.Clear(sprite,-1,true);}
void Unload() {
    bindings.Reset();
    if (programs) NativeShaderBackend().drain();
    while (programs) {
        auto* p=programs;
        programs=p->next;
        NativeShaderBackend().destroy(p->compiled);
        std::free(p);
    }
    std::free(icon.file);
    icon={};
}

// Switch has no desktop window. Keep the selected resource and honor the
// file-loading contract without touching the system's installed title icon.
bool SelectIcon(const char* path,int builtin,bool uncapped) {
    if (!path) {
        icon.builtin=builtin==1 ? 1 : 0;
        icon.uncapped=uncapped;
        return true;
    }
    if (!*path) return true;
    char key[256];
    if (!Normalize(path,key,sizeof(key))) return false;
    if (std::strcmp(key,icon.path)) {
        std::size_t length{};
        auto* data=ReadMountedGraphicsAsset(key,&length);
        if (!data) return false;
        unsigned count=length>=6 ? data[4]+256u*data[5] : 0;
        bool valid=count && count<=(length-6)/16 && !std::memcmp(data,"\0\0\1\0",4);
        for (unsigned i=0;valid && i<count;++i) {
            std::uint32_t offset{},size{};
            std::memcpy(&size,data+6+i*16+8,4);
            std::memcpy(&offset,data+6+i*16+12,4);
            valid=offset>=6+count*16 && offset<=length && size>=8 && size<=length-offset;
        }
        if (!valid) {std::free(data);return false;}
        std::free(icon.file);
        icon.file=data;icon.bytes=length;
        std::strcpy(icon.path,key);
    }
    icon.builtin=-1;
    icon.uncapped=uncapped;
    return true;
}
}
#endif
