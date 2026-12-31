#pragma once

#include <render/device/RenderHandle.hpp>
#include <render/device/pipeline/Pipeline.hpp>

#include <cstdint>
#include <string_view>

namespace TechEngine {
    class IRenderDevice;

    inline constexpr const char* SHADER_PREAMBLE = "#version 460 core\n#extension GL_ARB_bindless_texture : require\n";

    // One triangle that covers the target, whose corners engine/assets/client/shaders/common/Fullscreen.glsl makes from gl_VertexID.
    inline constexpr std::uint32_t FULLSCREEN_VERTEX_COUNT = 3;

    struct PassProgram {
        ProgramHandle program;
        PipelineHandle pipeline;

        // A failure logs and keeps the previous program and pipeline, or leaves neither when there were none, and the other
        // passes keep theirs.
        void build(IRenderDevice& device, std::string_view vertexSource, std::string_view fragmentSource, PipelineDescription description, const char* pass);

        // A compute pass has no pipeline, so only the program is set. A failure logs and keeps the previous program.
        void buildCompute(IRenderDevice& device, std::string_view computeSource, const char* pass);

        void destroy(IRenderDevice& device);

        static PipelineDescription describeFullscreen();
    };
}
