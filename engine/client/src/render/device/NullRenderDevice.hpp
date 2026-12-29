#pragma once

#include <render/device/IRenderDevice.hpp>
#include <render/device/RenderHandle.hpp>
#include <render/device/RenderObjects.hpp>
#include <render/device/buffer/Buffer.hpp>
#include <render/device/pass/ComputePass.hpp>
#include <render/device/pass/RenderPass.hpp>
#include <render/device/pipeline/Pipeline.hpp>
#include <render/device/program/Program.hpp>
#include <render/device/target/RenderTarget.hpp>
#include <render/device/texture/Texture.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <system_error>

namespace TechEngine {
    class Window;

    class NullRenderDevice final : public IRenderDevice {
    private:
        RenderObjects m_objects;
        std::uint64_t m_completedFrame = 0;
        unsigned int m_nextNativeTexture = 1;
        std::uint64_t m_nextBindlessHandle = 1;
        std::size_t m_pixelUploadCount = 0;
        std::chrono::steady_clock::time_point m_lastPresent;
        Window* m_window = nullptr;

        std::error_code m_nextBufferError;
        std::error_code m_nextTextureError;

    public:
        NullRenderDevice() = default;

        ~NullRenderDevice() override;

        NullRenderDevice(const NullRenderDevice&) = delete;

        NullRenderDevice& operator=(const NullRenderDevice&) = delete;

        NullRenderDevice(NullRenderDevice&&) = delete;

        NullRenderDevice& operator=(NullRenderDevice&&) = delete;

#pragma region Buffers
        std::error_code createBuffer(const BufferDescription& description, BufferHandle& out) override;

        void updateBuffer(BufferHandle buffer, std::size_t offset, std::span<const std::byte> data) override;

        void readBuffer(BufferHandle buffer, std::size_t offset, std::span<std::byte> out) const override;

        void destroyBuffer(BufferHandle buffer) override;

        // The next createBuffer with a valid description creates nothing and returns `error`, once.
        void failNextBuffer(std::error_code error);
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

        // The next createTexture with a valid description creates nothing and returns `error`, once.
        void failNextTexture(std::error_code error);

        // The accepted updateTexture calls, one per level.
        std::size_t getPixelUploadCount() const;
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
    };
}
