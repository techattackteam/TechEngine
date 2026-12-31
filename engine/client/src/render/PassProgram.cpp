#include <TechEngine/base/diagnostics/Log.hpp>

#include <render/PassProgram.hpp>
#include <render/device/IRenderDevice.hpp>

#include <string>
#include <string_view>
#include <system_error>

namespace TechEngine {
    void PassProgram::build(IRenderDevice& device, const std::string_view vertexSource, const std::string_view fragmentSource, PipelineDescription description, const char* pass) {
        const std::string vertex = std::string(SHADER_PREAMBLE) + std::string(vertexSource);
        const std::string fragment = std::string(SHADER_PREAMBLE) + std::string(fragmentSource);
        PassProgram built;
        const char* outcome = pipeline.valid() ? "keeps its previous program" : "draws nothing until a shader upload rebuilds it";
        const std::error_code programError = device.createProgram(ProgramDescription{vertex, fragment}, built.program);
        if (programError) {
            TE_LOGGER_ERROR("Failed to create the {0} pass's program, so it {1}: {2}", pass, outcome, programError.message());
            built.destroy(device);
            return;
        }
        description.program = built.program;
        const std::error_code pipelineError = device.createPipeline(description, built.pipeline);
        if (pipelineError) {
            TE_LOGGER_ERROR("Failed to create the {0} pass's pipeline, so it {1}: {2}", pass, outcome, pipelineError.message());
            built.destroy(device);
            return;
        }
        destroy(device);
        program = built.program;
        pipeline = built.pipeline;
    }

    void PassProgram::buildCompute(IRenderDevice& device, const std::string_view computeSource, const char* pass) {
        const std::string compute = std::string(SHADER_PREAMBLE) + std::string(computeSource);
        ProgramDescription description;
        description.computeSource = compute;
        ProgramHandle built;
        const std::error_code programError = device.createProgram(description, built);
        if (programError) {
            const char* outcome = program.valid() ? "keeps its previous program" : "does not run until a shader upload rebuilds it";
            TE_LOGGER_ERROR("Failed to create the {0} pass's program, so it {1}: {2}", pass, outcome, programError.message());
            return;
        }
        destroy(device);
        program = built;
    }

    void PassProgram::destroy(IRenderDevice& device) {
        if (pipeline.valid()) {
            device.destroyPipeline(pipeline);
            pipeline = {};
        }
        if (program.valid()) {
            device.destroyProgram(program);
            program = {};
        }
    }

    PipelineDescription PassProgram::describeFullscreen() {
        PipelineDescription description;
        description.topology = PrimitiveTopology::Triangles;
        description.cull = CullMode::None;
        description.depth = DepthState{false, false, CompareOp::Always};
        description.blend = BlendMode::Opaque;
        return description;
    }
}
