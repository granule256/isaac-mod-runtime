#pragma once
#include "application/shader/shader_pipeline.hpp"
namespace isaac::runtime {
const ShaderBackend& NativeShaderBackend() noexcept;
void* NativeShaderObject(void* compiled) noexcept;
struct ImageSurfaceState {
    ShaderTarget previous{};
    bool flag{};
    std::uint64_t blend[2]{};
    void* shader{};
};
bool BeginImageSurface(void* image,ImageSurfaceState&) noexcept;
void EndImageSurface(const ImageSurfaceState&) noexcept;
bool DrawImageQuad(const ShaderTarget&,bool,const void*,const void*,const void*,const void*) noexcept;
}
