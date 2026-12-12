#pragma once
#include "infrastructure/memory/engine_field_access.hpp"
#include <algorithm>
#include <cstdint>
#include <cstring>
namespace isaac::runtime::console {
using OutputDeallocator=void(*)(void*);
// Fixed Switch libc++ deque: 85 HistoryEntry objects (0x30 bytes) per block.
// Native pop_back/clear prove the string at +0 and delete[] buffer at +0x20.
// Front-spare recycling follows libc++ pop_front, retaining one spare block.
inline bool PopConsoleOutputHistoryObject(void* object,std::uint32_t amount,
    OutputDeallocator deallocate,OutputDeallocator deallocateArray) noexcept {
 if(!object||!deallocate||!deallocateArray)return false;
 const auto address=reinterpret_cast<std::uintptr_t>(object);
 const auto read=engine_memory::EngineMemoryReadable;
 const auto write=engine_memory::EngineMemoryWritable;
 if(address>UINTPTR_MAX-0x80||!read(address+0x50,0x30)||!write(address+0x50,0x30))return false;
 auto* bytes=static_cast<unsigned char*>(object);
 std::uintptr_t map{},mapEnd{};std::uint64_t start{},count{};
 std::memcpy(&map,bytes+0x58,8);std::memcpy(&mapEnd,bytes+0x60,8);
 std::memcpy(&start,bytes+0x70,8);std::memcpy(&count,bytes+0x78,8);
 if(!amount||!count)return true;
 if(!map||mapEnd<map||(mapEnd-map)%8||count>0x10000||start>=170||start>UINT64_MAX-count)return false;
 const auto blocks=(mapEnd-map)/8;
 if(blocks>0x10000||(start+count-1)/85>=blocks||!read(map,mapEnd-map))return false;
 const auto removed=std::min<std::uint64_t>(amount,count);
 auto entryAt=[&](std::uint64_t position,std::uintptr_t* output) {
  std::uintptr_t block{};std::memcpy(&block,reinterpret_cast<const void*>(map+(position/85)*8),8);
  const auto offset=(position%85)*0x30;
  if(!block||block>UINTPTR_MAX-offset-0x30||!read(block+offset,0x30))return false;
  *output=block+offset;return true;
 };
 const auto freedBlocks=(start+removed>=170)?(start+removed)/85-1:0;
 for(std::uint64_t i=0;i<freedBlocks;++i) {
  std::uintptr_t spare{};std::memcpy(&spare,reinterpret_cast<const void*>(map+i*8),8);
  if(!spare||!read(spare,85*0x30))return false;
 }
 // Validate every removed entry before releasing the first owned allocation.
 for(std::uint64_t i=0;i<removed;++i) {
  std::uintptr_t entry{};if(!entryAt(start+i,&entry))return false;
  const auto* value=reinterpret_cast<const unsigned char*>(entry);
  std::uintptr_t lines{};std::memcpy(&lines,value+0x20,8);
  if(lines&&!read(lines,1))return false;
  if(value[0]&1U) {
   std::uintptr_t string{};std::uint64_t length{},capacity{};
   std::memcpy(&capacity,value,8);std::memcpy(&length,value+8,8);std::memcpy(&string,value+16,8);
   if(!string||length>1024*1024||length>=(capacity&~1ULL)||!read(string,length+1))return false;
  }
 }
 for(std::uint64_t i=0;i<removed;++i) {
  std::uintptr_t block{};std::memcpy(&block,reinterpret_cast<const void*>(map+(start/85)*8),8);
  const auto* entry=reinterpret_cast<const unsigned char*>(block+(start%85)*0x30);
  std::uintptr_t lines{};std::memcpy(&lines,entry+0x20,8);if(lines)deallocateArray(reinterpret_cast<void*>(lines));
  if(entry[0]&1U){std::uintptr_t string{};std::memcpy(&string,entry+16,8);deallocate(reinterpret_cast<void*>(string));}
  --count;++start;
  if(start>=2*85) {
   std::uintptr_t spare{};std::memcpy(&spare,reinterpret_cast<const void*>(map),8);
   deallocate(reinterpret_cast<void*>(spare));map+=8;start-=85;
  }
  std::memcpy(bytes+0x58,&map,8);std::memcpy(bytes+0x70,&start,8);std::memcpy(bytes+0x78,&count,8);
 }
 return true;
}
}
