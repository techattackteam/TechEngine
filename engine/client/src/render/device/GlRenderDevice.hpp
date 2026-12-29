#pragma once

#include <render/device/GlProfile.hpp>
#include <render/device/GpuZoneSite.hpp>
#include <render/device/IRenderDevice.hpp>
#include <render/device/RenderHandle.hpp>
#include <render/device/RenderObjects.hpp>
#include <render/device/buffer/Buffer.hpp>
#include <render/device/fence/FrameFence.hpp>
#include <render/device/pass/ComputePass.hpp>
#include <render/device/pass/RenderPass.hpp>
#include <render/device/pipeline/Pipeline.hpp>
#include <render/device/program/Program.hpp>
#include <render/device/target/RenderTarget.hpp>
#include <render/device/texture/Texture.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <system_error>
#include <vector>

namespace TechEngine {
    class Window;

    class GlRenderDevice final : public IRenderDevice {
    private:
        RenderObjects m_objects;
        // By getSamplerIndex, 0 until a texture first uses that sampler.
        std::array<unsigned int, GPU_SAMPLER_COUNT> m_samplers{};

        // Oldest first; frames rise.
        std::vector<GpuFrameFence> m_frameFences;
        std::uint64_t m_completedFrame = 0;
        Window* m_window = nullptr;
#if defined(TE_PROFILE_ENABLED)
        // Opened by openPassScope and closed by closePassScope. Passes never nest.
        std::optional<::tracy::GpuCtxScope> m_passZone;
#endif

    public:
        GlRenderDevice() = default;

        ~GlRenderDevice() override;

        GlRenderDevice(const GlRenderDevice&) = delete;

        GlRenderDevice& operator=(const GlRenderDevice&) = delete;

        GlRenderDevice(GlRenderDevice&&) = delete;

        GlRenderDevice& operator=(GlRenderDevice&&) = delete;

#pragma region Buffers
        std::error_code createBuffer(const BufferDescription& description, BufferHandle& out) override;

        void updateBuffer(BufferHandle buffer, std::size_t offset, std::span<const std::byte> data) override;

        void readBuffer(BufferHandle buffer, std::size_t offset, std::span<std::byte> out) const override;

        void destroyBuffer(BufferHandle buffer) override;
#pragma endregion

#pragma region Textures
        bool supportsSampleCount(GpuTextureFormat format, int samples) const override;

        std::error_code createTexture(const TextureDescription& description, TextureHandle& out) override;

        void updateTexture(TextureHandle texture, std::uint32_t level, std::span<const std::byte> data) override;

        void generateMipmaps(TextureHandle texture) override;

        void makeTextureResident(TextureHandle texture) override;

        void setTextureSampler(TextureHandle texture, const GpuSampler& sampler) override;

        std::uint64_t getBindlessHandle(TextureHandle texture) const override;

        std::uint64_t getNativeTexture(TextureHandle texture) const override;

        void readTexture(TextureHandle handle, std::uint32_t level, std::uint32_t face, std::span<std::byte> out) const override;

        void destroyTexture(TextureHandle handle) override;
#pragma endregion

#pragma region Programs
        std::error_code createProgram(const ProgramDescription& description, ProgramHandle& out) override;

        void destroyProgram(ProgramHandle program) override;
#pragma endregion

#pragma region Pipelines
        std::error_code createPipeline(const PipelineDescription& description, PipelineHandle& out) override;

        void destroyPipeline(PipelineHandle pipeline) override;
#pragma endregion

#pragma region Render targets
        std::error_code createRenderTarget(const RenderTargetDescription& description, RenderTargetHandle& out) override;

        void destroyRenderTarget(RenderTargetHandle target) override;
#pragma endregion

#pragma region Passes
        void beginRenderPass(const RenderPassDescription& description) override;

        void endRenderPass() override;

        void beginComputePass(const ComputePassDescription& description) override;

        void dispatch(ProgramHandle program, std::uint32_t groupsX, std::uint32_t groupsY, std::uint32_t groupsZ) override;

        void memoryBarrier() override;

        void endComputePass() override;
#pragma endregion

#pragma region Drawing
        void bindPipeline(PipelineHandle pipeline) override;

        void bindVertexBuffer(std::uint32_t binding, BufferHandle buffer, std::size_t offset) override;

        void bindIndexBuffer(BufferHandle buffer) override;

        void bindStorageBuffer(std::uint32_t binding, BufferHandle buffer, std::size_t offset, std::size_t size) override;

        void bindUniformBuffer(std::uint32_t binding, BufferHandle buffer, std::size_t offset, std::size_t size) override;

        void draw(std::uint32_t vertexCount, std::uint32_t firstVertex) override;

        void drawIndexed(std::uint32_t indexCount, std::uint32_t firstIndex, std::int32_t baseVertex) override;

        void drawIndexedIndirect(BufferHandle commands, std::size_t offset, std::uint32_t drawCount) override;
#pragma endregion

#pragma region Frames
        void signalFrame(std::uint64_t frame) override;

        std::uint64_t getCompletedFrame() override;

        void setVSync(bool enabled) override;

        void present() override;
#pragma endregion

#pragma region Lifetime
        std::error_code start(Window& window) override;

        std::size_t getLiveObjectCount() const override;

        void shutdown() override;
#pragma endregion

    private:
        void bindBufferRange(unsigned int target, std::uint32_t binding, BufferHandle buffer, std::size_t offset, std::size_t size, std::string_view caller);

        void openPassScope(std::string_view name, const GpuZoneSite* gpuZone);

        void closePassScope();

        void dropOlderErrors(std::string_view caller) const;

        std::error_code checkStorage(std::string_view kind, std::string_view debugName) const;

        unsigned int acquireSampler(const GpuSampler& sampler);

        void deleteTexture(const GpuTexture& texture) const;

        unsigned int getGlTextureFormat(GpuTextureFormat format) const;

        unsigned int getGlTextureTarget(GpuTextureType type, int samples) const;

        int getGlTextureWrap(GpuTextureWrap wrap) const;

        bool compileShader(unsigned int shader, std::string_view source, const char* stage) const;

        // The caller still owns the shaders, whether or not the link succeeds.
        std::error_code linkProgram(std::span<const unsigned int> shaders, unsigned int& out) const;
    };
}
