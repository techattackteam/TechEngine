#include <TechEngine/base/diagnostics/Assert.hpp>
#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/client/ClientError.hpp>
#include <TechEngine/platform/window/Window.hpp>

#include <render/GlRequirements.hpp>
#include <render/device/GlRenderDevice.hpp>

#include <glad/gl.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <system_error>

namespace TechEngine {
    static constexpr std::string_view UNNAMED_RENDER_PASS = "Render pass";
    static constexpr std::string_view UNNAMED_COMPUTE_PASS = "Compute pass";
    // A lost context can report an error on every call, so a loop that waits for GL_NO_ERROR may never end.
    static constexpr int MAX_OLDER_ERRORS = 10;

    GlRenderDevice::~GlRenderDevice() {
        TE_CHECK(getLiveObjectCount() == 0, "RenderDevice was not shutdown before destruction");
    }

#pragma region Buffers
    std::error_code GlRenderDevice::createBuffer(const BufferDescription& description, BufferHandle& out) {
        const std::error_code descriptionError = m_objects.checkBuffer(description);
        if (descriptionError) {
            return descriptionError;
        }
        dropOlderErrors("createBuffer");
        unsigned int id = 0;
        glCreateBuffers(1, &id);
        glNamedBufferStorage(id, description.size, description.initialData.data(), description.usage == BufferUsage::Dynamic ? GL_DYNAMIC_STORAGE_BIT : 0);
        const std::error_code storageError = checkStorage("buffer", description.debugName);
        if (storageError) {
            glDeleteBuffers(1, &id);
            return storageError;
        }
        if (!description.debugName.empty()) {
            glObjectLabel(GL_BUFFER, id, static_cast<GLsizei>(description.debugName.size()), description.debugName.data());
        }
        out = m_objects.addBuffer(GpuBuffer{id, description.size, description.usage});
        return {};
    }

    void GlRenderDevice::updateBuffer(const BufferHandle buffer, const std::size_t offset, const std::span<const std::byte> data) {
        const GpuBuffer* gpuBuffer = m_objects.findBufferToUpdate(buffer, offset, data.size());
        if (gpuBuffer == nullptr) {
            return;
        }
        glNamedBufferSubData(gpuBuffer->id, offset, data.size(), data.data());
    }

    void GlRenderDevice::readBuffer(const BufferHandle buffer, const std::size_t offset, const std::span<std::byte> out) const {
        const GpuBuffer* gpuBuffer = m_objects.findBufferRange(buffer, offset, out.size(), "readBuffer");
        if (gpuBuffer == nullptr) {
            return;
        }
        glGetNamedBufferSubData(gpuBuffer->id, offset, out.size(), out.data());
    }

    void GlRenderDevice::destroyBuffer(const BufferHandle buffer) {
        const GpuBuffer* gpuBuffer = m_objects.findBuffer(buffer, "destroyBuffer");
        if (gpuBuffer == nullptr) {
            return;
        }
        glDeleteBuffers(1, &gpuBuffer->id);
        m_objects.removeBuffer(buffer);
    }
#pragma endregion

#pragma region Textures
    bool GlRenderDevice::supportsSampleCount(const GpuTextureFormat format, const int samples) const {
        if (samples == 1) {
            return true;
        }
        const unsigned int glFormat = getGlTextureFormat(format);
        if (glFormat == 0) {
            return false;
        }
        int listed = 0;
        glGetInternalformativ(GL_TEXTURE_2D_MULTISAMPLE, glFormat, GL_NUM_SAMPLE_COUNTS, 1, &listed);
        std::vector<int> counts(static_cast<std::size_t>(listed));
        glGetInternalformativ(GL_TEXTURE_2D_MULTISAMPLE, glFormat, GL_SAMPLES, listed, counts.data());
        return std::ranges::find(counts, samples) != counts.end();
    }

    std::error_code GlRenderDevice::createTexture(const TextureDescription& description, TextureHandle& out) {
        const std::error_code descriptionError = m_objects.checkTexture(description, supportsSampleCount(description.format, description.samples));
        if (descriptionError) {
            return descriptionError;
        }
        dropOlderErrors("createTexture");
        unsigned int id = 0;
        glCreateTextures(getGlTextureTarget(description.type, description.samples), 1, &id);
        if (description.samples > 1) {
            glTextureStorage2DMultisample(id, description.samples, getGlTextureFormat(description.format), description.width, description.height, GL_TRUE);
        } else {
            glTextureStorage2D(id, description.mipLevels, getGlTextureFormat(description.format), description.width, description.height);
        }
        const std::error_code storageError = checkStorage("texture", description.debugName);
        if (storageError) {
            glDeleteTextures(1, &id);
            return storageError;
        }
        if (!description.debugName.empty()) {
            glObjectLabel(GL_TEXTURE, id, static_cast<GLsizei>(description.debugName.size()), description.debugName.data());
        }
        out = m_objects.addTexture(GpuTexture{id, {description.width, description.height}, description.format, description.type, description.mipLevels, description.samples, description.sampler});
        return {};
    }

    void GlRenderDevice::updateTexture(const TextureHandle texture, const std::uint32_t level, const std::span<const std::byte> data) {
        const GpuTexture* gpuTexture = m_objects.findTextureToUpdate(texture, level, data.size());
        if (gpuTexture == nullptr) {
            return;
        }

        const int levelIndex = static_cast<int>(level);
        const RenderExtent levelExtent = getLevelExtent(gpuTexture->extent, level);
        if (gpuTexture->type == GpuTextureType::Cube) {
            const int faceCount = static_cast<int>(getFaceCount(gpuTexture->type));
            if (gpuTexture->format == GpuTextureFormat::Rgb9E5) {
                glTextureSubImage3D(gpuTexture->id, levelIndex, 0, 0, 0, levelExtent.width, levelExtent.height, faceCount, GL_RGB, GL_UNSIGNED_INT_5_9_9_9_REV, data.data());
            } else {
                glCompressedTextureSubImage3D(gpuTexture->id, levelIndex, 0, 0, 0, levelExtent.width, levelExtent.height, faceCount, getGlTextureFormat(gpuTexture->format), static_cast<int>(data.size()), data.data());
            }
        } else {
            if (gpuTexture->format == GpuTextureFormat::Rgb9E5) {
                glTextureSubImage2D(gpuTexture->id, levelIndex, 0, 0, levelExtent.width, levelExtent.height, GL_RGB, GL_UNSIGNED_INT_5_9_9_9_REV, data.data());
            } else {
                glCompressedTextureSubImage2D(gpuTexture->id, levelIndex, 0, 0, levelExtent.width, levelExtent.height, getGlTextureFormat(gpuTexture->format), static_cast<int>(data.size()), data.data());
            }
        }
    }

    void GlRenderDevice::generateMipmaps(const TextureHandle texture) {
        const GpuTexture* gpuTexture = m_objects.findTextureToGenerateMipmaps(texture);
        if (gpuTexture == nullptr) {
            return;
        }
        glGenerateTextureMipmap(gpuTexture->id);
    }

    void GlRenderDevice::makeTextureResident(const TextureHandle texture) {
        GpuTexture* gpuTexture = m_objects.findTextureToMakeResident(texture);
        if (gpuTexture == nullptr) {
            return;
        }
        // A multisampled texture has no sampler state, so its handle is the plain one.
        const std::uint64_t handle = gpuTexture->samples > 1 ? glGetTextureHandleARB(gpuTexture->id) : glGetTextureSamplerHandleARB(gpuTexture->id, acquireSampler(gpuTexture->sampler));
        glMakeTextureHandleResidentARB(handle);
        gpuTexture->bindlessHandles[getSamplerIndex(gpuTexture->sampler)] = handle;
    }

    void GlRenderDevice::setTextureSampler(const TextureHandle texture, const GpuSampler& sampler) {
        GpuTexture* gpuTexture = m_objects.findTextureToSetSampler(texture);
        if (gpuTexture == nullptr) {
            return;
        }
        const bool isResident = gpuTexture->bindlessHandles[getSamplerIndex(gpuTexture->sampler)] != 0;
        gpuTexture->sampler = sampler;
        std::uint64_t& handle = gpuTexture->bindlessHandles[getSamplerIndex(sampler)];
        // A stored handle is still resident, and making it resident again is a GL error.
        if (!isResident || handle != 0) {
            return;
        }
        handle = glGetTextureSamplerHandleARB(gpuTexture->id, acquireSampler(sampler));
        glMakeTextureHandleResidentARB(handle);
    }

    std::uint64_t GlRenderDevice::getBindlessHandle(const TextureHandle texture) const {
        const GpuTexture* gpuTexture = m_objects.findTexture(texture, "getBindlessHandle");
        if (gpuTexture == nullptr) {
            return 0;
        }
        return gpuTexture->bindlessHandles[getSamplerIndex(gpuTexture->sampler)];
    }

    std::uint64_t GlRenderDevice::getNativeTexture(const TextureHandle texture) const {
        const GpuTexture* gpuTexture = m_objects.findTexture(texture, "getNativeTexture");
        if (gpuTexture == nullptr) {
            return 0;
        }
        return gpuTexture->id;
    }

    void GlRenderDevice::readTexture(const TextureHandle handle, const std::uint32_t level, const std::uint32_t face, const std::span<std::byte> out) const {
        const GpuTexture* texture = m_objects.findTextureToRead(handle, level, face, out.size());
        if (texture == nullptr) {
            return;
        }
        const RenderExtent levelExtent = getLevelExtent(texture->extent, level);
        const unsigned int pixelFormat = texture->format == GpuTextureFormat::Depth32F ? GL_DEPTH_COMPONENT : GL_RGBA;
        const unsigned int pixelType = texture->format == GpuTextureFormat::Rgba8 ? GL_UNSIGNED_BYTE : GL_FLOAT;
        glGetTextureSubImage(texture->id, static_cast<int>(level), 0, 0, static_cast<int>(face), levelExtent.width, levelExtent.height, 1, pixelFormat, pixelType, static_cast<int>(out.size()), out.data());
    }

    void GlRenderDevice::destroyTexture(const TextureHandle handle) {
        const GpuTexture* gpuTexture = m_objects.findTexture(handle, "destroyTexture");
        if (gpuTexture == nullptr) {
            return;
        }
        deleteTexture(*gpuTexture);
        m_objects.removeTexture(handle);
    }

    void GlRenderDevice::deleteTexture(const GpuTexture& texture) const {
        for (const std::uint64_t handle: texture.bindlessHandles) {
            if (handle != 0) {
                glMakeTextureHandleNonResidentARB(handle);
            }
        }
        glDeleteTextures(1, &texture.id);
    }

    unsigned int GlRenderDevice::acquireSampler(const GpuSampler& sampler) {
        unsigned int& id = m_samplers[getSamplerIndex(sampler)];
        if (id == 0) {
            const bool nearest = sampler.filter == GpuTextureFilter::Nearest;
            glCreateSamplers(1, &id);
            glSamplerParameteri(id, GL_TEXTURE_WRAP_S, getGlTextureWrap(sampler.wrapU));
            glSamplerParameteri(id, GL_TEXTURE_WRAP_T, getGlTextureWrap(sampler.wrapV));
            // A texture with one level reads the same through a mipmapped filter, so one sampler serves both.
            glSamplerParameteri(id, GL_TEXTURE_MIN_FILTER, nearest ? GL_NEAREST_MIPMAP_NEAREST : GL_LINEAR_MIPMAP_LINEAR);
            glSamplerParameteri(id, GL_TEXTURE_MAG_FILTER, nearest ? GL_NEAREST : GL_LINEAR);
        }
        return id;
    }

    unsigned int GlRenderDevice::getGlTextureFormat(const GpuTextureFormat format) const {
        switch (format) {
            case GpuTextureFormat::Rgba8:
                return GL_RGBA8;
            case GpuTextureFormat::Rgba16F:
                return GL_RGBA16F;
            case GpuTextureFormat::Depth32F:
                return GL_DEPTH_COMPONENT32F;
            case GpuTextureFormat::Bc7Srgb:
                return GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM;
            case GpuTextureFormat::Bc7Unorm:
                return GL_COMPRESSED_RGBA_BPTC_UNORM;
            case GpuTextureFormat::Bc5Unorm:
                return GL_COMPRESSED_RG_RGTC2;
            case GpuTextureFormat::Rgb9E5:
                return GL_RGB9_E5;
        }
        return 0;
    }

    unsigned int GlRenderDevice::getGlTextureTarget(const GpuTextureType type, const int samples) const {
        switch (type) {
            case GpuTextureType::Texture2D:
                return samples > 1 ? GL_TEXTURE_2D_MULTISAMPLE : GL_TEXTURE_2D;
            case GpuTextureType::Cube:
                return GL_TEXTURE_CUBE_MAP;
        }
        return GL_TEXTURE_2D;
    }

    int GlRenderDevice::getGlTextureWrap(const GpuTextureWrap wrap) const {
        switch (wrap) {
            case GpuTextureWrap::Repeat:
                return GL_REPEAT;
            case GpuTextureWrap::Clamp:
                return GL_CLAMP_TO_EDGE;
            case GpuTextureWrap::Mirror:
                return GL_MIRRORED_REPEAT;
        }
        return GL_REPEAT;
    }
#pragma endregion

#pragma region Programs
    std::error_code GlRenderDevice::createProgram(const ProgramDescription& description, ProgramHandle& out) {
        const std::error_code descriptionError = m_objects.checkProgram(description);
        if (descriptionError) {
            return descriptionError;
        }
        if (!description.computeSource.empty()) {
            const unsigned int computeShader = glCreateShader(GL_COMPUTE_SHADER);
            if (!compileShader(computeShader, description.computeSource, "compute")) {
                glDeleteShader(computeShader);
                return ClientError::ShaderCompileFailed;
            }
            const std::array<unsigned int, 1> shaders{computeShader};
            unsigned int program = 0;
            const std::error_code linkError = linkProgram(shaders, program);
            glDeleteShader(computeShader);
            if (linkError) {
                return linkError;
            }
            out = m_objects.addProgram(GpuProgram{program, true});
            return {};
        }

        const unsigned int vertexShader = glCreateShader(GL_VERTEX_SHADER);
        if (!compileShader(vertexShader, description.vertexSource, "vertex")) {
            glDeleteShader(vertexShader);
            return ClientError::ShaderCompileFailed;
        }

        const unsigned int fragmentShader = glCreateShader(GL_FRAGMENT_SHADER);
        if (!compileShader(fragmentShader, description.fragmentSource, "fragment")) {
            glDeleteShader(vertexShader);
            glDeleteShader(fragmentShader);
            return ClientError::ShaderCompileFailed;
        }

        const std::array<unsigned int, 2> shaders{vertexShader, fragmentShader};
        unsigned int program = 0;
        const std::error_code linkError = linkProgram(shaders, program);
        glDeleteShader(vertexShader);
        glDeleteShader(fragmentShader);

        if (linkError) {
            return linkError;
        }
        out = m_objects.addProgram(GpuProgram{program});
        return {};
    }

    void GlRenderDevice::destroyProgram(const ProgramHandle program) {
        const GpuProgram* gpuProgram = m_objects.findProgram(program, "destroyProgram");
        if (gpuProgram == nullptr) {
            return;
        }
        glDeleteProgram(gpuProgram->id);
        m_objects.removeProgram(program);
    }

    bool GlRenderDevice::compileShader(unsigned int shader, std::string_view source, const char* stage) const {
        const char* sourcePtr = source.data();
        const int sourceLength = static_cast<int>(source.size());
        glShaderSource(shader, 1, &sourcePtr, &sourceLength);
        glCompileShader(shader);
        int compileStatus = 0;
        glGetShaderiv(shader, GL_COMPILE_STATUS, &compileStatus);

        if (compileStatus == GL_FALSE) {
            int infoLogLength = 0;
            glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &infoLogLength);
            std::string infoLog(infoLogLength, '\0');
            glGetShaderInfoLog(shader, infoLogLength, nullptr, infoLog.data());
            TE_LOGGER_ERROR("Failed to compile {0} shader: {1}", stage, infoLog);
            return false;
        }
        return true;
    }

    std::error_code GlRenderDevice::linkProgram(const std::span<const unsigned int> shaders, unsigned int& out) const {
        const unsigned int program = glCreateProgram();
        for (const unsigned int shader: shaders) {
            glAttachShader(program, shader);
        }
        glLinkProgram(program);
        int linkStatus = 0;
        glGetProgramiv(program, GL_LINK_STATUS, &linkStatus);

        if (linkStatus == GL_FALSE) {
            int infoLogLength = 0;
            glGetProgramiv(program, GL_INFO_LOG_LENGTH, &infoLogLength);
            std::string infoLog(infoLogLength, '\0');
            glGetProgramInfoLog(program, infoLogLength, nullptr, infoLog.data());
            TE_LOGGER_ERROR("Failed to link program: {0}", infoLog);
            glDeleteProgram(program);
            return ClientError::ShaderLinkFailed;
        }

        for (const unsigned int shader: shaders) {
            glDetachShader(program, shader);
        }
        out = program;
        return {};
    }
#pragma endregion

#pragma region Pipelines
    std::error_code GlRenderDevice::createPipeline(const PipelineDescription& description, PipelineHandle& out) {
        std::array<std::uint32_t, MAX_VERTEX_BINDINGS> strides{};
        const std::error_code descriptionError = m_objects.checkPipeline(description, strides);
        if (descriptionError) {
            return descriptionError;
        }

        unsigned int vertexArray = 0;
        glCreateVertexArrays(1, &vertexArray);
        for (const VertexAttribute& attribute: description.vertexLayout.attributes) {
            glEnableVertexArrayAttrib(vertexArray, attribute.location);
            int componentCount = 0;
            switch (attribute.format) {
                case VertexFormat::Float2:
                    componentCount = 2;
                    break;
                case VertexFormat::Float3:
                    componentCount = 3;
                    break;
                case VertexFormat::Float4:
                    componentCount = 4;
                    break;
            }
            glVertexArrayAttribFormat(vertexArray, attribute.location, componentCount, GL_FLOAT, GL_FALSE, attribute.offset);
            glVertexArrayAttribBinding(vertexArray, attribute.location, attribute.binding);
        }

        out = m_objects.addPipeline(GpuPipeline{vertexArray, description.program, strides, description.topology, description.cull, description.frontFace, description.depth, description.blend, description.fill, description.alphaToCoverage, description.writesColor});

        return {};
    }

    void GlRenderDevice::destroyPipeline(const PipelineHandle pipeline) {
        const GpuPipeline* gpuPipeline = m_objects.findPipeline(pipeline, "destroyPipeline");
        if (gpuPipeline == nullptr) {
            return;
        }
        glDeleteVertexArrays(1, &gpuPipeline->vertexArray);
        m_objects.removePipeline(pipeline);
    }
#pragma endregion

#pragma region Render targets
    std::error_code GlRenderDevice::createRenderTarget(const RenderTargetDescription& description, RenderTargetHandle& out) {
        RenderTargetAttachments attachments;
        const std::error_code descriptionError = m_objects.checkRenderTarget(description, attachments);
        if (descriptionError) {
            return descriptionError;
        }

        unsigned int framebuffer = 0;
        glCreateFramebuffers(1, &framebuffer);
        if (attachments.color->type == GpuTextureType::Cube) {
            glNamedFramebufferTextureLayer(framebuffer, GL_COLOR_ATTACHMENT0, attachments.color->id, static_cast<int>(description.colorLevel), static_cast<int>(description.colorFace));
        } else {
            glNamedFramebufferTexture(framebuffer, GL_COLOR_ATTACHMENT0, attachments.color->id, static_cast<int>(description.colorLevel));
        }
        if (attachments.depth != nullptr) {
            glNamedFramebufferTexture(framebuffer, GL_DEPTH_ATTACHMENT, attachments.depth->id, 0);
        }

        const unsigned int status = glCheckNamedFramebufferStatus(framebuffer, GL_FRAMEBUFFER);
        if (status != GL_FRAMEBUFFER_COMPLETE) {
            glDeleteFramebuffers(1, &framebuffer);
            return ClientError::IncompleteRenderTarget;
        }
        out = m_objects.addRenderTarget(GpuRenderTarget{framebuffer, attachments.extent, description.color, description.depth});
        return {};
    }

    void GlRenderDevice::destroyRenderTarget(const RenderTargetHandle target) {
        const GpuRenderTarget* gpuRenderTarget = m_objects.findRenderTarget(target, "destroyRenderTarget");
        if (gpuRenderTarget == nullptr) {
            return;
        }
        glDeleteFramebuffers(1, &gpuRenderTarget->framebuffer);
        m_objects.removeRenderTarget(target);
    }
#pragma endregion

#pragma region Passes
    void GlRenderDevice::beginRenderPass(const RenderPassDescription& description) {
        const GpuRenderTarget* renderTarget = nullptr;
        if (!m_objects.beginRenderPass(description, renderTarget)) {
            return;
        }
        const RenderExtent extent = description.extent;

        openPassScope(description.debugName.empty() ? UNNAMED_RENDER_PASS : description.debugName, description.gpuZone);
        glBindFramebuffer(GL_FRAMEBUFFER, renderTarget != nullptr ? renderTarget->framebuffer : 0);
        glViewport(0, 0, extent.width, extent.height);
        glEnable(GL_SCISSOR_TEST);
        glScissor(0, 0, extent.width, extent.height);

        if (description.colorLoad == LoadAction::Clear) {
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            glClearBufferfv(GL_COLOR, 0, description.clearColor.data());
        }
        if (description.depthLoad == LoadAction::Clear && (renderTarget == nullptr || renderTarget->depth.valid())) {
            // A depth clear obeys the depth write mask, which the last pipeline bound may have turned off.
            glDepthMask(GL_TRUE);
            glClearBufferfv(GL_DEPTH, 0, &description.clearDepth);
        }
    }

    void GlRenderDevice::endRenderPass() {
        if (!m_objects.endRenderPass()) {
            return;
        }
        glDisable(GL_SCISSOR_TEST);
        // Code outside the device, such as ImGui's backend, draws into whatever is bound and never binds the window itself.
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        closePassScope();
    }

    void GlRenderDevice::beginComputePass(const ComputePassDescription& description) {
        if (!m_objects.beginComputePass()) {
            return;
        }
        openPassScope(description.debugName.empty() ? UNNAMED_COMPUTE_PASS : description.debugName, description.gpuZone);
    }

    void GlRenderDevice::dispatch(const ProgramHandle program, const std::uint32_t groupsX, const std::uint32_t groupsY, const std::uint32_t groupsZ) {
        const GpuProgram* gpuProgram = m_objects.findProgramToDispatch(program, groupsX, groupsY, groupsZ);
        if (gpuProgram == nullptr) {
            return;
        }
        glUseProgram(gpuProgram->id);
        glDispatchCompute(groupsX, groupsY, groupsZ);
    }

    void GlRenderDevice::memoryBarrier() {
        if (!m_objects.isInComputePass("memoryBarrier")) {
            return;
        }
        glMemoryBarrier(GL_ALL_BARRIER_BITS);
    }

    void GlRenderDevice::endComputePass() {
        if (!m_objects.endComputePass()) {
            return;
        }
        closePassScope();
    }

    void GlRenderDevice::openPassScope(const std::string_view name, [[maybe_unused]] const GpuZoneSite* gpuZone) {
        glPushDebugGroup(GL_DEBUG_SOURCE_APPLICATION, 0, static_cast<GLsizei>(name.size()), name.data());
#ifdef TE_PROFILE_ENABLED
        if (gpuZone != nullptr) {
            m_passZone.emplace(gpuZone, true);
        }
#endif
    }

    void GlRenderDevice::closePassScope() {
#ifdef TE_PROFILE_ENABLED
        m_passZone.reset();
#endif
        glPopDebugGroup();
    }
#pragma endregion

#pragma region Drawing
    void GlRenderDevice::bindPipeline(const PipelineHandle pipeline) {
        const GpuPipeline* gpuPipeline = m_objects.bindPipeline(pipeline);
        if (gpuPipeline == nullptr) {
            return;
        }
        const GpuProgram* gpuProgram = m_objects.findProgram(gpuPipeline->program, "bindPipeline");

        if (gpuPipeline->cull == CullMode::None) {
            glDisable(GL_CULL_FACE);
        } else {
            glEnable(GL_CULL_FACE);
            glCullFace(gpuPipeline->cull == CullMode::Back ? GL_BACK : GL_FRONT);
        }
        glFrontFace(gpuPipeline->frontFace == FrontFace::CounterClockwise ? GL_CCW : GL_CW);
        glPolygonMode(GL_FRONT_AND_BACK, gpuPipeline->fill == FillMode::Solid ? GL_FILL : GL_LINE);

        if (gpuPipeline->depth.test) {
            glEnable(GL_DEPTH_TEST);
        } else {
            glDisable(GL_DEPTH_TEST);
        }
        glDepthMask(gpuPipeline->depth.write ? GL_TRUE : GL_FALSE);
        switch (gpuPipeline->depth.compare) {
            case CompareOp::Never:
                glDepthFunc(GL_NEVER);
                break;
            case CompareOp::Less:
                glDepthFunc(GL_LESS);
                break;
            case CompareOp::LessOrEqual:
                glDepthFunc(GL_LEQUAL);
                break;
            case CompareOp::Equal:
                glDepthFunc(GL_EQUAL);
                break;
            case CompareOp::Greater:
                glDepthFunc(GL_GREATER);
                break;
            case CompareOp::GreaterOrEqual:
                glDepthFunc(GL_GEQUAL);
                break;
            case CompareOp::Always:
                glDepthFunc(GL_ALWAYS);
                break;
        }

        if (gpuPipeline->blend == BlendMode::AlphaBlend) {
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        } else {
            glDisable(GL_BLEND);
            glBlendFunc(GL_ONE, GL_ZERO);
        }

        if (gpuPipeline->alphaToCoverage) {
            glEnable(GL_SAMPLE_ALPHA_TO_COVERAGE);
        } else {
            glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE);
        }

        const GLboolean drawColor = gpuPipeline->writesColor ? GL_TRUE : GL_FALSE;
        glColorMask(drawColor, drawColor, drawColor, drawColor);

        glUseProgram(gpuProgram->id);
        glBindVertexArray(gpuPipeline->vertexArray);
    }

    void GlRenderDevice::bindVertexBuffer(const std::uint32_t binding, const BufferHandle buffer, const std::size_t offset) {
        const GpuPipeline* gpuPipeline = m_objects.findBoundPipeline("bindVertexBuffer");
        if (gpuPipeline == nullptr) {
            return;
        }
        const GpuBuffer* gpuBuffer = m_objects.findVertexBuffer(*gpuPipeline, binding, buffer, offset);
        if (gpuBuffer == nullptr) {
            return;
        }
        glVertexArrayVertexBuffer(gpuPipeline->vertexArray, binding, gpuBuffer->id, static_cast<GLintptr>(offset), static_cast<GLsizei>(gpuPipeline->strides[binding]));
    }

    void GlRenderDevice::bindIndexBuffer(const BufferHandle buffer) {
        const GpuPipeline* gpuPipeline = m_objects.findBoundPipeline("bindIndexBuffer");
        if (gpuPipeline == nullptr) {
            return;
        }
        const GpuBuffer* gpuBuffer = m_objects.bindIndexBuffer(buffer);
        if (gpuBuffer == nullptr) {
            return;
        }
        glVertexArrayElementBuffer(gpuPipeline->vertexArray, gpuBuffer->id);
    }

    void GlRenderDevice::bindStorageBuffer(const std::uint32_t binding, const BufferHandle buffer, const std::size_t offset, const std::size_t size) {
        bindBufferRange(GL_SHADER_STORAGE_BUFFER, binding, buffer, offset, size, "bindStorageBuffer");
    }

    void GlRenderDevice::bindUniformBuffer(const std::uint32_t binding, const BufferHandle buffer, const std::size_t offset, const std::size_t size) {
        bindBufferRange(GL_UNIFORM_BUFFER, binding, buffer, offset, size, "bindUniformBuffer");
    }

    void GlRenderDevice::drawIndexedIndirect(const BufferHandle commands, const std::size_t offset, const std::uint32_t drawCount) {
        const GpuPipeline* gpuPipeline = m_objects.findBoundPipeline("drawIndexedIndirect");
        if (gpuPipeline == nullptr) {
            return;
        }
        if (!m_objects.hasIndexBuffer("drawIndexedIndirect")) {
            return;
        }
        const GpuBuffer* gpuBuffer = m_objects.findIndirectCommands(commands, offset, drawCount);
        if (gpuBuffer == nullptr) {
            return;
        }
        const unsigned int mode = gpuPipeline->topology == PrimitiveTopology::Lines ? GL_LINES : GL_TRIANGLES;
        // With no buffer bound here, GL reads the offset as a pointer into client memory.
        glBindBuffer(GL_DRAW_INDIRECT_BUFFER, gpuBuffer->id);
        glMultiDrawElementsIndirect(mode, GL_UNSIGNED_INT, reinterpret_cast<const void*>(offset), static_cast<GLsizei>(drawCount), 0);
    }

    void GlRenderDevice::draw(const std::uint32_t vertexCount, const std::uint32_t firstVertex) {
        const GpuPipeline* gpuPipeline = m_objects.findBoundPipeline("draw");
        if (gpuPipeline == nullptr) {
            return;
        }
        glDrawArrays(gpuPipeline->topology == PrimitiveTopology::Lines ? GL_LINES : GL_TRIANGLES, static_cast<GLint>(firstVertex), static_cast<GLsizei>(vertexCount));
    }

    void GlRenderDevice::drawIndexed(const std::uint32_t indexCount, const std::uint32_t firstIndex, const std::int32_t baseVertex) {
        const GpuPipeline* gpuPipeline = m_objects.findBoundPipeline("drawIndexed");
        if (gpuPipeline == nullptr) {
            return;
        }
        if (!m_objects.hasIndexBuffer("drawIndexed")) {
            return;
        }
        const unsigned int mode = gpuPipeline->topology == PrimitiveTopology::Lines ? GL_LINES : GL_TRIANGLES;
        const auto byteOffset = static_cast<std::uintptr_t>(firstIndex) * sizeof(std::uint32_t);
        glDrawElementsBaseVertex(mode, static_cast<int>(indexCount), GL_UNSIGNED_INT, reinterpret_cast<const void*>(byteOffset), baseVertex);
    }

    void GlRenderDevice::bindBufferRange(const unsigned int target, const std::uint32_t binding, const BufferHandle buffer, const std::size_t offset, const std::size_t size, const std::string_view caller) {
        const GpuBuffer* gpuBuffer = m_objects.findBufferRange(buffer, offset, size, caller);
        if (gpuBuffer == nullptr) {
            return;
        }
        glBindBufferRange(target, binding, gpuBuffer->id, static_cast<GLintptr>(offset), static_cast<GLsizeiptr>(size));
    }
#pragma endregion

#pragma region Frames
    void GlRenderDevice::signalFrame(const std::uint64_t frame) {
        const std::uint64_t newest = m_frameFences.empty() ? m_completedFrame : m_frameFences.back().frame;
        const bool rises = frame > newest;
        TE_CHECK(rises, "RenderDevice::signalFrame called with frame {0}, which is not above frame {1}", frame, newest);
        if (!rises) {
            return;
        }
        m_frameFences.push_back(GpuFrameFence{frame, glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0)});
    }

    std::uint64_t GlRenderDevice::getCompletedFrame() {
        auto firstPending = m_frameFences.begin();
        while (firstPending != m_frameFences.end()) {
            const auto result = glClientWaitSync(static_cast<GLsync>(firstPending->sync), 0, 0);
            if (result != GL_ALREADY_SIGNALED && result != GL_CONDITION_SATISFIED) {
                break;
            }
            m_completedFrame = firstPending->frame;
            glDeleteSync(static_cast<GLsync>(firstPending->sync));
            firstPending++;
        }
        m_frameFences.erase(m_frameFences.begin(), firstPending);
        return m_completedFrame;
    }

    void GlRenderDevice::setVSync(const bool enabled) {
        TE_CHECK(m_window != nullptr, "RenderDevice::setVSync called before start");
        if (m_window == nullptr) {
            return;
        }
        m_window->setVSync(enabled);
    }

    void GlRenderDevice::present() {
        TE_CHECK(m_window != nullptr, "RenderDevice::present called before start");
        if (m_window == nullptr) {
            return;
        }
        m_window->swapBuffers();
        TE_PROFILER_GPU_COLLECT();
    }
#pragma endregion

#pragma region Errors
    void GlRenderDevice::dropOlderErrors(const std::string_view caller) const {
        for (int i = 0; i < MAX_OLDER_ERRORS; i++) {
            const unsigned int error = glGetError();
            if (error == GL_NO_ERROR) {
                return;
            }
            TE_LOGGER_ERROR("OpenGL error {0:#06x} was raised before {1}", error, caller);
        }
    }

    std::error_code GlRenderDevice::checkStorage(const std::string_view kind, const std::string_view debugName) const {
        const unsigned int error = glGetError();
        if (error != GL_NO_ERROR) {
            TE_LOGGER_ERROR("OpenGL error {0:#06x} while allocating {1} '{2}'", error, kind, debugName);
            return ClientError::GpuAllocationFailed;
        }
        return {};
    }
#pragma endregion

#pragma region Lifetime
    std::error_code GlRenderDevice::start(Window& window) {
        window.makeContextCurrent();
        const auto loader = window.processLoader();
        const int version = loader != nullptr ? gladLoadGL(loader) : 0;
        const GlSupport glSupport{
            .loadedVersion = version,
            .core46 = GLAD_GL_VERSION_4_6 != 0,
            .bindlessTextures = GLAD_GL_ARB_bindless_texture != 0,
        };
        if (!meetsGlRequirements(glSupport)) {
            window.releaseContext();
            return ClientError::RendererStartFailed;
        }
        m_window = &window;
        glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
        TE_PROFILER_GPU_CONTEXT();
        return {};
    }

    std::size_t GlRenderDevice::getLiveObjectCount() const {
        return m_objects.getLiveObjectCount();
    }

    void GlRenderDevice::shutdown() {
        m_objects.destroyAll(
            [](const GpuBuffer& buffer) {
                glDeleteBuffers(1, &buffer.id);
            },
            [this](const GpuTexture& texture) {
                deleteTexture(texture);
            },
            [](const GpuProgram& program) {
                glDeleteProgram(program.id);
            },
            [](const GpuPipeline& pipeline) {
                glDeleteVertexArrays(1, &pipeline.vertexArray);
            },
            [](const GpuRenderTarget& renderTarget) {
                glDeleteFramebuffers(1, &renderTarget.framebuffer);
            });

        // After the textures: deleting a sampler also deletes the handles made with it, which must not be resident then.
        for (unsigned int& sampler: m_samplers) {
            if (sampler != 0) {
                glDeleteSamplers(1, &sampler);
                sampler = 0;
            }
        }

        for (const GpuFrameFence& fence: m_frameFences) {
            glDeleteSync(static_cast<GLsync>(fence.sync));
        }

        m_frameFences.clear();
        m_completedFrame = 0;

        if (m_window != nullptr) {
            m_window->releaseContext();
            m_window = nullptr;
        }
    }
#pragma endregion
}
