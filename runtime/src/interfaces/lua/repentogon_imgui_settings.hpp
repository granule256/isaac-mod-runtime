#pragma once
#include "ports/save_file_port.hpp"
#include <array>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string_view>

namespace isaac::runtime::imgui_settings {
inline constexpr char kFileName[]="imgui.ini";
inline constexpr std::size_t kCapacity=256,kMaximumBytes=32768;
// Fixed ImGui 1.92.9b ImHashStr: CRC32C, resetting AND skipping ###.
// Hash-only section identities keep arbitrary author labels/paths off disk.
inline std::uint32_t AppendName(std::uint32_t previous,std::string_view name,std::uint32_t resetSeed) noexcept {
    std::uint32_t crc=~previous;
    for(std::size_t i=0;i<name.size();++i) {
        if(name[i]=='\0')break;
        if(name[i]=='#'&&i+2<name.size()&&name[i+1]=='#'&&name[i+2]=='#'){crc=~resetSeed;i+=2;continue;}
        crc^=static_cast<unsigned char>(name[i]);
        for(unsigned bit=0;bit<8;++bit)crc=(crc>>1)^((crc&1)?0x82f63b78U:0);
    }
    return ~crc;
}
inline std::uint32_t WindowId(std::string_view name,std::uint32_t seed=0) noexcept {
    return AppendName(seed,name,seed);
}
struct Geometry {
    int x{},y{},width{},height{};bool collapsed{};
    friend bool operator==(const Geometry&,const Geometry&)=default;
};
class Store {
    struct Entry {std::uint32_t id{};Geometry geometry{};};
    std::array<Entry,kCapacity> entries_{};
    std::size_t count_{};
    std::array<char,kMaximumBytes> docking_{};
    std::size_t dockingSize_{};
    ISaveFilePort* port_{};
    bool attempted_{},ready_{},dirty_{};
    Status status_{StatusCode::Unsupported};
    static bool Integer(std::string_view text,int& value) noexcept {
        if(text.empty())return false;
        const auto r=std::from_chars(text.data(),text.data()+text.size(),value);
        return r.ec==std::errc{}&&r.ptr==text.data()+text.size();
    }
    static bool Pair(std::string_view text,int& x,int& y) noexcept {
        const auto comma=text.find(',');
        return comma!=text.npos&&Integer(text.substr(0,comma),x)&&Integer(text.substr(comma+1),y);
    }
    static bool Valid(const Geometry& g) noexcept {
        return g.x>=-32768&&g.x<=32767&&g.y>=-32768&&g.y<=32767&&g.width>0&&g.width<=32767&&g.height>0&&g.height<=32767;
    }
    static bool DockLine(std::string_view line,std::array<std::uint32_t,kCapacity*2-1>& ids,std::size_t& count) noexcept {
        while(!line.empty()&&line.front()==' ')line.remove_prefix(1);
        if(line.starts_with("DockNode "))line.remove_prefix(9);
        else if(line.starts_with("DockSpace "))line.remove_prefix(10);
        else return false;
        unsigned fields{};std::uint32_t id{},parent{};
        while(!line.empty()) {
            while(!line.empty()&&line.front()==' ')line.remove_prefix(1);
            if(line.empty())break;
            const auto end=line.find(' ');const auto token=line.substr(0,end);line=end==line.npos?std::string_view{}:line.substr(end+1);
            const auto equal=token.find('=');if(equal==token.npos)return false;
            const auto key=token.substr(0,equal),value=token.substr(equal+1);unsigned bit{};
            if(key=="ID"||key=="Parent"||key=="Window"||key=="Selected") {
                bit=key=="ID"?1:key=="Parent"?2:key=="Window"?32:128;
                if(value.size()!=10||!value.starts_with("0x"))return false;
                std::uint32_t number{};const auto r=std::from_chars(value.data()+2,value.data()+10,number,16);if(r.ec!=std::errc{}||r.ptr!=value.data()+10)return false;
                if(key=="ID"){if(!number)return false;id=number;}else if(key=="Parent"){if(!number)return false;parent=number;}
            } else if(key=="Pos"||key=="Size"||key=="SizeRef") {
                bit=key=="Pos"?4:key=="Size"?8:16;int x{},y{};
                if(!Pair(value,x,y)||x<-32768||x>32767||y<-32768||y>32767||(key!="Pos"&&(x<=0||y<=0)))return false;
            } else if(key=="Split") {bit=64;if(value!="X"&&value!="Y")return false;}
            else {
                constexpr std::string_view names[]={"NoResize","CentralNode","NoTabBar","HiddenTabBar","NoWindowMenuButton","NoCloseButton"};
                for(unsigned i=0;i<6;++i)if(key==names[i])bit=256U<<i;
                if(!bit||value!="1")return false;
            }
            if(fields&bit)return false;
            fields|=bit;
        }
        if(!(fields&1)||(parent?!(fields&16):((fields&12)!=12))||count==ids.size())return false;
        bool foundParent=!parent;
        for(std::size_t i=0;i<count;++i){if(ids[i]==id)return false;if(ids[i]==parent)foundParent=true;}
        if(!foundParent)return false;
        ids[count++]=id;return true;
    }
    static bool DockingValid(std::string_view bytes) noexcept {
        std::array<std::uint32_t,kCapacity*2-1> ids{};std::size_t count{};
        while(!bytes.empty()) {
            const auto end=bytes.find('\n');auto line=bytes.substr(0,end);bytes=end==bytes.npos?std::string_view{}:bytes.substr(end+1);
            if(!line.empty()&&line.back()=='\r')line.remove_suffix(1);
            if(!line.empty()&&!DockLine(line,ids,count))return false;
        }
        return true;
    }
    bool Parse(std::string_view data) noexcept {
        std::array<Entry,kCapacity> parsed{};std::size_t count{};unsigned fields{};
        std::array<char,kMaximumBytes> docking{};std::size_t dockSize{};bool inDocking{},seenDocking{};
        while(!data.empty()) {
            const auto end=data.find('\n');auto line=data.substr(0,end);
            data=end==data.npos?std::string_view{}:data.substr(end+1);
            if(!line.empty()&&line.back()=='\r')line.remove_suffix(1);
            if(line.empty()||line.front()==';')continue;
            if(line=="[Docking][Data]") {
                if(seenDocking||(count&&fields!=7))return false;
                seenDocking=inDocking=true;continue;
            }
            if(line.starts_with("[Window][ID=")) {
                inDocking=false;
                if((count&&fields!=7)||count==kCapacity||line.size()!=21||line.back()!=']')return false;
                auto& entry=parsed[count++];const auto r=std::from_chars(line.data()+12,line.data()+20,entry.id,16);
                if(r.ec!=std::errc{}||r.ptr!=line.data()+20)return false;
                for(std::size_t i=0;i+1<count;++i)if(parsed[i].id==entry.id)return false;
                fields=0;
            } else if(inDocking) {
                if(line.size()+1>docking.size()-dockSize)return false;
                std::memcpy(docking.data()+dockSize,line.data(),line.size());dockSize+=line.size();docking[dockSize++]='\n';
            } else {
                if(!count)return false;
                auto& g=parsed[count-1].geometry;
                if(line.starts_with("Pos=")){if((fields&1)||!Pair(line.substr(4),g.x,g.y))return false;fields|=1;}
                else if(line.starts_with("Size=")){if((fields&2)||!Pair(line.substr(5),g.width,g.height))return false;fields|=2;}
                else if(line=="Collapsed=0"||line=="Collapsed=1"){if(fields&4)return false;g.collapsed=line.back()=='1';fields|=4;}
                else return false;
            }
        }
        if(count&&fields!=7)return false;
        if(!DockingValid({docking.data(),dockSize}))return false;
        for(std::size_t i=0;i<count;++i)if(!Valid(parsed[i].geometry))return false;
        entries_=parsed;count_=count;docking_=docking;dockingSize_=dockSize;return true;
    }
public:
    void Reset() noexcept {*this=Store{};}
    bool HasDocking() const noexcept {return ready_&&dockingSize_!=0;}
    Status Load(ISaveFilePort* port) noexcept {
        if(!port)return Status{StatusCode::Unsupported};
        if(attempted_)return port==port_?status_:Status{StatusCode::Rejected};
        port_=port;attempted_=true;
        std::array<char,kMaximumBytes> bytes{};std::size_t size{};
        status_=port->Read(kFileName,bytes.data(),bytes.size(),&size);
        if(status_.code()==StatusCode::Unsupported){attempted_=false;return status_;}
        if(status_.code()==StatusCode::NotFound){status_=Status::Ok();ready_=true;return status_;}
        if(!status_.ok())return status_;
        if(size>bytes.size()||!Parse({bytes.data(),size})){status_=Status{StatusCode::Corrupted};return status_;}
        ready_=true;return status_;
    }
    const Geometry* Find(std::uint32_t id) const noexcept {
        if(!ready_)return nullptr;
        for(std::size_t i=0;i<count_;++i)if(entries_[i].id==id)return &entries_[i].geometry;
        return nullptr;
    }
    Status Put(std::uint32_t id,Geometry geometry) noexcept {
        if(!ready_)return status_;
        if(!Valid(geometry))return Status{StatusCode::InvalidArgument};
        for(std::size_t i=0;i<count_;++i)if(entries_[i].id==id) {
            if(entries_[i].geometry!=geometry){entries_[i].geometry=geometry;dirty_=true;}return Status::Ok();
        }
        if(count_==kCapacity)return Status{StatusCode::CapacityExceeded};
        entries_[count_++]={id,geometry};dirty_=true;return Status::Ok();
    }
    Status SetDocking(std::string_view bytes) noexcept {
        if(!ready_)return status_;
        if(bytes.size()>docking_.size())return Status{StatusCode::CapacityExceeded};
        if(bytes==std::string_view(docking_.data(),dockingSize_))return Status::Ok();
        if(!DockingValid(bytes))return Status{StatusCode::InvalidArgument};
        std::memcpy(docking_.data(),bytes.data(),bytes.size());dockingSize_=bytes.size();dirty_=true;return Status::Ok();
    }
    Status Flush(ISaveFilePort* port) noexcept {
        const auto loaded=Load(port);if(!loaded.ok())return loaded;
        if(!dirty_)return Status::Ok();
        std::array<char,kMaximumBytes> output{};
        constexpr std::string_view header="[Docking][Data]\n";
        if(header.size()+dockingSize_+1>=output.size())return Status{StatusCode::CapacityExceeded};
        std::memcpy(output.data(),header.data(),header.size());std::size_t used=header.size();
        std::memcpy(output.data()+used,docking_.data(),dockingSize_);used+=dockingSize_;output[used++]='\n';
        for(std::size_t i=0;i<count_;++i) {
            const auto& e=entries_[i];const auto& g=e.geometry;
            const int n=std::snprintf(output.data()+used,output.size()-used,"[Window][ID=%08x]\nPos=%d,%d\nSize=%d,%d\nCollapsed=%d\n\n",e.id,g.x,g.y,g.width,g.height,g.collapsed?1:0);
            if(n<0||static_cast<std::size_t>(n)>=output.size()-used)return Status{StatusCode::CapacityExceeded};
            used+=static_cast<std::size_t>(n);
        }
        const auto written=port->Write(kFileName,{output.data(),used});
        if(written.ok())dirty_=false;
        return written;
    }
};
} // namespace isaac::runtime::imgui_settings
