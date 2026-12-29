#pragma once

#include <string_view>

namespace TechEngine {
    struct ProgramDescription {
        std::string_view vertexSource;
        std::string_view fragmentSource;
        // Set alone: GL links no program that mixes compute with another stage.
        std::string_view computeSource{};
    };

    struct GpuProgram {
        unsigned int id = 0;
        bool isCompute = false;
    };
}
