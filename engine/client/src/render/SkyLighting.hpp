#pragma once

#include <render/FrameStreamBuffer.hpp>
#include <render/PassProgram.hpp>
#include <render/device/GpuZoneSite.hpp>
#include <render/device/RenderExtent.hpp>
#include <render/device/RenderHandle.hpp>

#include <cstdint>
#include <string_view>

namespace TechEngine {
    struct GpuCopy;
    struct SkyBakeUniforms;
    class GpuCopies;
    class IRenderDevice;

    // A sampler edit keeps the texture and changes its bindless handle, and a bake depends on both.
    struct SkyImage {
        TextureHandle texture;
        std::uint64_t bindlessHandle = 0;

        bool operator==(const SkyImage&) const = default;
    };

    class SkyLighting {
    public:
        static constexpr int CUBE_MIP_COUNT = 5;

    private:
        IRenderDevice* m_device = nullptr;
        PassProgram m_cubePass;
        PassProgram m_prefilterPass;
        PassProgram m_shPass;
        FrameStreamBuffer m_uniforms{{}, 0, "Sky bake uniforms"};
        TextureHandle m_cube;
        TextureHandle m_irradiance;
        // Kept between bakes: freeing it while the bake's passes may still read it through its bindless handle is undefined.
        TextureHandle m_source;
        // The image texture that m_cube and m_irradiance were baked from. Null when they hold no bake, so the next update
        // bakes again.
        SkyImage m_bakedImage;
        // The image whose bake could not create its textures. It is not tried again until the image or the bake shaders
        // change, so the failure logs once instead of every frame.
        SkyImage m_failedImage;

    public:
        SkyLighting() = default;

        SkyLighting(const SkyLighting&) = delete;

        SkyLighting& operator=(const SkyLighting&) = delete;

        SkyLighting(SkyLighting&&) = delete;

        SkyLighting& operator=(SkyLighting&&) = delete;

        void initialize(IRenderDevice& device);

        // Builds each bake program whose shader settings names, and bakes again on the next update.
        void buildPrograms(const GpuCopy& settings, const GpuCopies& copies);

        // Bakes image when it is not the image last baked. Null keeps the last bake.
        void update(const GpuCopy* image);

        bool holds(const GpuCopy& image) const;

        // Null until an image has been baked.
        TextureHandle getCube() const;

        // One texel per SH coefficient. Null until an image has been baked.
        TextureHandle getIrradiance() const;

        void shutdown();

    private:
        SkyImage identify(const GpuCopy& image) const;

        // Creates the cube, the irradiance texture and the source cube on first use. False when one could not be created.
        bool createTextures();

        void bake(const GpuCopy& image);

        void renderSource(const GpuCopy& image);

        void prefilter();

        void projectSh();

        void drawPass(TextureHandle texture, std::uint32_t level, std::uint32_t face, RenderExtent extent, const PassProgram& pass, const SkyBakeUniforms& uniforms, const GpuZoneSite& zone, std::string_view debugName);
    };
}
