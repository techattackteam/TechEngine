#pragma once

#include <TechEngine/client/render/RenderView.hpp>

#include <ui/panels/Panel.hpp>

namespace TechEngine {
    class RendererPanel final : public Panel {
    private:
        ViewMode* m_sceneViewMode = nullptr;

    public:
        explicit RendererPanel(ViewMode& sceneViewMode);

    protected:
        void onDraw(const EditorSnapshot& snapshot) override;

    private:
        void drawDebugSection();
    };
}
