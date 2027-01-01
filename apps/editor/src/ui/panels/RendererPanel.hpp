#pragma once

#include <TechEngine/core/TimingMetrics.hpp>

#include <ui/SceneViewOptions.hpp>
#include <ui/panels/Panel.hpp>

#include <cstddef>
#include <span>
#include <string_view>

namespace TechEngine {
    class RendererPanel final : public Panel {
    private:
        SceneViewOptions* m_sceneViewOptions = nullptr;
        const RenderTiming* m_renderTiming = nullptr;
        bool m_showingStats = false;
        RenderTiming m_shownTiming;
        // In ImGui's time.
        double m_nextRefreshTime = 0.0;

    public:
        RendererPanel(SceneViewOptions& sceneViewOptions, const RenderTiming& renderTiming);

        // As of the last frame the panel was drawn. While it shows them, seconds is how long until the stats take a new sample.
        bool getStatsRefresh(double& seconds) const;

        const RenderTiming& getShownTiming() const;

    protected:
        void onDraw(const EditorSnapshot& snapshot) override;

    private:
        void drawSettingsSection(const EditorSnapshot& snapshot);

        void drawDebugSection(const EditorSnapshot& snapshot);

        // True in the frame a value is picked, which fills picked.
        static bool drawPreviewCombo(const char* label, std::span<const std::string_view> names, std::size_t shown, std::size_t& picked);

        static void drawLightCountRamp();

        void drawStats();
    };
}
