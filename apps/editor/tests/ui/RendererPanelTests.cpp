#include <TechEngine/client/render/RenderView.hpp>
#include <TechEngine/core/TimingMetrics.hpp>

#include <edit/snapshot/EditorSnapshot.hpp>
#include <ui/ImGuiTestContext.hpp>
#include <ui/panels/RendererPanel.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <imgui.h>
#include <imgui_internal.h>

using Catch::Approx;
using TechEngine::RendererPanel;
using TechEngineTests::IMGUI_TEST_FRAME;
using TechEngineTests::ImGuiTestContext;

struct RendererPanelImGui {
    ImGuiTestContext context;
    TechEngine::ViewMode viewMode = TechEngine::ViewMode::Lit;
    TechEngine::RenderTiming timing;
    RendererPanel panel{viewMode, timing};
    TechEngine::EditorSnapshot snapshot;

    bool frame() {
        ImGui::NewFrame();
        const bool drawn = panel.draw(snapshot);
        ImGui::Render();
        return drawn;
    }

    void frames(const int count) {
        for (int i = 0; i < count; i++) {
            frame();
        }
    }

    void setDebugOpen(const bool open) {
        ImGuiWindow* window = ImGui::FindWindowByName(panel.getName().c_str());
        REQUIRE(window != nullptr);
        window->StateStorage.SetInt(window->GetID("Debug"), open ? 1 : 0);
    }
};

TEST_CASE("the Renderer panel shows the stats while its Debug section is open, and stops when it closes", "[editor][ui][renderer]") {
    RendererPanelImGui imgui;
    double seconds = 0.0;

    CHECK_FALSE(imgui.panel.getStatsRefresh(seconds));
    REQUIRE(imgui.frame());
    CHECK(imgui.panel.getStatsRefresh(seconds));

    imgui.setDebugOpen(false);
    REQUIRE(imgui.frame());
    CHECK_FALSE(imgui.panel.getStatsRefresh(seconds));

    imgui.setDebugOpen(true);
    REQUIRE(imgui.frame());
    CHECK(imgui.panel.getStatsRefresh(seconds));
}

TEST_CASE("the Renderer panel samples the stats every quarter second however often it is drawn, and says when the next sample is due", "[editor][ui][renderer]") {
    RendererPanelImGui imgui;
    imgui.timing.framesPerSecond = 10.0;
    imgui.timing.stats.triangles = 100;
    REQUIRE(imgui.frame());
    double first = 0.0;
    REQUIRE(imgui.panel.getStatsRefresh(first));
    CHECK(first == Approx(0.25));

    imgui.timing.framesPerSecond = 20.0;
    imgui.timing.stats.triangles = 200;
    imgui.frames(5);
    const TechEngine::RenderTiming held = imgui.panel.getShownTiming();
    double remaining = 0.0;
    REQUIRE(imgui.panel.getStatsRefresh(remaining));

    imgui.frames(12);
    const TechEngine::RenderTiming sampled = imgui.panel.getShownTiming();

    CHECK(held.framesPerSecond == 10.0);
    CHECK(held.stats.triangles == 100);
    CHECK(remaining == Approx(0.25 - 5 * IMGUI_TEST_FRAME));
    CHECK(sampled.framesPerSecond == 20.0);
    CHECK(sampled.stats.triangles == 200);
}
