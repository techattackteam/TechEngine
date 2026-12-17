#include <TechEngine/base/diagnostics/Assert.hpp>
#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/client/ClientError.hpp>
#include <TechEngine/platform/window/Window.hpp>

#include <render/GlRequirements.hpp>
#include <render/device/GlRenderDevice.hpp>
#include <render/device/draw/IndexedIndirectCommand.hpp>

#include <glad/gl.h>

#include <cstdint>
#include <string>
#include <string_view>

namespace TechEngine {
    static constexpr std::string_view UNNAMED_PASS = "Render pass";

    GlRenderDevice::~GlRenderDevice() {
        TE_CHECK(getLiveObjectCount() == 0, "RenderDevice was not shutdown before destruction");
    }

#pragma region Buffers
    std::error_code GlRenderDevice::createBuffer(const BufferDescription& description, BufferHandle& out) {
        if (description.size == 0 || (description.usage == BufferUsage::Static && description.initialData.empty()) || (!description.initialData.empty() && description.initialData.size() != description.size)) {
            return ClientError::InvalidRenderDescription;
        }
        unsigned int id = 0;
        glCreateBuffers(1, &id);
        glNamedBufferStorage(id, description.size, description.initialData.data(), description.usage == BufferUsage::Dynamic ? GL_DYNAMIC_STORAGE_BIT : 0);
        if (!description.debugName.empty()) {
            glObjectLabel(GL_BUFFER, id, static_cast<GLsizei>(description.debugName.size()), description.debugName.data());
        }
        out = m_buffers.create(GpuBuffer{id, description.size, description.usage});
        return {};
    }

    void GlRenderDevice::updateBuffer(const BufferHandle buffer, const std::size_t offset, const std::span<const std::byte> data) {
        const GpuBuffer* gpuBuffer = m_buffers.find(buffer);
        TE_CHECK(gpuBuffer != nullptr, "RenderDevice::updateBuffer called with a stale or invalid handle");
        if (gpuBuffer == nullptr) {
            return;
        }
        const bool dynamic = gpuBuffer->usage == BufferUsage::Dynamic;
        const bool inBounds = offset <= gpuBuffer->size && data.size() <= gpuBuffer->size - offset;

        TE_CHECK(dynamic, "RenderDevice::updateBuffer called on a non-dynamic buffer");
        TE_CHECK(inBounds, "RenderDevice::updateBuffer called with an out-of-bounds range");
        if (!dynamic || !inBounds) {
            return;
        }

        glNamedBufferSubData(gpuBuffer->id, offset, data.size(), data.data());
    }

    void GlRenderDevice::destroyBuffer(const BufferHandle buffer) {
        const GpuBuffer* gpuBuffer = m_buffers.find(buffer);
        TE_CHECK(gpuBuffer != nullptr, "RenderDevice::destroyBuffer called with a stale or invalid handle");
        if (gpuBuffer == nullptr) {
            return;
        }
        glDeleteBuffers(1, &gpuBuffer->id);
        m_buffers.destroy(buffer);
    }
#pragma endregion

#pragma region Textures
    std::error_code GlRenderDevice::createTexture(const TextureDescription& description, TextureHandle& out) {
        if (description.width <= 0 || description.height <= 0 || description.mipLevels < 1) {
            return ClientError::InvalidRenderDescription;
        }

        if (description.type == GpuTextureType::Cube && description.width != description.height) {
            return ClientError::InvalidRenderDescription;
        }

        const unsigned int internalFormat = getGlTextureFormat(description.format);
        if (internalFormat == 0) {
            return ClientError::InvalidRenderDescription;
        }
        unsigned int id = 0;
        glCreateTextures(getGlTextureTarget(description.type), 1, &id);
        glTextureStorage2D(id, description.mipLevels, internalFormat, description.width, description.height);
        const bool nearest = description.filter == GpuTextureFilter::Nearest;
        const bool mipmapped = description.mipLevels > 1;
        const int minFilter = nearest ? (mipmapped ? GL_NEAREST_MIPMAP_NEAREST : GL_NEAREST) : (mipmapped ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
        glTextureParameteri(id, GL_TEXTURE_WRAP_S, getGlTextureWrap(description.wrapU));
        glTextureParameteri(id, GL_TEXTURE_WRAP_T, getGlTextureWrap(description.wrapV));
        glTextureParameteri(id, GL_TEXTURE_MIN_FILTER, minFilter);
        glTextureParameteri(id, GL_TEXTURE_MAG_FILTER, nearest ? GL_NEAREST : GL_LINEAR);
        out = m_textures.create(GpuTexture{id, {description.width, description.height}, description.format, description.type, description.mipLevels});
        return {};
    }

    void GlRenderDevice::updateTexture(const TextureHandle texture, const std::uint32_t level, const std::span<const std::byte> data) {
        const GpuTexture* gpuTexture = m_textures.find(texture);
        TE_CHECK(gpuTexture != nullptr, "RenderDevice::updateTexture called with a stale or invalid handle");
        if (gpuTexture == nullptr) {
            return;
        }

        const bool levelInBounds = level < static_cast<std::uint32_t>(gpuTexture->mipLevels);
        TE_CHECK(levelInBounds, "RenderDevice::updateTexture called with a mip level outside the texture");
        if (!levelInBounds) {
            return;
        }

        const bool assetFormat = gpuTexture->format == GpuTextureFormat::Bc7Srgb || gpuTexture->format == GpuTextureFormat::Bc7Unorm || gpuTexture->format == GpuTextureFormat::Bc5Unorm || gpuTexture->format == GpuTextureFormat::Rgb9E5;
        TE_CHECK(assetFormat, "RenderDevice::updateTexture called with a non-asset texture format");
        if (!assetFormat) {
            return;
        }

        const int levelIndex = static_cast<int>(level);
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
        const bool sized = data.size() == expectedBytes;
        TE_CHECK(sized, "RenderDevice::updateTexture needs {0} bytes for this mip level, got {1}", expectedBytes, data.size());
        if (!sized) {
            return;
        }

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
        GpuTexture* gpuTexture = m_textures.find(texture);
        TE_CHECK(gpuTexture != nullptr, "RenderDevice::generateMipmaps called with a stale or invalid handle");
        if (gpuTexture == nullptr) {
            return;
        }
        glGenerateTextureMipmap(gpuTexture->id);
    }

    void GlRenderDevice::makeTextureResident(const TextureHandle texture) {
        GpuTexture* gpuTexture = m_textures.find(texture);
        TE_CHECK(gpuTexture != nullptr, "RenderDevice::makeTextureResident called with a stale or invalid handle");
        if (gpuTexture == nullptr) {
            return;
        }
        const bool resident = gpuTexture->bindlessHandle != 0;
        TE_CHECK(!resident, "RenderDevice::makeTextureResident called on a texture that is already resident");
        if (resident) {
            return;
        }
        const std::uint64_t handle = glGetTextureHandleARB(gpuTexture->id);
        glMakeTextureHandleResidentARB(handle);
        gpuTexture->bindlessHandle = handle;
    }

    std::uint64_t GlRenderDevice::getBindlessHandle(const TextureHandle texture) const {
        const GpuTexture* gpuTexture = m_textures.find(texture);
        TE_CHECK(gpuTexture != nullptr, "RenderDevice::getBindlessHandle called with a stale or invalid handle");
        if (gpuTexture == nullptr) {
            return 0;
        }
        return gpuTexture->bindlessHandle;
    }

    std::uint64_t GlRenderDevice::getNativeTexture(const TextureHandle texture) const {
        const GpuTexture* gpuTexture = m_textures.find(texture);
        TE_CHECK(gpuTexture != nullptr, "RenderDevice::getNativeTexture called with a stale or invalid handle");
        if (gpuTexture == nullptr) {
            return 0;
        }
        return gpuTexture->id;
    }

    void GlRenderDevice::readTexture(const TextureHandle handle, const std::uint32_t level, const std::uint32_t face, const std::span<std::byte> out) const {
        const GpuTexture* texture = m_textures.find(handle);
        TE_CHECK(texture != nullptr, "RenderDevice::readTexture called with a stale or invalid handle");
        if (texture == nullptr) {
            return;
        }

        const bool levelInBounds = level < static_cast<std::uint32_t>(texture->mipLevels);
        TE_CHECK(levelInBounds, "RenderDevice::readTexture called with a mip level outside the texture");
        if (!levelInBounds) {
            return;
        }

        const bool faceInBounds = face < getFaceCount(texture->type);
        TE_CHECK(faceInBounds, "RenderDevice::readTexture called with a face outside the texture");
        if (!faceInBounds) {
            return;
        }

        const std::size_t bytesPerPixel = getReadBytesPerPixel(texture->format);
        TE_CHECK(bytesPerPixel != 0, "RenderDevice::readTexture cannot read a compressed or packed texture");
        if (bytesPerPixel == 0) {
            return;
        }

        const RenderExtent levelExtent = getLevelExtent(texture->extent, level);
        const std::size_t expected = static_cast<std::size_t>(levelExtent.width) * static_cast<std::size_t>(levelExtent.height) * bytesPerPixel;
        const bool sized = out.size() == expected;
        TE_CHECK(sized, "RenderDevice::readTexture needs {0} bytes for this level, got {1}", expected, out.size());
        if (!sized) {
            return;
        }
        const unsigned int pixelFormat = texture->format == GpuTextureFormat::Depth32F ? GL_DEPTH_COMPONENT : GL_RGBA;
        const unsigned int pixelType = texture->format == GpuTextureFormat::Rgba8 ? GL_UNSIGNED_BYTE : GL_FLOAT;
        glGetTextureSubImage(texture->id, static_cast<int>(level), 0, 0, static_cast<int>(face), levelExtent.width, levelExtent.height, 1, pixelFormat, pixelType, static_cast<int>(out.size()), out.data());
    }

    void GlRenderDevice::destroyTexture(const TextureHandle handle) {
        const GpuTexture* gpuTexture = m_textures.find(handle);
        TE_CHECK(gpuTexture != nullptr, "RenderDevice::destroyTexture called with a stale or invalid handle");
        if (gpuTexture == nullptr) {
            return;
        }
        if (gpuTexture->bindlessHandle != 0) {
            glMakeTextureHandleNonResidentARB(gpuTexture->bindlessHandle);
        }
        glDeleteTextures(1, &gpuTexture->id);
        m_textures.destroy(handle);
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

    unsigned int GlRenderDevice::getGlTextureTarget(const GpuTextureType type) const {
        switch (type) {
            case GpuTextureType::Texture2D:
                return GL_TEXTURE_2D;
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
        if (description.vertexSource.empty() || description.fragmentSource.empty()) {
            return ClientError::InvalidRenderDescription;
        }
        unsigned int vertexShader = glCreateShader(GL_VERTEX_SHADER);
        if (!compileShader(vertexShader, description.vertexSource, "vertex")) {
            glDeleteShader(vertexShader);
            return ClientError::ShaderCompileFailed;
        }
        unsigned int fragmentShader = glCreateShader(GL_FRAGMENT_SHADER);
        if (!compileShader(fragmentShader, description.fragmentSource, "fragment")) {
            glDeleteShader(vertexShader);
            glDeleteShader(fragmentShader);
            return ClientError::ShaderCompileFailed;
        }
        unsigned int program = glCreateProgram();
        glAttachShader(program, vertexShader);
        glAttachShader(program, fragmentShader);
        glLinkProgram(program);
        int linkStatus = 0;
        glGetProgramiv(program, GL_LINK_STATUS, &linkStatus);

        if (linkStatus == GL_FALSE) {
            int infoLogLength = 0;
            glGetProgramiv(program, GL_INFO_LOG_LENGTH, &infoLogLength);
            std::string infoLog(infoLogLength, '\0');
            glGetProgramInfoLog(program, infoLogLength, nullptr, infoLog.data());
            TE_LOGGER_ERROR("Failed to link program: {0}", infoLog);
            glDeleteShader(vertexShader);
            glDeleteShader(fragmentShader);
            glDeleteProgram(program);
            return ClientError::ShaderLinkFailed;
        }

        glDetachShader(program, vertexShader);
        glDetachShader(program, fragmentShader);
        glDeleteShader(vertexShader);
        glDeleteShader(fragmentShader);
        out = m_programs.create(GpuProgram{program});

        return {};
    }

    void GlRenderDevice::destroyProgram(const ProgramHandle program) {
        const GpuProgram* gpuProgram = m_programs.find(program);
        TE_CHECK(gpuProgram != nullptr, "RenderDevice::destroyProgram called with a stale or invalid handle");
        if (gpuProgram == nullptr) {
            return;
        }
        glDeleteProgram(gpuProgram->id);
        m_programs.destroy(program);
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
#pragma endregion

#pragma region Pipelines
    std::error_code GlRenderDevice::createPipeline(const PipelineDescription& description, PipelineHandle& out) {
        const GpuProgram* program = m_programs.find(description.program);
        if (program == nullptr) {
            return ClientError::InvalidRenderDescription;
        }

        std::array<std::uint32_t, MAX_VERTEX_BINDINGS> strides{};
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

        out = m_pipelines.create(GpuPipeline{vertexArray, description.program, strides, description.topology, description.cull, description.frontFace, description.depth, description.blend, description.fill});

        return {};
    }

    void GlRenderDevice::destroyPipeline(const PipelineHandle pipeline) {
        const GpuPipeline* gpuPipeline = m_pipelines.find(pipeline);
        TE_CHECK(gpuPipeline != nullptr, "RenderDevice::destroyPipeline called with a stale or invalid handle");
        if (gpuPipeline == nullptr) {
            return;
        }
        glDeleteVertexArrays(1, &gpuPipeline->vertexArray);
        m_pipelines.destroy(pipeline);
    }
#pragma endregion

#pragma region Render targets
    std::error_code GlRenderDevice::createRenderTarget(const RenderTargetDescription& description, RenderTargetHandle& out) {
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

        unsigned int framebuffer = 0;
        glCreateFramebuffers(1, &framebuffer);
        if (colorTexture->type == GpuTextureType::Cube) {
            glNamedFramebufferTextureLayer(framebuffer, GL_COLOR_ATTACHMENT0, colorTexture->id, static_cast<int>(description.colorLevel), static_cast<int>(description.colorFace));
        } else {
            glNamedFramebufferTexture(framebuffer, GL_COLOR_ATTACHMENT0, colorTexture->id, static_cast<int>(description.colorLevel));
        }
        if (depthTexture != nullptr) {
            glNamedFramebufferTexture(framebuffer, GL_DEPTH_ATTACHMENT, depthTexture->id, 0);
        }

        const unsigned int status = glCheckNamedFramebufferStatus(framebuffer, GL_FRAMEBUFFER);
        if (status != GL_FRAMEBUFFER_COMPLETE) {
            glDeleteFramebuffers(1, &framebuffer);
            return ClientError::IncompleteRenderTarget;
        }
        out = m_renderTargets.create(GpuRenderTarget{framebuffer, colorExtent, description.color, description.depth});
        return {};
    }

    void GlRenderDevice::destroyRenderTarget(const RenderTargetHandle target) {
        const GpuRenderTarget* gpuRenderTarget = m_renderTargets.find(target);
        TE_CHECK(gpuRenderTarget != nullptr, "RenderDevice::destroyRenderTarget called with a stale or invalid handle");
        if (gpuRenderTarget == nullptr) {
            return;
        }
        glDeleteFramebuffers(1, &gpuRenderTarget->framebuffer);
        m_renderTargets.destroy(target);
    }
#pragma endregion

#pragma region Passes
    void GlRenderDevice::beginRenderPass(const RenderPassDescription& description) {
        TE_CHECK(!m_inPass, "RenderDevice::beginRenderPass called while a pass is already open");
        if (m_inPass) {
            return;
        }
        const RenderExtent extent = description.extent;
        const bool positive = extent.width >= 0 && extent.height >= 0;
        TE_CHECK(positive, "RenderDevice::beginRenderPass called with a negative extent {0}x{1}", extent.width, extent.height);
        if (!positive) {
            return;
        }

        const GpuRenderTarget* renderTarget = nullptr;
        if (description.target.valid()) {
            renderTarget = m_renderTargets.find(description.target);
            TE_CHECK(renderTarget != nullptr, "RenderDevice::beginRenderPass called with a stale render target");
            if (renderTarget == nullptr) {
                return;
            }

            const bool colorAlive = m_textures.find(renderTarget->color) != nullptr;
            const bool depthAlive = !renderTarget->depth.valid() || m_textures.find(renderTarget->depth) != nullptr;
            TE_CHECK(colorAlive && depthAlive, "RenderDevice::beginRenderPass called with a render target whose colour or depth texture was destroyed");
            if (!colorAlive || !depthAlive) {
                return;
            }

            const bool fits = extent.width <= renderTarget->extent.width && extent.height <= renderTarget->extent.height;
            TE_CHECK(fits, "RenderDevice::beginRenderPass extent {0}x{1} exceeds its {2}x{3} target", extent.width, extent.height, renderTarget->extent.width, renderTarget->extent.height);
            if (!fits) {
                return;
            }
        }

        const std::string_view groupName = description.debugName.empty() ? UNNAMED_PASS : description.debugName;
        glPushDebugGroup(GL_DEBUG_SOURCE_APPLICATION, 0, static_cast<GLsizei>(groupName.size()), groupName.data());
#ifdef TE_PROFILE_ENABLED
        if (description.gpuZone != nullptr) {
            m_passZone.emplace(description.gpuZone, true);
        }
#endif
        glBindFramebuffer(GL_FRAMEBUFFER, renderTarget != nullptr ? renderTarget->framebuffer : 0);
        glViewport(0, 0, extent.width, extent.height);
        glEnable(GL_SCISSOR_TEST);
        glScissor(0, 0, extent.width, extent.height);

        if (description.colorLoad == LoadAction::Clear) {
            glClearBufferfv(GL_COLOR, 0, description.clearColor.data());
        }
        if (description.depthLoad == LoadAction::Clear && (renderTarget == nullptr || renderTarget->depth.valid())) {
            // A depth clear obeys the depth write mask, which the last pipeline bound may have turned off.
            glDepthMask(GL_TRUE);
            glClearBufferfv(GL_DEPTH, 0, &description.clearDepth);
        }

        m_boundPipeline = {};
        m_boundIndexBuffer = {};
        m_inPass = true;
    }

    void GlRenderDevice::endRenderPass() {
        TE_CHECK(m_inPass, "RenderDevice::endRenderPass called while no pass is open");
        if (!m_inPass) {
            return;
        }
        glDisable(GL_SCISSOR_TEST);
        // Code outside the device, such as ImGui's backend, draws into whatever is bound and never binds the window itself.
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
#ifdef TE_PROFILE_ENABLED
        m_passZone.reset();
#endif
        glPopDebugGroup();
        m_inPass = false;
    }
#pragma endregion

#pragma region Drawing
    void GlRenderDevice::bindPipeline(const PipelineHandle pipeline) {
        TE_CHECK(m_inPass, "RenderDevice::bindPipeline called while no pass is open");
        if (!m_inPass) {
            return;
        }
        const GpuPipeline* gpuPipeline = m_pipelines.find(pipeline);
        TE_CHECK(gpuPipeline != nullptr, "RenderDevice::bindPipeline called with a stale or invalid handle");
        if (gpuPipeline == nullptr) {
            return;
        }
        const GpuProgram* gpuProgram = m_programs.find(gpuPipeline->program);
        TE_CHECK(gpuProgram != nullptr, "RenderDevice::bindPipeline called with a pipeline whose program was destroyed");
        if (gpuProgram == nullptr) {
            return;
        }
        m_boundPipeline = pipeline;
        m_boundIndexBuffer = {};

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

        glUseProgram(gpuProgram->id);
        glBindVertexArray(gpuPipeline->vertexArray);
    }

    void GlRenderDevice::bindVertexBuffer(const std::uint32_t binding, const BufferHandle buffer, const std::size_t offset) {
        const GpuPipeline* gpuPipeline = getBoundPipeline("bindVertexBuffer");
        if (gpuPipeline == nullptr) {
            return;
        }
        const bool declared = binding < MAX_VERTEX_BINDINGS && gpuPipeline->strides[binding] > 0;
        TE_CHECK(declared, "RenderDevice::bindVertexBuffer binding {0} is not declared by the bound pipeline", binding);
        if (!declared) {
            return;
        }
        const GpuBuffer* gpuBuffer = m_buffers.find(buffer);
        TE_CHECK(gpuBuffer != nullptr, "RenderDevice::bindVertexBuffer called with a stale or invalid buffer handle");
        if (gpuBuffer == nullptr) {
            return;
        }
        const bool inBounds = offset <= gpuBuffer->size;
        TE_CHECK(inBounds, "RenderDevice::bindVertexBuffer offset {0} is past the buffer's {1} bytes", offset, gpuBuffer->size);
        if (!inBounds) {
            return;
        }
        glVertexArrayVertexBuffer(gpuPipeline->vertexArray, binding, gpuBuffer->id, static_cast<GLintptr>(offset), static_cast<GLsizei>(gpuPipeline->strides[binding]));
    }

    void GlRenderDevice::bindIndexBuffer(const BufferHandle buffer) {
        const GpuPipeline* gpuPipeline = getBoundPipeline("bindIndexBuffer");
        if (gpuPipeline == nullptr) {
            return;
        }
        const GpuBuffer* gpuBuffer = m_buffers.find(buffer);
        TE_CHECK(gpuBuffer != nullptr, "RenderDevice::bindIndexBuffer called with a stale or invalid buffer handle");
        if (gpuBuffer == nullptr) {
            return;
        }
        glVertexArrayElementBuffer(gpuPipeline->vertexArray, gpuBuffer->id);
        m_boundIndexBuffer = buffer;
    }

    void GlRenderDevice::bindStorageBuffer(const std::uint32_t binding, const BufferHandle buffer, const std::size_t offset, const std::size_t size) {
        bindBufferRange(GL_SHADER_STORAGE_BUFFER, binding, buffer, offset, size, "bindStorageBuffer");
    }

    void GlRenderDevice::bindUniformBuffer(const std::uint32_t binding, const BufferHandle buffer, const std::size_t offset, const std::size_t size) {
        bindBufferRange(GL_UNIFORM_BUFFER, binding, buffer, offset, size, "bindUniformBuffer");
    }

    void GlRenderDevice::drawIndexedIndirect(const BufferHandle commands, const std::size_t offset, const std::uint32_t drawCount) {
        const GpuPipeline* gpuPipeline = getBoundPipeline("drawIndexedIndirect");
        if (gpuPipeline == nullptr) {
            return;
        }
        const bool indexed = m_buffers.find(m_boundIndexBuffer) != nullptr;
        TE_CHECK(indexed, "RenderDevice::drawIndexedIndirect called with no live index buffer bound");
        if (!indexed) {
            return;
        }
        const GpuBuffer* gpuBuffer = m_buffers.find(commands);
        TE_CHECK(gpuBuffer != nullptr, "RenderDevice::drawIndexedIndirect called with a stale or invalid command buffer handle");
        if (gpuBuffer == nullptr) {
            return;
        }
        const bool inBounds = offset <= gpuBuffer->size && drawCount * sizeof(IndexedIndirectCommand) <= gpuBuffer->size - offset;
        TE_CHECK(inBounds, "RenderDevice::drawIndexedIndirect range {0}+{1} is past the command buffer's {2} bytes", offset, drawCount * sizeof(IndexedIndirectCommand), gpuBuffer->size);
        if (!inBounds) {
            return;
        }
        const unsigned int mode = gpuPipeline->topology == PrimitiveTopology::Lines ? GL_LINES : GL_TRIANGLES;
        // With no buffer bound here, GL reads the offset as a pointer into client memory.
        glBindBuffer(GL_DRAW_INDIRECT_BUFFER, gpuBuffer->id);
        glMultiDrawElementsIndirect(mode, GL_UNSIGNED_INT, reinterpret_cast<const void*>(offset), static_cast<GLsizei>(drawCount), 0);
    }

    void GlRenderDevice::draw(const std::uint32_t vertexCount, const std::uint32_t firstVertex) {
        const GpuPipeline* gpuPipeline = getBoundPipeline("draw");
        if (gpuPipeline == nullptr) {
            return;
        }
        glDrawArrays(gpuPipeline->topology == PrimitiveTopology::Lines ? GL_LINES : GL_TRIANGLES, static_cast<GLint>(firstVertex), static_cast<GLsizei>(vertexCount));
    }

    void GlRenderDevice::drawIndexed(const std::uint32_t indexCount, const std::uint32_t firstIndex, const std::int32_t baseVertex) {
        const GpuPipeline* gpuPipeline = getBoundPipeline("drawIndexed");
        if (gpuPipeline == nullptr) {
            return;
        }
        const bool indexed = m_buffers.find(m_boundIndexBuffer) != nullptr;
        TE_CHECK(indexed, "RenderDevice::drawIndexed called with no live index buffer bound");
        if (!indexed) {
            return;
        }
        const unsigned int mode = gpuPipeline->topology == PrimitiveTopology::Lines ? GL_LINES : GL_TRIANGLES;
        const auto byteOffset = static_cast<std::uintptr_t>(firstIndex) * sizeof(std::uint32_t);
        glDrawElementsBaseVertex(mode, static_cast<int>(indexCount), GL_UNSIGNED_INT, reinterpret_cast<const void*>(byteOffset), baseVertex);
    }

    void GlRenderDevice::bindBufferRange(const unsigned int target, const std::uint32_t binding, const BufferHandle buffer, const std::size_t offset, const std::size_t size, const char* caller) {
        const GpuBuffer* gpuBuffer = m_buffers.find(buffer);
        TE_CHECK(gpuBuffer != nullptr, "RenderDevice::{0} called with a stale or invalid buffer handle", caller);
        if (gpuBuffer == nullptr) {
            return;
        }
        const bool inBounds = offset <= gpuBuffer->size && size <= gpuBuffer->size - offset;
        TE_CHECK(inBounds, "RenderDevice::{0} range {1}+{2} is past the buffer's {3} bytes", caller, offset, size, gpuBuffer->size);
        if (!inBounds) {
            return;
        }
        glBindBufferRange(target, binding, gpuBuffer->id, static_cast<GLintptr>(offset), static_cast<GLsizeiptr>(size));
    }

    const GpuPipeline* GlRenderDevice::getBoundPipeline(const char* caller) const {
        TE_CHECK(m_inPass, "RenderDevice::{0} called while no pass is open", caller);
        if (!m_inPass) {
            return nullptr;
        }
        const GpuPipeline* gpuPipeline = m_pipelines.find(m_boundPipeline);
        TE_CHECK(gpuPipeline != nullptr, "RenderDevice::{0} called with no live pipeline bound", caller);
        return gpuPipeline;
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
        return m_buffers.size() + m_textures.size() + m_programs.size() + m_pipelines.size() + m_renderTargets.size();
    }

    void GlRenderDevice::shutdown() {
        m_buffers.destroyAll([](const GpuBuffer& buffer) {
            glDeleteBuffers(1, &buffer.id);
        });
        m_textures.destroyAll([](const GpuTexture& texture) {
            if (texture.bindlessHandle != 0) {
                glMakeTextureHandleNonResidentARB(texture.bindlessHandle);
            }
            glDeleteTextures(1, &texture.id);
        });
        m_programs.destroyAll([](const GpuProgram& program) {
            glDeleteProgram(program.id);
        });
        m_pipelines.destroyAll([](const GpuPipeline& pipeline) {
            glDeleteVertexArrays(1, &pipeline.vertexArray);
        });
        m_renderTargets.destroyAll([](const GpuRenderTarget& renderTarget) {
            glDeleteFramebuffers(1, &renderTarget.framebuffer);
        });

        for (const GpuFrameFence& fence: m_frameFences) {
            glDeleteSync(static_cast<GLsync>(fence.sync));
        }

        m_frameFences.clear();
        m_completedFrame = 0;
        m_boundPipeline = {};
        m_boundIndexBuffer = {};
        m_inPass = false;

        if (m_window != nullptr) {
            m_window->releaseContext();
            m_window = nullptr;
        }
    }
#pragma endregion
}
