#pragma once

#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/client/render/RenderView.hpp>
#include <TechEngine/core/TimingMetrics.hpp>
#include <TechEngine/core/renderer/Tonemap.hpp>
#include <TechEngine/core/scene/Entity.hpp>

#include <render/DrawList.hpp>
#include <render/LightList.hpp>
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
    struct FrameView;
    struct GpuCopy;
    struct PacketCamera;
    struct ViewTarget;
    class GpuCopies;
    class IRenderDevice;

    struct FrameStreamBuffer {
        BufferHandle buffer;
        std::size_t capacity = 0;
        std::string_view debugName{};
    };

    struct ForwardPrograms {
        ProgramHandle forward;
        ProgramHandle cutout;
        ProgramHandle blended;
        std::array<PipelineHandle, DRAW_BUCKET_COUNT> pipelines{};
        std::array<PipelineHandle, DRAW_BUCKET_COUNT> wireframePipelines{};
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

    class FrameRenderer {
    private:
        IRenderDevice* m_device = nullptr;
        ForwardPrograms m_forwardPrograms;
        DrawList m_drawList;
        LightList m_lights;

        FrameStreamBuffer m_frameUniforms{{}, 0, "Frame uniforms"};
        FrameStreamBuffer m_instanceWorlds{{}, 0, "Instance worlds"};
        FrameStreamBuffer m_drawInstances{{}, 0, "Draw instances"};
        FrameStreamBuffer m_commands{{}, 0, "Draw commands"};
        FrameStreamBuffer m_lightStream{{}, 0, "Lights"};

        ProgramHandle m_shapeProgram;
        PipelineHandle m_shapePipeline;

        Visualizers m_visualizers;
        FrameStreamBuffer m_shapeStream{{}, 0, "Shape vertices"};

        ProgramHandle m_gridProgram;
        PipelineHandle m_gridPipeline;

        ProgramHandle m_finalProgram;
        PipelineHandle m_finalPipeline;

        FrameStreamBuffer m_finalUniforms{{}, 0, "Final uniforms"};

        ProgramHandle m_dfgProgram;
        PipelineHandle m_dfgPipeline;
        TextureHandle m_dfgTable;
        RenderTargetHandle m_dfgTarget;

        ProgramHandle m_skyProgram;
        PipelineHandle m_skyPipeline;
        FrameStreamBuffer m_skyUniforms{{}, 0, "Sky uniforms"};

        Tonemap m_settingsTonemap = Tonemap::PbrNeutral;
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

        // Once per frame, after this frame's uploads are applied. Every draw until the next prepare must pass the same frame and copies.
        void prepare(const FrameView& frame, const GpuCopies& copies);

        void draw(const FrameView& frame, const GpuCopies& copies, const ViewDraw& view);

        // Filled by prepare and the draws after it.
        const RenderStats& getStats() const;

        // Null until the DFG shader has arrived and its pass has run.
        TextureHandle getDfgTable() const;

        void shutdown();

        static float getExposure(float ev100);

    private:
        void collectDraws(const FrameView& frame, const GpuCopies& copies);

        std::error_code writeFrameStreams(const FrameView& frame);

        std::error_code writeStream(FrameStreamBuffer& stream, std::span<const std::byte> data);

        void destroyStream(FrameStreamBuffer& stream);

        // A failure logs and keeps the previous programs, or leaves none when there were none.
        void buildPrograms(std::string_view vertexSource, std::string_view fragmentSource);

        void destroyPrograms(ForwardPrograms& programs);

        void abandonPrograms(const char* step, const std::error_code& error, ForwardPrograms& built);

        const std::array<PipelineHandle, DRAW_BUCKET_COUNT>& getPipelines(ViewMode mode) const;

        // True when it drew, so the forward pass keeps the image's colour instead of clearing it.
        bool drawSky(const FrameView& frame, const GpuCopies& copies, const ViewDraw& view);

        // Null when the view draws no sky.
        const GpuCopy* findSkyImage(const FrameView& frame, const GpuCopies& copies, const ViewDraw& view) const;

        void drawForward(const FrameView& frame, const GpuCopies& copies, const ViewDraw& view, bool keepsColor);

        std::error_code writeViewUniforms(const FrameView& frame, const PacketCamera& camera, const ViewDraw& view);

        // Only inside a forward pass whose view uniforms are bound.
        void drawScene(const FrameView& frame, const GpuCopies& copies, ViewMode mode);

        void drawShapes(const FrameView& frame, std::span<const Entity> selection);

        void drawGrid();

        // Writes the view's HDR image to its display texture, or to the window for the window's target.
        void drawFinal(const FrameView& frame, const ViewDraw& view);

        void renderDfgTable();

        // For a pass with one program and one pipeline. A failure logs and keeps the pass's previous program and pipeline, or
        // leaves neither when there were none, and the other passes keep theirs.
        void buildPassProgram(std::string_view vertexSource, std::string_view fragmentSource, PipelineDescription description, const char* pass, ProgramHandle& program, PipelineHandle& pipeline);

        void destroyPassProgram(ProgramHandle& program, PipelineHandle& pipeline);

        static PipelineDescription describePipeline(DrawBucket bucket, ProgramHandle forward, ProgramHandle cutout, ProgramHandle blended, FillMode fill);

        static PipelineDescription describeShapePipeline();

        static PipelineDescription describeGridPipeline();

        static PipelineDescription describeFullscreenPipeline();

        static Mat4 getViewProjection(const PacketCamera& camera, const RenderExtent& extent);

        static bool hasSun(const FrameView& frame);
    };
}
