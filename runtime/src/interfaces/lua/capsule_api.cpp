#include "interfaces/lua/capsule_api.hpp"
#include "interfaces/lua/vector_api.hpp"
#include "lua_object_handles.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

extern "C" {
#include <lauxlib.h>
}

namespace isaac::runtime {
namespace {

using Vec = LuaRuntime::VectorHandle;

constexpr char kCapsuleMetatable[] = "IsaacRuntime.Capsule";
constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegreesToRadians = kPi / 180.0f;
constexpr float kSegmentLengthSquaredEpsilon = 0.0001f;

// Pinned REPENTOGON Capsule.zhl and PC constructor/collision bodies use this
// exact 0x28-byte value layout. Keep it as a pure Lua-owned value.
struct CapsuleValue {
    Vec position;
    Vec startPoint;
    Vec endPoint;
    Vec direction;
    float size;
    float sizeDifference;
};
static_assert(sizeof(CapsuleValue) == 0x28);

CapsuleValue* CheckCapsule(lua_State* state, int index) {
    return static_cast<CapsuleValue*>(luaL_checkudata(state, index, kCapsuleMetatable));
}

Vec* CheckWritableVector(lua_State* state, int index) {
    auto* vector = static_cast<Vec*>(luaL_testudata(state, index, LuaRuntime::kVectorMetatable));
    if (vector == nullptr || lua_rawlen(state, index) != sizeof(Vec)) {
        luaL_argerror(state, index, "expected a writable Vector");
    }
    return vector;
}

float LengthSquared(const Vec& vector) {
    return vector.x * vector.x + vector.y * vector.y;
}

float Dot(const Vec& left, const Vec& right) {
    return left.x * right.x + left.y * right.y;
}

Vec ClosestPointOnSegment(const Vec& point, const Vec& start, const Vec& end) {
    const Vec segment{end.x - start.x, end.y - start.y};
    const float lengthSquared = LengthSquared(segment);
    if (!(kSegmentLengthSquaredEpsilon <= std::fabs(lengthSquared))) {
        return start;
    }

    const Vec offset{point.x - start.x, point.y - start.y};
    const float parameter = Dot(offset, segment) / lengthSquared;
    if (parameter < 0.0f) {
        return start;
    }
    if (parameter < 1.0f) {
        return {segment.x * parameter + start.x, segment.y * parameter + start.y};
    }
    return end;
}

Vec NormalizeScaled(const Vec& vector, float scale) {
    const float length = std::sqrt(LengthSquared(vector));
    if (!(length > 0.0f)) {
        return {};
    }
    return {vector.x / length * scale, vector.y / length * scale};
}

Vec IntersectionSeparation(const CapsuleValue& left, const CapsuleValue& right) {
    const Vec leftDelta{
        left.endPoint.x - left.startPoint.x,
        left.endPoint.y - left.startPoint.y,
    };
    const Vec rightDelta{
        right.endPoint.x - right.startPoint.x,
        right.endPoint.y - right.startPoint.y,
    };
    const float denominator =
        rightDelta.x * leftDelta.y - rightDelta.y * leftDelta.x;
    if (denominator == 0.0f) {
        return {};
    }

    const float leftParameter =
        ((left.startPoint.x - right.startPoint.x) * leftDelta.y +
         (right.startPoint.y - left.startPoint.y) * leftDelta.x) /
        denominator;
    const float rightParameter =
        ((left.startPoint.y - right.startPoint.y) * rightDelta.x +
         (right.startPoint.x - left.startPoint.x) * rightDelta.y) /
        -denominator;
    if (!(0.0f <= leftParameter && leftParameter <= 1.0f &&
          0.0f <= rightParameter && rightParameter <= 1.0f)) {
        return {};
    }

    const Vec intersection{
        leftDelta.x * leftParameter + left.startPoint.x,
        leftDelta.y * leftParameter + left.startPoint.y,
    };

    struct Candidate {
        Vec fromIntersection;
        float distanceSquared;
        float radius;
    };
    const std::array<Candidate, 4> candidates{{
        {{intersection.x - left.startPoint.x, intersection.y - left.startPoint.y},
         LengthSquared({intersection.x - left.startPoint.x,
                        intersection.y - left.startPoint.y}),
         left.size},
        {{intersection.x - left.endPoint.x, intersection.y - left.endPoint.y},
         LengthSquared({intersection.x - left.endPoint.x,
                        intersection.y - left.endPoint.y}),
         left.size},
        {{right.startPoint.x - intersection.x, right.startPoint.y - intersection.y},
         LengthSquared({right.startPoint.x - intersection.x,
                        right.startPoint.y - intersection.y}),
         right.size},
        {{right.endPoint.x - intersection.x, right.endPoint.y - intersection.y},
         LengthSquared({right.endPoint.x - intersection.x,
                        right.endPoint.y - intersection.y}),
         right.size},
    }};

    const auto nearest = std::min_element(
        candidates.begin(), candidates.end(),
        [](const Candidate& a, const Candidate& b) {
            return a.distanceSquared < b.distanceSquared;
        });
    return NormalizeScaled(nearest->fromIntersection,
                           std::sqrt(nearest->distanceSquared) + nearest->radius);
}

bool Collide(const CapsuleValue& left, const CapsuleValue& right, Vec* hitLocation) {
    Vec leftStart = left.startPoint;
    Vec leftEnd = left.endPoint;
    Vec rightStart = right.startPoint;
    Vec rightEnd = right.endPoint;

    const Vec intersectionSeparation = IntersectionSeparation(left, right);
    if (intersectionSeparation.x != 0.0f || intersectionSeparation.y != 0.0f) {
        leftStart.x += intersectionSeparation.x;
        leftStart.y += intersectionSeparation.y;
        leftEnd.x += intersectionSeparation.x;
        leftEnd.y += intersectionSeparation.y;
        rightStart.x += intersectionSeparation.x;
        rightStart.y += intersectionSeparation.y;
        rightEnd.x += intersectionSeparation.x;
        rightEnd.y += intersectionSeparation.y;
    }

    const Vec candidates[] = {
        [&] {
            const Vec closest = ClosestPointOnSegment(leftStart, rightStart, rightEnd);
            return Vec{closest.x - leftStart.x, closest.y - leftStart.y};
        }(),
        [&] {
            const Vec closest = ClosestPointOnSegment(leftEnd, rightStart, rightEnd);
            return Vec{closest.x - leftEnd.x, closest.y - leftEnd.y};
        }(),
        [&] {
            const Vec closest = ClosestPointOnSegment(rightStart, leftStart, leftEnd);
            return Vec{rightStart.x - closest.x, rightStart.y - closest.y};
        }(),
        [&] {
            const Vec closest = ClosestPointOnSegment(rightEnd, leftStart, leftEnd);
            return Vec{rightEnd.x - closest.x, rightEnd.y - closest.y};
        }(),
    };
    const Vec separations[] = {
        candidates[0],
        candidates[1],
        candidates[2],
        candidates[3],
    };
    Vec separation = separations[0];
    float distanceSquared = LengthSquared(separation);
    for (const Vec& candidate : separations) {
        const float candidateDistanceSquared = LengthSquared(candidate);
        if (candidateDistanceSquared < distanceSquared) {
            separation = candidate;
            distanceSquared = candidateDistanceSquared;
        }
    }

    if (hitLocation != nullptr) {
        *hitLocation = separation;
    }

    const float combinedRadius = left.size + right.size;
    if (combinedRadius * combinedRadius <= distanceSquared) {
        return false;
    }

    if (distanceSquared == 0.0f) {
        if (hitLocation != nullptr) {
            *hitLocation = intersectionSeparation;
        }
        return true;
    }

    if (hitLocation != nullptr) {
        const float distance = std::sqrt(distanceSquared);
        *hitLocation = {
            separation.x / distance * (combinedRadius - distance) +
                intersectionSeparation.x,
            separation.y / distance * (combinedRadius - distance) +
                intersectionSeparation.y,
        };
    }
    return true;
}

void ConstructDirectional(CapsuleValue* value, const Vec& position, const Vec& multiplier,
                          float rotationDegrees, float size) {
    value->position = position;
    value->startPoint = {};
    value->endPoint = {};
    value->direction = {};

    const float radians = rotationDegrees * kDegreesToRadians;
    const float scaledX = size * multiplier.x;
    const float scaledY = size * multiplier.y;
    const float sine = std::sin(radians);
    const float cosine = std::cos(radians);
    if (scaledX > scaledY) {
        value->size = scaledY;
        value->sizeDifference = scaledX - scaledY;
        value->direction = {cosine, sine};
    } else {
        value->size = scaledX;
        value->sizeDifference = scaledY - scaledX;
        value->direction = {sine, cosine};
    }

    value->startPoint = {
        value->position.x - value->sizeDifference * value->direction.x,
        value->position.y - value->sizeDifference * value->direction.y,
    };
    value->endPoint = {
        value->position.x + value->sizeDifference * value->direction.x,
        value->position.y + value->sizeDifference * value->direction.y,
    };
}

void ConstructBetween(CapsuleValue* value, const Vec& position, const Vec& target,
                      float size) {
    value->startPoint = position;
    value->endPoint = target;

    const Vec delta{target.x - position.x, target.y - position.y};
    const float length = std::sqrt(LengthSquared(delta));
    value->direction =
        length > 0.0f ? Vec{delta.x / length, delta.y / length} : Vec{};
    value->size = size;
    value->sizeDifference = length * 0.5f;
    value->position = {
        (position.x + target.x) * 0.5f,
        (position.y + target.y) * 0.5f,
    };
}

void PushCapsule(lua_State* state, const CapsuleValue& value) {
    auto* capsule = static_cast<CapsuleValue*>(
        lua_newuserdata(state, sizeof(CapsuleValue)));
    *capsule = value;
    luaL_getmetatable(state, kCapsuleMetatable);
    lua_setmetatable(state, -2);
}

int Construct(lua_State* state) {
    const Vec position = *RequireVectorArgument(state, 1);
    const Vec second = *RequireVectorArgument(state, 2);
    const float third = static_cast<float>(luaL_checknumber(state, 3));

    CapsuleValue value{};
    if (lua_type(state, 4) == LUA_TNUMBER) {
        ConstructDirectional(&value, position, second, third,
                             static_cast<float>(luaL_checknumber(state, 4)));
    } else {
        ConstructBetween(&value, position, second, third);
    }
    PushCapsule(state, value);
    return 1;
}

int GetPosition(lua_State* state) {
    const auto* capsule = CheckCapsule(state, 1);
    PushLuaVector(state, capsule->position.x, capsule->position.y);
    return 1;
}

int GetStartPoint(lua_State* state) {
    const auto* capsule = CheckCapsule(state, 1);
    PushLuaVector(state, capsule->startPoint.x, capsule->startPoint.y);
    return 1;
}

int GetEndPoint(lua_State* state) {
    const auto* capsule = CheckCapsule(state, 1);
    PushLuaVector(state, capsule->endPoint.x, capsule->endPoint.y);
    return 1;
}

int GetDirection(lua_State* state) {
    const auto* capsule = CheckCapsule(state, 1);
    PushLuaVector(state, capsule->direction.x, capsule->direction.y);
    return 1;
}

int GetSize(lua_State* state) {
    const auto* capsule = CheckCapsule(state, 1);
    lua_pushnumber(state, capsule->size);
    return 1;
}

int GetSizeDifference(lua_State* state) {
    const auto* capsule = CheckCapsule(state, 1);
    lua_pushnumber(state, capsule->sizeDifference);
    return 1;
}

int CollideLua(lua_State* state) {
    const auto* left = CheckCapsule(state, 1);
    const auto* right = CheckCapsule(state, 2);
    Vec* hitLocation = CheckWritableVector(state, 3);
    lua_pushboolean(state, Collide(*left, *right, hitLocation) ? 1 : 0);
    return 1;
}

int NoopGc(lua_State*) {
    return 0;
}

} // namespace

int RegisterCapsuleApi(lua_State* state) {
    luaL_newmetatable(state, kCapsuleMetatable);
    lua_pushvalue(state, -1);
    lua_setfield(state, -2, "__index");
    lua_pushliteral(state, "Capsule");
    lua_setfield(state, -2, "__type");
    lua_pushliteral(state, "Capsule");
    lua_setfield(state, -2, "__class");
    lua_pushcfunction(state, NoopGc);
    lua_setfield(state, -2, "__gc");

    const luaL_Reg methods[] = {
        {"GetPosition", GetPosition},
        {"GetStartPoint", GetStartPoint},
        {"GetEndPoint", GetEndPoint},
        {"GetDirection", GetDirection},
        {"GetSize", GetSize},
        {"GetSizeDifference", GetSizeDifference},
        {"Collide", CollideLua},
        {"GetVec2", GetStartPoint},
        {"GetVec3", GetEndPoint},
        {"GetF1", GetSize},
        {"GetF2", GetSizeDifference},
        {nullptr, nullptr},
    };
    luaL_setfuncs(state, methods, 0);
    lua_pop(state, 1);

    lua_pushcfunction(state, Construct);
    lua_setglobal(state, "Capsule");
    return 0;
}

} // namespace isaac::runtime
