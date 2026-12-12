#pragma once

#include "ports/save_file_port.hpp"
#include <algorithm>
#include <bit>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace isaac::runtime::completion_achievements {

// The XML adapter supplies stable name/source identities, never persisted XML
// IDs. Internal condition nodes have id=0; only real roots call the unlock owner.
struct Node {
    std::string key;
    int id{}, mark{-1}, character{-1};
    std::int32_t initial{}; // PC counter starts at 1-count, AND subtracts n-1.
    std::vector<std::string> dependencies;
};
struct Port {
    void* context{};
    Status (*unlocked)(void*,int,bool*) noexcept{};
    Status (*unlock)(void*,int) noexcept{};
};

class Tracker {
public:
    void Reset() noexcept { files_=nullptr;slot_=0;loaded_=false;progress_.clear(); }
    Status Mark(ISaveFilePort* files,std::span<const Node> nodes,int mark,int player,Port port) {
        if (mark<0 || mark>=15 || player< -1 || !port.unlocked || !port.unlock)
            return Status{StatusCode::InvalidArgument};
        if(std::none_of(nodes.begin(),nodes.end(),[&](const Node& n){
            return n.mark==mark && (n.character==player || n.character== -1);
        }))return Status::Ok();
        const auto loaded=Load(files);if(!loaded.ok())return loaded;
        // RunTrackersForMark: exact-character listeners precede wildcard -1.
        for(int pass=0;pass<(player>=0?2:1);++pass)for(const auto& node:nodes) {
            const auto character=pass==0?player:-1;
            if(node.mark==mark && node.character==character) {
                const auto result=Advance(nodes,node,port,0);if(!result.ok())return result;
            }
        }
        return Status::Ok();
    }
    Status Achievement(ISaveFilePort* files,std::span<const Node> nodes,
                       std::string_view key,Port port) {
        if(!port.unlocked || !port.unlock)return Status{StatusCode::InvalidArgument};
        if(std::none_of(nodes.begin(),nodes.end(),[&](const Node& n){
            return std::find(n.dependencies.begin(),n.dependencies.end(),key)!=n.dependencies.end();
        }))return Status::Ok();
        const auto loaded=Load(files);if(!loaded.ok())return loaded;
        return Emit(nodes,key,port,0);
    }
private:
    static constexpr std::string_view kHeader="ISACT1\n";
    static constexpr std::size_t kMaximumBytes=1024*1024;
    ISaveFilePort* files_{};
    unsigned slot_{};
    bool loaded_{};
    std::unordered_map<std::string,std::int32_t> progress_;
    static void Name(unsigned slot,char (&out)[64]) noexcept {
        std::snprintf(out,sizeof(out),"repentogon-achievement-trackers-%u.dat",slot);
    }
    static void Put(std::string& out,std::uint32_t value) {
        for(unsigned n=0;n<4;++n)out.push_back(static_cast<char>(value>>(8*n)));
    }
    static std::uint32_t Get(const char* bytes) noexcept {
        std::uint32_t value{};
        for(unsigned n=0;n<4;++n)value|=std::uint32_t(static_cast<unsigned char>(bytes[n]))<<(8*n);
        return value;
    }
    Status Load(ISaveFilePort* files) {
        if(!files)return Status{StatusCode::Unsupported};
        unsigned slot{};auto status=files->GetSaveSlot(&slot);if(!status.ok())return status;
        if(slot>3)return Status{StatusCode::InvalidState};
        if(!slot)slot=1;
        if(loaded_ && files_==files && slot_==slot)return Status::Ok();
        Reset();char name[64]{};Name(slot,name);
        std::size_t capacity{};status=files->GetSize(name,&capacity);
        if(status.code()==StatusCode::NotFound){files_=files;slot_=slot;loaded_=true;return Status::Ok();}
        if(status.code()==StatusCode::Unsupported)capacity=kMaximumBytes;
        else if(!status.ok())return status;
        if(capacity>kMaximumBytes)return Status{StatusCode::CapacityExceeded};
        if(capacity<kHeader.size())return Status{StatusCode::Corrupted};
        std::unique_ptr<char[]> bytes(new(std::nothrow)char[capacity]);
        if(!bytes)return Status{StatusCode::CapacityExceeded};
        std::size_t size{};status=files->Read(name,bytes.get(),capacity,&size);
        if(status.code()==StatusCode::NotFound){files_=files;slot_=slot;loaded_=true;return Status::Ok();}
        if(!status.ok())return status;
        if(size>capacity || size<kHeader.size() || std::memcmp(bytes.get(),kHeader.data(),kHeader.size()))
            return Status{StatusCode::Corrupted};
        std::unordered_map<std::string,std::int32_t> parsed;
        for(std::size_t at=kHeader.size();at<size;) {
            if(size-at<8)return Status{StatusCode::Corrupted};
            const auto length=Get(bytes.get()+at),value=Get(bytes.get()+at+4);at+=8;
            if(!length || length>size-at)return Status{StatusCode::Corrupted};
            if(!parsed.emplace(std::string(bytes.get()+at,length),std::bit_cast<std::int32_t>(value)).second)
                return Status{StatusCode::Corrupted};
            at+=length;
        }
        progress_=std::move(parsed);files_=files;slot_=slot;loaded_=true;return Status::Ok();
    }
    Status Save() {
        std::string bytes(kHeader);
        for(const auto& [key,value]:progress_) {
            if(key.empty() || key.size()>kMaximumBytes-8 || bytes.size()>kMaximumBytes-8-key.size())
                return Status{StatusCode::CapacityExceeded};
            Put(bytes,static_cast<std::uint32_t>(key.size()));Put(bytes,std::bit_cast<std::uint32_t>(value));bytes+=key;
        }
        char name[64]{};Name(slot_,name);return files_->Write(name,bytes);
    }
    Status Emit(std::span<const Node> nodes,std::string_view key,Port port,std::size_t depth) {
        if(depth>nodes.size())return Status{StatusCode::InvalidState};
        for(const auto& node:nodes)
            if(std::find(node.dependencies.begin(),node.dependencies.end(),key)!=node.dependencies.end()) {
                const auto status=Advance(nodes,node,port,depth+1);if(!status.ok())return status;
            }
        return Status::Ok();
    }
    Status Advance(std::span<const Node> nodes,const Node& node,Port port,std::size_t depth) {
        bool unlocked{};
        if(node.id) {
            const auto status=port.unlocked(port.context,node.id,&unlocked);
            if(!status.ok() || unlocked)return status;
        }
        const auto found=progress_.find(node.key);
        const bool had=found!=progress_.end();
        const auto old=had?found->second:node.initial;
        // PC reload takes max(current definition's initial value, saved count).
        const auto current=std::max(old,node.initial);
        if(current>=1)return Status::Ok();
        const auto next=current+1;
        progress_[node.key]=next;
        const auto saved=Save();
        if(!saved.ok()) {
            if(had)progress_[node.key]=old;else progress_.erase(node.key);
            return saved;
        }
        if(next!=1)return Status::Ok();
        // A root unlock notifies dependent achievements through the SAME owner
        // as explicit TryUnlock. Internal conditions only notify their parent.
        const auto owner=files_;const auto ownerSlot=slot_;
        const auto action=node.id?port.unlock(port.context,node.id):Emit(nodes,node.key,port,depth+1);
        if(action.ok())return action;
        // A failed unlock must not leave a persisted counter frozen at 1.
        // Reentrant profile changes do not grant access to the new owner's state.
        unsigned selected{};
        if(files_!=owner || slot_!=ownerSlot || !owner->GetSaveSlot(&selected).ok() ||
           (selected?selected:1)!=ownerSlot)return Status{StatusCode::InvalidState};
        if(had)progress_[node.key]=old;else progress_.erase(node.key);
        const auto rollback=Save();return rollback.ok()?action:rollback;
    }
};
} // namespace isaac::runtime::completion_achievements
