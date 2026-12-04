#pragma once

#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/core/scene/Entity.hpp>

#include <render/DrawList.hpp>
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
    struct PacketCamera;
    class GpuCopies;
    class RenderDevice;

    struct FrameStreamBuffer {
        BufferHandle buffer;
        std::size_t capacity = 0;
    };

    struct ViewDraw {
        RenderTargetHandle target;
        RenderExtent extent;
        // Null clears the target and draws nothing.
        const PacketCamera* camera = nullptr;
        bool drawShapes = false;
        bool drawGrid = false;
        std::span<const Entity> selection;
    };

    class FrameRenderer {
    private:
        RenderDevice* m_device = nullptr;
        ProgramHandle m_forwardProgram;
        ProgramHandle m_cutoutProgram;
        ProgramHandle m_blendedProgram;
        std::array<PipelineHandle, DRAW_BUCKET_COUNT> m_pipelines{};
        DrawList m_drawList;
        FrameStreamBuffer m_frameUniforms;
        FrameStreamBuffer m_instanceWorlds;
        FrameStreamBuffer m_drawInstances;
        FrameStreamBuffer m_commands;
        ProgramHandle m_shapeProgram;
        PipelineHandle m_shapePipeline;
        Visualizers m_visualizers;
        FrameStreamBuffer m_shapeStream;
        ProgramHandle m_gridProgram;
        PipelineHandle m_gridPipeline;
        bool m_prepared = false;
        std::uint64_t m_shaderGeneration = 0;

    public:
        FrameRenderer() = default;

        FrameRenderer(const FrameRenderer&) = delete;

        FrameRenderer& operator=(const FrameRenderer&) = delete;

        FrameRenderer(FrameRenderer&&) = delete;

        FrameRenderer& operator=(FrameRenderer&&) = delete;

        void initialize(RenderDevice& device);

        // Once per frame, after this frame's uploads are applied. Every draw until the next prepare must pass the same frame and copies.
        void prepare(const FrameView& frame, const GpuCopies& copies);

        void draw(const FrameView& frame, const GpuCopies& copies, const ViewDraw& view);

        void shutdown();

    private:
        void collectDraws(const FrameView& frame, const GpuCopies& copies);

        std::error_code writeInstanceStreams(const FrameView& frame);

        std::error_code writeStream(FrameStreamBuffer& stream, std::span<const std::byte> data);

        void destroyStream(FrameStreamBuffer& stream);

        void buildPrograms(std::string_view vertexSource, std::string_view fragmentSource);

        void destroyPrograms();

        void abandonPrograms(const char* step, const std::error_code& error);

        void drawShapes(const FrameView& frame, std::span<const Entity> selection);

        void drawGrid();

        // For a pass with one program and one pipeline. A failure logs and leaves neither, so the pass draws nothing until
        // the next shader upload, and the other passes keep theirs.
        void buildPassProgram(std::string_view vertexSource, std::string_view fragmentSource, PipelineDescription description, const char* pass, ProgramHandle& program, PipelineHandle& pipeline);

        void destroyPassProgram(ProgramHandle& program, PipelineHandle& pipeline);

        static PipelineDescription describePipeline(DrawBucket bucket, ProgramHandle forward, ProgramHandle cutout, ProgramHandle blended);

        static PipelineDescription describeShapePipeline();

        static PipelineDescription describeGridPipeline();

        static Mat4 getViewProjection(const PacketCamera& camera, const RenderExtent& extent);
    };
}
