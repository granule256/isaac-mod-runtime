#pragma once
// PC Callbacks（main.lua SHA ae0efa…）；默认匹配内联，执行仍读取共享表。
namespace isaac::runtime {
inline constexpr char kPcCallbackBootstrap[] = R"pc(local invoke, changed, ownerMatches, nativeInvoke, nextMatching, extendedPolicy, nativeDefault, normalizeItemConfigFilter, statusEffectOverride = ...
nativeInvoke = nativeInvoke or invoke
local debug_getinfo = debug.getinfo
local diagnostic_pcall = pcall

local function checktype(index, val, typ, level)
	local t = type(val)
	if t ~= typ then
		error(string.format("bad argument #%d to '%s' (%s expected, got %s)", index, debug_getinfo(level).name, typ, t), level+1)
	end
end

local function checknumber(index, val, level) checktype(index, val, "number", (level or 2)+1) end
local function checkfunction(index, val, level) checktype(index, val, "function", (level or 2)+1) end
local function checkstring(index, val, level) checktype(index, val, "string", (level or 2)+1) end
local function checktable(index, val, level) checktype(index, val, "table", (level or 2)+1) end

------------------------------------------------------------
-- Callbacks

local Callbacks = {}

local defaultCallbackMeta = {
	__matchParams = function(a, b)
		return not a or not b or a == -1 or b == -1 or a == b
	end
}

local originalDefaultMatch = defaultCallbackMeta.__matchParams
-- Keep custom ipairs iterators live; only the fixed Lua array iterator uses the direct loop.
local standardIterator = ipairs({})

-- Function objects are created once at bootstrap, never per rendered entity.
local function InvokeRender(invoke, id, entry, offset, entity, ignored, ...)
    local result = invoke(id, entry, entity, offset, ...)
    if result == false then return false, offset end
    if result ~= nil and type(result) ~= "boolean" and result.X and result.Y then
        offset = offset + result
    end
    return nil, offset
end

local function MakeRunner(invoke, nextMatching, nativeDefault)
 return function(callbackId, param, ...)
    local callbacks = Callbacks[callbackId]
    if callbacks then
        local matchFunc = getmetatable(callbacks).__matchParams or defaultCallbackMeta.__matchParams
        local useDefault = matchFunc == originalDefaultMatch
        local iterator, iteratorState, iteratorIndex = ipairs(callbacks)
        if iterator == standardIterator and iteratorState == callbacks and iteratorIndex == 0 then
          if nativeDefault and useDefault and
              (callbackId == 44 or callbackId == 13 or callbackId == 0 or
               callbackId == 1 or callbackId == 6 or callbackId == 30 or
               callbackId == 31 or callbackId == 32 or callbackId == 40 or
               callbackId == 41 or callbackId == 55 or callbackId == 56 or
               callbackId == 67 or callbackId == 24) then
            return nativeDefault(callbacks, callbackId, param, ...)
          end
          if nextMatching and useDefault and param and param ~= -1 then
            local index = 0
            while true do
                index = index + 1
                local v = callbacks[index]
                if v == nil then break end
                local p = v.Param
                if not p or p == -1 or param == p then
                    local result = invoke(callbackId, v, ...)
                    if result ~= nil then return result end
                else
                    -- Param was already read. Scan after it and do not re-read
                    -- the matching entry's potentially live getter.
                    local nextIndex, nextEntry
                    if callbackId == 54 or callbackId == 55 or callbackId == 56 then
                        nextIndex, nextEntry = nextMatching(callbacks, index, param, callbackId)
                    else
                        nextIndex, nextEntry = nextMatching(callbacks, index, param)
                    end
                    if nextIndex == nil then break end
                    index, v = nextIndex, nextEntry
                    local result = invoke(callbackId, v, ...)
                    if result ~= nil then return result end
                end
            end
          else
            local index = 0
            while true do
                index = index + 1
                local v = callbacks[index]
                if v == nil then break end
                local p = v.Param
                local matched
                if useDefault then
                    matched = not param or not p or param == -1 or p == -1 or param == p
                else
                    matched = matchFunc(param, p)
                end
                if matched then
                    local result = invoke(callbackId, v, ...)
                    if result ~= nil then return result end
                end
            end
          end
        else
            for _, v in iterator, iteratorState, iteratorIndex do
                local p = v.Param
                local matched
                if useDefault then
                    matched = not param or not p or param == -1 or p == -1 or param == p
                else
                    matched = matchFunc(param, p)
                end
                if matched then
                    local result = invoke(callbackId, v, ...)
                    if result ~= nil then return result end
                end
            end
        end
    end
end
end

-- Ordinary callbacks retain their original runner, including the OFF hot path.
local mutations = extendedPolicy and {}
local removedNext = extendedPolicy and setmetatable({}, {__mode="k"})
local function IsExtensionList(id)
    return extendedPolicy and type(id)=="number" and id>=1000 and extendedPolicy(id)
end
local function MarkRemoved(id, callbacks, index)
    if IsExtensionList(id) then
        removedNext[callbacks[index]]=callbacks[index+1] or false
        mutations[id]=(mutations[id] or 0)+1
    end
end
local function ResumeAfterMutation(callbacks, entry)
    while entry and removedNext[entry]~=nil do entry=removedNext[entry] end
    if not entry then return #callbacks+1, nil end
    for i=1,#callbacks do
        if callbacks[i]==entry then return i,entry end
    end
    return #callbacks+1,nil
end
local function ApplyCollectibleOverride(result, id, charge, first, slot, data)
    if type(result)=="number" then return result,charge,first,slot,data,true end
    if type(result)~="table" then return id,charge,first,slot,data,false end
    if type(result[1])=="number" then id=result[1] end
    if type(result[2])=="number" then charge=result[2] end
    if type(result[3])=="boolean" then first=result[3] end
    if type(result[4])=="number" then slot=result[4] end
    if type(result[5])=="number" then data=result[5] end
    return id,charge,first,slot,data,true
end
local function ApplyTrinketOverride(ret,id,first,combined,lastType)
    if type(ret)=="number" then
        id,lastType=ret,ret
        if combined then combined.Type=ret end
    elseif type(ret)=="table" then
        id=ret[1] or id
        if ret[2]~=nil then first=ret[2] end
        if combined then for key,value in pairs(ret) do combined[key]=value end
        else combined=ret;combined[1]=combined[1] or id end
    end
    return id,first,combined,lastType
end
local function IsValue(value, name)
    local mt=type(value)=="userdata" and getmetatable(value)
    return type(mt)=="table" and (mt.__type==name or (name=="BitSet128" and mt==getmetatable(BitSet128).__class))
end
local function ApplyBombOverride(ret, combined, pos, damage, radius, tears, flags, mult, isDamage)
    if IsValue(ret.Position,"Vector") then pos=ret.Position end
    if type(ret.Radius)=="number" then radius=ret.Radius end
    if IsValue(ret.TearFlags,"BitSet128") then tears=ret.TearFlags end
    if isDamage then
        if type(ret.Damage)=="number" then damage=ret.Damage end
        if type(ret.DamageFlags)=="number" and math.tointeger(ret.DamageFlags) then flags=ret.DamageFlags end
    elseif type(ret.RadiusMult)=="number" then mult=ret.RadiusMult end
    if combined then for k,v in pairs(ret) do combined[k]=v end else combined=ret end
    return combined,pos,damage,radius,tears,flags,mult
end
local function NextExternal(iterator)
    local entry = iterator()
    return entry, entry
end
local function MakeExtensionRunner(invoke, nextMatching, external)
    return function(callbackId,param,...)
        local callbacks=Callbacks[callbackId]
        if not external and not callbacks then return end
        if not external and callbackId>=1054 and callbackId<=1057 then
            local player,item,key=...
            local index,entry=1,callbacks[1]
            while entry do
                local p=entry.Param
                if not p or p == -1 or p == param or p == key then
                    -- Prefetch the following matching listener before invoking.
                    local nextIndex,following=index+1,callbacks[index+1]
                    while following do
                        local candidate=following.Param
                        if not candidate or candidate == -1 or candidate == param or candidate == key then break end
                        nextIndex=nextIndex+1;following=callbacks[nextIndex]
                    end
                    local version=mutations[callbackId] or 0
                    local result=invoke(callbackId,entry,...)
                    if result~=nil then return result end
                    if (mutations[callbackId] or 0)~=version then
                        nextIndex,following=ResumeAfterMutation(callbacks,following)
                    end
                    index,entry=nextIndex,following
                else index=index+1;entry=callbacks[index] end
            end
            return
        end
        local render=callbackId>=1080 and callbackId<=1089
        local offset
        if render then offset=select(2,...) end
        local match=external and originalDefaultMatch or getmetatable(callbacks).__matchParams or defaultCallbackMeta.__matchParams
        local default=match==originalDefaultMatch
        local iterator,state,initial
        if external then
            iterator,state,param=NextExternal,param,nil
        else
            iterator,state,initial=ipairs(callbacks)
        end
        local standard=iterator==standardIterator and state==callbacks and initial==0
        -- Native pre-render events need only an offset and a live successor.
        -- Prefetch before invoking, but recheck Param after a listener mutates it.
        if render and standard and default and nextMatching and param and param~=-1 then
            local index,entry=1,callbacks[1]
            while entry do
                local p=entry.Param
                if not p or p==-1 or p==param then
                    -- Keep the generic runner's observable __index read on proxy lists.
                    local _=callbacks[index+1]
                    local nextIndex,following=nextMatching(callbacks,index,param)
                    local version=mutations[callbackId] or 0
                    local result
                    result,offset=InvokeRender(invoke,callbackId,entry,offset,...)
                    if result==false then return false end
                    if (mutations[callbackId] or 0)~=version then
                        nextIndex,following=ResumeAfterMutation(callbacks,following)
                    end
                    index,entry=nextIndex,following
                else
                    index,entry=nextMatching(callbacks,index,param)
                end
            end
            return offset
        end
        local noReturn=callbackId==1018 or callbackId==1128 or callbackId==1003 or callbackId==1275 or callbackId==1276 or callbackId==1278
        local statusApply=callbackId==1465
        local statusId,statusEntity,statusSource,statusDuration,statusExtra1,statusExtra2,statusExtra3,statusCombined
        if statusApply then statusId,statusEntity,statusSource,statusDuration,statusExtra1,statusExtra2,statusExtra3=... end
        noReturn=noReturn or callbackId==1028 or callbackId==1029
        local historyHud=callbackId==1027
        local hidden
        if historyHud then hidden={HideCollectibles={},HideTrinkets={}} end
        local gridHurt=callbackId==1017
        local hurtGrid,hurtDamage,hurtSource
        if gridHurt then hurtGrid,hurtDamage,hurtSource=... end
        local bombDamage=callbackId==1291
        local tearEffects=callbackId==1277
        local tearTarget
        local bombEffects=callbackId==1292
        local bombPos,bombAmount,bombRadius,bombLine,bombSource,bombTears,bombFlags,bombDamageSource,bombMult,bombCombined
        if bombDamage then bombPos,bombAmount,bombRadius,bombLine,bombSource,bombTears,bombFlags,bombDamageSource=...
        elseif bombEffects then bombPos,bombRadius,bombTears,bombSource,bombMult=...
        elseif tearEffects then tearTarget,bombPos,bombTears,bombSource,bombAmount=... end
        noReturn=noReturn or callbackId==1330 or callbackId==1332
        local characterFalse=callbackId==1328 or callbackId==1329
        local portrait=callbackId==1331
        local portraitType,portraitSprite,portraitPos,portraitScale,portraitColor
        if portrait then portraitType,portraitSprite,portraitPos,portraitScale,portraitColor=... end
        local waveRoom=callbackId==1058 or callbackId==1059
        local waveValue,waveSeed
        if waveRoom then waveValue,waveSeed=... end
        local activeCharge=callbackId==1073
        local maxCharge=callbackId==1072
        local heartLimit=callbackId==1074
        local healthType=callbackId==1067
        local maxItem,maxPlayer,maxVarData,maxValue
        local limitPlayer,limitValue,limitKeeper
        if maxCharge then maxItem,maxPlayer,maxVarData,maxValue=... end
        if heartLimit then limitPlayer,limitValue,limitKeeper=... end
        local tearHit=callbackId==1490
        local tearPlayer,tearParams,tearWeapon,tearScale,tearDisplacement,tearSource
        if tearHit then tearPlayer,tearParams,tearWeapon,tearScale,tearDisplacement,tearSource=... end
        local multiShot=callbackId==1289
        local shotPlayer,shotParams,shotWeapon
        if multiShot then shotPlayer,shotParams,shotWeapon=... end
        local innateCount=callbackId==1092
        local innateValue,innatePlayer,innateItem,innateTrueOnly
        if innateCount then innateValue,innatePlayer,innateItem,innateTrueOnly=... end
        -- REPENTOGON passes the last numeric chance to the next listener.
        -- A listener that only observes the chance leaves it unchanged.
        local devilChance=callbackId==1130 or callbackId==1132 or callbackId==1133
        local chance
        if devilChance then chance=... end
        local evaluateStat=callbackId==1226
        local statPlayer,statStage,statValue
        if evaluateStat then statPlayer,statStage,statValue=... end
        local customCache=callbackId==1224
        local cachePlayer,cacheTag,cacheValue
        if customCache then cachePlayer,cacheTag,cacheValue=... end
        local addCollectible=callbackId==1004
        local addTrinket=callbackId==1014
        local bagCrafting=callbackId==1015
        local bagPlayer,bagPickup,bagValues
        if bagCrafting then bagPlayer,bagPickup,bagValues=... end
        local trinketPlayer,trinketId,trinketFirst,trinketCombined,trinketLastType
        if addTrinket then trinketPlayer,trinketId,trinketFirst=... end
        local itemId,itemCharge,itemFirst,itemSlot,itemData,itemPlayer
        local itemOverridden=false
        if addCollectible then itemId,itemCharge,itemFirst,itemSlot,itemData,itemPlayer=... end
        local death=callbackId==1050 or callbackId==1051
        local deathPlayer
        if death then deathPlayer=... end
        local chargeSlot,chargePlayer,chargeValue
        if activeCharge then chargeSlot,chargePlayer,chargeValue=... end
        if standard then
            local index,entry=1,callbacks[1]
            while entry do
                local p=entry.Param
                local matched
                if default then matched=not param or not p or param==-1 or p==-1 or param==p
                else matched=match(param,p) end
                if matched then
                    -- Prefetch before invoking, as the upstream linked iterator does.
                    local nextIndex,following=index+1,callbacks[index+1]
                    if default and nextMatching and param and param~=-1 then
                        nextIndex,following=nextMatching(callbacks,index,param)
                    else
                        while following do
                            local candidate=following.Param
                            local accepted
                            if default then accepted=not param or not candidate or param==-1 or candidate==-1 or param==candidate
                            else accepted=match(param,candidate) end
                            if accepted then break end
                            nextIndex=nextIndex+1;following=callbacks[nextIndex]
                        end
                    end
                    local version=mutations[callbackId] or 0
                    local result
                    if portrait then result=invoke(callbackId,entry,portraitType,portraitSprite,portraitPos,portraitScale,portraitColor)
                    elseif render then result,offset=InvokeRender(invoke,callbackId,entry,offset,...)
                    elseif statusApply then result=invoke(callbackId,entry,statusId,statusEntity,statusSource,statusDuration,statusExtra1,statusExtra2,statusExtra3)
                    elseif gridHurt then result=invoke(callbackId,entry,hurtGrid,hurtDamage,hurtSource)
                    elseif waveRoom then result=invoke(callbackId,entry,waveValue,waveSeed)
                    elseif activeCharge then result=invoke(callbackId,entry,chargeSlot,chargePlayer,chargeValue)
                    elseif maxCharge then result=invoke(callbackId,entry,maxItem,maxPlayer,maxVarData,maxValue)
                    elseif heartLimit then result=invoke(callbackId,entry,limitPlayer,limitValue,limitKeeper)
                    elseif tearHit then result=invoke(callbackId,entry,tearPlayer,tearParams,tearWeapon,tearScale,tearDisplacement,tearSource)
                    elseif bombDamage then result=invoke(callbackId,entry,bombPos,bombAmount,bombRadius,bombLine,bombSource,bombTears,bombFlags,bombDamageSource)
                    elseif bombEffects then result=invoke(callbackId,entry,bombPos,bombRadius,bombTears,bombSource,bombMult)
                    elseif tearEffects then result=invoke(callbackId,entry,tearTarget,bombPos,bombTears,bombSource,bombAmount)
                    elseif multiShot then result=invoke(callbackId,entry,shotPlayer,shotParams,shotWeapon)
                    elseif innateCount then result=invoke(callbackId,entry,innateValue,innatePlayer,innateItem,innateTrueOnly)
                    elseif evaluateStat then result=invoke(callbackId,entry,statPlayer,statStage,statValue)
                    elseif devilChance then result=invoke(callbackId,entry,chance)
                    elseif customCache then result=invoke(callbackId,entry,cachePlayer,cacheTag,cacheValue)
                    elseif bagCrafting then result=invoke(callbackId,entry,bagPlayer,bagPickup,bagValues)
                    elseif addTrinket then result=invoke(callbackId,entry,trinketPlayer,trinketId,trinketFirst,select(4,...))
                    elseif addCollectible then result=invoke(callbackId,entry,itemId,itemCharge,itemFirst,itemSlot,itemData,itemPlayer)
                    else result=invoke(callbackId,entry,...) end
                    if death then
                        if not deathPlayer:IsDead() or not deathPlayer:Exists() then return end
                        if result==false then return false end
                    elseif characterFalse then
                        if result==false then return false end
                    elseif portrait then
                        if type(result)=="boolean" then
                            if result==false then return false end
                        elseif result~=nil then portraitPos=result end
                    elseif not noReturn and result~=nil then
                        if statusApply then
                            if result==false then return false end
                            local ok,d,e1,e2,e3,combined=diagnostic_pcall(statusEffectOverride,statusId,result,statusDuration,statusExtra1,statusExtra2,statusExtra3,statusCombined)
                            if ok then statusDuration,statusExtra1,statusExtra2,statusExtra3,statusCombined=d,e1,e2,e3,combined
                            elseif Isaac.DebugString then Isaac.DebugString(d) end
                        elseif historyHud then
                            if result==false then return false end
                            if type(result)=="table" then
                                if type(result.HideCollectibles)=="table" then
                                    for _,id in pairs(result.HideCollectibles) do hidden.HideCollectibles[id]=true end
                                end
                                if type(result.HideTrinkets)=="table" then
                                    for _,id in pairs(result.HideTrinkets) do hidden.HideTrinkets[id]=true end
                                end
                            end
                        elseif gridHurt then
                            if result==false then return false end
                            if type(result)~="boolean" then hurtDamage=result end
                        elseif bagCrafting then
                            if result==false then return false end
                            if type(result)=="table" then
                                bagValues={}
                                for i=1,8 do
                                    local value=result[i]
                                    if not value or value<=0 or value>29 then break end
                                    bagValues[#bagValues+1]=value
                                end
                            end
                        elseif addTrinket then
                            if result==false then return false end
                            trinketId,trinketFirst,trinketCombined,trinketLastType=
                                ApplyTrinketOverride(result,trinketId,trinketFirst,trinketCombined,trinketLastType)
                        elseif addCollectible then
                            if result==false then return false end
                            local changed
                            itemId,itemCharge,itemFirst,itemSlot,itemData,changed=ApplyCollectibleOverride(result,itemId,itemCharge,itemFirst,itemSlot,itemData)
                            itemOverridden=itemOverridden or changed
                        elseif bombDamage or bombEffects or tearEffects then
                            if result==false then return false end
                            if type(result)=="table" then
                                bombCombined,bombPos,bombAmount,bombRadius,bombTears,bombFlags,bombMult=ApplyBombOverride(result,bombCombined,bombPos,bombAmount,bombRadius,bombTears,bombFlags,bombMult,bombDamage or tearEffects)
                            end
                        elseif waveRoom then if IsValue(result,"RoomConfigRoom") then waveValue=result end
                        elseif activeCharge then chargeValue=result
                        elseif tearHit then tearParams=result
                        elseif multiShot then
                            local mt=type(result)=="userdata" and getmetatable(result)
                            if type(mt)=="table" and mt.__type=="MultiShotParams" then shotParams=result end
                        elseif innateCount then innateValue=result
                        elseif evaluateStat then statValue=result
                        elseif devilChance then if type(result)=="number" then chance=result end
                        elseif customCache then cacheValue=result
                        elseif maxCharge then if math.type(result)=="integer" then maxValue=result end
                        elseif heartLimit then if math.type(result)=="integer" then limitValue=result end
                        elseif callbackId==1065 then if type(result)=="boolean" then return result end
                        elseif not healthType or math.type(result)=="integer" then return result end
                    end
                    if (mutations[callbackId] or 0)~=version then
                        nextIndex,following=ResumeAfterMutation(callbacks,following)
                    end
                    index,entry=nextIndex,following
                else
                    if default and nextMatching and param and param~=-1 then
                        index,entry=nextMatching(callbacks,index,param)
                    else index=index+1;entry=callbacks[index] end
                end
            end
        else
            -- Preserve authored custom array iterators and matcher behavior.
            for _,entry in iterator,state,initial do
                local p=entry.Param
                local matched
                if default then matched=not param or not p or param==-1 or p==-1 or param==p
                else matched=match(param,p) end
                if matched then
                    local result
                    if portrait then result=invoke(callbackId,entry,portraitType,portraitSprite,portraitPos,portraitScale,portraitColor)
                    elseif render then result,offset=InvokeRender(invoke,callbackId,entry,offset,...)
                    elseif statusApply then result=invoke(callbackId,entry,statusId,statusEntity,statusSource,statusDuration,statusExtra1,statusExtra2,statusExtra3)
                    elseif gridHurt then result=invoke(callbackId,entry,hurtGrid,hurtDamage,hurtSource)
                    elseif waveRoom then result=invoke(callbackId,entry,waveValue,waveSeed)
                    elseif activeCharge then result=invoke(callbackId,entry,chargeSlot,chargePlayer,chargeValue)
                    elseif maxCharge then result=invoke(callbackId,entry,maxItem,maxPlayer,maxVarData,maxValue)
                    elseif heartLimit then result=invoke(callbackId,entry,limitPlayer,limitValue,limitKeeper)
                    elseif tearHit then result=invoke(callbackId,entry,tearPlayer,tearParams,tearWeapon,tearScale,tearDisplacement,tearSource)
                    elseif bombDamage then result=invoke(callbackId,entry,bombPos,bombAmount,bombRadius,bombLine,bombSource,bombTears,bombFlags,bombDamageSource)
                    elseif bombEffects then result=invoke(callbackId,entry,bombPos,bombRadius,bombTears,bombSource,bombMult)
                    elseif tearEffects then result=invoke(callbackId,entry,tearTarget,bombPos,bombTears,bombSource,bombAmount)
                    elseif multiShot then result=invoke(callbackId,entry,shotPlayer,shotParams,shotWeapon)
                    elseif innateCount then result=invoke(callbackId,entry,innateValue,innatePlayer,innateItem,innateTrueOnly)
                    elseif evaluateStat then result=invoke(callbackId,entry,statPlayer,statStage,statValue)
                    elseif devilChance then result=invoke(callbackId,entry,chance)
                    elseif customCache then result=invoke(callbackId,entry,cachePlayer,cacheTag,cacheValue)
                    elseif bagCrafting then result=invoke(callbackId,entry,bagPlayer,bagPickup,bagValues)
                    elseif addTrinket then result=invoke(callbackId,entry,trinketPlayer,trinketId,trinketFirst,select(4,...))
                    elseif addCollectible then result=invoke(callbackId,entry,itemId,itemCharge,itemFirst,itemSlot,itemData,itemPlayer)
                    else result=invoke(callbackId,entry,...) end
                    if death then
                        if not deathPlayer:IsDead() or not deathPlayer:Exists() then return end
                        if result==false then return false end
                    elseif characterFalse then
                        if result==false then return false end
                    elseif portrait then
                        if type(result)=="boolean" then
                            if result==false then return false end
                        elseif result~=nil then portraitPos=result end
                    elseif not noReturn and result~=nil then
                        if statusApply then
                            if result==false then return false end
                            local ok,d,e1,e2,e3,combined=diagnostic_pcall(statusEffectOverride,statusId,result,statusDuration,statusExtra1,statusExtra2,statusExtra3,statusCombined)
                            if ok then statusDuration,statusExtra1,statusExtra2,statusExtra3,statusCombined=d,e1,e2,e3,combined
                            elseif Isaac.DebugString then Isaac.DebugString(d) end
                        elseif historyHud then
                            if result==false then return false end
                            if type(result)=="table" then
                                if type(result.HideCollectibles)=="table" then
                                    for _,id in pairs(result.HideCollectibles) do hidden.HideCollectibles[id]=true end
                                end
                                if type(result.HideTrinkets)=="table" then
                                    for _,id in pairs(result.HideTrinkets) do hidden.HideTrinkets[id]=true end
                                end
                            end
                        elseif gridHurt then
                            if result==false then return false end
                            if type(result)~="boolean" then hurtDamage=result end
                        elseif bagCrafting then
                            if result==false then return false end
                            if type(result)=="table" then
                                bagValues={}
                                for i=1,8 do
                                    local value=result[i]
                                    if not value or value<=0 or value>29 then break end
                                    bagValues[#bagValues+1]=value
                                end
                            end
                        elseif addTrinket then
                            if result==false then return false end
                            trinketId,trinketFirst,trinketCombined,trinketLastType=
                                ApplyTrinketOverride(result,trinketId,trinketFirst,trinketCombined,trinketLastType)
                        elseif addCollectible then
                            if result==false then return false end
                            local changed
                            itemId,itemCharge,itemFirst,itemSlot,itemData,changed=ApplyCollectibleOverride(result,itemId,itemCharge,itemFirst,itemSlot,itemData)
                            itemOverridden=itemOverridden or changed
                        elseif bombDamage or bombEffects or tearEffects then
                            if result==false then return false end
                            if type(result)=="table" then
                                bombCombined,bombPos,bombAmount,bombRadius,bombTears,bombFlags,bombMult=ApplyBombOverride(result,bombCombined,bombPos,bombAmount,bombRadius,bombTears,bombFlags,bombMult,bombDamage or tearEffects)
                            end
                        elseif waveRoom then if IsValue(result,"RoomConfigRoom") then waveValue=result end
                        elseif activeCharge then chargeValue=result
                        elseif tearHit then tearParams=result
                        elseif multiShot then
                            local mt=type(result)=="userdata" and getmetatable(result)
                            if type(mt)=="table" and mt.__type=="MultiShotParams" then shotParams=result end
                        elseif innateCount then innateValue=result
                        elseif evaluateStat then statValue=result
                        elseif devilChance then if type(result)=="number" then chance=result end
                        elseif customCache then cacheValue=result
                        elseif maxCharge then if math.type(result)=="integer" then maxValue=result end
                        elseif heartLimit then if math.type(result)=="integer" then limitValue=result end
                        elseif callbackId==1065 then if type(result)=="boolean" then return result end
                        elseif not healthType or math.type(result)=="integer" then return result end
                    end
                end
            end
        end
        if bombDamage or bombEffects or tearEffects then return bombCombined end
        if statusApply then return statusCombined end
        if historyHud then return hidden end
        if gridHurt then return hurtDamage end
        if portrait then return portraitPos end
        if render then return offset end
        if waveRoom then return waveValue end
        if activeCharge then return chargeValue end
        if maxCharge then return maxValue end
        if heartLimit then return limitValue end
        if tearHit then return tearParams end
        if multiShot then return shotParams end
        if innateCount then return innateValue end
        if devilChance then return chance end
        if evaluateStat then return statValue end
        if customCache then return cacheValue end
        if addTrinket then return trinketCombined or trinketLastType end
        if bagCrafting then return bagValues end
        if itemOverridden then return {itemId,itemCharge,itemFirst,itemSlot,itemData} end
        if death then return true end
    end
end
local function SelectRunner(invoke,nextMatching,nativeDefault)
    local ordinary=MakeRunner(invoke,nextMatching,nativeDefault)
    if not extendedPolicy then return ordinary end
    local extension=MakeExtensionRunner(invoke,nextMatching)
    return function(id,param,...)
    if not Callbacks[id] then return end
    if IsExtensionList(id) then
        if normalizeItemConfigFilter and type(param) == "userdata" then
            param = normalizeItemConfigFilter(id, param)
        end
        return extension(id,param,...)
    end
        return ordinary(id,param,...)
    end
end
_RunCallback=SelectRunner(invoke)
local RunNative=SelectRunner(nativeInvoke,nextMatching,nativeDefault)

function _UnloadMod(mod)
	Isaac.RunCallback(ModCallbacks.MC_PRE_MOD_UNLOAD, mod)
	
	for callbackId,callbacks in pairs(Callbacks) do
		for i=#callbacks,1,-1 do
			if callbacks[i].Mod == mod then
				MarkRemoved(callbackId,callbacks,i)
				table.remove(callbacks, i)
			end
		end
		
		if #callbacks == 0 then
			if type(callbackId) == "number" then
				-- No more functions left, disable this callback
				Isaac.SetBuiltInCallbackState(callbackId, false)
			end
		end
	end
end

rawset(Isaac, "AddPriorityCallback", function(mod, callbackId, priority, fn, param)
	checknumber(3, priority)
	checkfunction(4, fn)
	if normalizeItemConfigFilter and type(param) == "userdata" then
		param = normalizeItemConfigFilter(callbackId, param)
	end
	
	local callbacks = Isaac.GetCallbacks(callbackId, true)
	local wasEmpty = #callbacks == 0
	
	local pos = #callbacks+1
	for i=#callbacks,1,-1 do
		if callbacks[i].Priority <= priority then
			break
		else
			pos = pos-1
		end
	end
	
	table.insert(callbacks, pos, {Mod = mod, Function = fn, Priority = priority, Param = param})
    if IsExtensionList(callbackId) then mutations[callbackId]=(mutations[callbackId] or 0)+1 end
	diagnostic_pcall(changed, callbackId, true)
	
	if wasEmpty then
		if type(callbackId) == "number" then
			-- Enable this callback
			Isaac.SetBuiltInCallbackState(callbackId, true)
		end
	end
end)

rawset(Isaac, "AddCallback", function(mod, callbackId, fn, param)
	checkfunction(3, fn)
	Isaac.AddPriorityCallback(mod, callbackId, CallbackPriority.DEFAULT, fn, param)
end)

rawset(Isaac, "RemoveCallback", function(mod, callbackId, fn)
	checkfunction(3, fn)
	
	local callbacks = Callbacks[callbackId]
	if callbacks then
		for i=#callbacks,1,-1 do
			if callbacks[i].Function == fn then
				MarkRemoved(callbackId,callbacks,i)
				table.remove(callbacks, i)
			end
		end
		
		-- No more functions left, disable this callback
		diagnostic_pcall(changed, callbackId)
		if not next(callbacks) then
			if type(callbackId) == "number" then
				Isaac.SetBuiltInCallbackState(callbackId, false)
			end
		end
	end
end)

rawset(Isaac, "GetCallbacks", function(callbackId, createIfMissing)
	if createIfMissing and not Callbacks[callbackId] then
		Callbacks[callbackId] = setmetatable({}, defaultCallbackMeta)
	end
	
	return Callbacks[callbackId] or {}
end)

local RunCallback = _RunCallback

if extendedPolicy then
    local function emptyIterator() end
    local runExternal=MakeExtensionRunner(invoke,nil,true)
    rawset(Isaac,"GetCallbackIterator",function(id,param)
        local list=Callbacks[id]
        if not list then return emptyIterator end
        if normalizeItemConfigFilter and type(param)=="userdata" then
            param=normalizeItemConfigFilter(id,param)
        end
        local index,previous=1,nil
        return function()
            if previous and list[index-1]~=previous then
                -- Resume at the shifted successor when a listener removes itself.
                if list[index-2]==previous then index=index-1
                else
                    for i=1,#list do
                        if list[i]==previous then index=i+1;break end
                    end
                    if list[index-1]~=previous then index=index-1 end
                end
            end
            previous=nil
            while list[index] do
                local entry=list[index]
                index=index+1
                local p=entry.Param
                if p==nil or p==-1 or param==-1 or p==param then
                    previous=entry
                    return entry
                end
            end
        end
    end)
    rawset(Isaac,"RunCallbackOverIterator",function(id,iterator,...)
        if IsExtensionList(id) then return runExternal(id,iterator,...) end
        for entry in iterator do
            local result=invoke(id,entry,...)
            if result~=nil then return result end
        end
    end)
end

rawset(Isaac, "RunCallbackWithParam", RunCallback)
rawset(Isaac, "RunCallback", function(callbackID, ...) return RunCallback(callbackID, nil, ...) end)

local function RunOwner(callbackId, param, owner, ...)
    local callbacks = Callbacks[callbackId]
    if callbacks then
        local matchFunc = getmetatable(callbacks).__matchParams or defaultCallbackMeta.__matchParams
        local useDefault = matchFunc == originalDefaultMatch
        for _, v in ipairs(callbacks) do
            if ownerMatches(v.Mod, owner) then
                local p = v.Param
                local matched
                if useDefault then
                    matched = not param or not p or param == -1 or p == -1 or param == p
                else
                    matched = matchFunc(param, p)
                end
                if matched then
                    local result = nativeInvoke(callbackId, v, ...)
                    if result ~= nil then return result end
                end
            end
        end
    end
end

return _RunCallback, Callbacks, _UnloadMod, RunOwner, RunNative
)pc";
}
