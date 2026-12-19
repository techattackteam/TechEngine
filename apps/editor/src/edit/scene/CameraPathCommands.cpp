#include <edit/scene/CameraPathCommands.hpp>
#include <edit/session/EditSession.hpp>

namespace TechEngine {
    SetCameraPathPreviewCommand::SetCameraPathPreviewCommand(EditSession& session, const CameraPathPreview preview) : m_session(&session), m_preview(preview) {
    }

    void SetCameraPathPreviewCommand::apply(Scene&) {
        m_session->setCameraPathPreview(m_preview);
    }
}
