#include <TechEngine/base/diagnostics/Log.hpp>

#include <render/GpuCopies.hpp>
#include <render/SkyLighting.hpp>
#include <render/device/IRenderDevice.hpp>

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <string_view>
#include <system_error>

namespace TechEngine {
    struct SkyBakeUniforms {
        // 1. block --- 16 bytes ---
        std::uint64_t source = 0;
        std::uint32_t face = 0;
        float roughness = 0.0f;
        // 2. block --- 16 bytes ---
        std::uint32_t sourceSize = 0;
        std::uint32_t sourceLevel = 0;
        std::uint32_t targetSize = 0;
        std::uint32_t padding = 0;
    };

    // Declared by number in engine/assets/client/shaders/sky/SkyBake.glsl.
    static constexpr std::uint32_t SKY_BAKE_UNIFORM_BINDING = 3;
    static constexpr int CUBE_SIZE = 256;
    static constexpr std::uint32_t CUBE_FACE_COUNT = 6;
    static constexpr int SOURCE_MIP_COUNT = 9;
    static constexpr std::uint32_t SH_SOURCE_LEVEL = 4;
    // The count and the texel order are also in engine/assets/client/shaders/lighting/Sh.glsl.
    static constexpr int SH_COEFFICIENT_COUNT = 9;

    void SkyLighting::initialize(IRenderDevice& device) {
        m_device = &device;
    }

    void SkyLighting::buildPrograms(const GpuCopy& settings, const GpuCopies& copies) {
        const GpuCopy* cubeShader = copies.findCopy(settings.skyCubeShader);
        if (cubeShader != nullptr) {
            m_cubePass.build(*m_device, cubeShader->vertexShaderSource, cubeShader->fragmentShaderSource, PassProgram::describeFullscreen(), "sky cube");
        }
        const GpuCopy* prefilterShader = copies.findCopy(settings.skyPrefilterShader);
        if (prefilterShader != nullptr) {
            m_prefilterPass.build(*m_device, prefilterShader->vertexShaderSource, prefilterShader->fragmentShaderSource, PassProgram::describeFullscreen(), "sky prefilter");
        }
        const GpuCopy* shShader = copies.findCopy(settings.skyShShader);
        if (shShader != nullptr) {
            m_shPass.build(*m_device, shShader->vertexShaderSource, shShader->fragmentShaderSource, PassProgram::describeFullscreen(), "sky SH");
        }
        m_bakedImage = {};
        m_failedImage = {};
    }

    void SkyLighting::update(const GpuCopy* image) {
        if (m_device == nullptr || image == nullptr || holds(*image) || identify(*image) == m_failedImage) {
            return;
        }
        if (!m_cubePass.pipeline.valid() || !m_prefilterPass.pipeline.valid() || !m_shPass.pipeline.valid()) {
            return;
        }
        bake(*image);
    }

    bool SkyLighting::holds(const GpuCopy& image) const {
        return m_bakedImage.texture.valid() && m_bakedImage == identify(image);
    }

    SkyImage SkyLighting::identify(const GpuCopy& image) const {
        return SkyImage{image.texture, m_device->getBindlessHandle(image.texture)};
    }

    TextureHandle SkyLighting::getCube() const {
        return m_cube;
    }

    TextureHandle SkyLighting::getIrradiance() const {
        return m_irradiance;
    }

    void SkyLighting::shutdown() {
        if (m_device == nullptr) {
            return;
        }
        m_uniforms.destroy(*m_device);
        for (TextureHandle* texture: {&m_cube, &m_irradiance, &m_source}) {
            if (texture->valid()) {
                m_device->destroyTexture(*texture);
                *texture = {};
            }
        }
        m_bakedImage = {};
        m_failedImage = {};
        m_shPass.destroy(*m_device);
        m_prefilterPass.destroy(*m_device);
        m_cubePass.destroy(*m_device);
        m_device = nullptr;
    }

    bool SkyLighting::createTextures() {
        TextureDescription cube;
        cube.width = CUBE_SIZE;
        cube.height = CUBE_SIZE;
        cube.format = GpuTextureFormat::Rgba16F;
        cube.type = GpuTextureType::Cube;
        cube.sampler.wrapU = GpuTextureWrap::Clamp;
        cube.sampler.wrapV = GpuTextureWrap::Clamp;
        cube.sampler.filter = GpuTextureFilter::Linear;

        TextureDescription irradiance;
        irradiance.width = SH_COEFFICIENT_COUNT;
        irradiance.height = 1;
        irradiance.format = GpuTextureFormat::Rgba16F;
        irradiance.sampler.wrapU = GpuTextureWrap::Clamp;
        irradiance.sampler.wrapV = GpuTextureWrap::Clamp;
        irradiance.sampler.filter = GpuTextureFilter::Nearest;

        const auto create = [&](TextureDescription description, const int mipLevels, const std::string_view debugName, TextureHandle& out) {
            if (out.valid()) {
                return true;
            }
            description.mipLevels = mipLevels;
            description.debugName = debugName;
            const std::error_code createError = m_device->createTexture(description, out);
            if (createError) {
                TE_LOGGER_ERROR("Failed to create the {0} texture, so the sky lights nothing: {1}", debugName, createError.message());
                return false;
            }
            m_device->makeTextureResident(out);
            return true;
        };
        return create(cube, CUBE_MIP_COUNT, "Sky prefiltered cube", m_cube) && create(cube, SOURCE_MIP_COUNT, "Sky source cube", m_source) && create(irradiance, 1, "Sky SH", m_irradiance);
    }

    void SkyLighting::bake(const GpuCopy& image) {
        if (!createTextures()) {
            m_failedImage = identify(image);
            return;
        }
        renderSource(image);
        m_device->generateMipmaps(m_source);
        prefilter();
        projectSh();
        m_bakedImage = identify(image);
    }

    void SkyLighting::renderSource(const GpuCopy& image) {
        TE_PROFILER_GPU_SITE(sourceZone, "Sky source");
        SkyBakeUniforms uniforms;
        uniforms.source = m_device->getBindlessHandle(image.texture);
        uniforms.sourceSize = image.textureHeight;
        uniforms.targetSize = CUBE_SIZE;
        for (std::uint32_t face = 0; face < CUBE_FACE_COUNT; face++) {
            uniforms.face = face;
            drawPass(m_source, 0, face, RenderExtent{CUBE_SIZE, CUBE_SIZE}, m_cubePass, uniforms, sourceZone, "Sky source");
        }
    }

    void SkyLighting::prefilter() {
        TE_PROFILER_GPU_SITE(prefilterZone, "Sky prefilter");
        SkyBakeUniforms uniforms;
        uniforms.source = m_device->getBindlessHandle(m_source);
        uniforms.sourceSize = CUBE_SIZE;
        for (std::uint32_t level = 0; level < CUBE_MIP_COUNT; level++) {
            const int size = CUBE_SIZE >> level;
            uniforms.roughness = static_cast<float>(level) / static_cast<float>(CUBE_MIP_COUNT - 1);
            uniforms.targetSize = static_cast<std::uint32_t>(size);
            for (std::uint32_t face = 0; face < CUBE_FACE_COUNT; face++) {
                uniforms.face = face;
                drawPass(m_cube, level, face, RenderExtent{size, size}, m_prefilterPass, uniforms, prefilterZone, "Sky prefilter");
            }
        }
    }

    void SkyLighting::projectSh() {
        TE_PROFILER_GPU_SITE(shZone, "Sky SH");
        SkyBakeUniforms uniforms;
        uniforms.source = m_device->getBindlessHandle(m_source);
        uniforms.sourceSize = CUBE_SIZE;
        uniforms.sourceLevel = SH_SOURCE_LEVEL;
        drawPass(m_irradiance, 0, 0, RenderExtent{SH_COEFFICIENT_COUNT, 1}, m_shPass, uniforms, shZone, "Sky SH");
    }

    void SkyLighting::drawPass(const TextureHandle texture, const std::uint32_t level, const std::uint32_t face, const RenderExtent extent, const PassProgram& pass, const SkyBakeUniforms& uniforms, const GpuZoneSite& zone, const std::string_view debugName) {
        RenderTargetHandle target;
        const std::error_code targetError = m_device->createRenderTarget(RenderTargetDescription{texture, TextureHandle{}, level, face}, target);
        if (targetError) {
            TE_LOGGER_ERROR("The sky bake skipped its {0} pass because its render target was not created: {1}", debugName, targetError.message());
            return;
        }
        const std::error_code writeError = m_uniforms.write(*m_device, std::as_bytes(std::span{&uniforms, 1}));
        if (writeError) {
            TE_LOGGER_ERROR("The sky bake skipped its {0} pass because its uniforms were not written: {1}", debugName, writeError.message());
            m_device->destroyRenderTarget(target);
            return;
        }

        RenderPassDescription description{target, extent, LoadAction::DontCare, {0, 0, 0, 1}, StoreAction::Store, LoadAction::DontCare, 1.0F};
        description.debugName = debugName;
        description.gpuZone = &zone;
        m_device->beginRenderPass(description);
        m_device->bindUniformBuffer(SKY_BAKE_UNIFORM_BINDING, m_uniforms.buffer, 0, sizeof(SkyBakeUniforms));
        m_device->bindPipeline(pass.pipeline);
        m_device->draw(FULLSCREEN_VERTEX_COUNT, 0);
        m_device->endRenderPass();
        m_device->destroyRenderTarget(target);
    }
}
