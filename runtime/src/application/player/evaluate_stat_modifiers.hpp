#pragma once
#include "program/xml_data_store.hpp"
#include <array>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <map>

namespace isaac::runtime::evaluate_stat {
enum class Category : unsigned { Collectible, Trinket, Null };
enum class ItemStat : unsigned { Tears, FlatTears, TearsMultiplier, Damage, FlatDamage, DamageMultiplier };
enum class PlayerStat : unsigned { TearsModifier, TearsMultiplier, DamageModifier, DamageMultiplier };
struct Counts {
    void* user{};
    int (*count)(void*,Category,int,bool effect){};
    int Get(Category kind,int id,bool effect) const { return count?count(user,kind,id,effect):0; }
};

// Parsed at XML acceptance, never by the stat callback hot path. These are the
// dependencies actually consumed by the five producers in EvaluateStats.cpp.
class Modifiers {
    static constexpr std::array<const char*,6> kTags={"tears","flattears","tearsmult","damage","flatdamage","damagemult"};
    static constexpr std::array<const char*,6> kEffectTags={"effecttears","effectflattears","effecttearsmult","effectdamage","effectflatdamage","effectdamagemult"};
    static constexpr std::array<const char*,4> kPlayerTags={"tearsmodifier","tearsmultiplier","damagemodifier","damagemultiplier"};
    static constexpr std::array<float,6> kDefaults={0,0,1,0,0,1};
    struct ItemValues {std::array<float,6> ordinary=kDefaults,effect=kDefaults;};
    struct PlayerValues {std::array<float,4> values={0,1,0,1};std::array<bool,4> present{};};
    struct Entry {Category category;int id;float ordinary,effect;};
    std::map<std::pair<Category,int>,ItemValues> items_;
    std::map<int,PlayerValues> players_;
    std::array<std::map<std::pair<Category,int>,Entry>,6> lookups_;
    static bool Parse(const xml_data::XmlAttribute* attribute,float& value) {
        if(!attribute)return false;
        char* end{};errno=0;
        const auto parsed=std::strtof(attribute->value.c_str(),&end);
        if(end==attribute->value.c_str()||errno==ERANGE)return false;
        value=parsed;return true; // std::stof accepts a numeric prefix, NaN and Inf.
    }
public:
    void Player(const xml_data::XmlRecord& record) {
        auto [entry,inserted]=players_.try_emplace(record.id);
        static_cast<void>(inserted);
        auto& values=entry->second.values;
        float legacy{};
        if(Parse(record.FindAttribute("firedelaymodifier"),legacy)) {
            values[0]=legacy<0?legacy*0.686655f:legacy;entry->second.present[0]=true;
        }
        for(unsigned stat=0;stat<4;++stat)
            if(Parse(record.FindAttribute(kPlayerTags[stat]),values[stat]))entry->second.present[stat]=true;
    }
    void Item(Category category,const xml_data::XmlRecord& record) {
        const auto key=std::pair{category,record.id};
        const auto previous=items_.find(key);
        auto values=previous==items_.end()?ItemValues{}:previous->second;
        for(unsigned stat=0;stat<6;++stat) {
            auto& ordinary=category==Category::Null?values.effect[stat]:values.ordinary[stat];
            static_cast<void>(Parse(record.FindAttribute(kTags[stat]),ordinary));
            static_cast<void>(Parse(record.FindAttribute(kEffectTags[stat]),values.effect[stat]));
        }
        // Update only this item; loading N items must not rebuild N full
        // lookup tables. Default vanilla records allocate no metadata nodes.
        if(values.ordinary==kDefaults&&values.effect==kDefaults)items_.erase(key);
        else items_[key]=values;
        for(unsigned stat=0;stat<6;++stat) {
            if(values.ordinary[stat]!=kDefaults[stat]||values.effect[stat]!=kDefaults[stat])
                lookups_[stat].insert_or_assign(key,Entry{category,record.id,values.ordinary[stat],values.effect[stat]});
            else lookups_[stat].erase(key);
        }
    }
    unsigned CacheFlags(Category category,int id) const noexcept {
        const auto entry=items_.find({category,id});if(entry==items_.end())return 0;
        unsigned flags=0;
        for(unsigned stat=0;stat<6;++stat)if(entry->second.ordinary[stat]!=kDefaults[stat]||entry->second.effect[stat]!=kDefaults[stat])
            flags|=stat<3?2U:1U;
        return flags;
    }
    bool HasOrdinaryStats(Category category,int id) const noexcept {
        const auto entry=items_.find({category,id});if(entry==items_.end()||category==Category::Null)return false;
        return entry->second.ordinary!=kDefaults;
    }
    float PlayerValue(int id,PlayerStat stat) const noexcept {
        const auto found=players_.find(id);
        if(found!=players_.end())return found->second.values[static_cast<unsigned>(stat)];
        return stat==PlayerStat::TearsMultiplier||stat==PlayerStat::DamageMultiplier?1:0;
    }
    float ApplyPlayer(int id,PlayerStat stat,float value) const noexcept {
        const auto found=players_.find(id);
        if(found==players_.end()||!found->second.present[static_cast<unsigned>(stat)])return value;
        const float modifier=PlayerValue(id,stat);
        if(stat==PlayerStat::TearsMultiplier||stat==PlayerStat::DamageMultiplier)
            return modifier>0?value*modifier:value;
        return value+modifier;
    }
    float Change(ItemStat stat,const Counts& counts) const {
        float value=0;
        // std::map order matches PC's sorted per-category ID lookups.
        for(const auto& [key,entry]:lookups_[static_cast<unsigned>(stat)]) {
            static_cast<void>(key);
            if(entry.category!=Category::Null&&entry.ordinary!=0)
                value+=static_cast<float>(counts.Get(entry.category,entry.id,false))*entry.ordinary;
            if(entry.effect!=0)
                value+=static_cast<float>(counts.Get(entry.category,entry.id,true))*entry.effect;
        }
        return value;
    }
    float Multiplier(ItemStat stat,const Counts& counts) const {
        const auto power=[](float multiplier,int count) {
            return multiplier>0&&count>0?static_cast<float>(std::pow(multiplier,count)):1.0f;
        };
        float value=1;
        for(const auto& [key,entry]:lookups_[static_cast<unsigned>(stat)]) {
            static_cast<void>(key);
            if(entry.category==Category::Null) {
                if(entry.effect!=1)value*=power(entry.effect,counts.Get(entry.category,entry.id,true));
            } else {
                if(entry.ordinary!=1)value*=power(entry.ordinary,counts.Get(entry.category,entry.id,false));
                // Preserve the pinned PC's ordinary-value use in this branch.
                if(entry.effect!=1)value*=power(entry.ordinary,counts.Get(entry.category,entry.id,true));
            }
        }
        return value;
    }
};
} // namespace isaac::runtime::evaluate_stat
