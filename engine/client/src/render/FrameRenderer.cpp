#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/core/material/Material.hpp>

#include <render/FrameRenderer.hpp>
#include <render/FrameView.hpp>
#include <render/GeometryBuffers.hpp>
#include <render/GpuCopies.hpp>
#include <render/ViewTargets.hpp>
#include <render/device/GpuZoneSite.hpp>
#include <render/device/IRenderDevice.hpp>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <system_error>

namespace TechEngine {
    struct ForwardFrameUniforms {
        // 1. block --- 64 bytes ---
        Mat4 viewProjection = Mat4(1.0f);
        // 2. block --- 16 bytes ---
        Vec3 cameraPosition = Vec3(0.0f);
        float farPlane = 0.0f;
        // 3. block --- 16 bytes ---
        std::uint32_t viewMode = 0;
        float exposure = 1.0f;
        std::uint64_t dfgTable = 0;
        // 4. block --- 16 bytes ---
        Vec3 toSun = Vec3(0.0f);
        std::uint32_t hasSun = 0;
        // 5. block --- 16 bytes ---
        Vec3 sunIlluminance = Vec3(0.0f);
        float sunAngularRadius = 0.0f;
        // 6. block --- 16 bytes ---
        std::uint32_t lightCount = 0;
        std::uint32_t padding1 = 0;
        std::uint32_t padding2 = 0;
        std::uint32_t padding3 = 0;
    };

    struct FinalPassUniforms {
        // 1. block --- 16 bytes ---
        std::uint64_t hdrImage = 0;
        std::uint32_t tonemap = 0;
        std::uint32_t appliesTonemap = 0;
    };

    struct SkyPassUniforms {
        // 1. block --- 64 bytes ---
        Mat4 inverseViewProjection = Mat4(1.0f);
        // 2. block --- 16 bytes ---
        std::uint64_t image = 0;
        float scale = 0.0f;
        std::uint32_t padding = 0;
    };

    // The engine's forward shaders declare these bindings by number, in engine/assets/client/shaders/ForwardCommon.glsl.
    static constexpr std::uint32_t FRAME_UNIFORM_BINDING = 0;
    // Declared by number in engine/assets/client/shaders/Final.frag.glsl.
    static constexpr std::uint32_t FINAL_UNIFORM_BINDING = 1;
    // Declared by number in engine/assets/client/shaders/Sky.frag.glsl.
    static constexpr std::uint32_t SKY_UNIFORM_BINDING = 2;
    static constexpr std::uint32_t MATERIAL_STORAGE_BINDING = 0;
    static constexpr std::uint32_t INSTANCE_WORLD_STORAGE_BINDING = 1;
    static constexpr std::uint32_t DRAW_INSTANCE_STORAGE_BINDING = 2;
    static constexpr std::uint32_t LIGHT_STORAGE_BINDING = 3;

    static constexpr std::uint32_t POSITION_BINDING = 0;
    static constexpr std::uint32_t ATTRIBUTE_BINDING = 1;

    static constexpr std::array<VertexAttribute, 4> GEOMETRY_ATTRIBUTES{
        VertexAttribute{0, POSITION_BINDING, VertexFormat::Float3, 0},
        VertexAttribute{1, ATTRIBUTE_BINDING, VertexFormat::Float3, static_cast<std::uint32_t>(offsetof(GeometryAttributes, normal))},
        VertexAttribute{2, ATTRIBUTE_BINDING, VertexFormat::Float4, static_cast<std::uint32_t>(offsetof(GeometryAttributes, tangent))},
        VertexAttribute{3, ATTRIBUTE_BINDING, VertexFormat::Float2, static_cast<std::uint32_t>(offsetof(GeometryAttributes, uv0))},
    };
    static constexpr std::array<VertexBinding, 2> GEOMETRY_BINDINGS{
        VertexBinding{POSITION_BINDING, static_cast<std::uint32_t>(sizeof(Vec3))},
        VertexBinding{ATTRIBUTE_BINDING, static_cast<std::uint32_t>(sizeof(GeometryAttributes))},
    };

    static constexpr std::uint32_t SHAPE_VERTEX_BINDING = 0;

    static constexpr std::array<VertexAttribute, 2> SHAPE_ATTRIBUTES{
        VertexAttribute{0, SHAPE_VERTEX_BINDING, VertexFormat::Float3, static_cast<std::uint32_t>(offsetof(ShapeVertex, position))},
        VertexAttribute{1, SHAPE_VERTEX_BINDING, VertexFormat::Float4, static_cast<std::uint32_t>(offsetof(ShapeVertex, color))},
    };
    static constexpr std::array<VertexBinding, 1> SHAPE_BINDINGS{
        VertexBinding{SHAPE_VERTEX_BINDING, static_cast<std::uint32_t>(sizeof(ShapeVertex))},
    };

    // Two triangles, whose corners Grid.vert.glsl makes from gl_VertexID.
    static constexpr std::uint32_t GRID_VERTEX_COUNT = 6;

    // One triangle that covers the target, whose corners Final.vert.glsl, Dfg.vert.glsl and Sky.vert.glsl make from gl_VertexID.
    static constexpr std::uint32_t FULLSCREEN_VERTEX_COUNT = 3;

    static constexpr int DFG_TABLE_SIZE = 128;

    static constexpr const char* SHADER_PREAMBLE = "#version 460 core\n#extension GL_ARB_bindless_texture : require\n";

    static constexpr const char* CUTOUT_DEFINE = "#define TE_ALPHA_CUTOUT\n";

    static constexpr const char* BLENDED_DEFINE = "#define TE_ALPHA_BLENDED\n";

    void FrameRenderer::initialize(IRenderDevice& device) {
        m_device = &device;
    }

    void FrameRenderer::prepare(const FrameView& frame, const GpuCopies& copies) {
        m_prepared = false;
        m_stats = RenderStats{};
        if (m_device == nullptr) {
            return;
        }
        m_lights.build(frame);
        m_stats.lights = static_cast<std::uint32_t>(m_lights.getLights().size()) + (hasSun(frame) ? 1 : 0);

        if (copies.getShaderGeneration() != m_shaderGeneration) {
            m_shaderGeneration = copies.getShaderGeneration();
            const GpuCopy* settingsCopy = copies.findRendererSettings();
            if (settingsCopy == nullptr) {
                return;
            }

            m_settingsTonemap = settingsCopy->tonemap;
            const GpuCopy* shapeShader = copies.findCopy(settingsCopy->shapeShader);
            if (shapeShader != nullptr) {
                buildPassProgram(shapeShader->vertexShaderSource, shapeShader->fragmentShaderSource, describeShapePipeline(), "shape", m_shapeProgram, m_shapePipeline);
            }
            const GpuCopy* gridShader = copies.findCopy(settingsCopy->gridShader);
            if (gridShader != nullptr) {
                buildPassProgram(gridShader->vertexShaderSource, gridShader->fragmentShaderSource, describeGridPipeline(), "grid", m_gridProgram, m_gridPipeline);
            }
            const GpuCopy* finalShader = copies.findCopy(settingsCopy->finalShader);
            if (finalShader != nullptr) {
                buildPassProgram(finalShader->vertexShaderSource, finalShader->fragmentShaderSource, describeFullscreenPipeline(), "final", m_finalProgram, m_finalPipeline);
            }
            const GpuCopy* dfgShader = copies.findCopy(settingsCopy->dfgShader);
            if (dfgShader != nullptr) {
                buildPassProgram(dfgShader->vertexShaderSource, dfgShader->fragmentShaderSource, describeFullscreenPipeline(), "DFG", m_dfgProgram, m_dfgPipeline);
                renderDfgTable();
            }
            const GpuCopy* skyShader = copies.findCopy(settingsCopy->skyShader);
            if (skyShader != nullptr) {
                buildPassProgram(skyShader->vertexShaderSource, skyShader->fragmentShaderSource, describeFullscreenPipeline(), "sky", m_skyProgram, m_skyPipeline);
            }
            const GpuCopy* forwardShader = copies.findCopy(settingsCopy->forwardShader);
            if (forwardShader == nullptr) {
                return;
            }
            buildPrograms(forwardShader->vertexShaderSource, forwardShader->fragmentShaderSource);
        }

        if (!m_forwardPrograms.pipelines[0].valid()) {
            return;
        }
        collectDraws(frame, copies);
        m_drawList.build();
        if (m_drawList.getBatches().empty()) {
            return;
        }
        const std::error_code writeError = writeFrameStreams(frame);
        if (writeError) {
            TE_LOGGER_ERROR("The forward pass skipped a frame because a per-frame buffer was not written: {0}", writeError.message());
            return;
        }
        m_prepared = true;
        m_stats.drawCommands = static_cast<std::uint32_t>(m_drawList.getCommands().size());
        m_stats.instances = static_cast<std::uint32_t>(m_drawList.getInstances().size());
        m_stats.triangles = m_drawList.getTriangleCount();
    }

    void FrameRenderer::draw(const FrameView& frame, const GpuCopies& copies, const ViewDraw& view) {
        if (m_device == nullptr || view.target == nullptr || view.extent.width == 0 || view.extent.height == 0) {
            return;
        }
        const bool drewSky = drawSky(frame, copies, view);
        drawForward(frame, copies, view, drewSky);
        drawFinal(frame, view);
    }

    bool FrameRenderer::drawSky(const FrameView& frame, const GpuCopies& copies, const ViewDraw& view) {
        TE_PROFILER_GPU_SITE(skyZone, "Sky");
        const GpuCopy* image = findSkyImage(frame, copies, view);
        if (image == nullptr) {
            return false;
        }

        SkyPassUniforms uniforms;
        const float aspect = static_cast<float>(view.extent.width) / static_cast<float>(view.extent.height);
        Mat4 viewRotation = glm::inverse(view.camera->world);
        viewRotation[3] = Vec4(0.0f, 0.0f, 0.0f, 1.0f);
        uniforms.inverseViewProjection = glm::inverse(view.camera->settings.getProjection(aspect) * viewRotation);
        uniforms.image = m_device->getBindlessHandle(image->texture);
        uniforms.scale = frame.packet->skyLight.intensity * getExposure(view.camera->settings.exposure);

        const std::error_code writeError = writeStream(m_skyUniforms, std::as_bytes(std::span{&uniforms, 1}));
        if (writeError) {
            TE_LOGGER_ERROR("The sky pass skipped a view because its uniforms were not written: {0}", writeError.message());
            return false;
        }

        RenderPassDescription pass{view.target->hdrTarget, view.extent, LoadAction::DontCare, frame.clearColor, StoreAction::Store, LoadAction::DontCare, 1.0F};
        pass.debugName = "Sky";
        pass.gpuZone = &skyZone;
        m_device->beginRenderPass(pass);
        m_device->bindUniformBuffer(SKY_UNIFORM_BINDING, m_skyUniforms.buffer, 0, sizeof(SkyPassUniforms));
        m_device->bindPipeline(m_skyPipeline);
        m_device->draw(FULLSCREEN_VERTEX_COUNT, 0);
        m_device->endRenderPass();
        return true;
    }

    const GpuCopy* FrameRenderer::findSkyImage(const FrameView& frame, const GpuCopies& copies, const ViewDraw& view) const {
        if (view.viewMode != ViewMode::Lit || view.camera == nullptr || frame.packet == nullptr || !m_skyPipeline.valid()) {
            return nullptr;
        }
        const FramePacket& packet = *frame.packet;
        if (!packet.hasSkyLight || !packet.skyLight.drawAsBackground) {
            return nullptr;
        }
        const GpuCopy* image = copies.findCopy(packet.skyLight.image.handle.slot());
        if (image == nullptr || !image->texture.valid()) {
            return nullptr;
        }
        return image;
    }

    void FrameRenderer::drawForward(const FrameView& frame, const GpuCopies& copies, const ViewDraw& view, const bool keepsColor) {
        TE_PROFILER_GPU_SITE(viewZone, "View");
        TE_PROFILER_GPU_SITE(windowZone, "Window");
        const bool isWindow = !view.target->displayTarget.valid();
        const LoadAction colorLoad = keepsColor ? LoadAction::Load : LoadAction::Clear;
        RenderPassDescription pass{view.target->hdrTarget, view.extent, colorLoad, frame.clearColor, StoreAction::Store, LoadAction::Clear, 1.0F};
        pass.debugName = isWindow ? "Window" : "View";
        pass.gpuZone = isWindow ? &windowZone : &viewZone;
        m_device->beginRenderPass(pass);

        const bool drawsShapes = view.drawShapes && m_shapePipeline.valid() && frame.packet != nullptr;
        const bool drawsGrid = view.drawGrid && m_gridPipeline.valid();
        if (view.camera != nullptr && (m_prepared || drawsShapes || drawsGrid)) {
            const std::error_code uniformsError = writeViewUniforms(frame, *view.camera, view);
            if (uniformsError) {
                TE_LOGGER_ERROR("A view was skipped because its uniforms were not written: {0}", uniformsError.message());
            } else {
                if (m_prepared) {
                    drawScene(frame, copies, view.viewMode);
                }
                if (drawsGrid) {
                    drawGrid();
                }
                if (drawsShapes) {
                    drawShapes(frame, view.selection);
                }
            }
        }
        m_device->endRenderPass();
    }

    std::error_code FrameRenderer::writeViewUniforms(const FrameView& frame, const PacketCamera& camera, const ViewDraw& view) {
        ForwardFrameUniforms uniforms;
        uniforms.viewProjection = getViewProjection(camera, view.extent);
        uniforms.cameraPosition = Vec3(camera.world[3]);
        uniforms.farPlane = camera.settings.farPlane;
        uniforms.viewMode = static_cast<std::uint32_t>(view.viewMode);
        uniforms.exposure = view.viewMode == ViewMode::Lit ? getExposure(camera.settings.exposure) : 1.0F;
        uniforms.dfgTable = m_dfgTable.valid() ? m_device->getBindlessHandle(m_dfgTable) : 0;

        uniforms.lightCount = static_cast<std::uint32_t>(m_lights.getLights().size());

        if (hasSun(frame)) {
            const PacketLight<DirectionalLight>& sun = frame.packet->directionalLights[frame.packet->sunIndex];
            uniforms.toSun = glm::normalize(Vec3(frame.directionalLightWorlds[frame.packet->sunIndex][2]));
            uniforms.sunIlluminance = sun.light.illuminance * Vec3(sun.light.color);
            uniforms.sunAngularRadius = glm::radians(sun.light.angularDiameter) * 0.5F;
            uniforms.hasSun = 1;
        }

        const std::error_code writeError = writeStream(m_frameUniforms, std::as_bytes(std::span{&uniforms, 1}));
        if (writeError) {
            return writeError;
        }
        m_device->bindUniformBuffer(FRAME_UNIFORM_BINDING, m_frameUniforms.buffer, 0, sizeof(ForwardFrameUniforms));
        return {};
    }

    void FrameRenderer::drawScene(const FrameView& frame, const GpuCopies& copies, const ViewMode mode) {
        m_device->bindStorageBuffer(INSTANCE_WORLD_STORAGE_BINDING, m_instanceWorlds.buffer, 0, std::span{frame.instanceWorlds}.size_bytes());
        m_device->bindStorageBuffer(DRAW_INSTANCE_STORAGE_BINDING, m_drawInstances.buffer, 0, std::span{m_drawList.getInstances()}.size_bytes());
        m_device->bindStorageBuffer(MATERIAL_STORAGE_BINDING, copies.getMaterials().getBuffer(), 0, copies.getMaterials().getBufferSize());
        if (!m_lights.getLights().empty()) {
            m_device->bindStorageBuffer(LIGHT_STORAGE_BINDING, m_lightStream.buffer, 0, std::span{m_lights.getLights()}.size_bytes());
        }

        m_stats.views++;
        const GeometryBuffers& geometry = copies.getGeometry();
        const std::array<PipelineHandle, DRAW_BUCKET_COUNT>& pipelines = getPipelines(mode);
        for (const DrawBatch& batch: m_drawList.getBatches()) {
            m_device->bindPipeline(pipelines[static_cast<std::size_t>(batch.bucket)]);
            const GeometryBlock& block = geometry.getBlock(batch.block);
            m_device->bindVertexBuffer(POSITION_BINDING, block.positionsBuffer, 0);
            m_device->bindVertexBuffer(ATTRIBUTE_BINDING, block.attributesBuffer, 0);
            m_device->bindIndexBuffer(block.indexBuffer);
            m_device->drawIndexedIndirect(m_commands.buffer, batch.firstCommand * sizeof(IndexedIndirectCommand), batch.commandCount);
        }
    }

    const RenderStats& FrameRenderer::getStats() const {
        return m_stats;
    }

    TextureHandle FrameRenderer::getDfgTable() const {
        return m_dfgTable;
    }

    float FrameRenderer::getExposure(const float ev100) {
        return 1.0f / (1.2f * std::pow(2.0f, ev100));
    }

    void FrameRenderer::shutdown() {
        if (m_device == nullptr) {
            return;
        }
        destroyStream(m_skyUniforms);
        destroyStream(m_finalUniforms);
        destroyStream(m_shapeStream);
        destroyStream(m_lightStream);
        destroyStream(m_commands);
        destroyStream(m_drawInstances);
        destroyStream(m_instanceWorlds);
        destroyStream(m_frameUniforms);
        if (m_dfgTarget.valid()) {
            m_device->destroyRenderTarget(m_dfgTarget);
            m_dfgTarget = {};
        }
        if (m_dfgTable.valid()) {
            m_device->destroyTexture(m_dfgTable);
            m_dfgTable = {};
        }
        destroyPassProgram(m_skyProgram, m_skyPipeline);
        destroyPassProgram(m_dfgProgram, m_dfgPipeline);
        destroyPassProgram(m_finalProgram, m_finalPipeline);
        destroyPassProgram(m_gridProgram, m_gridPipeline);
        destroyPassProgram(m_shapeProgram, m_shapePipeline);
        destroyPrograms(m_forwardPrograms);
        m_drawList.clear();
        m_lights = LightList{};
        m_visualizers.clear();
        m_prepared = false;
        m_stats = RenderStats{};
        m_settingsTonemap = Tonemap::PbrNeutral;
        m_shaderGeneration = 0;
        m_device = nullptr;
    }

    void FrameRenderer::buildPrograms(const std::string_view vertexSource, const std::string_view fragmentSource) {
        const std::string vertex = std::string(SHADER_PREAMBLE) + std::string(vertexSource);
        const std::string fragment = std::string(SHADER_PREAMBLE) + std::string(fragmentSource);
        const std::string cutoutFragment = std::string(SHADER_PREAMBLE) + CUTOUT_DEFINE + std::string(fragmentSource);
        const std::string blendedFragment = std::string(SHADER_PREAMBLE) + BLENDED_DEFINE + std::string(fragmentSource);
        ForwardPrograms built;
        const std::error_code forwardError = m_device->createProgram(ProgramDescription{vertex, fragment}, built.forward);
        if (forwardError) {
            abandonPrograms("forward program", forwardError, built);
            return;
        }
        const std::error_code cutoutError = m_device->createProgram(ProgramDescription{vertex, cutoutFragment}, built.cutout);
        if (cutoutError) {
            abandonPrograms("cut-out program", cutoutError, built);
            return;
        }
        const std::error_code blendedError = m_device->createProgram(ProgramDescription{vertex, blendedFragment}, built.blended);
        if (blendedError) {
            abandonPrograms("blended program", blendedError, built);
            return;
        }
        for (std::size_t bucket = 0; bucket < DRAW_BUCKET_COUNT; bucket++) {
            const PipelineDescription pipeline = describePipeline(static_cast<DrawBucket>(bucket), built.forward, built.cutout, built.blended, FillMode::Solid);
            const std::error_code pipelineError = m_device->createPipeline(pipeline, built.pipelines[bucket]);
            if (pipelineError) {
                abandonPrograms("pipeline", pipelineError, built);
                return;
            }
            const PipelineDescription wireframePipeline = describePipeline(static_cast<DrawBucket>(bucket), built.forward, built.cutout, built.blended, FillMode::Line);
            const std::error_code wireframeError = m_device->createPipeline(wireframePipeline, built.wireframePipelines[bucket]);
            if (wireframeError) {
                abandonPrograms("wireframe pipeline", wireframeError, built);
                return;
            }
        }
        destroyPrograms(m_forwardPrograms);
        m_forwardPrograms = built;
    }

    void FrameRenderer::destroyPrograms(ForwardPrograms& programs) {
        for (std::array<PipelineHandle, DRAW_BUCKET_COUNT>* set: {&programs.pipelines, &programs.wireframePipelines}) {
            for (PipelineHandle& pipeline: *set) {
                if (pipeline.valid()) {
                    m_device->destroyPipeline(pipeline);
                    pipeline = {};
                }
            }
        }
        if (programs.blended.valid()) {
            m_device->destroyProgram(programs.blended);
            programs.blended = {};
        }
        if (programs.cutout.valid()) {
            m_device->destroyProgram(programs.cutout);
            programs.cutout = {};
        }
        if (programs.forward.valid()) {
            m_device->destroyProgram(programs.forward);
            programs.forward = {};
        }
    }

    void FrameRenderer::collectDraws(const FrameView& frame, const GpuCopies& copies) {
        m_drawList.clear();
        if (frame.packet == nullptr) {
            return;
        }
        const FramePacket& packet = *frame.packet;
        for (std::size_t i = 0; i < packet.instances.size(); i++) {
            const PacketInstance& instance = packet.instances[i];
            const GpuCopy* mesh = copies.findCopy(instance.mesh.slot());
            if (mesh == nullptr || mesh->geometry.indexCount == 0) {
                continue;
            }
            const bool mirrored = DrawList::isMirrored(frame.instanceWorlds[i]);
            for (std::size_t s = 0; s < mesh->meshSlots.size(); s++) {
                const GpuMeshSlot& meshSlot = mesh->meshSlots[s];
                if (meshSlot.indexCount == 0) {
                    continue;
                }
                const ResourceSlotId materialSlot = s < instance.materialCount ? packet.materials[instance.firstMaterial + s].slot() : meshSlot.defaultMaterial;
                const GpuCopy* material = copies.findCopy(materialSlot);
                const bool usable = material != nullptr && material->materialRecord != DEFAULT_MATERIAL_RECORD;

                DrawItem item;
                item.block = mesh->geometry.block;
                item.firstIndex = mesh->geometry.firstIndex + meshSlot.firstIndex;
                item.indexCount = meshSlot.indexCount;
                item.baseVertex = static_cast<std::int32_t>(mesh->geometry.baseVertex);
                item.materialRecord = usable ? material->materialRecord : DEFAULT_MATERIAL_RECORD;
                item.instance = static_cast<std::uint32_t>(i);
                item.bucket = usable ? DrawList::selectBucket(material->alphaMode, material->doubleSided, mirrored) : DrawList::selectBucket(MaterialAlphaMode::Opaque, false, mirrored);
                m_drawList.add(item);
            }
        }
    }

    std::error_code FrameRenderer::writeFrameStreams(const FrameView& frame) {
        const std::error_code worldsError = writeStream(m_instanceWorlds, std::as_bytes(std::span{frame.instanceWorlds}));
        if (worldsError) {
            return worldsError;
        }
        const std::error_code instancesError = writeStream(m_drawInstances, std::as_bytes(std::span{m_drawList.getInstances()}));
        if (instancesError) {
            return instancesError;
        }
        const std::error_code commandsError = writeStream(m_commands, std::as_bytes(std::span{m_drawList.getCommands()}));
        if (commandsError) {
            return commandsError;
        }

        if (m_lights.getLights().empty()) {
            return {};
        }
        return writeStream(m_lightStream, std::as_bytes(std::span{m_lights.getLights()}));
    }

    std::error_code FrameRenderer::writeStream(FrameStreamBuffer& stream, const std::span<const std::byte> data) {
        if (data.size() > stream.capacity) {
            BufferDescription description;
            description.size = std::max(data.size(), stream.capacity * 2);
            description.usage = BufferUsage::Dynamic;
            description.debugName = stream.debugName;
            BufferHandle buffer;
            const std::error_code createError = m_device->createBuffer(description, buffer);
            if (createError) {
                return createError;
            }
            // GL keeps a deleted buffer alive until the frames that bound it have finished.
            if (stream.buffer.valid()) {
                m_device->destroyBuffer(stream.buffer);
            }
            stream.buffer = buffer;
            stream.capacity = description.size;
        }
        m_device->updateBuffer(stream.buffer, 0, data);
        return {};
    }

    void FrameRenderer::destroyStream(FrameStreamBuffer& stream) {
        if (stream.buffer.valid()) {
            m_device->destroyBuffer(stream.buffer);
            stream.buffer = {};
        }
        stream.capacity = 0;
    }

    void FrameRenderer::abandonPrograms(const char* step, const std::error_code& error, ForwardPrograms& built) {
        const char* outcome = m_forwardPrograms.pipelines[0].valid() ? "keeps its previous programs" : "draws nothing until a shader upload rebuilds it";
        TE_LOGGER_ERROR("Failed to create the forward pass's {0}, so it {1}: {2}", step, outcome, error.message());
        destroyPrograms(built);
    }

    const std::array<PipelineHandle, DRAW_BUCKET_COUNT>& FrameRenderer::getPipelines(const ViewMode mode) const {
        if (mode == ViewMode::Wireframe) {
            return m_forwardPrograms.wireframePipelines;
        } else {
            return m_forwardPrograms.pipelines;
        }
    }

    void FrameRenderer::drawShapes(const FrameView& frame, const std::span<const Entity> selection) {
        m_visualizers.build(*frame.packet, selection);
        const std::vector<ShapeVertex>& vertices = m_visualizers.getVertices();
        if (vertices.empty()) {
            return;
        }
        const std::error_code writeError = writeStream(m_shapeStream, std::as_bytes(std::span{vertices}));
        if (writeError) {
            TE_LOGGER_ERROR("The shape pass skipped a view because its vertex buffer was not written: {0}", writeError.message());
            return;
        }
        m_device->bindPipeline(m_shapePipeline);
        m_device->bindVertexBuffer(SHAPE_VERTEX_BINDING, m_shapeStream.buffer, 0);
        m_device->draw(static_cast<std::uint32_t>(vertices.size()), 0);
    }

    void FrameRenderer::drawGrid() {
        m_device->bindPipeline(m_gridPipeline);
        m_device->draw(GRID_VERTEX_COUNT, 0);
    }

    void FrameRenderer::drawFinal(const FrameView& frame, const ViewDraw& view) {
        TE_PROFILER_GPU_SITE(finalZone, "Final");
        // The clear shows the clear colour until the final shader arrives; the triangle then covers it.
        RenderPassDescription pass{view.target->displayTarget, view.extent, LoadAction::Clear, frame.clearColor, StoreAction::Store, LoadAction::DontCare, 1.0F};
        pass.debugName = "Final";
        pass.gpuZone = &finalZone;
        m_device->beginRenderPass(pass);

        if (m_finalPipeline.valid()) {
            FinalPassUniforms uniforms;
            uniforms.hdrImage = m_device->getBindlessHandle(view.target->hdrColor);
            uniforms.tonemap = static_cast<std::uint32_t>(view.overridesTonemap ? view.tonemap : m_settingsTonemap);
            uniforms.appliesTonemap = view.viewMode == ViewMode::Lit ? 1 : 0;

            const std::error_code writeError = writeStream(m_finalUniforms, std::as_bytes(std::span{&uniforms, 1}));
            if (writeError) {
                TE_LOGGER_ERROR("The final pass skipped a view because its uniforms were not written: {0}", writeError.message());
                m_device->endRenderPass();
                return;
            }
            m_device->bindUniformBuffer(FINAL_UNIFORM_BINDING, m_finalUniforms.buffer, 0, sizeof(FinalPassUniforms));
            m_device->bindPipeline(m_finalPipeline);
            m_device->draw(FULLSCREEN_VERTEX_COUNT, 0);
        }

        m_device->endRenderPass();
    }

    void FrameRenderer::renderDfgTable() {
        TE_PROFILER_GPU_SITE(dfgZone, "DFG");
        if (!m_dfgPipeline.valid()) {
            return;
        }
        if (!m_dfgTable.valid()) {
            TextureDescription description;
            description.width = DFG_TABLE_SIZE;
            description.height = DFG_TABLE_SIZE;
            description.format = GpuTextureFormat::Rgba16F;
            description.wrapU = GpuTextureWrap::Clamp;
            description.wrapV = GpuTextureWrap::Clamp;
            description.filter = GpuTextureFilter::Linear;
            const std::error_code createError = m_device->createTexture(description, m_dfgTable);
            if (createError) {
                TE_LOGGER_ERROR("Failed to create the DFG table texture: {0}", createError.message());
                return;
            }
            m_device->makeTextureResident(m_dfgTable);
            const std::error_code targetError = m_device->createRenderTarget(RenderTargetDescription{m_dfgTable, TextureHandle{}}, m_dfgTarget);
            if (targetError) {
                TE_LOGGER_ERROR("Failed to create the DFG table render target: {0}", targetError.message());
                m_device->destroyTexture(m_dfgTable);
                m_dfgTable = {};
                return;
            }
        }

        RenderPassDescription pass{m_dfgTarget, RenderExtent{DFG_TABLE_SIZE, DFG_TABLE_SIZE}, LoadAction::Clear, {0, 0, 0, 1}, StoreAction::Store, LoadAction::DontCare, 1.0F};
        pass.debugName = "DFG";
        pass.gpuZone = &dfgZone;
        m_device->beginRenderPass(pass);
        m_device->bindPipeline(m_dfgPipeline);
        m_device->draw(FULLSCREEN_VERTEX_COUNT, 0);
        m_device->endRenderPass();
    }

    void FrameRenderer::buildPassProgram(const std::string_view vertexSource, const std::string_view fragmentSource, PipelineDescription description, const char* pass, ProgramHandle& program, PipelineHandle& pipeline) {
        const std::string vertex = std::string(SHADER_PREAMBLE) + std::string(vertexSource);
        const std::string fragment = std::string(SHADER_PREAMBLE) + std::string(fragmentSource);
        ProgramHandle builtProgram;
        PipelineHandle builtPipeline;
        const char* outcome = pipeline.valid() ? "keeps its previous program" : "draws nothing until a shader upload rebuilds it";
        const std::error_code programError = m_device->createProgram(ProgramDescription{vertex, fragment}, builtProgram);
        if (programError) {
            TE_LOGGER_ERROR("Failed to create the {0} pass's program, so it {1}: {2}", pass, outcome, programError.message());
            destroyPassProgram(builtProgram, builtPipeline);
            return;
        }
        description.program = builtProgram;
        const std::error_code pipelineError = m_device->createPipeline(description, builtPipeline);
        if (pipelineError) {
            TE_LOGGER_ERROR("Failed to create the {0} pass's pipeline, so it {1}: {2}", pass, outcome, pipelineError.message());
            destroyPassProgram(builtProgram, builtPipeline);
            return;
        }
        destroyPassProgram(program, pipeline);
        program = builtProgram;
        pipeline = builtPipeline;
    }

    void FrameRenderer::destroyPassProgram(ProgramHandle& program, PipelineHandle& pipeline) {
        if (pipeline.valid()) {
            m_device->destroyPipeline(pipeline);
            pipeline = {};
        }
        if (program.valid()) {
            m_device->destroyProgram(program);
            program = {};
        }
    }

    PipelineDescription FrameRenderer::describePipeline(const DrawBucket bucket, const ProgramHandle forward, const ProgramHandle cutout, const ProgramHandle blended, const FillMode fill) {
        PipelineDescription description;
        description.vertexLayout = VertexLayout{GEOMETRY_ATTRIBUTES, GEOMETRY_BINDINGS};
        const bool isCutout = bucket == DrawBucket::Cutout || bucket == DrawBucket::CutoutMirrored || bucket == DrawBucket::CutoutDoubleSided || bucket == DrawBucket::CutoutDoubleSidedMirrored;
        const bool isBlended = bucket == DrawBucket::Blended || bucket == DrawBucket::BlendedMirrored || bucket == DrawBucket::BlendedDoubleSided || bucket == DrawBucket::BlendedDoubleSidedMirrored;
        const bool isMirrored = bucket == DrawBucket::OpaqueMirrored || bucket == DrawBucket::CutoutMirrored || bucket == DrawBucket::BlendedMirrored || bucket == DrawBucket::OpaqueDoubleSidedMirrored || bucket == DrawBucket::CutoutDoubleSidedMirrored ||
                                bucket == DrawBucket::BlendedDoubleSidedMirrored;
        const bool isDoubleSided = bucket == DrawBucket::OpaqueDoubleSided || bucket == DrawBucket::CutoutDoubleSided || bucket == DrawBucket::BlendedDoubleSided || bucket == DrawBucket::OpaqueDoubleSidedMirrored || bucket == DrawBucket::CutoutDoubleSidedMirrored ||
                                   bucket == DrawBucket::BlendedDoubleSidedMirrored;
        description.program = isCutout ? cutout : (isBlended ? blended : forward);
        description.cull = isDoubleSided ? CullMode::None : CullMode::Back;
        description.frontFace = isMirrored ? FrontFace::Clockwise : FrontFace::CounterClockwise;
        description.depth = DepthState{true, !isBlended, CompareOp::Less};
        description.blend = isBlended ? BlendMode::AlphaBlend : BlendMode::Opaque;
        description.fill = fill;
        return description;
    }

    PipelineDescription FrameRenderer::describeShapePipeline() {
        PipelineDescription description;
        description.vertexLayout = VertexLayout{SHAPE_ATTRIBUTES, SHAPE_BINDINGS};
        description.topology = PrimitiveTopology::Lines;
        description.cull = CullMode::None;
        description.depth = DepthState{true, false, CompareOp::Less};
        description.blend = BlendMode::Opaque;
        return description;
    }

    PipelineDescription FrameRenderer::describeGridPipeline() {
        PipelineDescription description;
        description.topology = PrimitiveTopology::Triangles;
        description.cull = CullMode::None;
        description.depth = DepthState{true, false, CompareOp::Less};
        description.blend = BlendMode::AlphaBlend;
        return description;
    }

    PipelineDescription FrameRenderer::describeFullscreenPipeline() {
        PipelineDescription description;
        description.topology = PrimitiveTopology::Triangles;
        description.cull = CullMode::None;
        description.depth = DepthState{false, false, CompareOp::Always};
        description.blend = BlendMode::Opaque;
        return description;
    }

    bool FrameRenderer::hasSun(const FrameView& frame) {
        return frame.packet != nullptr && frame.packet->hasSun && frame.packet->sunIndex < frame.directionalLightWorlds.size();
    }

    Mat4 FrameRenderer::getViewProjection(const PacketCamera& camera, const RenderExtent& extent) {
        const float aspect = static_cast<float>(extent.width) / static_cast<float>(extent.height);
        return camera.settings.getProjection(aspect) * glm::inverse(camera.world);
    }
}
