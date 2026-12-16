#include "application/repentogon/entity_save_state_ids.hpp"
#include <limits>

namespace isaac::runtime::save_state_ids {
namespace {
bool ValidKind(Kind kind) noexcept {
    return kind==Kind::Entity||kind==Kind::Player||kind==Kind::Familiar;
}
bool Reserved(std::int32_t marker) noexcept {
    return marker==kWritten||marker==kHijacked||marker==kRead||marker==kCleared;
}
bool ValidWords(Kind kind,Words fields) noexcept {
    return kind!=Kind::Entity||(fields.marker>=std::numeric_limits<std::int16_t>::min()&&
        fields.marker<=std::numeric_limits<std::int16_t>::max());
}
}
Status ValidateOriginal(Kind kind,Words fields) noexcept {
    if(!ValidKind(kind))return Status::InvalidKind;
    return ValidWords(kind,fields)?Status::Ok:Status::InvalidMarker;
}
Result Store::FindId(Kind kind,std::uint32_t id) const noexcept {
    if(!ValidKind(kind))return {Status::InvalidKind};
    if(Index(id)>=slots_.size())return {Status::InvalidId};
    const auto& slot=slots_[Index(id)];
    if(!slot.active||slot.id!=id)return {Status::InvalidId};
    if(slot.kind!=kind)return {Status::WrongKind};
    return {slot.exposed?Status::InUse:Status::Ok,id,id,slot.original};
}
Result Store::Find(Kind kind,const Words& fields) const noexcept {
    if(!ValidKind(kind))return {Status::InvalidKind};
    if(fields.marker!=kHijacked)
        return {Reserved(fields.marker)?Status::NotLive:Status::Untracked,0,0,fields};
    return FindId(kind,fields.id);
}
Result Store::Allocate(Kind kind,Words original) {
    if(!ValidKind(kind))return {Status::InvalidKind};
    if(!ValidWords(kind,original))return {Status::InvalidMarker};
    std::uint32_t id{};
    if(!free_.empty()) {id=free_.back();free_.pop_back();}
    else {
        if(slots_.size()>=kSlotCount)return {Status::Capacity};
        id=static_cast<std::uint32_t>(slots_.size());slots_.emplace_back();
    }
    slots_[Index(id)]={original,id,kind,true,false};++active_;
    return {Status::Ok,id,id,original};
}
Result Store::Hijack(Kind kind,Words& fields) {
    if(!ValidKind(kind))return {Status::InvalidKind};
    if(Reserved(fields.marker))return {Status::AlreadyTracked};
    return HijackFresh(kind,fields);
}
Result Store::HijackFresh(Kind kind,Words& fields) {
    const auto result=Allocate(kind,fields);
    if(result.status==Status::Ok)fields={result.id,kHijacked};
    return result;
}
Result Store::Original(Kind kind,const Words& fields) const noexcept {return Find(kind,fields);}
Result Store::UpdateOriginal(Kind kind,const Words& fields,Words original) noexcept {
    if(!ValidWords(kind,original))return {Status::InvalidMarker};
    auto result=Find(kind,fields);
    if(result.status==Status::Ok) {slots_[Index(result.id)].original=original;result.words=original;}
    return result;
}
Result Store::Copy(Kind kind,Words& fields) {
    const auto source=Find(kind,fields);
    if(source.status!=Status::Ok)return source;
    auto result=Allocate(kind,source.words);
    if(result.status==Status::Ok) {fields={result.id,kHijacked};result.sourceId=source.id;}
    return result;
}
Result Store::Clear(Kind kind,Words& fields) {
    const auto result=Find(kind,fields);
    if(result.status!=Status::Ok)return result;
    // Retire the slot instead of wrapping its generation back to zero.
    if(result.id<=std::numeric_limits<std::uint32_t>::max()-kSlotCount)
        free_.push_back(result.id+kSlotCount);
    slots_[Index(result.id)].active=false;--active_;
    // A surviving native view must not resolve a recycled ID as a different state.
    fields.marker=kCleared;
    return result;
}
Result Store::Unwrap(Kind kind,Words& fields) noexcept {
    const auto result=Find(kind,fields);
    if(result.status==Status::Ok) {slots_[Index(result.id)].exposed=true;fields=result.words;}
    return result;
}
Result Store::Rewrap(Kind kind,Words& fields,std::uint32_t id) noexcept {
    auto result=FindId(kind,id);
    if(result.status==Status::Ok)return {Status::AlreadyTracked};
    if(result.status!=Status::InUse)return result;
    if(!ValidWords(kind,fields))return {Status::InvalidMarker};
    auto& slot=slots_[Index(id)];slot.original=fields;slot.exposed=false;
    result.status=Status::Ok;result.words=fields;fields={id,kHijacked};
    return result;
}
bool Store::CanAllocate(std::size_t count) const noexcept {
    return count<=kSlotCount-slots_.size()+free_.size();
}
}
