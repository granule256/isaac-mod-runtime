#pragma once
#include "infrastructure/memory/engine_field_access.hpp"
#include "program/xml_data_store.hpp"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <map>
#include <new>
#include <string>
#include <string_view>
#include <vector>

namespace isaac::runtime::item_custom_tags {
struct Identity {std::int32_t type{},id{};std::uintptr_t owner{};};
struct Entry {std::uintptr_t item{},owner{};std::vector<std::string> tags;};
using Key=std::pair<std::int32_t,std::int32_t>;
struct Store {
    std::map<Key,Entry> entries;
    // Build the small HUD lookup at load time, not every render callback.
    std::multimap<Key,bool> chanceRevives;
};
inline Store* g_Store{};
inline bool g_BaseReady{},g_Failed{};
inline Key Category(const Identity& identity) noexcept {
    return {identity.type==0?0:identity.type==2?2:1,identity.id};
}
inline bool ReadIdentity(std::uintptr_t item,Identity& identity) noexcept {
    const auto read=engine_memory::EngineMemoryReadable;
    return item&&engine_memory::ReadField(item,0,&identity.type,read)&&
        engine_memory::ReadField(item,4,&identity.id,read)&&
        engine_memory::ReadField(item,0xf0,&identity.owner,read);
}
inline bool Ready() noexcept {return g_BaseReady&&!g_Failed;}
inline bool BaseLoaded() noexcept {return g_BaseReady;}
inline void Reset() noexcept {
    delete g_Store;g_Store=nullptr;g_BaseReady=false;g_Failed=false;
}
inline bool StoreTags(std::uintptr_t item,const Identity& identity,std::vector<std::string> tags) {
    const auto key=Category(identity);
    if(g_Store)g_Store->chanceRevives.erase(key);
    if(tags.empty()) {if(g_Store)g_Store->entries.erase(key);return true;}
    if(!g_Store)g_Store=new(std::nothrow) Store;
    if(!g_Store)return false;
    const auto has=[&](std::string_view tag){return std::binary_search(tags.begin(),tags.end(),tag);};
    if(has("chancerevive")&&!has("hiddenrevive")) {
        if(has("revive"))g_Store->chanceRevives.emplace(key,false);
        if(has("reviveeffect")||has("revive_effect"))g_Store->chanceRevives.emplace(key,true);
    }
    g_Store->entries[key]={item,identity.owner,std::move(tags)};
    return true;
}
inline bool Set(std::uintptr_t item,std::string_view text) {
    Identity identity;
    if(!ReadIdentity(item,identity))return false;
    text=text.substr(0,text.find('\0'));
    std::vector<std::string> tags;
    for(std::size_t start=0;start<text.size();) {
        const auto end=text.find(' ',start);
        std::string tag(text.substr(start,end==std::string_view::npos?end:end-start));
        for(auto& c:tag)if(c>='A'&&c<='Z')c=static_cast<char>(c+'a'-'A');
        if(identity.type==0&&tag=="revive")tag="revive_effect";
        if(!tag.empty())tags.push_back(std::move(tag));
        if(end==std::string_view::npos)break;
        start=end+1;
    }
    std::sort(tags.begin(),tags.end());tags.erase(std::unique(tags.begin(),tags.end()),tags.end());
    return StoreTags(item,identity,std::move(tags));
}
inline const std::vector<std::string>* Find(std::uintptr_t item) noexcept {
    Identity identity;
    if(!g_Store||!ReadIdentity(item,identity))return nullptr;
    const auto found=g_Store->entries.find(Category(identity));
    if(found==g_Store->entries.end()||found->second.item!=item||found->second.owner!=identity.owner)return nullptr;
    return &found->second.tags;
}
inline bool ChangeTag(std::uintptr_t item,std::string_view tag,bool add) {
    Identity identity;
    if(!ReadIdentity(item,identity))return false;
    const auto* current=Find(item);
    if((current&&std::binary_search(current->begin(),current->end(),tag))==add)return true;
    auto tags=current?*current:std::vector<std::string>{};
    const auto pos=std::lower_bound(tags.begin(),tags.end(),tag);
    if(add)tags.emplace(pos,tag);
    else tags.erase(pos);
    return StoreTags(item,identity,std::move(tags));
}
inline bool CaptureNode(std::uintptr_t item,std::uintptr_t node) {
    const auto read=engine_memory::EngineMemoryReadable;
    std::uintptr_t attribute{};
    if(!engine_memory::ReadField(node,0x40,&attribute,read))return false;
    for(std::size_t n=0;attribute&&n<65536;++n) {
        std::uintptr_t name{},value{},next{};std::size_t length{};
        if(!engine_memory::ReadAt(attribute,&name,read)||
           !engine_memory::ReadField(attribute,0x10,&length,read)||
           !engine_memory::ReadField(attribute,0x30,&next,read)||next==attribute)return false;
        if(length==10&&name&&read(name,10)&&
           !std::memcmp(engine_memory::AsObject(name),"customtags",10)) {
            if(!engine_memory::ReadField(attribute,8,&value,read))return false;
            if(!value)return Set(item,{});
            std::string tags;
            for(std::size_t offset=0;offset<16U*1024U*1024U;++offset) {
                char c{};
                if(!engine_memory::ReadField(value,offset,&c,read))return false;
                if(!c)return Set(item,tags);
                tags.push_back(c);
            }
            return false;
        }
        attribute=next;
    }
    return !attribute&&Set(item,{});
}
inline bool IngestBase(std::uintptr_t config,const char* xml,std::size_t length) {
    Reset();
    struct Context {std::uintptr_t config;bool ok{true};} context{config};
    const bool parsed=xml_data::VisitRootXmlElements(xml,length,"items",&context,
        [](void* opaque,std::string_view tag,const xml_data::XmlRecord& record) {
            auto& state=*static_cast<Context*>(opaque);
            const int type=tag=="null"?0:tag=="trinket"?2:tag=="passive"?1:tag=="active"?3:tag=="familiar"?4:-1;
            const auto* idText=record.FindAttribute("id");
            if(type<0||!idText)return;
            char* end{};const auto id=std::strtol(idText->value.c_str(),&end,10);
            if(end==idText->value.c_str()||id<0||id>INT32_MAX)return;
            const auto read=engine_memory::EngineMemoryReadable;
            const auto vector=type==0?0x30U:type==2?0x18U:0U;
            std::uintptr_t begin{},last{},item{};
            if(!engine_memory::ReadField(state.config,vector,&begin,read)||
               !engine_memory::ReadField(state.config,vector+8,&last,read)) {state.ok=false;return;}
            if(!begin||last<begin||(last-begin)%8||static_cast<std::uintptr_t>(id)>=(last-begin)/8)return;
            if(!engine_memory::ReadField(begin,static_cast<std::uintptr_t>(id)*8,&item,read)) {state.ok=false;return;}
            if(!item)return;
            Identity identity;
            if(!ReadIdentity(item,identity)) {state.ok=false;return;}
            // Base IDs are explicit; content IDs are captured at native acceptance instead.
            if(identity.owner||identity.type!=type||identity.id!=id)return;
            const auto* tags=record.FindAttribute("customtags");
            state.ok=Set(item,tags?std::string_view(tags->value):std::string_view{})&&state.ok;
        });
    g_BaseReady=parsed&&context.ok;
    return g_BaseReady;
}
}
