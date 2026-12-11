#pragma once

#include <TechEngine/client/render/RenderView.hpp>
#include <TechEngine/core/TimingMetrics.hpp>

#include <ui/panels/Panel.hpp>

namespace TechEngine {
    class RendererPanel final : public Panel {
    private:
        ViewMode* m_sceneViewMode = nullptr;
        const RenderTiming* m_renderTiming = nullptr;
        bool m_showingStats = false;
        RenderTiming m_shownTiming;
        // In ImGui's time.
        double m_nextRefreshTime = 0.0;

    public:
        RendererPanel(ViewMode& sceneViewMode, const RenderTiming& renderTiming);

        // As of the last frame the panel was drawn. While it shows them, seconds is how long until the stats take a new sample.
        bool getStatsRefresh(double& seconds) const;

        const RenderTiming& getShownTiming() const;

    protected:
        void onDraw(const EditorSnapshot& snapshot) override;

    private:
        void drawDebugSection();

        void drawStats();
    };
}
