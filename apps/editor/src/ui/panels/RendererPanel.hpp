#pragma once

#include <TechEngine/client/render/RenderView.hpp>

#include <ui/panels/Panel.hpp>

namespace TechEngine {
    struct RenderTiming;

    class RendererPanel final : public Panel {
    private:
        ViewMode* m_sceneViewMode = nullptr;
        const RenderTiming* m_renderTiming = nullptr;

    public:
        RendererPanel(ViewMode& sceneViewMode, const RenderTiming& renderTiming);

    protected:
        void onDraw(const EditorSnapshot& snapshot) override;

    private:
        void drawDebugSection();

        void drawStats() const;
    };
}
