#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/core/material/Material.hpp>

#include <render/FrameRenderer.hpp>
#include <render/FrameView.hpp>
#include <render/GeometryBuffers.hpp>
#include <render/GpuCopies.hpp>
#include <render/device/RenderDevice.hpp>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <system_error>

namespace TechEngine {
    struct ForwardFrameUniforms {
        Mat4 viewProjection = Mat4(1.0f);
        Vec3 cameraPosition = Vec3(0.0f);
        float farPlane = 0.0f;
    };

    // The engine's forward shaders declare these bindings by number, in engine/assets/client/shaders/ForwardCommon.glsl.
    static constexpr std::uint32_t FRAME_UNIFORM_BINDING = 0;
    static constexpr std::uint32_t MATERIAL_STORAGE_BINDING = 0;
    static constexpr std::uint32_t INSTANCE_WORLD_STORAGE_BINDING = 1;
    static constexpr std::uint32_t DRAW_INSTANCE_STORAGE_BINDING = 2;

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

    static constexpr const char* SHADER_PREAMBLE = "#version 460 core\n#extension GL_ARB_bindless_texture : require\n";

    static constexpr const char* CUTOUT_DEFINE = "#define TE_ALPHA_CUTOUT\n";

    static constexpr const char* BLENDED_DEFINE = "#define TE_ALPHA_BLENDED\n";

    void FrameRenderer::initialize(RenderDevice& device) {
        m_device = &device;
    }

    void FrameRenderer::prepare(const FrameView& frame, const GpuCopies& copies) {
        m_prepared = false;
        m_shapesPrepared = false;
        if (m_device == nullptr) {
            return;
        }

        if (copies.getShaderGeneration() != m_shaderGeneration) {
            m_shaderGeneration = copies.getShaderGeneration();
            const GpuCopy* settingsCopy = copies.findRendererSettings();
            if (settingsCopy == nullptr) {
                return;
            }
            const GpuCopy* shapeShader = copies.findCopy(settingsCopy->shapeShader);
            if (shapeShader != nullptr) {
                buildPassProgram(shapeShader->vertexShaderSource, shapeShader->fragmentShaderSource, describeShapePipeline(), "shape", m_shapeProgram, m_shapePipeline);
            }
            const GpuCopy* gridShader = copies.findCopy(settingsCopy->gridShader);
            if (gridShader != nullptr) {
                buildPassProgram(gridShader->vertexShaderSource, gridShader->fragmentShaderSource, describeGridPipeline(), "grid", m_gridProgram, m_gridPipeline);
            }
            const GpuCopy* forwardShader = copies.findCopy(settingsCopy->forwardShader);
            if (forwardShader == nullptr) {
                return;
            }
            buildPrograms(forwardShader->vertexShaderSource, forwardShader->fragmentShaderSource);
        }

        prepareShapes(frame);

        if (!m_pipelines[0].valid()) {
            return;
        }
        collectDraws(frame, copies);
        m_drawList.build();
        if (m_drawList.getBatches().empty()) {
            return;
        }
        const std::error_code writeError = writeInstanceStreams(frame);
        if (writeError) {
            TE_LOGGER_ERROR("The forward pass skipped a frame because a per-frame buffer was not written: {0}", writeError.message());
            return;
        }
        m_prepared = true;
    }

    void FrameRenderer::draw(const FrameView& frame, const GpuCopies& copies, const ViewDraw& view) {
        if (m_device == nullptr || view.extent.width == 0 || view.extent.height == 0) {
            return;
        }

        m_device->beginRenderPass(RenderPassDescription{view.target, view.extent, LoadAction::Clear, frame.clearColor, StoreAction::Store, LoadAction::Clear, 1.0F});

        const bool drawsShapes = view.drawShapes && m_shapesPrepared;
        const bool drawsGrid = view.drawGrid && m_gridPipeline.valid();
        if (view.camera != nullptr && (m_prepared || drawsShapes || drawsGrid)) {
            ForwardFrameUniforms uniforms;
            uniforms.viewProjection = getViewProjection(*view.camera, view.extent);
            uniforms.cameraPosition = Vec3(view.camera->world[3]);
            uniforms.farPlane = view.camera->settings.farPlane;
            const std::error_code uniformsError = writeStream(m_frameUniforms, std::as_bytes(std::span{&uniforms, 1}));
            if (uniformsError) {
                TE_LOGGER_ERROR("A view was skipped because its uniforms were not written: {0}", uniformsError.message());
                m_device->endRenderPass();
                return;
            }
            m_device->bindUniformBuffer(FRAME_UNIFORM_BINDING, m_frameUniforms.buffer, 0, sizeof(ForwardFrameUniforms));

            if (m_prepared) {
                m_device->bindStorageBuffer(INSTANCE_WORLD_STORAGE_BINDING, m_instanceWorlds.buffer, 0, std::span{frame.instanceWorlds}.size_bytes());
                m_device->bindStorageBuffer(DRAW_INSTANCE_STORAGE_BINDING, m_drawInstances.buffer, 0, std::span{m_drawList.getInstances()}.size_bytes());
                m_device->bindStorageBuffer(MATERIAL_STORAGE_BINDING, copies.getMaterials().getBuffer(), 0, copies.getMaterials().getBufferSize());

                const GeometryBuffers& geometry = copies.getGeometry();
                for (const DrawBatch& batch: m_drawList.getBatches()) {
                    m_device->bindPipeline(m_pipelines[static_cast<std::size_t>(batch.bucket)]);
                    const GeometryBlock& block = geometry.getBlock(batch.block);
                    m_device->bindVertexBuffer(POSITION_BINDING, block.positionsBuffer, 0);
                    m_device->bindVertexBuffer(ATTRIBUTE_BINDING, block.attributesBuffer, 0);
                    m_device->bindIndexBuffer(block.indexBuffer);
                    m_device->drawIndexedIndirect(m_commands.buffer, batch.firstCommand * sizeof(IndexedIndirectCommand), batch.commandCount);
                }
            }
            if (drawsGrid) {
                drawGrid();
            }
            if (drawsShapes) {
                drawShapes();
            }
        }
        m_device->endRenderPass();
    }

    void FrameRenderer::shutdown() {
        if (m_device == nullptr) {
            return;
        }
        destroyStream(m_shapeStream);
        destroyStream(m_commands);
        destroyStream(m_drawInstances);
        destroyStream(m_instanceWorlds);
        destroyStream(m_frameUniforms);
        destroyPassProgram(m_gridProgram, m_gridPipeline);
        destroyPassProgram(m_shapeProgram, m_shapePipeline);
        destroyPrograms();
        m_drawList.clear();
        m_shapeVertices.clear();
        m_prepared = false;
        m_shapesPrepared = false;
        m_shaderGeneration = 0;
        m_device = nullptr;
    }

    void FrameRenderer::buildPrograms(const std::string_view vertexSource, const std::string_view fragmentSource) {
        destroyPrograms();
        const std::string vertex = std::string(SHADER_PREAMBLE) + std::string(vertexSource);
        const std::string fragment = std::string(SHADER_PREAMBLE) + std::string(fragmentSource);
        const std::string cutoutFragment = std::string(SHADER_PREAMBLE) + CUTOUT_DEFINE + std::string(fragmentSource);
        const std::string blendedFragment = std::string(SHADER_PREAMBLE) + BLENDED_DEFINE + std::string(fragmentSource);
        const std::error_code forwardError = m_device->createProgram(ProgramDescription{vertex, fragment}, m_forwardProgram);
        if (forwardError) {
            abandonPrograms("forward program", forwardError);
            return;
        }
        const std::error_code cutoutError = m_device->createProgram(ProgramDescription{vertex, cutoutFragment}, m_cutoutProgram);
        if (cutoutError) {
            abandonPrograms("cut-out program", cutoutError);
            return;
        }
        const std::error_code blendedError = m_device->createProgram(ProgramDescription{vertex, blendedFragment}, m_blendedProgram);
        if (blendedError) {
            abandonPrograms("blended program", blendedError);
            return;
        }
        for (std::size_t bucket = 0; bucket < DRAW_BUCKET_COUNT; bucket++) {
            const PipelineDescription pipeline = describePipeline(static_cast<DrawBucket>(bucket), m_forwardProgram, m_cutoutProgram, m_blendedProgram);
            const std::error_code pipelineError = m_device->createPipeline(pipeline, m_pipelines[bucket]);
            if (pipelineError) {
                abandonPrograms("pipeline", pipelineError);
                return;
            }
        }
    }

    void FrameRenderer::destroyPrograms() {
        for (PipelineHandle& pipeline: m_pipelines) {
            if (pipeline.valid()) {
                m_device->destroyPipeline(pipeline);
                pipeline = {};
            }
        }
        if (m_blendedProgram.valid()) {
            m_device->destroyProgram(m_blendedProgram);
            m_blendedProgram = {};
        }
        if (m_cutoutProgram.valid()) {
            m_device->destroyProgram(m_cutoutProgram);
            m_cutoutProgram = {};
        }
        if (m_forwardProgram.valid()) {
            m_device->destroyProgram(m_forwardProgram);
            m_forwardProgram = {};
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

    std::error_code FrameRenderer::writeInstanceStreams(const FrameView& frame) {
        const std::error_code worldsError = writeStream(m_instanceWorlds, std::as_bytes(std::span{frame.instanceWorlds}));
        if (worldsError) {
            return worldsError;
        }
        const std::error_code instancesError = writeStream(m_drawInstances, std::as_bytes(std::span{m_drawList.getInstances()}));
        if (instancesError) {
            return instancesError;
        }
        return writeStream(m_commands, std::as_bytes(std::span{m_drawList.getCommands()}));
    }

    std::error_code FrameRenderer::writeStream(FrameStreamBuffer& stream, const std::span<const std::byte> data) {
        if (data.size() > stream.capacity) {
            BufferDescription description;
            description.size = std::max(data.size(), stream.capacity * 2);
            description.usage = BufferUsage::Dynamic;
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

    void FrameRenderer::abandonPrograms(const char* step, const std::error_code& error) {
        TE_LOGGER_ERROR("Failed to create the forward pass's {0}, so it draws nothing until a shader upload rebuilds it: {1}", step, error.message());
        destroyPrograms();
    }

    void FrameRenderer::prepareShapes(const FrameView& frame) {
        if (!m_shapePipeline.valid()) {
            return;
        }
        collectShapes(frame);
        if (m_shapeVertices.empty()) {
            return;
        }
        const std::error_code writeError = writeStream(m_shapeStream, std::as_bytes(std::span{m_shapeVertices}));
        if (writeError) {
            TE_LOGGER_ERROR("The shape pass skipped a frame because its vertex buffer was not written: {0}", writeError.message());
            return;
        }
        m_shapesPrepared = true;
    }

    void FrameRenderer::collectShapes(const FrameView& frame) {
        m_shapeVertices.clear();
        // TODO(S12-T7): every camera's and light's visualizer from frame.packet, the selected ones brighter.
    }

    void FrameRenderer::addLine(const Vec3& from, const Vec3& to, const Vec4& color) {
        m_shapeVertices.push_back(ShapeVertex{from, color});
        m_shapeVertices.push_back(ShapeVertex{to, color});
    }

    void FrameRenderer::drawShapes() {
        m_device->bindPipeline(m_shapePipeline);
        m_device->bindVertexBuffer(SHAPE_VERTEX_BINDING, m_shapeStream.buffer, 0);
        m_device->draw(static_cast<std::uint32_t>(m_shapeVertices.size()), 0);
    }

    void FrameRenderer::drawGrid() {
        m_device->bindPipeline(m_gridPipeline);
        m_device->draw(GRID_VERTEX_COUNT, 0);
    }

    void FrameRenderer::buildPassProgram(const std::string_view vertexSource, const std::string_view fragmentSource, PipelineDescription description, const char* pass, ProgramHandle& program, PipelineHandle& pipeline) {
        destroyPassProgram(program, pipeline);
        const std::string vertex = std::string(SHADER_PREAMBLE) + std::string(vertexSource);
        const std::string fragment = std::string(SHADER_PREAMBLE) + std::string(fragmentSource);
        const std::error_code programError = m_device->createProgram(ProgramDescription{vertex, fragment}, program);
        if (programError) {
            TE_LOGGER_ERROR("Failed to create the {0} pass's program, so it draws nothing until a shader upload rebuilds it: {1}", pass, programError.message());
            destroyPassProgram(program, pipeline);
            return;
        }
        description.program = program;
        const std::error_code pipelineError = m_device->createPipeline(description, pipeline);
        if (pipelineError) {
            TE_LOGGER_ERROR("Failed to create the {0} pass's pipeline, so it draws nothing until a shader upload rebuilds it: {1}", pass, pipelineError.message());
            destroyPassProgram(program, pipeline);
        }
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

    PipelineDescription FrameRenderer::describePipeline(const DrawBucket bucket, const ProgramHandle forward, const ProgramHandle cutout, const ProgramHandle blended) {
        PipelineDescription description;
        description.vertexLayout = VertexLayout{GEOMETRY_ATTRIBUTES, GEOMETRY_BINDINGS};
        const bool isCutout = bucket == DrawBucket::Cutout || bucket == DrawBucket::CutoutMirrored || bucket == DrawBucket::CutoutDoubleSided;
        const bool isBlended = bucket == DrawBucket::Blended || bucket == DrawBucket::BlendedMirrored || bucket == DrawBucket::BlendedDoubleSided;
        const bool isMirrored = bucket == DrawBucket::OpaqueMirrored || bucket == DrawBucket::CutoutMirrored || bucket == DrawBucket::BlendedMirrored;
        const bool isDoubleSided = bucket == DrawBucket::OpaqueDoubleSided || bucket == DrawBucket::CutoutDoubleSided || bucket == DrawBucket::BlendedDoubleSided;
        description.program = isCutout ? cutout : (isBlended ? blended : forward);
        description.cull = isDoubleSided ? CullMode::None : CullMode::Back;
        description.frontFace = isMirrored ? FrontFace::Clockwise : FrontFace::CounterClockwise;
        description.depth = DepthState{true, !isBlended, CompareOp::Less};
        description.blend = isBlended ? BlendMode::AlphaBlend : BlendMode::Opaque;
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

    Mat4 FrameRenderer::getViewProjection(const PacketCamera& camera, const RenderExtent& extent) {
        const float aspect = static_cast<float>(extent.width) / static_cast<float>(extent.height);
        const Mat4 projection = glm::perspective(glm::radians(camera.settings.verticalFieldOfView), aspect, camera.settings.nearPlane, camera.settings.farPlane);
        return projection * glm::inverse(camera.world);
    }
}
