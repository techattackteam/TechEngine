#include <TechEngine/base/diagnostics/Assert.hpp>
#include <TechEngine/client/ClientError.hpp>

#include <render/device/RenderObjects.hpp>
#include <render/device/draw/IndexedIndirectCommand.hpp>
#include <render/device/pass/ComputePass.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <system_error>

namespace TechEngine {
#pragma region Buffers
    std::error_code RenderObjects::checkBuffer(const BufferDescription& description) const {
        if (description.size == 0 || (description.usage == BufferUsage::Static && description.initialData.empty()) || (!description.initialData.empty() && description.initialData.size() != description.size)) {
            return ClientError::InvalidRenderDescription;
        }
        return {};
    }

    BufferHandle RenderObjects::addBuffer(const GpuBuffer& buffer) {
        return m_buffers.create(buffer);
    }

    const GpuBuffer* RenderObjects::findBuffer(const BufferHandle buffer, const std::string_view caller) const {
        const GpuBuffer* gpuBuffer = m_buffers.find(buffer);
        TE_CHECK(gpuBuffer != nullptr, "RenderDevice::{0} called with a stale or invalid buffer handle", caller);
        return gpuBuffer;
    }

    const GpuBuffer* RenderObjects::findBufferToUpdate(const BufferHandle buffer, const std::size_t offset, const std::size_t size) const {
        const GpuBuffer* gpuBuffer = findBuffer(buffer, "updateBuffer");
        if (gpuBuffer == nullptr) {
            return nullptr;
        }
        const bool dynamic = gpuBuffer->usage == BufferUsage::Dynamic;
        const bool inBounds = offset <= gpuBuffer->size && size <= gpuBuffer->size - offset;

        TE_CHECK(dynamic, "RenderDevice::updateBuffer called on a non-dynamic buffer");
        TE_CHECK(inBounds, "RenderDevice::updateBuffer called with an out-of-bounds range");
        if (!dynamic || !inBounds) {
            return nullptr;
        }
        return gpuBuffer;
    }

    void RenderObjects::removeBuffer(const BufferHandle buffer) {
        m_buffers.destroy(buffer);
    }
#pragma endregion

#pragma region Textures
    std::error_code RenderObjects::checkTexture(const TextureDescription& description, const bool samplesSupported) const {
        if (description.width <= 0 || description.height <= 0 || description.mipLevels < 1) {
            return ClientError::InvalidRenderDescription;
        }

        if (description.type == GpuTextureType::Cube && description.width != description.height) {
            return ClientError::InvalidRenderDescription;
        }

        if (!isKnownFormat(description.format)) {
            return ClientError::InvalidRenderDescription;
        }

        const bool allowedCount = description.samples == 1 || description.samples == 2 || description.samples == 4 || description.samples == 8;
        if (!allowedCount || !samplesSupported) {
            return ClientError::InvalidRenderDescription;
        }

        const bool singleSampleOnly = description.type == GpuTextureType::Cube || description.mipLevels > 1 || isAssetFormat(description.format);
        if (description.samples > 1 && singleSampleOnly) {
            return ClientError::InvalidRenderDescription;
        }

        return {};
    }

    TextureHandle RenderObjects::addTexture(const GpuTexture& texture) {
        return m_textures.create(texture);
    }

    GpuTexture* RenderObjects::findTexture(const TextureHandle texture, const std::string_view caller) {
        GpuTexture* gpuTexture = m_textures.find(texture);
        TE_CHECK(gpuTexture != nullptr, "RenderDevice::{0} called with a stale or invalid handle", caller);
        return gpuTexture;
    }

    const GpuTexture* RenderObjects::findTexture(const TextureHandle texture, const std::string_view caller) const {
        const GpuTexture* gpuTexture = m_textures.find(texture);
        TE_CHECK(gpuTexture != nullptr, "RenderDevice::{0} called with a stale or invalid handle", caller);
        return gpuTexture;
    }

    const GpuTexture* RenderObjects::findTextureToUpdate(const TextureHandle texture, const std::uint32_t level, const std::size_t size) const {
        const GpuTexture* gpuTexture = findTexture(texture, "updateTexture");
        if (gpuTexture == nullptr) {
            return nullptr;
        }

        const bool levelInBounds = level < static_cast<std::uint32_t>(gpuTexture->mipLevels);
        TE_CHECK(levelInBounds, "RenderDevice::updateTexture called with a mip level outside the texture");
        if (!levelInBounds) {
            return nullptr;
        }

        const bool assetFormat = isAssetFormat(gpuTexture->format);
        TE_CHECK(assetFormat, "RenderDevice::updateTexture called with a non-asset texture format");
        if (!assetFormat) {
            return nullptr;
        }

        const RenderExtent levelExtent = getLevelExtent(gpuTexture->extent, level);
        const std::size_t levelWidth = static_cast<std::size_t>(levelExtent.width);
        const std::size_t levelHeight = static_cast<std::size_t>(levelExtent.height);
        std::size_t faceBytes = 0;
        if (gpuTexture->format == GpuTextureFormat::Rgb9E5) {
            faceBytes = levelWidth * levelHeight * 4;
        } else {
            const std::size_t blockWidth = (levelWidth - 1) / 4 + 1;
            const std::size_t blockHeight = (levelHeight - 1) / 4 + 1;
            faceBytes = blockWidth * blockHeight * 16;
        }
        const std::size_t expectedBytes = faceBytes * getFaceCount(gpuTexture->type);
        const bool sized = size == expectedBytes;
        TE_CHECK(sized, "RenderDevice::updateTexture needs {0} bytes for this mip level, got {1}", expectedBytes, size);
        if (!sized) {
            return nullptr;
        }
        return gpuTexture;
    }

    const GpuTexture* RenderObjects::findTextureToGenerateMipmaps(const TextureHandle texture) const {
        return findSingleSampledTexture(texture, "generateMipmaps");
    }

    GpuTexture* RenderObjects::findTextureToMakeResident(const TextureHandle texture) {
        GpuTexture* gpuTexture = findTexture(texture, "makeTextureResident");
        if (gpuTexture == nullptr) {
            return nullptr;
        }
        const bool resident = gpuTexture->bindlessHandles[getSamplerIndex(gpuTexture->sampler)] != 0;
        TE_CHECK(!resident, "RenderDevice::makeTextureResident called on a texture that is already resident");
        if (resident) {
            return nullptr;
        }
        return gpuTexture;
    }

    GpuTexture* RenderObjects::findTextureToSetSampler(const TextureHandle texture) {
        return const_cast<GpuTexture*>(findSingleSampledTexture(texture, "setTextureSampler"));
    }

    const GpuTexture* RenderObjects::findTextureToRead(const TextureHandle texture, const std::uint32_t level, const std::uint32_t face, const std::size_t size) const {
        const GpuTexture* gpuTexture = findSingleSampledTexture(texture, "readTexture");
        if (gpuTexture == nullptr) {
            return nullptr;
        }

        const bool levelInBounds = level < static_cast<std::uint32_t>(gpuTexture->mipLevels);
        TE_CHECK(levelInBounds, "RenderDevice::readTexture called with a mip level outside the texture");
        if (!levelInBounds) {
            return nullptr;
        }

        const bool faceInBounds = face < getFaceCount(gpuTexture->type);
        TE_CHECK(faceInBounds, "RenderDevice::readTexture called with a face outside the texture");
        if (!faceInBounds) {
            return nullptr;
        }

        const std::size_t bytesPerPixel = getReadBytesPerPixel(gpuTexture->format);
        TE_CHECK(bytesPerPixel != 0, "RenderDevice::readTexture cannot read a compressed or packed texture");
        if (bytesPerPixel == 0) {
            return nullptr;
        }

        const RenderExtent levelExtent = getLevelExtent(gpuTexture->extent, level);
        const std::size_t expected = static_cast<std::size_t>(levelExtent.width) * static_cast<std::size_t>(levelExtent.height) * bytesPerPixel;
        const bool sized = size == expected;
        TE_CHECK(sized, "RenderDevice::readTexture needs {0} bytes for this level, got {1}", expected, size);
        if (!sized) {
            return nullptr;
        }
        return gpuTexture;
    }

    void RenderObjects::removeTexture(const TextureHandle texture) {
        m_textures.destroy(texture);
    }

    const GpuTexture* RenderObjects::findSingleSampledTexture(const TextureHandle texture, const std::string_view caller) const {
        const GpuTexture* gpuTexture = findTexture(texture, caller);
        if (gpuTexture == nullptr) {
            return nullptr;
        }
        const bool hasSamples = gpuTexture->samples > 1;
        TE_CHECK(!hasSamples, "RenderDevice::{0} called on a multisampled texture", caller);
        return hasSamples ? nullptr : gpuTexture;
    }

    bool RenderObjects::isKnownFormat(const GpuTextureFormat format) const {
        switch (format) {
            case GpuTextureFormat::Rgba8:
            case GpuTextureFormat::Rgba16F:
            case GpuTextureFormat::Depth32F:
            case GpuTextureFormat::Bc7Srgb:
            case GpuTextureFormat::Bc7Unorm:
            case GpuTextureFormat::Bc5Unorm:
            case GpuTextureFormat::Rgb9E5:
                return true;
        }
        return false;
    }

    bool RenderObjects::isAssetFormat(const GpuTextureFormat format) const {
        return format == GpuTextureFormat::Bc7Srgb || format == GpuTextureFormat::Bc7Unorm || format == GpuTextureFormat::Bc5Unorm || format == GpuTextureFormat::Rgb9E5;
    }
#pragma endregion

#pragma region Programs
    std::error_code RenderObjects::checkProgram(const ProgramDescription& description) const {
        const bool isGraphics = !description.vertexSource.empty() && !description.fragmentSource.empty() && description.computeSource.empty();
        const bool isCompute = description.vertexSource.empty() && description.fragmentSource.empty() && !description.computeSource.empty();
        if (!isGraphics && !isCompute) {
            return ClientError::InvalidRenderDescription;
        }
        return {};
    }

    ProgramHandle RenderObjects::addProgram(const GpuProgram& program) {
        return m_programs.create(program);
    }

    const GpuProgram* RenderObjects::findProgram(const ProgramHandle program, const std::string_view caller) const {
        const GpuProgram* gpuProgram = m_programs.find(program);
        TE_CHECK(gpuProgram != nullptr, "RenderDevice::{0} called with a stale or invalid handle", caller);
        return gpuProgram;
    }

    void RenderObjects::removeProgram(const ProgramHandle program) {
        m_programs.destroy(program);
    }
#pragma endregion

#pragma region Pipelines
    std::error_code RenderObjects::checkPipeline(const PipelineDescription& description, std::array<std::uint32_t, MAX_VERTEX_BINDINGS>& strides) const {
        const GpuProgram* program = m_programs.find(description.program);
        if (program == nullptr || program->isCompute) {
            return ClientError::InvalidRenderDescription;
        }

        strides = {};
        for (const VertexBinding& binding: description.vertexLayout.bindings) {
            if (binding.binding >= MAX_VERTEX_BINDINGS) {
                return ClientError::InvalidRenderDescription;
            }
            strides[binding.binding] = binding.stride;
        }

        for (const VertexAttribute& attribute: description.vertexLayout.attributes) {
            bool declared = false;
            for (const VertexBinding& binding: description.vertexLayout.bindings) {
                if (binding.binding == attribute.binding) {
                    declared = true;
                    break;
                }
            }
            if (!declared || attribute.binding >= MAX_VERTEX_BINDINGS) {
                return ClientError::InvalidRenderDescription;
            }
        }
        return {};
    }

    PipelineHandle RenderObjects::addPipeline(const GpuPipeline& pipeline) {
        return m_pipelines.create(pipeline);
    }

    const GpuPipeline* RenderObjects::findPipeline(const PipelineHandle pipeline, const std::string_view caller) const {
        const GpuPipeline* gpuPipeline = m_pipelines.find(pipeline);
        TE_CHECK(gpuPipeline != nullptr, "RenderDevice::{0} called with a stale or invalid handle", caller);
        return gpuPipeline;
    }

    void RenderObjects::removePipeline(const PipelineHandle pipeline) {
        m_pipelines.destroy(pipeline);
    }
#pragma endregion

#pragma region Render targets
    std::error_code RenderObjects::checkRenderTarget(const RenderTargetDescription& description, RenderTargetAttachments& out) const {
        const GpuTexture* colorTexture = m_textures.find(description.color);
        if (colorTexture == nullptr) {
            return ClientError::InvalidRenderDescription;
        }

        const GpuTexture* depthTexture = nullptr;
        if (description.depth.valid()) {
            depthTexture = m_textures.find(description.depth);
            if (depthTexture == nullptr) {
                return ClientError::InvalidRenderDescription;
            }
        }

        const bool colorRenderable = colorTexture->format == GpuTextureFormat::Rgba8 || colorTexture->format == GpuTextureFormat::Rgba16F;
        if (!colorRenderable || (depthTexture && depthTexture->format != GpuTextureFormat::Depth32F)) {
            return ClientError::InvalidRenderDescription;
        }

        if (description.colorLevel >= static_cast<std::uint32_t>(colorTexture->mipLevels)) {
            return ClientError::InvalidRenderDescription;
        }
        if (description.colorFace >= getFaceCount(colorTexture->type)) {
            return ClientError::InvalidRenderDescription;
        }
        if (depthTexture && depthTexture->type != GpuTextureType::Texture2D) {
            return ClientError::InvalidRenderDescription;
        }
        const RenderExtent colorExtent = getLevelExtent(colorTexture->extent, description.colorLevel);
        if (depthTexture && (colorExtent.width != depthTexture->extent.width || colorExtent.height != depthTexture->extent.height)) {
            return ClientError::InvalidRenderDescription;
        }

        if (depthTexture && depthTexture->samples != colorTexture->samples) {
            return ClientError::InvalidRenderDescription;
        }

        out = RenderTargetAttachments{colorTexture, depthTexture, colorExtent};
        return {};
    }

    RenderTargetHandle RenderObjects::addRenderTarget(const GpuRenderTarget& target) {
        return m_renderTargets.create(target);
    }

    const GpuRenderTarget* RenderObjects::findRenderTarget(const RenderTargetHandle target, const std::string_view caller) const {
        const GpuRenderTarget* gpuRenderTarget = m_renderTargets.find(target);
        TE_CHECK(gpuRenderTarget != nullptr, "RenderDevice::{0} called with a stale or invalid handle", caller);
        return gpuRenderTarget;
    }

    void RenderObjects::removeRenderTarget(const RenderTargetHandle target) {
        m_renderTargets.destroy(target);
    }
#pragma endregion

#pragma region Passes
    bool RenderObjects::beginRenderPass(const RenderPassDescription& description, const GpuRenderTarget*& target) {
        TE_CHECK(m_openPass == OpenPass::None, "RenderDevice::beginRenderPass called while a pass is already open");
        if (m_openPass != OpenPass::None) {
            return false;
        }
        const RenderExtent extent = description.extent;
        const bool positive = extent.width >= 0 && extent.height >= 0;
        TE_CHECK(positive, "RenderDevice::beginRenderPass called with a negative extent {0}x{1}", extent.width, extent.height);
        if (!positive) {
            return false;
        }

        const GpuRenderTarget* renderTarget = nullptr;
        if (description.target.valid()) {
            renderTarget = m_renderTargets.find(description.target);
            TE_CHECK(renderTarget != nullptr, "RenderDevice::beginRenderPass called with a stale render target");
            if (renderTarget == nullptr) {
                return false;
            }

            const bool colorAlive = m_textures.find(renderTarget->color) != nullptr;
            const bool depthAlive = !renderTarget->depth.valid() || m_textures.find(renderTarget->depth) != nullptr;
            TE_CHECK(colorAlive && depthAlive, "RenderDevice::beginRenderPass called with a render target whose colour or depth texture was destroyed");
            if (!colorAlive || !depthAlive) {
                return false;
            }

            const bool fits = extent.width <= renderTarget->extent.width && extent.height <= renderTarget->extent.height;
            TE_CHECK(fits, "RenderDevice::beginRenderPass extent {0}x{1} exceeds its {2}x{3} target", extent.width, extent.height, renderTarget->extent.width, renderTarget->extent.height);
            if (!fits) {
                return false;
            }
        }

        m_boundPipeline = {};
        m_boundIndexBuffer = {};
        m_openPass = OpenPass::Render;
        target = renderTarget;
        return true;
    }

    bool RenderObjects::endRenderPass() {
        TE_CHECK(m_openPass == OpenPass::Render, "RenderDevice::endRenderPass called while no render pass is open");
        if (m_openPass != OpenPass::Render) {
            return false;
        }
        m_openPass = OpenPass::None;
        return true;
    }

    bool RenderObjects::beginComputePass() {
        TE_CHECK(m_openPass == OpenPass::None, "RenderDevice::beginComputePass called while a pass is already open");
        if (m_openPass != OpenPass::None) {
            return false;
        }
        m_openPass = OpenPass::Compute;
        return true;
    }

    bool RenderObjects::isInComputePass(const std::string_view caller) const {
        const bool inCompute = m_openPass == OpenPass::Compute;
        TE_CHECK(inCompute, "RenderDevice::{0} called while no compute pass is open", caller);
        return inCompute;
    }

    const GpuProgram* RenderObjects::findProgramToDispatch(const ProgramHandle program, const std::uint32_t groupsX, const std::uint32_t groupsY, const std::uint32_t groupsZ) const {
        if (!isInComputePass("dispatch")) {
            return nullptr;
        }
        const GpuProgram* gpuProgram = findProgram(program, "dispatch");
        if (gpuProgram == nullptr) {
            return nullptr;
        }
        const bool compute = gpuProgram->isCompute;
        TE_CHECK(compute, "RenderDevice::dispatch called with a program that is not a compute program");
        if (!compute) {
            return nullptr;
        }
        const bool validCounts = groupsX > 0 && groupsY > 0 && groupsZ > 0 && groupsX <= MAX_DISPATCH_GROUPS && groupsY <= MAX_DISPATCH_GROUPS && groupsZ <= MAX_DISPATCH_GROUPS;
        TE_CHECK(validCounts, "RenderDevice::dispatch called with invalid group counts {0}x{1}x{2}", groupsX, groupsY, groupsZ);
        if (!validCounts) {
            return nullptr;
        }
        return gpuProgram;
    }

    bool RenderObjects::endComputePass() {
        if (!isInComputePass("endComputePass")) {
            return false;
        }
        m_openPass = OpenPass::None;
        return true;
    }
#pragma endregion

#pragma region Drawing
    const GpuPipeline* RenderObjects::bindPipeline(const PipelineHandle pipeline) {
        TE_CHECK(m_openPass == OpenPass::Render, "RenderDevice::bindPipeline called while no render pass is open");
        if (m_openPass != OpenPass::Render) {
            return nullptr;
        }
        const GpuPipeline* gpuPipeline = findPipeline(pipeline, "bindPipeline");
        if (gpuPipeline == nullptr) {
            return nullptr;
        }
        const bool programAlive = m_programs.find(gpuPipeline->program) != nullptr;
        TE_CHECK(programAlive, "RenderDevice::bindPipeline called with a pipeline whose program was destroyed");
        if (!programAlive) {
            return nullptr;
        }
        m_boundPipeline = pipeline;
        m_boundIndexBuffer = {};
        return gpuPipeline;
    }

    const GpuPipeline* RenderObjects::findBoundPipeline(const std::string_view caller) const {
        TE_CHECK(m_openPass == OpenPass::Render, "RenderDevice::{0} called while no render pass is open", caller);
        if (m_openPass != OpenPass::Render) {
            return nullptr;
        }
        const GpuPipeline* gpuPipeline = m_pipelines.find(m_boundPipeline);
        TE_CHECK(gpuPipeline != nullptr, "RenderDevice::{0} called with no live pipeline bound", caller);
        return gpuPipeline;
    }

    const GpuBuffer* RenderObjects::findVertexBuffer(const GpuPipeline& pipeline, const std::uint32_t binding, const BufferHandle buffer, const std::size_t offset) const {
        const bool declared = binding < MAX_VERTEX_BINDINGS && pipeline.strides[binding] > 0;
        TE_CHECK(declared, "RenderDevice::bindVertexBuffer binding {0} is not declared by the bound pipeline", binding);
        if (!declared) {
            return nullptr;
        }
        const GpuBuffer* gpuBuffer = findBuffer(buffer, "bindVertexBuffer");
        if (gpuBuffer == nullptr) {
            return nullptr;
        }
        const bool inBounds = offset <= gpuBuffer->size;
        TE_CHECK(inBounds, "RenderDevice::bindVertexBuffer offset {0} is past the buffer's {1} bytes", offset, gpuBuffer->size);
        if (!inBounds) {
            return nullptr;
        }
        return gpuBuffer;
    }

    const GpuBuffer* RenderObjects::bindIndexBuffer(const BufferHandle buffer) {
        const GpuBuffer* gpuBuffer = findBuffer(buffer, "bindIndexBuffer");
        if (gpuBuffer == nullptr) {
            return nullptr;
        }
        m_boundIndexBuffer = buffer;
        return gpuBuffer;
    }

    bool RenderObjects::hasIndexBuffer(const std::string_view caller) const {
        const bool indexed = m_buffers.find(m_boundIndexBuffer) != nullptr;
        TE_CHECK(indexed, "RenderDevice::{0} called with no live index buffer bound", caller);
        return indexed;
    }

    const GpuBuffer* RenderObjects::findBufferRange(const BufferHandle buffer, const std::size_t offset, const std::size_t size, const std::string_view caller) const {
        const GpuBuffer* gpuBuffer = findBuffer(buffer, caller);
        if (gpuBuffer == nullptr) {
            return nullptr;
        }
        const bool inBounds = offset <= gpuBuffer->size && size <= gpuBuffer->size - offset;
        TE_CHECK(inBounds, "RenderDevice::{0} range {1}+{2} is past the buffer's {3} bytes", caller, offset, size, gpuBuffer->size);
        if (!inBounds) {
            return nullptr;
        }
        return gpuBuffer;
    }

    const GpuBuffer* RenderObjects::findIndirectCommands(const BufferHandle commands, const std::size_t offset, const std::uint32_t drawCount) const {
        const GpuBuffer* gpuBuffer = findBuffer(commands, "drawIndexedIndirect");
        if (gpuBuffer == nullptr) {
            return nullptr;
        }
        const bool inBounds = offset <= gpuBuffer->size && drawCount * sizeof(IndexedIndirectCommand) <= gpuBuffer->size - offset;
        TE_CHECK(inBounds, "RenderDevice::drawIndexedIndirect range {0}+{1} is past the command buffer's {2} bytes", offset, drawCount * sizeof(IndexedIndirectCommand), gpuBuffer->size);
        if (!inBounds) {
            return nullptr;
        }
        return gpuBuffer;
    }
#pragma endregion

#pragma region Lifetime
    std::size_t RenderObjects::getLiveObjectCount() const {
        return m_buffers.size() + m_textures.size() + m_programs.size() + m_pipelines.size() + m_renderTargets.size();
    }
#pragma endregion
}
