#pragma once

#include <TechEngine/core/resources/ResourceId.hpp>

#include <cstdint>
#include <string>

namespace TechEngine {
    enum class CloseChoice : std::uint8_t {
        None,
        Save,
        Discard,
        Cancel,
    };

    class ClosePrompt {
    private:
        bool m_openRequested = false;
        // Valid only while the prompt asks before opening this scene, not before closing.
        ResourceId m_openTarget;
        std::string m_openTargetPath;

    public:
        void open();

        void openBeforeOpening(ResourceId scene, std::string path);

        bool getOpenTarget(ResourceId& out) const;

        // ImGui opens a modal only from inside a frame, so open() is honoured by the next draw().
        CloseChoice draw();
    };
}
