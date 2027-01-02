#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/base/diagnostics/Profile.hpp>
#include <TechEngine/core/material/Material.hpp>

#include <render/FrameRenderer.hpp>
#include <render/FrameView.hpp>
#include <render/GeometryBuffers.hpp>
#include <render/GpuCopies.hpp>
#include <render/ViewTargets.hpp>
#include <render/device/GpuZoneSite.hpp>
#include <render/device/IRenderDevice.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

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
        std::uint32_t multisampled = 0;
        std::uint64_t skyCube = 0;
        // 7. block --- 16 bytes ---
        std::uint64_t skyIrradiance = 0;
        float skyIntensity = 0.0f;
        float skyLastMip = 0.0f;
        // 8. block --- 16 bytes ---
        UVec2 viewExtent = UVec2(0);
        float lightBinScale = 0.0f;
        float lightBinOffset = 0.0f;
    };

    struct FinalPassUniforms {
        // 1. block --- 16 bytes ---
        std::uint64_t hdrImage = 0;
        std::uint32_t tonemap = 0;
        std::uint32_t appliesTonemap = 0;
        // 2. block --- 16 bytes ---
        std::uint32_t samples = 1;
        std::uint32_t padding1 = 0;
        std::uint32_t padding2 = 0;
        std::uint32_t padding3 = 0;
    };

    struct SkyPassUniforms {
        // 1. block --- 64 bytes ---
        Mat4 inverseViewProjection = Mat4(1.0f);
        // 2. block --- 16 bytes ---
        std::uint64_t image = 0;
        float scale = 0.0f;
        std::uint32_t padding = 0;
    };

    struct InterpolationUniforms {
        // 1. block --- 16 bytes ---
        float blend = 1.0f;
        std::uint32_t instanceCount = 0;
        std::uint32_t padding1 = 0;
        std::uint32_t padding2 = 0;
    };

    // The engine's forward shaders declare these bindings by number, in engine/assets/client/shaders/forward/ForwardCommon.glsl.
    static constexpr std::uint32_t FRAME_UNIFORM_BINDING = 0;
    // Declared by number in engine/assets/client/shaders/image/Final.frag.glsl.
    static constexpr std::uint32_t FINAL_UNIFORM_BINDING = 1;
    // Declared by number in engine/assets/client/shaders/sky/Sky.frag.glsl.
    static constexpr std::uint32_t SKY_UNIFORM_BINDING = 2;
    static constexpr std::uint32_t MATERIAL_STORAGE_BINDING = 0;
    static constexpr std::uint32_t INSTANCE_WORLD_STORAGE_BINDING = 1;
    static constexpr std::uint32_t DRAW_INSTANCE_STORAGE_BINDING = 2;
    static constexpr std::uint32_t LIGHT_STORAGE_BINDING = 3;
    // Declared by number in Forward.frag.glsl, and the tiles' in engine/assets/client/shaders/lighting/LightTiles.comp.glsl too.
    static constexpr std::uint32_t LIGHT_TILE_STORAGE_BINDING = 4;
    static constexpr std::uint32_t LIGHT_BIN_STORAGE_BINDING = 5;
    // Declared by number in engine/assets/client/shaders/forward/InstanceWorlds.comp.glsl, which writes the worlds at
    // INSTANCE_WORLD_STORAGE_BINDING. The draws bind their own buffers at these storage numbers afterwards.
    static constexpr std::uint32_t INTERPOLATION_UNIFORM_BINDING = 3;
    static constexpr std::uint32_t PREVIOUS_WORLD_STORAGE_BINDING = 2;
    static constexpr std::uint32_t CURRENT_WORLD_STORAGE_BINDING = 3;
    static constexpr std::uint32_t INSTANCE_MATCH_STORAGE_BINDING = 4;

    // Instances in one compute group. Also in engine/assets/client/shaders/forward/InstanceWorlds.comp.glsl.
    static constexpr std::size_t INSTANCE_WORLDS_GROUP_SIZE = 64;

    // Pixels a side. Also in engine/assets/client/shaders/lighting/LightMasks.glsl.
    static constexpr int LIGHT_TILE_SIZE = 32;
    // Tiles a side in one compute group. Also in engine/assets/client/shaders/lighting/LightTiles.comp.glsl.
    static constexpr int LIGHT_TILE_GROUP_SIZE = 8;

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

    static constexpr std::array<VertexAttribute, 1> DEPTH_ATTRIBUTES{
        VertexAttribute{0, POSITION_BINDING, VertexFormat::Float3, 0},
    };
    static constexpr std::array<VertexBinding, 1> DEPTH_BINDINGS{
        VertexBinding{POSITION_BINDING, static_cast<std::uint32_t>(sizeof(Vec3))},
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

    static constexpr int DFG_TABLE_SIZE = 128;

    static constexpr const char* CUTOUT_DEFINE = "#define TE_ALPHA_CUTOUT\n";

    static constexpr const char* BLENDED_DEFINE = "#define TE_ALPHA_BLENDED\n";

    static constexpr const char* DEPTH_ONLY_DEFINE = "#define TE_DEPTH_ONLY\n";

    // The device refuses a program without a fragment stage.
    static constexpr const char* DEPTH_ONLY_FRAGMENT = "void main() {}\n";

    static constexpr const char* MULTISAMPLE_DEFINE = "#define TE_MULTISAMPLE\n";

    void FrameRenderer::initialize(IRenderDevice& device) {
        m_device = &device;
        m_sky.initialize(device);
    }

    void FrameRenderer::prepare(const FrameView& frame, const GpuCopies& copies) {
        m_prepared = false;
        m_stats = RenderStats{};
        if (m_device == nullptr) {
            return;
        }
        m_lights.build(frame);
        m_stats.lights = static_cast<std::uint32_t>(m_lights.getLights().size()) + (hasSun(frame) ? 1 : 0);

        const GpuCopy* settingsCopy = copies.findRendererSettings();
        if (settingsCopy != nullptr) {
            m_settingsTonemap = settingsCopy->tonemap;
            m_settingsAntiAliasing = settingsCopy->antiAliasing;
        }
        if (copies.getShaderGeneration() != m_shaderGeneration) {
            m_shaderGeneration = copies.getShaderGeneration();
            if (settingsCopy == nullptr) {
                return;
            }

            const GpuCopy* shapeShader = copies.findCopy(settingsCopy->shapeShader);
            if (shapeShader != nullptr) {
                m_shapePass.build(*m_device, shapeShader->vertexShaderSource, shapeShader->fragmentShaderSource, describeShapePipeline(), "shape");
                m_shapeFillPass.build(*m_device, shapeShader->vertexShaderSource, shapeShader->fragmentShaderSource, describeShapeFillPipeline(), "shape fill");
            }
            const GpuCopy* gridShader = copies.findCopy(settingsCopy->gridShader);
            if (gridShader != nullptr) {
                m_gridPass.build(*m_device, gridShader->vertexShaderSource, gridShader->fragmentShaderSource, describeGridPipeline(), "grid");
            }
            const GpuCopy* finalShader = copies.findCopy(settingsCopy->finalShader);
            if (finalShader != nullptr) {
                m_finalPass.build(*m_device, finalShader->vertexShaderSource, finalShader->fragmentShaderSource, PassProgram::describeFullscreen(), "final");
                const std::string multisampleFragment = std::string(MULTISAMPLE_DEFINE) + finalShader->fragmentShaderSource;
                m_multisampleFinalPass.build(*m_device, finalShader->vertexShaderSource, multisampleFragment, PassProgram::describeFullscreen(), "multisample final");
            }
            const GpuCopy* dfgShader = copies.findCopy(settingsCopy->dfgShader);
            if (dfgShader != nullptr) {
                m_dfgPass.build(*m_device, dfgShader->vertexShaderSource, dfgShader->fragmentShaderSource, PassProgram::describeFullscreen(), "DFG");
                renderDfgTable();
            }
            const GpuCopy* skyShader = copies.findCopy(settingsCopy->skyShader);
            if (skyShader != nullptr) {
                m_skyPass.build(*m_device, skyShader->vertexShaderSource, skyShader->fragmentShaderSource, PassProgram::describeFullscreen(), "sky");
            }
            m_sky.buildPrograms(*settingsCopy, copies);
            const GpuCopy* lightTilesShader = copies.findCopy(settingsCopy->lightTilesShader);
            if (lightTilesShader != nullptr) {
                m_lightTilesPass.buildCompute(*m_device, lightTilesShader->computeShaderSource, "light tiles");
            }
            const GpuCopy* instanceWorldsShader = copies.findCopy(settingsCopy->instanceWorldsShader);
            if (instanceWorldsShader != nullptr) {
                m_instanceWorldsPass.buildCompute(*m_device, instanceWorldsShader->computeShaderSource, "instance worlds");
            }
            const GpuCopy* forwardShader = copies.findCopy(settingsCopy->forwardShader);
            if (forwardShader == nullptr) {
                return;
            }
            buildPrograms(forwardShader->vertexShaderSource, forwardShader->fragmentShaderSource);
        }
        m_sky.update(findSkyImage(frame, copies));

        if (frame.packet == nullptr || !m_forwardPrograms.pipelines[0].valid() || !m_instanceWorldsPass.program.valid()) {
            return;
        }
        if (needsGrouping(*frame.packet, copies)) {
            const std::error_code groupError = groupDraws(frame, copies);
            if (groupError) {
                TE_LOGGER_ERROR("The forward pass skipped a frame because its packet's buffers were not written: {0}", groupError.message());
                return;
            }
        }
        if (m_drawList.getBatches().empty()) {
            return;
        }
        const std::error_code writeError = writeFrameStreams(frame);
        if (writeError) {
            TE_LOGGER_ERROR("The forward pass skipped a frame because a per-frame buffer was not written: {0}", writeError.message());
            return;
        }
        interpolateInstances(frame);
        m_prepared = true;
        m_stats.drawCommands = static_cast<std::uint32_t>(m_drawList.getCommands().size());
        m_stats.instances = static_cast<std::uint32_t>(m_drawList.getInstances().size());
        m_stats.triangles = m_drawList.getTriangleCount();
    }

    void FrameRenderer::draw(const FrameView& frame, const GpuCopies& copies, const ViewDraw& view) {
        if (m_device == nullptr || view.target == nullptr || view.extent.width == 0 || view.extent.height == 0) {
            return;
        }
        const bool drawsView = prepareView(frame, copies, view);
        const bool drewSky = drawSky(frame, copies, view);
        drawForward(frame, copies, view, drewSky, drawsView);
        drawFinal(frame, view);
    }

    bool FrameRenderer::prepareView(const FrameView& frame, const GpuCopies& copies, const ViewDraw& view) {
        m_isLightMaskReady = false;
        if (view.camera == nullptr || (!m_prepared && !showsShapes(frame, view) && !showsGrid(view))) {
            return false;
        }
        m_isLightMaskReady = writeLightMasks(view);
        const std::error_code uniformsError = writeViewUniforms(frame, copies, *view.camera, view);
        if (uniformsError) {
            TE_LOGGER_ERROR("A view was skipped because its uniforms were not written: {0}", uniformsError.message());
            return false;
        }
        if (m_isLightMaskReady) {
            fillLightTiles(view);
        }
        return true;
    }

    bool FrameRenderer::writeLightMasks(const ViewDraw& view) {
        m_lightBins.build(m_lights.getLights(), *view.camera);
        if (!m_prepared || m_lights.getLights().empty() || !m_lightTilesPass.program.valid()) {
            return false;
        }
        const std::error_code writeError = m_lightBinStream.write(*m_device, std::as_bytes(std::span{m_lightBins.getMasks()}));
        if (writeError) {
            TE_LOGGER_ERROR("A view is drawn without its local lights because its depth bins were not written: {0}", writeError.message());
            return false;
        }
        const std::size_t tileCountX = (view.extent.width + LIGHT_TILE_SIZE - 1) / LIGHT_TILE_SIZE;
        const std::size_t tileCountY = (view.extent.height + LIGHT_TILE_SIZE - 1) / LIGHT_TILE_SIZE;
        const std::size_t tileCount = tileCountX * tileCountY;
        const std::size_t tileStorageSize = tileCount * sizeof(std::uint32_t) * LightBins::getWordCount(m_lights.getLights().size());
        const std::error_code reserveError = m_lightTiles.reserve(*m_device, tileStorageSize);
        if (reserveError) {
            TE_LOGGER_ERROR("A view is drawn without its local lights because the buffer for its light tiles was not created: {0}", reserveError.message());
            return false;
        }
        return true;
    }

    void FrameRenderer::fillLightTiles(const ViewDraw& view) {
        TE_PROFILER_GPU_SITE(lightTilesZone, "Light tiles");
        constexpr int GROUP_PIXELS = LIGHT_TILE_SIZE * LIGHT_TILE_GROUP_SIZE;
        const std::uint32_t groupsX = static_cast<std::uint32_t>((view.extent.width + GROUP_PIXELS - 1) / GROUP_PIXELS);
        const std::uint32_t groupsY = static_cast<std::uint32_t>((view.extent.height + GROUP_PIXELS - 1) / GROUP_PIXELS);
        ComputePassDescription pass;
        pass.debugName = "Light tiles";
        pass.gpuZone = &lightTilesZone;
        m_device->beginComputePass(pass);
        // The pixels of the view drawn before may still be reading the tiles.
        m_device->memoryBarrier();
        m_device->bindUniformBuffer(FRAME_UNIFORM_BINDING, m_frameUniforms.buffer, 0, sizeof(ForwardFrameUniforms));
        m_device->bindStorageBuffer(LIGHT_STORAGE_BINDING, m_lightStream.buffer, 0, std::span{m_lights.getLights()}.size_bytes());
        m_device->bindStorageBuffer(LIGHT_TILE_STORAGE_BINDING, m_lightTiles.buffer, 0, m_lightTiles.capacity);
        m_device->dispatch(m_lightTilesPass.program, groupsX, groupsY, 1);
        m_device->memoryBarrier();
        m_device->endComputePass();
    }

    bool FrameRenderer::drawSky(const FrameView& frame, const GpuCopies& copies, const ViewDraw& view) {
        TE_PROFILER_GPU_SITE(skyZone, "Sky");
        const GpuCopy* image = findSkyImage(frame, copies);
        if (view.viewMode != ViewMode::Lit || view.camera == nullptr || !m_skyPass.pipeline.valid() || image == nullptr || !frame.packet->skyLight.drawAsBackground) {
            return false;
        }

        SkyPassUniforms uniforms;
        const float aspect = static_cast<float>(view.extent.width) / static_cast<float>(view.extent.height);
        Mat4 viewRotation = glm::inverse(view.camera->world);
        viewRotation[3] = Vec4(0.0f, 0.0f, 0.0f, 1.0f);
        uniforms.inverseViewProjection = glm::inverse(view.camera->settings.getProjection(aspect) * viewRotation);
        uniforms.image = m_device->getBindlessHandle(image->texture);
        uniforms.scale = frame.packet->skyLight.intensity * getExposure(view.camera->settings.exposure);

        const std::error_code writeError = m_skyUniforms.write(*m_device, std::as_bytes(std::span{&uniforms, 1}));
        if (writeError) {
            TE_LOGGER_ERROR("The sky pass skipped a view because its uniforms were not written: {0}", writeError.message());
            return false;
        }

        RenderPassDescription pass{view.target->hdrTarget, view.extent, LoadAction::DontCare, frame.clearColor, StoreAction::Store, LoadAction::DontCare, 1.0F};
        pass.debugName = "Sky";
        pass.gpuZone = &skyZone;
        m_device->beginRenderPass(pass);
        m_device->bindUniformBuffer(SKY_UNIFORM_BINDING, m_skyUniforms.buffer, 0, sizeof(SkyPassUniforms));
        m_device->bindPipeline(m_skyPass.pipeline);
        m_device->draw(FULLSCREEN_VERTEX_COUNT, 0);
        m_device->endRenderPass();
        return true;
    }

    const GpuCopy* FrameRenderer::findSkyImage(const FrameView& frame, const GpuCopies& copies) const {
        if (frame.packet == nullptr || !frame.packet->hasSkyLight) {
            return nullptr;
        }
        const GpuCopy* image = copies.findCopy(frame.packet->skyLight.image.handle.slot());
        if (image == nullptr || !image->texture.valid()) {
            return nullptr;
        }
        return image;
    }

    void FrameRenderer::drawForward(const FrameView& frame, const GpuCopies& copies, const ViewDraw& view, const bool keepsColor, const bool drawsView) {
        TE_PROFILER_GPU_SITE(viewZone, "View");
        TE_PROFILER_GPU_SITE(windowZone, "Window");
        const bool isWindow = !view.target->displayTarget.valid();
        const bool drewDepth = drawsView && drawDepthPrePass(frame, copies, view);

        const LoadAction colorLoad = keepsColor ? LoadAction::Load : LoadAction::Clear;
        const LoadAction depthLoad = drewDepth ? LoadAction::Load : LoadAction::Clear;
        RenderPassDescription pass{view.target->hdrTarget, view.extent, colorLoad, frame.clearColor, StoreAction::Store, depthLoad, 1.0F};
        pass.debugName = isWindow ? "Window" : "View";
        pass.gpuZone = isWindow ? &windowZone : &viewZone;
        m_device->beginRenderPass(pass);

        if (drawsView) {
            m_device->bindUniformBuffer(FRAME_UNIFORM_BINDING, m_frameUniforms.buffer, 0, sizeof(ForwardFrameUniforms));
            if (m_prepared) {
                drawScene(frame, copies, getPipelines(view.viewMode));
            }
            if (showsGrid(view)) {
                drawGrid();
            }
            if (showsShapes(frame, view)) {
                drawShapes(frame, view.selection);
            }
        }
        m_device->endRenderPass();
    }

    bool FrameRenderer::drawDepthPrePass(const FrameView& frame, const GpuCopies& copies, const ViewDraw& view) {
        TE_PROFILER_GPU_SITE(depthZone, "Depth pre-pass");
        if (!m_prepared || view.viewMode == ViewMode::Wireframe) {
            return false;
        }

        RenderPassDescription pass{view.target->hdrTarget, view.extent, LoadAction::Load, frame.clearColor, StoreAction::Store, LoadAction::Clear, 1.0F, StoreAction::Store};
        pass.debugName = "Depth pre-pass";
        pass.gpuZone = &depthZone;
        m_device->beginRenderPass(pass);
        m_device->bindUniformBuffer(FRAME_UNIFORM_BINDING, m_frameUniforms.buffer, 0, sizeof(ForwardFrameUniforms));
        drawBatches(frame, copies, m_forwardPrograms.depthPipelines, false);
        m_device->endRenderPass();
        return true;
    }

    std::error_code FrameRenderer::writeViewUniforms(const FrameView& frame, const GpuCopies& copies, const PacketCamera& camera, const ViewDraw& view) {
        ForwardFrameUniforms uniforms;
        uniforms.viewProjection = getViewProjection(camera, view.extent);
        uniforms.cameraPosition = Vec3(camera.world[3]);
        uniforms.farPlane = camera.settings.getClipPlanes().farPlane;
        uniforms.viewMode = static_cast<std::uint32_t>(view.viewMode);
        uniforms.exposure = view.viewMode == ViewMode::Lit ? getExposure(camera.settings.exposure) : 1.0F;
        uniforms.dfgTable = m_dfgTable.valid() ? m_device->getBindlessHandle(m_dfgTable) : 0;

        uniforms.viewExtent = UVec2(view.extent.width, view.extent.height);
        if (m_isLightMaskReady) {
            uniforms.lightCount = static_cast<std::uint32_t>(m_lights.getLights().size());
        }
        uniforms.lightBinScale = m_lightBins.getScale();
        uniforms.lightBinOffset = m_lightBins.getOffset();
        uniforms.multisampled = view.target->samples > 1 ? 1 : 0;
        const GpuCopy* skyImage = findSkyImage(frame, copies);
        if (skyImage != nullptr && m_sky.holds(*skyImage)) {
            uniforms.skyCube = m_device->getBindlessHandle(m_sky.getCube());
            uniforms.skyIrradiance = m_device->getBindlessHandle(m_sky.getIrradiance());
            uniforms.skyIntensity = frame.packet->skyLight.intensity;
            uniforms.skyLastMip = static_cast<float>(SkyLighting::CUBE_MIP_COUNT - 1);
        }

        if (hasSun(frame)) {
            const PacketLight<DirectionalLight>& sun = frame.packet->directionalLights[frame.packet->sunIndex];
            uniforms.toSun = glm::normalize(Vec3(frame.directionalLightWorlds[frame.packet->sunIndex][2]));
            uniforms.sunIlluminance = sun.light.illuminance * Vec3(sun.light.color);
            uniforms.sunAngularRadius = glm::radians(sun.light.angularDiameter) * 0.5F;
            uniforms.hasSun = 1;
        }

        return m_frameUniforms.write(*m_device, std::as_bytes(std::span{&uniforms, 1}));
    }

    void FrameRenderer::drawScene(const FrameView& frame, const GpuCopies& copies, const std::array<PipelineHandle, DRAW_BUCKET_COUNT>& pipelines) {
        m_device->bindStorageBuffer(MATERIAL_STORAGE_BINDING, copies.getMaterials().getBuffer(), 0, copies.getMaterials().getBufferSize());
        if (m_isLightMaskReady) {
            m_device->bindStorageBuffer(LIGHT_STORAGE_BINDING, m_lightStream.buffer, 0, std::span{m_lights.getLights()}.size_bytes());
            m_device->bindStorageBuffer(LIGHT_TILE_STORAGE_BINDING, m_lightTiles.buffer, 0, m_lightTiles.capacity);
            m_device->bindStorageBuffer(LIGHT_BIN_STORAGE_BINDING, m_lightBinStream.buffer, 0, std::span{m_lightBins.getMasks()}.size_bytes());
        }

        m_stats.views++;
        drawBatches(frame, copies, pipelines, true);
    }

    void FrameRenderer::drawBatches(const FrameView& frame, const GpuCopies& copies, const std::span<const PipelineHandle> pipelines, const bool bindsAttributes) const {
        m_device->bindStorageBuffer(INSTANCE_WORLD_STORAGE_BINDING, m_instanceWorlds.buffer, 0, frame.packet->instances.size() * sizeof(Mat4));
        m_device->bindStorageBuffer(DRAW_INSTANCE_STORAGE_BINDING, m_drawInstances.buffer, 0, std::span{m_drawList.getInstances()}.size_bytes());

        const GeometryBuffers& geometry = copies.getGeometry();
        for (const DrawBatch& batch: m_drawList.getBatches()) {
            const std::size_t bucket = static_cast<std::size_t>(batch.bucket);
            if (bucket >= pipelines.size()) {
                continue;
            }
            m_device->bindPipeline(pipelines[bucket]);
            const GeometryBlock& block = geometry.getBlock(batch.block);
            m_device->bindVertexBuffer(POSITION_BINDING, block.positionsBuffer, 0);
            if (bindsAttributes) {
                m_device->bindVertexBuffer(ATTRIBUTE_BINDING, block.attributesBuffer, 0);
            }
            m_device->bindIndexBuffer(block.indexBuffer);
            m_device->drawIndexedIndirect(m_commands.buffer, batch.firstCommand * sizeof(IndexedIndirectCommand), batch.commandCount);
        }
    }

    const RenderStats& FrameRenderer::getStats() const {
        return m_stats;
    }

    AntiAliasing FrameRenderer::getAntiAliasing() const {
        return m_settingsAntiAliasing;
    }

    TextureHandle FrameRenderer::getDfgTable() const {
        return m_dfgTable;
    }

    TextureHandle FrameRenderer::getSkyCube() const {
        return m_sky.getCube();
    }

    TextureHandle FrameRenderer::getSkyIrradiance() const {
        return m_sky.getIrradiance();
    }

    BufferHandle FrameRenderer::getLightTiles() const {
        return m_lightTiles.buffer;
    }

    BufferHandle FrameRenderer::getInstanceWorlds() const {
        return m_instanceWorlds.buffer;
    }

    float FrameRenderer::getExposure(const float ev100) {
        return 1.0f / (1.2f * std::pow(2.0f, ev100));
    }

    void FrameRenderer::shutdown() {
        if (m_device == nullptr) {
            return;
        }
        m_skyUniforms.destroy(*m_device);
        m_finalUniforms.destroy(*m_device);
        m_shapeStream.destroy(*m_device);
        m_shapeTriangleStream.destroy(*m_device);
        m_lightTiles.destroy(*m_device);
        m_lightBinStream.destroy(*m_device);
        m_lightStream.destroy(*m_device);
        m_commands.destroy(*m_device);
        m_drawInstances.destroy(*m_device);
        m_instanceWorlds.destroy(*m_device);
        m_interpolationUniforms.destroy(*m_device);
        m_instanceMatches.destroy(*m_device);
        m_currentWorlds.buffer.destroy(*m_device);
        m_previousWorlds.buffer.destroy(*m_device);
        m_frameUniforms.destroy(*m_device);
        if (m_dfgTarget.valid()) {
            m_device->destroyRenderTarget(m_dfgTarget);
            m_dfgTarget = {};
        }
        if (m_dfgTable.valid()) {
            m_device->destroyTexture(m_dfgTable);
            m_dfgTable = {};
        }
        m_sky.shutdown();
        m_instanceWorldsPass.destroy(*m_device);
        m_lightTilesPass.destroy(*m_device);
        m_skyPass.destroy(*m_device);
        m_dfgPass.destroy(*m_device);
        m_multisampleFinalPass.destroy(*m_device);
        m_finalPass.destroy(*m_device);
        m_gridPass.destroy(*m_device);
        m_shapePass.destroy(*m_device);
        m_shapeFillPass.destroy(*m_device);
        destroyPrograms(m_forwardPrograms);
        m_drawList.clear();
        m_isGrouped = false;
        m_currentWorlds = PacketWorldStream{};
        m_previousWorlds = PacketWorldStream{};
        m_lights = LightList{};
        m_lightBins = LightBins{};
        m_isLightMaskReady = false;
        m_visualizers.clear();
        m_prepared = false;
        m_stats = RenderStats{};
        m_settingsTonemap = Tonemap::PbrNeutral;
        m_settingsAntiAliasing = AntiAliasing::Msaa4x;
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
        const std::string depthOnlyVertex = std::string(SHADER_PREAMBLE) + DEPTH_ONLY_DEFINE + std::string(vertexSource);
        const std::string depthOnlyFragment = std::string(SHADER_PREAMBLE) + DEPTH_ONLY_FRAGMENT;
        const std::error_code depthOnlyError = m_device->createProgram(ProgramDescription{depthOnlyVertex, depthOnlyFragment}, built.depthOnly);
        if (depthOnlyError) {
            abandonPrograms("depth-only program", depthOnlyError, built);
            return;
        }

        for (std::size_t bucket = 0; bucket < DRAW_BUCKET_COUNT; bucket++) {
            const PipelineDescription pipeline = describePipeline(static_cast<DrawBucket>(bucket), built.forward, built.cutout, built.blended, FillMode::Solid, true);
            const std::error_code pipelineError = m_device->createPipeline(pipeline, built.pipelines[bucket]);
            if (pipelineError) {
                abandonPrograms("pipeline", pipelineError, built);
                return;
            }

            const PipelineDescription wireframePipeline = describePipeline(static_cast<DrawBucket>(bucket), built.forward, built.cutout, built.blended, FillMode::Line, false);
            const std::error_code wireframeError = m_device->createPipeline(wireframePipeline, built.wireframePipelines[bucket]);
            if (wireframeError) {
                abandonPrograms("wireframe pipeline", wireframeError, built);
                return;
            }

            if (bucket < OPAQUE_BUCKET_COUNT) {
                const PipelineDescription depthPipeline = describeDepthPipeline(static_cast<DrawBucket>(bucket), built.depthOnly);
                const std::error_code depthError = m_device->createPipeline(depthPipeline, built.depthPipelines[bucket]);
                if (depthError) {
                    abandonPrograms("depth pipeline", depthError, built);
                    return;
                }
            }
        }
        destroyPrograms(m_forwardPrograms);
        m_forwardPrograms = built;
    }

    void FrameRenderer::destroyPrograms(ForwardPrograms& programs) {
        for (const std::span<PipelineHandle> set: {std::span<PipelineHandle>{programs.pipelines}, std::span<PipelineHandle>{programs.wireframePipelines}, std::span<PipelineHandle>{programs.depthPipelines}}) {
            for (PipelineHandle& pipeline: set) {
                if (pipeline.valid()) {
                    m_device->destroyPipeline(pipeline);
                    pipeline = {};
                }
            }
        }
        if (programs.depthOnly.valid()) {
            m_device->destroyProgram(programs.depthOnly);
            programs.depthOnly = {};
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

    bool FrameRenderer::needsGrouping(const FramePacket& frame, const GpuCopies& copies) const {
        if (!m_isGrouped) {
            return true;
        }
        if (frame.sequence != m_groupedSequence) {
            return true;
        }
        if (copies.getDrawGeneration() != m_groupedGeneration) {
            return true;
        }
        return false;
    }

    std::error_code FrameRenderer::groupDraws(const FrameView& frame, const GpuCopies& copies) {
        m_isGrouped = false;
        {
            TE_PROFILER_SCOPE("Render.GroupDraws");
            collectDraws(*frame.packet, copies);
            m_drawList.build();
        }
        if (!m_drawList.getBatches().empty()) {
            TE_PROFILER_SCOPE("Render.UploadPacket");
            const std::error_code drawInstancesError = m_drawInstances.write(*m_device, std::as_bytes(std::span{m_drawList.getInstances()}));
            if (drawInstancesError) {
                return drawInstancesError;
            }
            const std::error_code commandsError = m_commands.write(*m_device, std::as_bytes(std::span{m_drawList.getCommands()}));
            if (commandsError) {
                return commandsError;
            }
            const std::error_code instancesError = writeInstances(frame);
            if (instancesError) {
                return instancesError;
            }
        }
        m_groupedSequence = frame.packet->sequence;
        m_groupedGeneration = copies.getDrawGeneration();
        m_isGrouped = true;
        return {};
    }

    void FrameRenderer::collectDraws(const FramePacket& packet, const GpuCopies& copies) {
        m_drawList.clear();
        for (std::size_t i = 0; i < packet.instances.size(); i++) {
            const PacketInstance& instance = packet.instances[i];
            const GpuCopy* mesh = copies.findCopy(instance.mesh.slot());
            if (mesh == nullptr || mesh->geometry.indexCount == 0) {
                continue;
            }
            const bool mirrored = DrawList::isMirrored(packet.instanceWorlds[i]);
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

    std::error_code FrameRenderer::writeInstances(const FrameView& frame) {
        const auto holds = [](const PacketWorldStream& stream, const std::uint64_t sequence) {
            return stream.isWritten && stream.sequence == sequence;
        };
        const auto upload = [&](PacketWorldStream& stream, const FramePacket& packet) -> std::error_code {
            const std::error_code writeError = stream.buffer.write(*m_device, std::as_bytes(std::span{packet.instanceWorlds}));
            if (writeError) {
                return writeError;
            }
            stream.sequence = packet.sequence;
            stream.isWritten = true;
            return {};
        };

        const bool hasPrevious = frame.previousPacket != nullptr && !frame.previousPacket->instances.empty();
        if (hasPrevious && !holds(m_previousWorlds, frame.previousPacket->sequence)) {
            if (holds(m_currentWorlds, frame.previousPacket->sequence)) {
                std::swap(m_previousWorlds, m_currentWorlds);
            } else {
                const std::error_code previousError = upload(m_previousWorlds, *frame.previousPacket);
                if (previousError) {
                    return previousError;
                }
            }
        }
        if (holds(m_currentWorlds, frame.packet->sequence)) {
            return {};
        }

        // Before the worlds, which mark the packet as held: a frame that fails here then writes both again.
        const std::error_code matchesError = m_instanceMatches.write(*m_device, std::as_bytes(frame.previousInstances));
        if (matchesError) {
            return matchesError;
        }
        return upload(m_currentWorlds, *frame.packet);
    }

    std::error_code FrameRenderer::writeFrameStreams(const FrameView& frame) {
        const std::error_code worldsError = m_instanceWorlds.reserve(*m_device, frame.packet->instances.size() * sizeof(Mat4));
        if (worldsError) {
            return worldsError;
        }
        InterpolationUniforms uniforms;
        uniforms.blend = frame.blend;
        uniforms.instanceCount = static_cast<std::uint32_t>(frame.packet->instances.size());
        const std::error_code uniformsError = m_interpolationUniforms.write(*m_device, std::as_bytes(std::span{&uniforms, 1}));
        if (uniformsError) {
            return uniformsError;
        }

        if (m_lights.getLights().empty()) {
            return {};
        }
        return m_lightStream.write(*m_device, std::as_bytes(std::span{m_lights.getLights()}));
    }

    void FrameRenderer::interpolateInstances(const FrameView& frame) {
        TE_PROFILER_GPU_SITE(instanceWorldsZone, "Instance worlds");
        const std::size_t instanceCount = frame.packet->instances.size();
        ComputePassDescription pass;
        pass.debugName = "Instance worlds";
        pass.gpuZone = &instanceWorldsZone;
        m_device->beginComputePass(pass);
        // The last frame's draws may still be reading the worlds.
        m_device->memoryBarrier();
        m_device->bindUniformBuffer(INTERPOLATION_UNIFORM_BINDING, m_interpolationUniforms.buffer, 0, sizeof(InterpolationUniforms));
        m_device->bindStorageBuffer(INSTANCE_WORLD_STORAGE_BINDING, m_instanceWorlds.buffer, 0, instanceCount * sizeof(Mat4));
        m_device->bindStorageBuffer(CURRENT_WORLD_STORAGE_BINDING, m_currentWorlds.buffer.buffer, 0, instanceCount * sizeof(Mat4));
        m_device->bindStorageBuffer(INSTANCE_MATCH_STORAGE_BINDING, m_instanceMatches.buffer, 0, instanceCount * sizeof(std::uint32_t));
        if (frame.previousPacket != nullptr && !frame.previousPacket->instances.empty()) {
            m_device->bindStorageBuffer(PREVIOUS_WORLD_STORAGE_BINDING, m_previousWorlds.buffer.buffer, 0, frame.previousPacket->instances.size() * sizeof(Mat4));
        }
        m_device->dispatch(m_instanceWorldsPass.program, static_cast<std::uint32_t>((instanceCount + INSTANCE_WORLDS_GROUP_SIZE - 1) / INSTANCE_WORLDS_GROUP_SIZE), 1, 1);
        m_device->memoryBarrier();
        m_device->endComputePass();
    }

    void FrameRenderer::abandonPrograms(const char* step, const std::error_code& error, ForwardPrograms& built) {
        const char* outcome = m_forwardPrograms.pipelines[0].valid() ? "keeps its previous programs" : "draws nothing until a shader upload rebuilds it";
        TE_LOGGER_ERROR("Failed to create the forward pass's {0}, so it {1}: {2}", step, outcome, error.message());
        destroyPrograms(built);
    }

    const std::array<PipelineHandle, DRAW_BUCKET_COUNT>& FrameRenderer::getPipelines(const ViewMode mode) const {
        return mode == ViewMode::Wireframe ? m_forwardPrograms.wireframePipelines : m_forwardPrograms.pipelines;
    }

    void FrameRenderer::drawShapes(const FrameView& frame, const std::span<const Entity> selection) {
        m_visualizers.build(*frame.packet, selection);
        drawShapeVertices(m_shapeStream, m_shapePass.pipeline, m_visualizers.getVertices());
        if (m_shapeFillPass.pipeline.valid()) {
            drawShapeVertices(m_shapeTriangleStream, m_shapeFillPass.pipeline, m_visualizers.getTriangles());
        }
    }

    void FrameRenderer::drawShapeVertices(FrameStreamBuffer& stream, const PipelineHandle pipeline, const std::vector<ShapeVertex>& vertices) {
        if (vertices.empty()) {
            return;
        }
        const std::error_code writeError = stream.write(*m_device, std::as_bytes(std::span{vertices}));
        if (writeError) {
            TE_LOGGER_ERROR("The shape pass skipped part of a view because its {0} buffer was not written: {1}", stream.debugName, writeError.message());
            return;
        }
        m_device->bindPipeline(pipeline);
        m_device->bindVertexBuffer(SHAPE_VERTEX_BINDING, stream.buffer, 0);
        m_device->draw(static_cast<std::uint32_t>(vertices.size()), 0);
    }

    void FrameRenderer::drawGrid() {
        m_device->bindPipeline(m_gridPass.pipeline);
        m_device->draw(GRID_VERTEX_COUNT, 0);
    }

    void FrameRenderer::drawFinal(const FrameView& frame, const ViewDraw& view) {
        TE_PROFILER_GPU_SITE(finalZone, "Final");
        // The clear shows the clear colour until the final shader arrives; the triangle then covers it.
        RenderPassDescription pass{view.target->displayTarget, view.extent, LoadAction::Clear, frame.clearColor, StoreAction::Store, LoadAction::DontCare, 1.0F};
        pass.debugName = "Final";
        pass.gpuZone = &finalZone;
        m_device->beginRenderPass(pass);

        const PassProgram& finalPass = view.target->samples > 1 ? m_multisampleFinalPass : m_finalPass;
        if (finalPass.pipeline.valid()) {
            FinalPassUniforms uniforms;
            uniforms.hdrImage = m_device->getBindlessHandle(view.target->hdrColor);
            uniforms.tonemap = static_cast<std::uint32_t>(view.overridesTonemap ? view.tonemap : m_settingsTonemap);
            uniforms.appliesTonemap = view.viewMode == ViewMode::Lit ? 1 : 0;
            uniforms.samples = static_cast<std::uint32_t>(view.target->samples);

            const std::error_code writeError = m_finalUniforms.write(*m_device, std::as_bytes(std::span{&uniforms, 1}));
            if (writeError) {
                TE_LOGGER_ERROR("The final pass skipped a view because its uniforms were not written: {0}", writeError.message());
                m_device->endRenderPass();
                return;
            }
            m_device->bindUniformBuffer(FINAL_UNIFORM_BINDING, m_finalUniforms.buffer, 0, sizeof(FinalPassUniforms));
            m_device->bindPipeline(finalPass.pipeline);
            m_device->draw(FULLSCREEN_VERTEX_COUNT, 0);
        }

        m_device->endRenderPass();
    }

    void FrameRenderer::renderDfgTable() {
        TE_PROFILER_GPU_SITE(dfgZone, "DFG");
        if (!m_dfgPass.pipeline.valid()) {
            return;
        }
        if (!m_dfgTable.valid()) {
            TextureDescription description;
            description.width = DFG_TABLE_SIZE;
            description.height = DFG_TABLE_SIZE;
            description.format = GpuTextureFormat::Rgba16F;
            description.sampler.wrapU = GpuTextureWrap::Clamp;
            description.sampler.wrapV = GpuTextureWrap::Clamp;
            description.sampler.filter = GpuTextureFilter::Linear;
            description.debugName = "DFG table";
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
        m_device->bindPipeline(m_dfgPass.pipeline);
        m_device->draw(FULLSCREEN_VERTEX_COUNT, 0);
        m_device->endRenderPass();
    }

    PipelineDescription FrameRenderer::describePipeline(const DrawBucket bucket, const ProgramHandle forward, const ProgramHandle cutout, const ProgramHandle blended, const FillMode fill, const bool afterDepthPrePass) {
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
        const bool isOpaque = !isCutout && !isBlended;
        if (afterDepthPrePass && isOpaque) {
            description.depth = DepthState{true, false, CompareOp::LessOrEqual};
        } else {
            description.depth = DepthState{true, !isBlended, CompareOp::Less};
        }
        description.blend = isBlended ? BlendMode::AlphaBlend : BlendMode::Opaque;
        description.fill = fill;
        description.alphaToCoverage = isCutout;
        return description;
    }

    PipelineDescription FrameRenderer::describeDepthPipeline(const DrawBucket bucket, const ProgramHandle depthOnly) {
        PipelineDescription description = describePipeline(bucket, depthOnly, depthOnly, depthOnly, FillMode::Solid, false);
        description.vertexLayout = VertexLayout{DEPTH_ATTRIBUTES, DEPTH_BINDINGS};
        description.writesColor = false;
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

    PipelineDescription FrameRenderer::describeShapeFillPipeline() {
        PipelineDescription description = describeShapePipeline();
        description.topology = PrimitiveTopology::Triangles;
        description.blend = BlendMode::AlphaBlend;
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

    bool FrameRenderer::hasSun(const FrameView& frame) {
        return frame.packet != nullptr && frame.packet->hasSun && frame.packet->sunIndex < frame.directionalLightWorlds.size();
    }

    bool FrameRenderer::showsShapes(const FrameView& frame, const ViewDraw& view) const {
        return view.drawShapes && m_shapePass.pipeline.valid() && frame.packet != nullptr;
    }

    bool FrameRenderer::showsGrid(const ViewDraw& view) const {
        return view.drawGrid && m_gridPass.pipeline.valid();
    }

    Mat4 FrameRenderer::getViewProjection(const PacketCamera& camera, const RenderExtent& extent) {
        const float aspect = static_cast<float>(extent.width) / static_cast<float>(extent.height);
        return camera.settings.getProjection(aspect) * glm::inverse(camera.world);
    }
}
