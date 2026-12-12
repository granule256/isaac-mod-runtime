#include "application/repentogon/entity_save_state_codec.hpp"
#include <limits>

namespace isaac::runtime::save_state_ids {
Result Encoder::Encode(Kind kind,const Words& fields) {
    if(error_!=Status::Ok)return {error_};
    const auto original=store_.Original(kind,fields);
    if(original.status!=Status::Ok) {error_=original.status;return original;}
    if(const auto found=local_.find(original.id);found!=local_.end()) {
        const auto local=found->second;
        if(records_[local].kind!=kind||records_[local].original!=original.words)
            return {error_=Status::Changed};
        return {Status::Ok,local,original.id,{local,kWritten}};
    }
    if(records_.size()>=std::numeric_limits<std::uint32_t>::max())return {error_=Status::Capacity};
    const auto local=static_cast<std::uint32_t>(records_.size());
    records_.push_back({kind,original.words});sources_.push_back(original.id);local_[original.id]=local;
    return {Status::Ok,local,original.id,{local,kWritten}};
}

DecodedStates DecodeBatch(Store& store,std::span<const StateInput> input,
                          std::span<const SerializedId> records,ReadMode mode) {
    struct Plan {Kind kind;Words original;std::optional<std::uint32_t> source;std::uintptr_t identity;};
    std::vector<Plan> plan;
    std::vector<std::size_t> indices;
    std::unordered_map<std::uintptr_t,std::pair<std::size_t,std::size_t>> aliases;
    indices.reserve(input.size());
    for(std::size_t i=0;i<input.size();++i) {
        const auto& state=input[i];
        if(!state.identity)return {Status::InvalidId,{},{}};
        const auto valid=ValidateOriginal(state.kind,state.words);
        if(valid!=Status::Ok)return {valid,{},{}};
        if(const auto alias=aliases.find(state.identity);alias!=aliases.end()) {
            const auto& prior=input[alias->second.first];
            if(prior.kind!=state.kind||prior.words!=state.words)return {Status::AliasMismatch,{},{}};
            indices.push_back(alias->second.second);continue;
        }
        Words original=state.words;
        std::optional<std::uint32_t> source;
        if(mode==ReadMode::Tagged) {
            if(state.words.marker!=kWritten&&state.words.marker!=kRead)return {Status::Untracked,{},{}};
            if(state.words.id>=records.size())return {Status::InvalidId,{},{}};
            const auto& saved=records[state.words.id];
            if(saved.kind!=state.kind)return {Status::WrongKind,{},{}};
            const auto validOriginal=ValidateOriginal(saved.kind,saved.original);
            if(validOriginal!=Status::Ok)return {validOriginal,{},{}};
            original=saved.original;source=state.words.id;
        } else if(mode!=ReadMode::Legacy)return {Status::NotLive,{},{}};
        aliases.emplace(state.identity,std::pair{i,plan.size()});
        indices.push_back(plan.size());plan.push_back({state.kind,original,source,state.identity});
    }
    if(!store.CanAllocate(plan.size()))return {Status::Capacity,{},{}};
    DecodedStates result;result.states.resize(input.size());result.ids.reserve(plan.size());
    std::vector<Words> fields;fields.reserve(plan.size());
    // All file IDs, types, aliases and original-field widths are checked before allocation.
    for(const auto& state:plan) {
        auto native=state.original;
        const auto allocated=store.HijackFresh(state.kind,native);
        if(allocated.status!=Status::Ok) {
            for(auto i=result.ids.rbegin();i!=result.ids.rend();++i) {
                Words rollback{i->id,kHijacked};static_cast<void>(store.Clear(i->kind,rollback));
            }
            return {allocated.status,{},{}};
        }
        fields.push_back(native);result.ids.push_back({state.kind,allocated.id,state.source,state.identity});
    }
    for(std::size_t i=0;i<input.size();++i)result.states[i]=fields[indices[i]];
    return result;
}
DecodedFileStates DecodeFileBatch(Store& store,std::span<const StateInput> input,
    std::span<const std::uint8_t> bytes,std::uint32_t checksum) {
    const auto file=DecodeFile(bytes,checksum);
    if(file.status!=FileStatus::Ok)return {file.status,{Status::FileError,{},{}}};
    // PC sidecars do not store carrier kinds. Bind each referenced file ID to
    // the real native carrier, rejecting cross-kind reuse before changing IDs.
    std::vector<SerializedId> records(file.fields.size());
    for(const auto& state:input) {
        const auto valid=ValidateOriginal(state.kind,state.words);
        if(valid!=Status::Ok)return {FileStatus::Ok,{valid,{},{}}};
        if(state.words.marker!=kWritten&&state.words.marker!=kRead)
            return {FileStatus::Ok,{Status::Untracked,{},{}}};
        if(state.words.id>=records.size())
            return {FileStatus::Ok,{Status::InvalidId,{},{}}};
        auto& record=records[state.words.id];
        if(record.kind!=Kind{}&&record.kind!=state.kind)
            return {FileStatus::Ok,{Status::WrongKind,{},{}}};
        record={state.kind,file.fields[state.words.id]};
    }
    return {FileStatus::Ok,DecodeBatch(store,input,records)};
}
}
