#pragma once

#include <render/device/RenderHandle.hpp>
#include <render/device/buffer/Buffer.hpp>
#include <render/device/pass/ComputePass.hpp>
#include <render/device/pass/RenderPass.hpp>
#include <render/device/pipeline/Pipeline.hpp>
#include <render/device/program/Program.hpp>
#include <render/device/target/RenderTarget.hpp>
#include <render/device/texture/Texture.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <system_error>

namespace TechEngine {
    class Window;

    class IRenderDevice {
    public:
        virtual ~IRenderDevice() = default;

#pragma region Buffers
        virtual std::error_code createBuffer(const BufferDescription& description, BufferHandle& out) = 0;

        virtual void updateBuffer(BufferHandle buffer, std::size_t offset, std::span<const std::byte> data) = 0;

        // Blocks until the GPU has finished with the buffer.
        virtual void readBuffer(BufferHandle buffer, std::size_t offset, std::span<std::byte> out) const = 0;

        virtual void destroyBuffer(BufferHandle buffer) = 0;
#pragma endregion

#pragma region Textures
        virtual bool supportsSampleCount(GpuTextureFormat format, int samples) const = 0;

        virtual std::error_code createTexture(const TextureDescription& description, TextureHandle& out) = 0;

        // A cube's data holds all six faces of the level, in GL's order: +X, -X, +Y, -Y, +Z, -Z.
        virtual void updateTexture(TextureHandle texture, std::uint32_t level, std::span<const std::byte> data) = 0;

        // Overwrites every level after 0 with a box-filtered copy of level 0. A cube filters each face on its own, so the seams do not blend.
        virtual void generateMipmaps(TextureHandle texture) = 0;

        virtual void makeTextureResident(TextureHandle texture) = 0;

        // A resident texture stays resident, and getBindlessHandle then answers with the new sampler's handle. The pixels are not touched.
        virtual void setTextureSampler(TextureHandle texture, const GpuSampler& sampler) = 0;

        // The handle for the texture's current sampler, 0 until makeTextureResident.
        virtual std::uint64_t getBindlessHandle(TextureHandle texture) const = 0;

        // For a backend outside the device, such as ImGui's, that binds the texture itself.
        virtual std::uint64_t getNativeTexture(TextureHandle texture) const = 0;

        virtual void readTexture(TextureHandle handle, std::uint32_t level, std::uint32_t face, std::span<std::byte> out) const = 0;

        virtual void destroyTexture(TextureHandle handle) = 0;
#pragma endregion

#pragma region Programs
        virtual std::error_code createProgram(const ProgramDescription& description, ProgramHandle& out) = 0;

        virtual void destroyProgram(ProgramHandle program) = 0;
#pragma endregion

#pragma region Pipelines
        virtual std::error_code createPipeline(const PipelineDescription& description, PipelineHandle& out) = 0;

        virtual void destroyPipeline(PipelineHandle pipeline) = 0;
#pragma endregion

#pragma region Render targets
        virtual std::error_code createRenderTarget(const RenderTargetDescription& description, RenderTargetHandle& out) = 0;

        virtual void destroyRenderTarget(RenderTargetHandle target) = 0;
#pragma endregion

#pragma region Passes
        virtual void beginRenderPass(const RenderPassDescription& description) = 0;

        virtual void endRenderPass() = 0;

        virtual void beginComputePass(const ComputePassDescription& description) = 0;

        virtual void dispatch(ProgramHandle program, std::uint32_t groupsX, std::uint32_t groupsY, std::uint32_t groupsZ) = 0;

        // endComputePass does not issue it. Without it, a later dispatch, draw or readBuffer may miss what the pass wrote.
        virtual void memoryBarrier() = 0;

        virtual void endComputePass() = 0;
#pragma endregion

#pragma region Drawing
        virtual void bindPipeline(PipelineHandle pipeline) = 0;

        virtual void bindVertexBuffer(std::uint32_t binding, BufferHandle buffer, std::size_t offset) = 0;

        virtual void bindIndexBuffer(BufferHandle buffer) = 0;

        virtual void bindStorageBuffer(std::uint32_t binding, BufferHandle buffer, std::size_t offset, std::size_t size) = 0;

        virtual void bindUniformBuffer(std::uint32_t binding, BufferHandle buffer, std::size_t offset, std::size_t size) = 0;

        virtual void draw(std::uint32_t vertexCount, std::uint32_t firstVertex) = 0;

        virtual void drawIndexed(std::uint32_t indexCount, std::uint32_t firstIndex, std::int32_t baseVertex) = 0;

        // Reads drawCount IndexedIndirectCommand records from commands, starting at offset bytes.
        virtual void drawIndexedIndirect(BufferHandle commands, std::size_t offset, std::uint32_t drawCount) = 0;
#pragma endregion

#pragma region Frames
        // Call after the frame's last draw and before present: a zero-timeout poll never sees a fence that was not flushed.
        virtual void signalFrame(std::uint64_t frame) = 0;

        // 0 until the first signalled frame finishes. Polls without waiting.
        virtual std::uint64_t getCompletedFrame() = 0;

        virtual void setVSync(bool enabled) = 0;

        virtual void present() = 0;
#pragma endregion

#pragma region Lifetime
        virtual std::error_code start(Window& window) = 0;

        virtual std::size_t getLiveObjectCount() const = 0;

        // Also releases the window's context, if start claimed it.
        virtual void shutdown() = 0;
#pragma endregion
    };
}
