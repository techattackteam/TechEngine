#include <TechEngine/base/diagnostics/Assert.hpp>
#include <TechEngine/client/ClientError.hpp>
#include <TechEngine/platform/window/Window.hpp>

#include <render/device/NullRenderDevice.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <system_error>
#include <thread>
#include <utility>

namespace TechEngine {
    static constexpr std::chrono::nanoseconds NULL_FRAME_INTERVAL{16'666'667};

    NullRenderDevice::~NullRenderDevice() {
        TE_CHECK(getLiveObjectCount() == 0, "RenderDevice was not shutdown before destruction");
    }

#pragma region Buffers
    std::error_code NullRenderDevice::createBuffer(const BufferDescription& description, BufferHandle& out) {
        const std::error_code descriptionError = m_objects.checkBuffer(description);
        if (descriptionError) {
            return descriptionError;
        }
        const std::error_code forcedError = std::exchange(m_nextBufferError, {});
        if (forcedError) {
            return forcedError;
        }
        out = m_objects.addBuffer(GpuBuffer{0, description.size, description.usage});
        return {};
    }

    void NullRenderDevice::updateBuffer(const BufferHandle buffer, const std::size_t offset, const std::span<const std::byte> data) {
        m_objects.findBufferToUpdate(buffer, offset, data.size());
    }

    void NullRenderDevice::readBuffer(const BufferHandle buffer, const std::size_t offset, const std::span<std::byte> out) const {
        const GpuBuffer* gpuBuffer = m_objects.findBufferRange(buffer, offset, out.size(), "readBuffer");
        if (gpuBuffer == nullptr) {
            return;
        }
        std::ranges::fill(out, std::byte{0});
    }

    void NullRenderDevice::destroyBuffer(const BufferHandle buffer) {
        const GpuBuffer* gpuBuffer = m_objects.findBuffer(buffer, "destroyBuffer");
        if (gpuBuffer == nullptr) {
            return;
        }
        m_objects.removeBuffer(buffer);
    }

    void NullRenderDevice::failNextBuffer(const std::error_code error) {
        m_nextBufferError = error;
    }
#pragma endregion

#pragma region Textures
    bool NullRenderDevice::supportsSampleCount(const GpuTextureFormat, const int samples) const {
        return samples == 1 || samples == 2 || samples == 4 || samples == 8;
    }

    std::error_code NullRenderDevice::createTexture(const TextureDescription& description, TextureHandle& out) {
        const std::error_code descriptionError = m_objects.checkTexture(description, supportsSampleCount(description.format, description.samples));
        if (descriptionError) {
            return descriptionError;
        }
        const std::error_code forcedError = std::exchange(m_nextTextureError, {});
        if (forcedError) {
            return forcedError;
        }
        const unsigned int nativeName = m_nextNativeTexture++;
        out = m_objects.addTexture(GpuTexture{nativeName, {description.width, description.height}, description.format, description.type, description.mipLevels, description.samples, description.sampler});
        return {};
    }

    void NullRenderDevice::updateTexture(const TextureHandle texture, const std::uint32_t level, const std::span<const std::byte> data) {
        if (m_objects.findTextureToUpdate(texture, level, data.size()) != nullptr) {
            m_pixelUploadCount++;
        }
    }

    void NullRenderDevice::generateMipmaps(const TextureHandle texture) {
        m_objects.findTextureToGenerateMipmaps(texture);
    }

    void NullRenderDevice::makeTextureResident(const TextureHandle texture) {
        GpuTexture* gpuTexture = m_objects.findTextureToMakeResident(texture);
        if (gpuTexture == nullptr) {
            return;
        }
        gpuTexture->bindlessHandles[getSamplerIndex(gpuTexture->sampler)] = m_nextBindlessHandle++;
    }

    void NullRenderDevice::setTextureSampler(const TextureHandle texture, const GpuSampler& sampler) {
        GpuTexture* gpuTexture = m_objects.findTextureToSetSampler(texture);
        if (gpuTexture == nullptr) {
            return;
        }
        const bool isResident = gpuTexture->bindlessHandles[getSamplerIndex(gpuTexture->sampler)] != 0;
        gpuTexture->sampler = sampler;
        std::uint64_t& handle = gpuTexture->bindlessHandles[getSamplerIndex(sampler)];
        if (isResident && handle == 0) {
            handle = m_nextBindlessHandle++;
        }
    }

    void NullRenderDevice::failNextTexture(const std::error_code error) {
        m_nextTextureError = error;
    }

    std::size_t NullRenderDevice::getPixelUploadCount() const {
        return m_pixelUploadCount;
    }

    std::uint64_t NullRenderDevice::getBindlessHandle(const TextureHandle texture) const {
        const GpuTexture* gpuTexture = m_objects.findTexture(texture, "getBindlessHandle");
        if (gpuTexture == nullptr) {
            return 0;
        }
        return gpuTexture->bindlessHandles[getSamplerIndex(gpuTexture->sampler)];
    }

    std::uint64_t NullRenderDevice::getNativeTexture(const TextureHandle texture) const {
        const GpuTexture* gpuTexture = m_objects.findTexture(texture, "getNativeTexture");
        if (gpuTexture == nullptr) {
            return 0;
        }
        return gpuTexture->id;
    }

    void NullRenderDevice::readTexture(const TextureHandle handle, const std::uint32_t level, const std::uint32_t face, const std::span<std::byte> out) const {
        const GpuTexture* texture = m_objects.findTextureToRead(handle, level, face, out.size());
        if (texture == nullptr) {
            return;
        }
        std::ranges::fill(out, std::byte{0});
    }

    void NullRenderDevice::destroyTexture(const TextureHandle handle) {
        const GpuTexture* gpuTexture = m_objects.findTexture(handle, "destroyTexture");
        if (gpuTexture == nullptr) {
            return;
        }
        m_objects.removeTexture(handle);
    }
#pragma endregion

#pragma region Programs
    std::error_code NullRenderDevice::createProgram(const ProgramDescription& description, ProgramHandle& out) {
        const std::error_code descriptionError = m_objects.checkProgram(description);
        if (descriptionError) {
            return descriptionError;
        }
        out = m_objects.addProgram(GpuProgram{0, !description.computeSource.empty()});
        return {};
    }

    void NullRenderDevice::destroyProgram(const ProgramHandle program) {
        const GpuProgram* gpuProgram = m_objects.findProgram(program, "destroyProgram");
        if (gpuProgram == nullptr) {
            return;
        }
        m_objects.removeProgram(program);
    }
#pragma endregion

#pragma region Pipelines
    std::error_code NullRenderDevice::createPipeline(const PipelineDescription& description, PipelineHandle& out) {
        std::array<std::uint32_t, MAX_VERTEX_BINDINGS> strides{};
        const std::error_code descriptionError = m_objects.checkPipeline(description, strides);
        if (descriptionError) {
            return descriptionError;
        }
        out = m_objects.addPipeline(GpuPipeline{0, description.program, strides, description.topology, description.cull, description.frontFace, description.depth, description.blend, description.fill, description.alphaToCoverage, description.writesColor});
        return {};
    }

    void NullRenderDevice::destroyPipeline(const PipelineHandle pipeline) {
        const GpuPipeline* gpuPipeline = m_objects.findPipeline(pipeline, "destroyPipeline");
        if (gpuPipeline == nullptr) {
            return;
        }
        m_objects.removePipeline(pipeline);
    }
#pragma endregion

#pragma region Render targets
    std::error_code NullRenderDevice::createRenderTarget(const RenderTargetDescription& description, RenderTargetHandle& out) {
        RenderTargetAttachments attachments;
        const std::error_code descriptionError = m_objects.checkRenderTarget(description, attachments);
        if (descriptionError) {
            return descriptionError;
        }
        out = m_objects.addRenderTarget(GpuRenderTarget{0, attachments.extent, description.color, description.depth});
        return {};
    }

    void NullRenderDevice::destroyRenderTarget(const RenderTargetHandle target) {
        const GpuRenderTarget* gpuRenderTarget = m_objects.findRenderTarget(target, "destroyRenderTarget");
        if (gpuRenderTarget == nullptr) {
            return;
        }
        m_objects.removeRenderTarget(target);
    }
#pragma endregion

#pragma region Passes
    void NullRenderDevice::beginRenderPass(const RenderPassDescription& description) {
        const GpuRenderTarget* renderTarget = nullptr;
        m_objects.beginRenderPass(description, renderTarget);
    }

    void NullRenderDevice::endRenderPass() {
        m_objects.endRenderPass();
    }

    void NullRenderDevice::beginComputePass(const ComputePassDescription&) {
        m_objects.beginComputePass();
    }

    void NullRenderDevice::dispatch(const ProgramHandle program, const std::uint32_t groupsX, const std::uint32_t groupsY, const std::uint32_t groupsZ) {
        m_objects.findProgramToDispatch(program, groupsX, groupsY, groupsZ);
    }

    void NullRenderDevice::memoryBarrier() {
        m_objects.isInComputePass("memoryBarrier");
    }

    void NullRenderDevice::endComputePass() {
        m_objects.endComputePass();
    }
#pragma endregion

#pragma region Drawing
    void NullRenderDevice::bindPipeline(const PipelineHandle pipeline) {
        m_objects.bindPipeline(pipeline);
    }

    void NullRenderDevice::bindVertexBuffer(const std::uint32_t binding, const BufferHandle buffer, const std::size_t offset) {
        const GpuPipeline* gpuPipeline = m_objects.findBoundPipeline("bindVertexBuffer");
        if (gpuPipeline == nullptr) {
            return;
        }
        m_objects.findVertexBuffer(*gpuPipeline, binding, buffer, offset);
    }

    void NullRenderDevice::bindIndexBuffer(const BufferHandle buffer) {
        const GpuPipeline* gpuPipeline = m_objects.findBoundPipeline("bindIndexBuffer");
        if (gpuPipeline == nullptr) {
            return;
        }
        m_objects.bindIndexBuffer(buffer);
    }

    void NullRenderDevice::bindStorageBuffer(const std::uint32_t, const BufferHandle buffer, const std::size_t offset, const std::size_t size) {
        m_objects.findBufferRange(buffer, offset, size, "bindStorageBuffer");
    }

    void NullRenderDevice::bindUniformBuffer(const std::uint32_t, const BufferHandle buffer, const std::size_t offset, const std::size_t size) {
        m_objects.findBufferRange(buffer, offset, size, "bindUniformBuffer");
    }

    void NullRenderDevice::draw(const std::uint32_t, const std::uint32_t) {
        m_objects.findBoundPipeline("draw");
    }

    void NullRenderDevice::drawIndexed(const std::uint32_t, const std::uint32_t, const std::int32_t) {
        const GpuPipeline* gpuPipeline = m_objects.findBoundPipeline("drawIndexed");
        if (gpuPipeline == nullptr) {
            return;
        }
        m_objects.hasIndexBuffer("drawIndexed");
    }

    void NullRenderDevice::drawIndexedIndirect(const BufferHandle commands, const std::size_t offset, const std::uint32_t drawCount) {
        const GpuPipeline* gpuPipeline = m_objects.findBoundPipeline("drawIndexedIndirect");
        if (gpuPipeline == nullptr) {
            return;
        }
        if (!m_objects.hasIndexBuffer("drawIndexedIndirect")) {
            return;
        }
        m_objects.findIndirectCommands(commands, offset, drawCount);
    }
#pragma endregion

#pragma region Frames
    void NullRenderDevice::signalFrame(const std::uint64_t frame) {
        const bool rises = frame > m_completedFrame;
        TE_CHECK(rises, "RenderDevice::signalFrame called with frame {0}, which is not above frame {1}", frame, m_completedFrame);
        if (!rises) {
            return;
        }
        m_completedFrame = frame;
    }

    std::uint64_t NullRenderDevice::getCompletedFrame() {
        return m_completedFrame;
    }

    void NullRenderDevice::setVSync(const bool) {
        TE_CHECK(m_window != nullptr, "RenderDevice::setVSync called before start");
    }

    void NullRenderDevice::present() {
        TE_CHECK(m_window != nullptr, "RenderDevice::present called before start");
        if (m_window == nullptr) {
            return;
        }
        std::this_thread::sleep_until(m_lastPresent + NULL_FRAME_INTERVAL);
        m_lastPresent = std::chrono::steady_clock::now();
    }
#pragma endregion

#pragma region Lifetime
    std::error_code NullRenderDevice::start(Window& window) {
        if (window.nativeWindow() == nullptr) {
            return ClientError::RendererStartFailed;
        }
        m_window = &window;
        m_lastPresent = {};
        return {};
    }

    std::size_t NullRenderDevice::getLiveObjectCount() const {
        return m_objects.getLiveObjectCount();
    }

    void NullRenderDevice::shutdown() {
        const auto forget = [](const auto&) {
        };
        m_objects.destroyAll(forget, forget, forget, forget, forget);
        m_completedFrame = 0;
        m_window = nullptr;
    }
#pragma endregion
}
