#pragma once

#include <render/device/RenderExtent.hpp>
#include <render/device/RenderHandle.hpp>

#include <cstdint>

namespace TechEngine {
    struct RenderTargetDescription {
        TextureHandle color;
        TextureHandle depth;
        std::uint32_t colorLevel = 0;
        std::uint32_t colorFace = 0;
    };

    struct GpuRenderTarget {
        unsigned int framebuffer = 0;
        RenderExtent extent;
        TextureHandle color;
        TextureHandle depth;
    };
}
