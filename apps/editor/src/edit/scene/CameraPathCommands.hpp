#pragma once

#include <TechEngine/app/Command.hpp>
#include <TechEngine/client/render/FrameExtraction.hpp>

namespace TechEngine {
    class EditSession;

    class SetCameraPathPreviewCommand final : public Command {
    private:
        EditSession* m_session = nullptr;
        CameraPathPreview m_preview;

    public:
        SetCameraPathPreviewCommand(EditSession& session, CameraPathPreview preview);

        void apply(Scene& scene) override;
    };
}
