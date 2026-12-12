#pragma once
#include <cstdint>
struct lua_State;
namespace isaac::runtime {
int TryPushApi500GridField(lua_State*,std::uintptr_t,const char*);
int Api500GridNewIndex(lua_State*);
bool PushApi500GridDesc(lua_State*,std::uintptr_t);
struct GridDescBorrowScope {
    explicit GridDescBorrowScope(std::uintptr_t) noexcept;
    ~GridDescBorrowScope();
    GridDescBorrowScope(const GridDescBorrowScope&)=delete;
    GridDescBorrowScope& operator=(const GridDescBorrowScope&)=delete;
    std::uintptr_t address{},serial{};
    GridDescBorrowScope* previous{};
};
void PushApi500BorrowedGridDesc(lua_State*,std::uintptr_t);
[[nodiscard]] bool ResolveApi500GridDesc(lua_State*,int,std::uintptr_t*) noexcept;
void PushApi500RoomConfig(lua_State*,std::uintptr_t data,std::uintptr_t descriptor);
[[nodiscard]] bool ResolveApi500RoomConfig(lua_State*,int,std::uintptr_t*) noexcept;
int Api500PushRoomSpawns(lua_State*,std::uintptr_t data);
int TryPushApi500DescriptorField(lua_State*,std::uintptr_t,const char*);
bool TryWriteApi500DescriptorField(lua_State*,std::uintptr_t,const char*);
int Api500ItemPoolIdentifyPill(lua_State*);
}
