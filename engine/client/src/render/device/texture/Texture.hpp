#pragma once

#include <render/device/RenderExtent.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace TechEngine {
    enum class GpuTextureFormat : std::uint8_t { Rgba8, Rgba16F, Depth32F, Bc7Srgb, Bc7Unorm, Bc5Unorm, Rgb9E5 };

    enum class GpuTextureWrap : std::uint8_t { Repeat, Clamp, Mirror };

    enum class GpuTextureFilter : std::uint8_t { Linear, Nearest };

    enum class GpuTextureType : std::uint8_t { Texture2D, Cube };

    inline constexpr std::size_t GPU_TEXTURE_WRAP_COUNT = 3;
    inline constexpr std::size_t GPU_TEXTURE_FILTER_COUNT = 2;
    inline constexpr std::size_t GPU_SAMPLER_COUNT = GPU_TEXTURE_WRAP_COUNT * GPU_TEXTURE_WRAP_COUNT * GPU_TEXTURE_FILTER_COUNT;

    struct GpuSampler {
        GpuTextureWrap wrapU = GpuTextureWrap::Repeat;
        GpuTextureWrap wrapV = GpuTextureWrap::Repeat;
        GpuTextureFilter filter = GpuTextureFilter::Linear;

        bool operator==(const GpuSampler&) const = default;
    };

    // Below GPU_SAMPLER_COUNT, and different for every sampler.
    std::size_t getSamplerIndex(const GpuSampler& sampler);

    struct TextureDescription {
        int width = 0;
        int height = 0;
        int mipLevels = 1;
        GpuTextureFormat format = GpuTextureFormat::Rgba8;
        GpuTextureType type = GpuTextureType::Texture2D;
        GpuSampler sampler;
        int samples = 1;
        std::string_view debugName{};
    };

    // Rgba16F reads back as 32-bit floats, not halves, so a caller gets values it can use directly.
    // A format readTexture cannot read returns 0.
    std::size_t getReadBytesPerPixel(GpuTextureFormat format);

    std::uint32_t getFaceCount(GpuTextureType type);

    RenderExtent getLevelExtent(RenderExtent extent, std::uint32_t level);

    struct GpuTexture {
        unsigned int id = 0;
        RenderExtent extent;
        GpuTextureFormat format = GpuTextureFormat::Rgba8;
        GpuTextureType type = GpuTextureType::Texture2D;
        int mipLevels = 1;
        int samples = 1;
        GpuSampler sampler;
        // By getSamplerIndex. A frame in flight may still read an older sampler's handle, so each one stays resident until
        // the texture is destroyed.
        std::array<std::uint64_t, GPU_SAMPLER_COUNT> bindlessHandles{};
    };
}
