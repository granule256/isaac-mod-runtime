"""Innate notifications run after the production mutation and cache evaluation."""
import hashlib
import re
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path
from . import test_repentogon_player_api as fixture
from . import test_support

ROOT = Path(__file__).resolve().parents[1]


def build_integrated(work, source):
    # Compile the actual production catalog, dispatcher, and Lua bootstrap.
    return test_support.build_lua_harness(source_root=fixture.SOURCE,
                                         workdir=work,harness_source=source)


def driver(script):
    source = fixture.DRIVER.replace('static int calls;', r'''
#include "interfaces/lua/repentogon_innate_collectible_api.hpp"
#include "application/player/innate_collectibles.hpp"
static int calls;
static unsigned char innateItem[0x100]{};
static unsigned evaluations, triggerCopies, costumeAdds, costumeRemoves;
static int Evaluations(lua_State* state) {lua_pushinteger(state,evaluations);return 1;}
static int TickInnate(lua_State*) {assert(UpdateInnateItemTimers(reinterpret_cast<std::uintptr_t>(player.data())));return 0;}
static void RemoveCostume(void*,const void*) { ++costumeRemoves; }
static bool HasTrinket(std::uintptr_t,int) { return false; }
static bool TriggerReady(bool,bool) noexcept { return true; }
static void Trigger(std::uintptr_t player,bool trinket,int id,int amount,bool added) {
 assert(player && id==20+(trinket && (id&0x8000) ? 0x8000 : 0));
 assert(amount>0);triggerCopies+=amount;(void)added;
}
static std::uintptr_t Item(std::int32_t id) {
 return (id == 20 || id == -1) ? reinterpret_cast<std::uintptr_t>(innateItem) : 0;
}
static void Costume(void*,const void*,bool) { ++costumeAdds; }
static void EvaluateInnate(void*) { ++evaluations; }
''')
    source = source.replace('LuaRuntime::SetRuntimeExtensionInstaller(Extensions);', '''
 SetInnateCollectibleTestBindings({Item,Costume,EvaluateInnate,Item,RemoveCostume,HasTrinket});
 SetInnateTriggerPort({TriggerReady,Trigger});
 LuaRuntime::SetRuntimeExtensionInstaller(Extensions);''')
    source = source.replace('lua_setglobal(state,"player");', '''lua_setglobal(state,"player");
 lua_pushcfunction(state,Evaluations);lua_setglobal(state,"_evaluations");
 lua_pushcfunction(state,TickInnate);lua_setglobal(state,"_tickInnate");''')
    begin = source.index('const char* script=R"lua(')
    end = source.index(')lua";', begin) + len(')lua";')
    source = source[:begin] + 'const char* script=R"lua(' + script + ')lua";' + source[end:]
    source = source.replace('assert(calls==4);', 'assert(evaluations > 0 && triggerCopies > 0);')
    source = source.replace(
        'RepentogonEntityPlayerGetDeadEyeCharge,RepentogonEntityPlayerGetPurityState,RepentogonEntitySetDead',
        'RepentogonEntityPlayerGetDeadEyeCharge,RepentogonEntityPlayerGetPurityState,RepentogonEntitySetDead,'
        'RepentogonEntityPlayerAddInnateCollectible,RepentogonEntityPlayerAddInnateTrinket,'
        'RepentogonEntityPlayerRemoveInnateCollectible,RepentogonEntityPlayerRemoveInnateTrinket,'
        'RepentogonEntityPlayerSetInnateCollectibleCount,RepentogonEntityPlayerSetInnateTrinketCount')
    return source


class InnateCallbackTests(unittest.TestCase):
    def test_pinned_collectible_added_effect_guards(self):
        image = test_support.original_nro().read_bytes()
        source = (ROOT / 'src/interfaces/lua/isaac_api.cpp').read_text()
        for name, offset in (('kInnateMarsItemGuard', 0x2b23d4),
                             ('kInnateMarsInputGuard', 0x2b2450),
                             ('kInnateMarsCooldownGuard', 0x2b24a4),
                             ('kInnateMarsResetGuard', 0x2b2424),
                             ('kInnateMarsReadyTransitionGuard', 0x2d2418),
                             ('kInnateMarsReadyCostumeGuard', 0x2d24e4),
                             ('kInnateVirtuesGuard', 0x29ac48)):
            match = re.search(name+r'\s*\{([^}]+)\}', source)
            self.assertIsNotNone(match, name)
            guard = bytes(int(value,16) for value in re.findall(r'0x[0-9a-f]+',match[1]))
            self.assertEqual(image[offset:offset+len(guard)], guard, name)
        # Independently decode the field immediates used by the native movement
        # code, rather than reusing the implementation's layout constants.
        self.assertEqual((int.from_bytes(image[0x2b24a4:0x2b24a8],'little')>>10&0xfff)*4, 0x25b8)
        self.assertEqual((int.from_bytes(image[0x2b2450:0x2b2454],'little')>>10&0xfff)*4, 0x25bc)
        self.assertEqual((int.from_bytes(image[0x2b245c:0x2b2460],'little')>>10&0xfff)*4, 0x25c0)
        # Producer proof: native item-593 switch case resets cooldown, native
        # movement resets direction/tap counter with STR w (never STRB), then
        # counts taps with a capped 32-bit load/update/store sequence.
        mars_case=0x2937d0+4*struct.unpack_from('<H',image,0x8bbdf8+(593-12)*2)[0]
        self.assertEqual(mars_case,0x295568)
        for address,field in ((mars_case,0x25b8),(0x2b2424,0x25bc),
                              (0x2b2428,0x25c0),(0x2b2564,0x25c0)):
            word=struct.unpack_from('<I',image,address)[0]
            self.assertEqual(word&0xffc00000,0xb9000000) # STR w: full-width store
            self.assertEqual((word>>5)&31,19 if address!=mars_case else 20)
            self.assertEqual(((word>>10)&0xfff)*4,field)
        self.assertEqual(hashlib.sha256(image[0x2b2554:0x2b2568]).hexdigest(),
                         '6f003c9f33b426befc89d943ebdd469f97fc499d8138a74ff208caf2a04d016f')
        # Original update_effects defers readiness: zero transitions to
        # -1 via CSINV, then native GetNullItem(58)/AddCostume(false) restores
        # the ready costume. Verify the PLT targets against the NRO imports.
        self.assertEqual(hashlib.sha256(image[0x2d2418:0x2d2434]).hexdigest(),
                         '6e275297674e925c80264ff53a0627d737b5b21e38889f11c5d1737b058d259b')
        import sys
        sys.path.insert(0,str(ROOT.parent/'tools'))
        import nro_disasm,nro_symbols
        _,relocations=nro_symbols.parse_dynamic_relocations(image)
        slots={entry.offset:name for name,entries in relocations.items()
               for entry in entries if entry.table=='jmprel'}
        for address,symbol in ((0x2d24e8,'_ZNK15IsaacRepentance10ItemConfig11GetNullItemEi'),
                               (0x2d24f8,'_ZN15IsaacRepentance13Entity_Player10AddCostumeEPKNS_10ItemConfig4ItemEb')):
            word=struct.unpack_from('<I',image,address)[0]
            self.assertEqual(word>>26,0b100101) # BL
            displacement=word&0x3ffffff
            if displacement&(1<<25): displacement-=1<<26
            self.assertEqual(nro_disasm._plt_import(image,address+4*displacement,slots),symbol)
        self.assertNotIn('kInnateMarsReadyOffset',source)
        self.assertNotIn('InnateMarsCostume()',source)
        self.assertNotIn('kInnateMarsTapCounterOffset',source)

    def test_collectible_added_effects_before_callbacks_and_without_listeners(self):
        source = driver('''
assert(not Isaac.GetBuiltInCallbackState(1053))
_seedMars()
player:AddInnateCollectible(593,1,'no-listener',-1,false)
local cooldown,direction,timer,adjacent,virtues,ready=_addedState()
assert(cooldown==0 and direction==-1 and timer==0x12345678 and adjacent==0x10203040 and ready==0,
 'Mars addition must defer readiness costume and preserve the tap counter')
_nativeMarsTick()
assert(select(1,_addedState())==-1 and select(6,_addedState())==1)
_nativeMarsTick()
assert(select(6,_addedState())==1,'native readiness transition must happen only once')
player:AddInnateCollectible(584,3,'no-listener',-1,false)
assert(select(5,_addedState())==1,'Virtues must update once per addition without a listener')
local m=RegisterMod('innate-added-effects',1)
local before=_evaluations()
local calls=0
m:AddCallback(1053,function(_,owner,id,first,innate)
 assert(first==false and innate==true)
 assert(_evaluations()==before,'1053 must precede EvaluateItems')
 local c,d,t,adjacent,v,ready=_addedState()
 if id==593 then assert(c==0 and d==-1 and t==0x12345678 and adjacent==0x10203040 and ready==1)
 elseif id==584 then assert(v==2) end
 calls=calls+1
end)
local after=0
m:AddCallback(1054,function(_,owner,id)
 assert(_evaluations()>before,'1054 must follow EvaluateItems')
 if id==593 then
  local c,d,t,adjacent,v,ready=_addedState()
  assert(c==0 and d==-1 and t==0x12345678 and adjacent==0x10203040 and ready==1,
   '1053, EvaluateItems and 1054 must all precede readiness costume')
 end
 after=after+1
end)
_seedMars();player:AddInnateCollectible(593,1,'listener',-1,false)
assert(calls==1 and after==1 and select(6,_addedState())==1)
_nativeMarsTick();assert(select(6,_addedState())==2)
_nativeMarsTick();assert(select(6,_addedState())==2)
before=_evaluations();player:AddInnateCollectible(584,2,'listener',-1,false)
assert(calls==2 and after==2 and select(5,_addedState())==2)
-- Guard failure must reject before innate state, native work, or callbacks.
_corruptMarsGuard()
assert(not pcall(player.AddInnateCollectible,player,593,1,'bad-guard',-1,false))
assert(player:GetInnateCollectibleCount(593,'bad-guard')==0 and calls==2 and after==2)
_corruptMarsGuard()
''')
        probe = r'''
static unsigned virtuesUpdates,marsReadyAdds;
static void Costume(void*,const void*,bool);
static unsigned char marsNullItem[0x100]{};
static void UpdateVirtues(void* owner,bool added){assert(owner==player.data()&&added);++virtuesUpdates;}
static int SeedMars(lua_State*){
 const int cooldown=90,direction=2,timer=0x12345678,adjacent=0x10203040;
 std::memcpy(player.data()+0x25b8,&cooldown,4);
 std::memcpy(player.data()+0x25bc,&direction,4);
 std::memcpy(player.data()+0x25c0,&timer,4);std::memcpy(player.data()+0x25c4,&adjacent,4);return 0;
}
static int AddedState(lua_State* s){
 int cooldown{},direction{},timer{},adjacent{};
 std::memcpy(&cooldown,player.data()+0x25b8,4);std::memcpy(&direction,player.data()+0x25bc,4);
 std::memcpy(&timer,player.data()+0x25c0,4);std::memcpy(&adjacent,player.data()+0x25c4,4);
 lua_pushinteger(s,cooldown);lua_pushinteger(s,direction);lua_pushinteger(s,timer);
 lua_pushinteger(s,adjacent);lua_pushinteger(s,virtuesUpdates);lua_pushinteger(s,marsReadyAdds);return 6;
}
static int CorruptMarsGuard(lua_State*){moduleBytes[0x2b2450]^=1;return 0;}
// Host model of the original update_effects gate/transition, not a runtime
// substitute. Every model tick checks the exact original NRO instructions.
static int NativeMarsTick(lua_State*){
 const unsigned char gate[]={@gate@};
 const unsigned char transition[]={@transition@};
 const unsigned char costume[]={@costume@};
 assert(!std::memcmp(moduleBytes.data()+0x2d1f74,gate,sizeof(gate)));
 assert(!std::memcmp(moduleBytes.data()+0x2d2418,transition,sizeof(transition)));
 assert(!std::memcmp(moduleBytes.data()+0x2d24e4,costume,sizeof(costume)));
 if(!innate_collectibles::Count(reinterpret_cast<std::uintptr_t>(player.data()),593)||(player[0x1b9]&(1U<<6)))return 0;
 int cooldown{};std::memcpy(&cooldown,player.data()+0x25b8,4);
 if(cooldown<0)return 0; // TBNZ sign bit: already consumed
 const int updated=cooldown-1;
 cooldown=updated>=0?updated:-1; // CSINV, then STR w9
 std::memcpy(player.data()+0x25b8,&cooldown,4);
 if(updated<0)Costume(player.data(),marsNullItem,false);
 return 0;
}

'''
        source = source.replace('static int calls;', 'static int calls;\n'+probe)
        source = source.replace('(id == 20 || id == -1)', '(id == 20 || id == -1 || id == 593 || id == 584)')
        source = source.replace('EvaluateInnate,Item,RemoveCostume,HasTrinket}',
                                'EvaluateInnate,Item,RemoveCostume,HasTrinket,UpdateVirtues}')
        source = source.replace('lua_pushcfunction(state,Evaluations);', '''
 lua_pushcfunction(state,SeedMars);lua_setglobal(state,"_seedMars");
 lua_pushcfunction(state,AddedState);lua_setglobal(state,"_addedState");
 lua_pushcfunction(state,CorruptMarsGuard);lua_setglobal(state,"_corruptMarsGuard");
 lua_pushcfunction(state,NativeMarsTick);lua_setglobal(state,"_nativeMarsTick");
 lua_pushcfunction(state,Evaluations);''')
        source = source.replace('static void Costume(void*,const void*,bool) { ++costumeAdds; }',
            'static void Costume(void* owner,const void* item,bool itemStateOnly){assert(owner==player.data()&&!itemStateOnly);if(item==marsNullItem)++marsReadyAdds;else ++costumeAdds;}')
        source = source.replace('assert(evaluations > 0 && triggerCopies > 0);', 'assert(evaluations > 0);')
        image = test_support.original_nro().read_bytes()
        pinned = {
            0x2d1f74: ('gate', '1097cc4774e8dfef743f51ee7fe3fec95ea80dd5fd0b4f329b5c91aa1c790de0'),
            0x2d2418: ('transition', '6e275297674e925c80264ff53a0627d737b5b21e38889f11c5d1737b058d259b'),
            0x2d24e4: ('costume', 'df9726e9db3e955c37ccaec0834e92e4f2dff1c0d55309a065ab173c5aa6c90b'),
        }
        guards = ''
        for offset, size in ((0x2b23d4,20),(0x2b2450,24),(0x2b24a4,40),
                             (0x2b2424,8),(0x2d1f74,8),(0x2d2418,28),(0x2d24e4,24)):
            values = ','.join(f'0x{v:02x}' for v in image[offset:offset+size])
            if offset in pinned:
                name, digest = pinned[offset]
                self.assertEqual(hashlib.sha256(image[offset:offset+size]).hexdigest(), digest)
                source = source.replace(f"@{name}@", values)
            guards += f'const unsigned char guard{offset:x}[]={{ {values} }};\n'
            guards += f'std::memcpy(moduleBytes.data()+0x{offset:x},guard{offset:x},{size});\n'
        source = source.replace('SetInnateCollectibleTestBindings({Item,', guards+'SetInnateCollectibleTestBindings({Item,')
        with tempfile.TemporaryDirectory(prefix='innate-added-effects-') as tmp:
            binary = build_integrated(Path(tmp), source)
            result = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_add_costume_uses_pc_truthiness(self):
        source = driver('''
local cases={{'false',false,false},{'nil',nil,false},{'true',true,true},
 {'zero',0,true},{'string','',true},{'table',{},true},{'unset',nil,true}}
for _,method in ipairs({'AddInnateCollectible','AddInnateTrinket',
 'SetInnateCollectibleCount','SetInnateTrinketCount'}) do
 for _,case in ipairs(cases) do
  local before=_costumeAdds()
  local key=method..case[1]
  if string.sub(method,1,3)=='Add' then
   if case[1]=='unset' then player[method](player,20,1,key,-1)
   else player[method](player,20,1,key,-1,case[2]) end
  else
   if case[1]=='unset' then player[method](player,20,1,key)
   else player[method](player,20,1,key,case[2]) end
  end
  assert(_costumeAdds()-before==(case[3] and 1 or 0),method..' '..case[1])
 end
end
''')
        source = source.replace('static int Evaluations(',
            'static int CostumeAdds(lua_State* s){lua_pushinteger(s,costumeAdds);return 1;}\nstatic int Evaluations(')
        source = source.replace('lua_pushcfunction(state,Evaluations);',
            'lua_pushcfunction(state,CostumeAdds);lua_setglobal(state,"_costumeAdds");\n lua_pushcfunction(state,Evaluations);')
        source = source.replace('SetInnateCollectibleTestBindings({Item,',
            'innateItem[kApi600ItemConfigShouldAddCostumeOnPickupFieldOffset]=1;\n SetInnateCollectibleTestBindings({Item,')
        with tempfile.TemporaryDirectory(prefix='innate-truthiness-') as tmp:
            binary = build_integrated(Path(tmp), source)
            result = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_production_lua_innate_transactions(self):
        source = driver('''
local seen = 0
local mod = RegisterMod('innate-post',1)
assert(ModCallbacks.MC_POST_ADD_INNATE_COLLECTIBLE == 1054,
       'missing innate callback registration')
mod:AddCallback(1054,function(_,owner,id,key,amount,duration)
 assert(GetPtrHash(owner)==GetPtrHash(player))
 assert(id==20 and key=='' and amount==2 and duration==-1)
 assert(owner:GetCollectibleNum(20)==2)
 seen=seen+1
end,20)
player:AddInnateCollectible(20,2)
assert(seen==1,'missing post-mutation innate callback')

mod:RemoveCallback(1054,Isaac.GetCallbacks(1054)[1].Function)
local log={}
local baseline=_evaluations()
local function record(callback)
 return function(_,owner,id,key,amount,last)
  assert(GetPtrHash(owner)==GetPtrHash(player))
  assert(_evaluations()>baseline,'callback must follow cache evaluation')
  log[#log+1]={callback,id,key,amount,last}
 end
end
for _,id in ipairs({1054,1055,1056,1057}) do mod:AddCallback(id,record(id)) end
player:AddInnateCollectible(20,3,'group',2,false)
assert(player:GetInnateCollectibleCount(20,'group')==3)
assert(log[1][1]==1054 and log[1][3]=='group' and log[1][4]==3 and log[1][5]==2)
assert(player:RemoveInnateCollectible(20,99,'other')==0 and #log==1)
assert(player:RemoveInnateCollectible(20,1,'group')==1)
assert(log[2][1]==1056 and log[2][4]==1 and log[2][5]==false)
player:AddInnateTrinket(20+0x8000,3,'group',0,false)
assert(player:GetInnateTrinketCount(20+0x8000,'group')==3)
assert(player:GetInnateTrinketCount(20,'group')==0)
assert(log[3][1]==1055 and log[3][2]==20+0x8000 and log[3][5]==0)
assert(player:RemoveInnateTrinket(20+0x8000,99,'group')==3)
assert(log[4][1]==1057 and log[4][4]==3 and log[4][5]==false)
local count,evals=#log,_evaluations()
player:AddInnateCollectible(20,0,'group')
player:AddInnateTrinket(20,-1,'group')
assert(player:RemoveInnateTrinket(20,0,'group')==0)
assert(#log==count and _evaluations()==evals)
_tickInnate();assert(#log==count)
_tickInnate();assert(#log==count+1)
assert(log[#log][1]==1056 and log[#log][4]==2 and log[#log][5]==true)
assert(player:GetInnateCollectibleCount(20,'group')==0)
-- Both kinds expire through the production timer entry, coalesced per group.
local timedStart=#log
player:AddInnateCollectible(20,2,'expire',1,false)
player:AddInnateCollectible(20,3,'expire',1,false)
player:AddInnateTrinket(20,2,'expire',1,false)
local beforeExpiry=_evaluations()
_tickInnate()
assert(_evaluations()==beforeExpiry+2)
assert(#log==timedStart+5)
assert(log[#log-1][1]==1056 and log[#log-1][4]==5 and log[#log-1][5]==true)
assert(log[#log][1]==1057 and log[#log][4]==2 and log[#log][5]==true)
-- Legacy negatives have real removal counts, retain the cache-only path,
-- and accept the formerly ignored boolean. New negative usage is rejected.
player:AddInnateCollectible(20,1,false)
assert(player:GetInnateCollectibleCount(20)==3)
player:AddInnateCollectible(20,-99)
assert(log[#log][1]==1056 and log[#log][4]==3 and not log[#log][5])
assert(not pcall(player.AddInnateCollectible,player,20,-1,'group'))
assert(not pcall(player.AddInnateCollectible,player,20,-1,nil,10))
assert(player:SetInnateCollectibleCount(20,2,'set',false)==2)
assert(player:SetInnateCollectibleCount(20,2,'set')==0)
assert(player:SetInnateCollectibleCount(20,-1,'set')==-2)
assert(player:SetInnateTrinketCount(20,4,'set',false)==4)
assert(player:SetInnateTrinketCount(20,1,'set')==-3)
-- ID/group/common listeners form one priority list. Registered -1/false are
-- COMMON; a dispatched collectible ID -1 must not broadcast to other ID filters.
local matched={}
local function mark(name) return function() matched[#matched+1]=name end end
local groupFn,idFn,wrongFn=mark('group'),mark('id'),function() error('wrong filter') end
local wildcardFn,falseFn=mark('common-minus-one'),mark('common-false')
mod:AddPriorityCallback(1054,-10,groupFn,'filters')
mod:AddCallback(1054,idFn,20)
mod:AddCallback(1054,wildcardFn,-1)
mod:AddCallback(1054,falseFn,false)
mod:AddCallback(1054,wrongFn,'other')
player:AddInnateCollectible(20,1,'filters')
assert(table.concat(matched,',')=='group,id,common-minus-one,common-false')
matched={}
player:AddInnateCollectible(-1,1,'filters')
assert(table.concat(matched,',')=='group,common-minus-one,common-false')
mod:RemoveCallback(1054,wildcardFn);mod:RemoveCallback(1054,falseFn)
mod:RemoveCallback(1054,groupFn);mod:RemoveCallback(1054,idFn);mod:RemoveCallback(1054,wrongFn)
-- PC default runner stops on non-nil; this does not cancel the addition.
local stop=function() return false end
local after=function() error('must stop on false') end
mod:AddPriorityCallback(1054,-20,stop,'stop')
mod:AddPriorityCallback(1054,-10,after,'stop')
player:AddInnateCollectible(20,1,'stop')
assert(player:GetInnateCollectibleCount(20,'stop')==1)
mod:RemoveCallback(1054,stop);mod:RemoveCallback(1054,after)
-- Removal of the current listener must not skip the next pre-fetched one.
local first,second
first=function() mod:RemoveCallback(1054,first) end
second=function() matched[#matched+1]='after-remove' end
mod:AddPriorityCallback(1054,-20,first,'mutation')
mod:AddPriorityCallback(1054,-10,second,'mutation')
player:AddInnateCollectible(20,1,'mutation')
assert(matched[#matched]=='after-remove')
mod:RemoveCallback(1054,second)
-- A listener error is isolated and does not undo state or skip later listeners.
local failed=function() error('expected innate listener error') end
local recovered=false
local continued=function() recovered=true end
mod:AddPriorityCallback(1054,-20,failed,'errors')
mod:AddPriorityCallback(1054,-10,continued,'errors')
player:AddInnateCollectible(20,1,'errors')
assert(recovered and player:GetInnateCollectibleCount(20,'errors')==1)
mod:RemoveCallback(1054,failed);mod:RemoveCallback(1054,continued)
assert(not pcall(player.AddInnateTrinket,{},20))
assert(not pcall(player.AddInnateTrinket,player,21))
assert(not pcall(player.RemoveInnateCollectible,{},20))
-- Reentrant changes use independent event payloads and finalized state.
local nested=function(_,owner,id,key)
 assert(owner:GetInnateCollectibleCount(id,key)==1)
 owner:RemoveInnateCollectible(id,1,key)
end
mod:AddPriorityCallback(1054,-10,nested,'nested')
player:AddInnateCollectible(20,1,'nested')
assert(player:GetInnateCollectibleCount(20,'nested')==0)
mod:RemoveCallback(1054,nested)
_retire()
assert(not pcall(player.AddInnateTrinket,player,20))
assert(not pcall(player.RemoveInnateCollectible,player,20))
''')
        with tempfile.TemporaryDirectory(prefix='innate-callbacks-') as tmp:
            binary = build_integrated(Path(tmp), source)
            result = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
