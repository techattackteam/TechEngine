#include <render/device/texture/Texture.hpp>

#include <algorithm>
#include <limits>

namespace TechEngine {
    std::size_t getSamplerIndex(const GpuSampler& sampler) {
        const std::size_t wrapIndex = static_cast<std::size_t>(sampler.wrapU) * GPU_TEXTURE_WRAP_COUNT + static_cast<std::size_t>(sampler.wrapV);
        return wrapIndex * GPU_TEXTURE_FILTER_COUNT + static_cast<std::size_t>(sampler.filter);
    }

    std::size_t getReadBytesPerPixel(const GpuTextureFormat format) {
        switch (format) {
            case GpuTextureFormat::Rgba8:
                return 4;
            case GpuTextureFormat::Rgba16F:
                return 16;
            case GpuTextureFormat::Depth32F:
                return 4;
            case GpuTextureFormat::Bc7Srgb:
            case GpuTextureFormat::Bc7Unorm:
            case GpuTextureFormat::Bc5Unorm:
            case GpuTextureFormat::Rgb9E5:
                return 0;
        }
        return 0;
    }

    std::uint32_t getFaceCount(const GpuTextureType type) {
        switch (type) {
            case GpuTextureType::Texture2D:
                return 1;
            case GpuTextureType::Cube:
                return 6;
        }
        return 1;
    }

    RenderExtent getLevelExtent(const RenderExtent extent, const std::uint32_t level) {
        if (level >= static_cast<std::uint32_t>(std::numeric_limits<int>::digits)) {
            return RenderExtent{1, 1};
        }
        const int levelIndex = static_cast<int>(level);
        return RenderExtent{std::max(1, extent.width >> levelIndex), std::max(1, extent.height >> levelIndex)};
    }
}
