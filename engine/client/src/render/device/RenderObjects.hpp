#pragma once

#include <render/device/RenderExtent.hpp>
#include <render/device/RenderHandle.hpp>
#include <render/device/RenderSlots.hpp>
#include <render/device/buffer/Buffer.hpp>
#include <render/device/pass/RenderPass.hpp>
#include <render/device/pipeline/Pipeline.hpp>
#include <render/device/pipeline/VertexLayout.hpp>
#include <render/device/program/Program.hpp>
#include <render/device/target/RenderTarget.hpp>
#include <render/device/texture/Texture.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <system_error>

namespace TechEngine {
    struct RenderTargetAttachments {
        const GpuTexture* color = nullptr;
        const GpuTexture* depth = nullptr;
        RenderExtent extent;
    };

    enum class OpenPass : std::uint8_t { None, Render, Compute };

    // A find that returns null has already fired its check, so the caller only returns.
    class RenderObjects {
    private:
        RenderSlots<BufferHandle, GpuBuffer> m_buffers;
        RenderSlots<TextureHandle, GpuTexture> m_textures;
        RenderSlots<ProgramHandle, GpuProgram> m_programs;
        RenderSlots<PipelineHandle, GpuPipeline> m_pipelines;
        RenderSlots<RenderTargetHandle, GpuRenderTarget> m_renderTargets;
        PipelineHandle m_boundPipeline;
        BufferHandle m_boundIndexBuffer;
        OpenPass m_openPass = OpenPass::None;

    public:
#pragma region Buffers
        std::error_code checkBuffer(const BufferDescription& description) const;

        BufferHandle addBuffer(const GpuBuffer& buffer);

        const GpuBuffer* findBuffer(BufferHandle buffer, std::string_view caller) const;

        const GpuBuffer* findBufferToUpdate(BufferHandle buffer, std::size_t offset, std::size_t size) const;

        void removeBuffer(BufferHandle buffer);
#pragma endregion

#pragma region Textures
        std::error_code checkTexture(const TextureDescription& description, bool samplesSupported) const;

        TextureHandle addTexture(const GpuTexture& texture);

        GpuTexture* findTexture(TextureHandle texture, std::string_view caller);

        const GpuTexture* findTexture(TextureHandle texture, std::string_view caller) const;

        const GpuTexture* findTextureToUpdate(TextureHandle texture, std::uint32_t level, std::size_t size) const;

        const GpuTexture* findTextureToGenerateMipmaps(TextureHandle texture) const;

        GpuTexture* findTextureToMakeResident(TextureHandle texture);

        GpuTexture* findTextureToSetSampler(TextureHandle texture);

        const GpuTexture* findTextureToRead(TextureHandle texture, std::uint32_t level, std::uint32_t face, std::size_t size) const;

        void removeTexture(TextureHandle texture);
#pragma endregion

#pragma region Programs
        std::error_code checkProgram(const ProgramDescription& description) const;

        ProgramHandle addProgram(const GpuProgram& program);

        const GpuProgram* findProgram(ProgramHandle program, std::string_view caller) const;

        void removeProgram(ProgramHandle program);
#pragma endregion

#pragma region Pipelines
        std::error_code checkPipeline(const PipelineDescription& description, std::array<std::uint32_t, MAX_VERTEX_BINDINGS>& strides) const;

        PipelineHandle addPipeline(const GpuPipeline& pipeline);

        const GpuPipeline* findPipeline(PipelineHandle pipeline, std::string_view caller) const;

        void removePipeline(PipelineHandle pipeline);
#pragma endregion

#pragma region Render targets
        std::error_code checkRenderTarget(const RenderTargetDescription& description, RenderTargetAttachments& out) const;

        RenderTargetHandle addRenderTarget(const GpuRenderTarget& target);

        const GpuRenderTarget* findRenderTarget(RenderTargetHandle target, std::string_view caller) const;

        void removeRenderTarget(RenderTargetHandle target);
#pragma endregion

#pragma region Passes
        // target is null for the window.
        bool beginRenderPass(const RenderPassDescription& description, const GpuRenderTarget*& target);

        bool endRenderPass();

        bool beginComputePass();

        bool isInComputePass(std::string_view caller) const;

        const GpuProgram* findProgramToDispatch(ProgramHandle program, std::uint32_t groupsX, std::uint32_t groupsY, std::uint32_t groupsZ) const;

        bool endComputePass();
#pragma endregion

#pragma region Drawing
        const GpuPipeline* bindPipeline(PipelineHandle pipeline);

        const GpuPipeline* findBoundPipeline(std::string_view caller) const;

        const GpuBuffer* findVertexBuffer(const GpuPipeline& pipeline, std::uint32_t binding, BufferHandle buffer, std::size_t offset) const;

        const GpuBuffer* bindIndexBuffer(BufferHandle buffer);

        bool hasIndexBuffer(std::string_view caller) const;

        const GpuBuffer* findBufferRange(BufferHandle buffer, std::size_t offset, std::size_t size, std::string_view caller) const;

        const GpuBuffer* findIndirectCommands(BufferHandle commands, std::size_t offset, std::uint32_t drawCount) const;
#pragma endregion

#pragma region Lifetime
        std::size_t getLiveObjectCount() const;

        template<typename BufferVisit, typename TextureVisit, typename ProgramVisit, typename PipelineVisit, typename TargetVisit>
        void destroyAll(BufferVisit&& buffers, TextureVisit&& textures, ProgramVisit&& programs, PipelineVisit&& pipelines, TargetVisit&& targets) {
            m_buffers.destroyAll(buffers);
            m_textures.destroyAll(textures);
            m_programs.destroyAll(programs);
            m_pipelines.destroyAll(pipelines);
            m_renderTargets.destroyAll(targets);
            m_boundPipeline = {};
            m_boundIndexBuffer = {};
            m_openPass = OpenPass::None;
        }
#pragma endregion

    private:
        const GpuTexture* findSingleSampledTexture(TextureHandle texture, std::string_view caller) const;

        bool isKnownFormat(GpuTextureFormat format) const;

        bool isAssetFormat(GpuTextureFormat format) const;
    };
}
