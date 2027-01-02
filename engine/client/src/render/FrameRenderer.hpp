#pragma once

#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/client/render/RenderView.hpp>
#include <TechEngine/core/TimingMetrics.hpp>
#include <TechEngine/core/renderer/AntiAliasing.hpp>
#include <TechEngine/core/renderer/Tonemap.hpp>
#include <TechEngine/core/scene/Entity.hpp>

#include <render/DrawList.hpp>
#include <render/FrameStreamBuffer.hpp>
#include <render/LightBins.hpp>
#include <render/LightList.hpp>
#include <render/PassProgram.hpp>
#include <render/SkyLighting.hpp>
#include <render/Visualizers.hpp>
#include <render/device/RenderExtent.hpp>
#include <render/device/RenderHandle.hpp>
#include <render/device/pipeline/Pipeline.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <system_error>
#include <vector>

namespace TechEngine {
    struct FramePacket;
    struct FrameView;
    struct GpuCopy;
    struct PacketCamera;
    struct ViewTarget;
    class GpuCopies;
    class IRenderDevice;

    struct ForwardPrograms {
        ProgramHandle forward;
        ProgramHandle cutout;
        ProgramHandle blended;
        ProgramHandle depthOnly;
        // The opaque ones write no depth, so they need the pre-pass's.
        std::array<PipelineHandle, DRAW_BUCKET_COUNT> pipelines{};
        std::array<PipelineHandle, DRAW_BUCKET_COUNT> wireframePipelines{};
        std::array<PipelineHandle, OPAQUE_BUCKET_COUNT> depthPipelines{};
    };

    struct ViewDraw {
        // Null draws nothing.
        const ViewTarget* target = nullptr;
        RenderExtent extent;
        // Null clears the image and draws nothing into it; the final pass still writes it out.
        const PacketCamera* camera = nullptr;
        bool drawShapes = false;
        bool drawGrid = false;
        std::span<const Entity> selection;
        ViewMode viewMode = ViewMode::Lit;
        bool overridesTonemap = false;
        Tonemap tonemap = Tonemap::PbrNeutral;
    };

    // The instance worlds of one packet.
    struct PacketWorldStream {
        FrameStreamBuffer buffer{{}, 0, "Packet worlds"};
        // Of the packet the buffer holds, read only when isWritten is set.
        std::uint64_t sequence = 0;
        bool isWritten = false;
    };

    class FrameRenderer {
    private:
        IRenderDevice* m_device = nullptr;
        ForwardPrograms m_forwardPrograms;
        LightList m_lights;

        DrawList m_drawList;
        // What m_drawList was grouped from, read only when m_isGrouped is set.
        std::uint64_t m_groupedSequence = 0;
        std::uint64_t m_groupedGeneration = 0;
        bool m_isGrouped = false;

        FrameStreamBuffer m_frameUniforms{{}, 0, "Frame uniforms"};
        FrameStreamBuffer m_drawInstances{{}, 0, "Draw instances"};
        FrameStreamBuffer m_commands{{}, 0, "Draw commands"};
        FrameStreamBuffer m_lightStream{{}, 0, "Lights"};

        PassProgram m_instanceWorldsPass;
        PacketWorldStream m_previousWorlds;
        PacketWorldStream m_currentWorlds;
        FrameStreamBuffer m_instanceMatches{{}, 0, "Instance matches"};
        FrameStreamBuffer m_interpolationUniforms{{}, 0, "Interpolation uniforms"};
        // Written by the instance worlds pass, never by the CPU.
        FrameStreamBuffer m_instanceWorlds{{}, 0, "Instance worlds"};

        // These hold the masks of the view being drawn, and the next view overwrites them.
        PassProgram m_lightTilesPass;
        LightBins m_lightBins;
        FrameStreamBuffer m_lightBinStream{{}, 0, "Light bins"};
        FrameStreamBuffer m_lightTiles{{}, 0, "Light tiles"};
        bool m_isLightMaskReady = false;

        PassProgram m_shapePass;
        // The shape shader again, for the see-through triangles.
        PassProgram m_shapeFillPass;

        Visualizers m_visualizers;
        FrameStreamBuffer m_shapeStream{{}, 0, "Shape vertices"};
        FrameStreamBuffer m_shapeTriangleStream{{}, 0, "Shape triangles"};

        PassProgram m_gridPass;

        PassProgram m_finalPass;
        // The final shader again, for a multisampled image.
        PassProgram m_multisampleFinalPass;

        FrameStreamBuffer m_finalUniforms{{}, 0, "Final uniforms"};

        PassProgram m_dfgPass;
        TextureHandle m_dfgTable;
        RenderTargetHandle m_dfgTarget;

        PassProgram m_skyPass;
        FrameStreamBuffer m_skyUniforms{{}, 0, "Sky uniforms"};

        SkyLighting m_sky;

        Tonemap m_settingsTonemap = Tonemap::PbrNeutral;
        AntiAliasing m_settingsAntiAliasing = AntiAliasing::Msaa4x;
        bool m_prepared = false;

        std::uint64_t m_shaderGeneration = 0;
        RenderStats m_stats;

    public:
        FrameRenderer() = default;

        FrameRenderer(const FrameRenderer&) = delete;

        FrameRenderer& operator=(const FrameRenderer&) = delete;

        FrameRenderer(FrameRenderer&&) = delete;

        FrameRenderer& operator=(FrameRenderer&&) = delete;

        void initialize(IRenderDevice& device);

        void prepare(const FrameView& frame, const GpuCopies& copies);

        void draw(const FrameView& frame, const GpuCopies& copies, const ViewDraw& view);

        // Filled by prepare and the draws after it.
        const RenderStats& getStats() const;

        // The renderer settings' value as of the last prepare.
        AntiAliasing getAntiAliasing() const;

        TextureHandle getDfgTable() const;

        TextureHandle getSkyCube() const;

        TextureHandle getSkyIrradiance() const;

        // The last drawn view's masks, tile by tile from the bottom left. Null until a view with local lights is drawn.
        BufferHandle getLightTiles() const;

        // The last prepared frame's blended worlds, in the packet's instance order. Null until a frame with a draw is prepared.
        BufferHandle getInstanceWorlds() const;

        void shutdown();

        static float getExposure(float ev100);

    private:
        bool needsGrouping(const FramePacket& packet, const GpuCopies& copies) const;

        std::error_code groupDraws(const FrameView& frame, const GpuCopies& copies);

        void collectDraws(const FramePacket& packet, const GpuCopies& copies);

        // Leaves both world streams and the matches holding the frame's two packets.
        std::error_code writeInstances(const FrameView& frame);

        std::error_code writeFrameStreams(const FrameView& frame);

        void interpolateInstances(const FrameView& frame);

        // A failure logs and keeps the previous programs, or leaves none when there were none.
        void buildPrograms(std::string_view vertexSource, std::string_view fragmentSource);

        void destroyPrograms(ForwardPrograms& programs);

        void abandonPrograms(const char* step, const std::error_code& error, ForwardPrograms& built);

        const std::array<PipelineHandle, DRAW_BUCKET_COUNT>& getPipelines(ViewMode mode) const;

        bool prepareView(const FrameView& frame, const GpuCopies& copies, const ViewDraw& view);

        bool writeLightMasks(const ViewDraw& view);

        void fillLightTiles(const ViewDraw& view);

        // True when it drew, so the forward pass keeps the image's colour instead of clearing it.
        bool drawSky(const FrameView& frame, const GpuCopies& copies, const ViewDraw& view);

        // Null when the packet has no active sky light, or its image has no texture yet.
        const GpuCopy* findSkyImage(const FrameView& frame, const GpuCopies& copies) const;

        void drawForward(const FrameView& frame, const GpuCopies& copies, const ViewDraw& view, bool keepsColor, bool drawsView);

        // True when it drew, so the forward pass keeps the depth instead of clearing it. Needs the view's uniforms written.
        bool drawDepthPrePass(const FrameView& frame, const GpuCopies& copies, const ViewDraw& view);

        std::error_code writeViewUniforms(const FrameView& frame, const GpuCopies& copies, const PacketCamera& camera, const ViewDraw& view);

        // Only inside a forward pass whose view uniforms are bound.
        void drawScene(const FrameView& frame, const GpuCopies& copies, const std::array<PipelineHandle, DRAW_BUCKET_COUNT>& pipelines);

        void drawBatches(const FrameView& frame, const GpuCopies& copies, std::span<const PipelineHandle> pipelines, bool bindsAttributes) const;

        void drawShapes(const FrameView& frame, std::span<const Entity> selection);

        void drawShapeVertices(FrameStreamBuffer& stream, PipelineHandle pipeline, const std::vector<ShapeVertex>& vertices);

        void drawGrid();

        // Writes the view's HDR image to its display texture, or to the window for the window's target.
        void drawFinal(const FrameView& frame, const ViewDraw& view);

        void renderDfgTable();

        static PipelineDescription describePipeline(DrawBucket bucket, ProgramHandle forward, ProgramHandle cutout, ProgramHandle blended, FillMode fill, bool afterDepthPrePass);

        static PipelineDescription describeDepthPipeline(DrawBucket bucket, ProgramHandle depthOnly);

        static PipelineDescription describeShapePipeline();

        static PipelineDescription describeShapeFillPipeline();

        static PipelineDescription describeGridPipeline();

        static Mat4 getViewProjection(const PacketCamera& camera, const RenderExtent& extent);

        static bool hasSun(const FrameView& frame);

        bool showsShapes(const FrameView& frame, const ViewDraw& view) const;

        bool showsGrid(const ViewDraw& view) const;
    };
}
