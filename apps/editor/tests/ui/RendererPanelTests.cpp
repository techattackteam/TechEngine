#include <TechEngine/client/render/RenderView.hpp>
#include <TechEngine/core/TimingMetrics.hpp>

#include <edit/snapshot/EditorSnapshot.hpp>
#include <ui/ImGuiTestContext.hpp>
#include <ui/panels/RendererPanel.hpp>

#include <catch2/catch_test_macros.hpp>
#include <imgui.h>
#include <imgui_internal.h>

using TechEngine::RendererPanel;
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

    void setDebugOpen(const bool open) {
        ImGuiWindow* window = ImGui::FindWindowByName(panel.getName().c_str());
        REQUIRE(window != nullptr);
        window->StateStorage.SetInt(window->GetID("Debug"), open ? 1 : 0);
    }
};

TEST_CASE("the Renderer panel shows the stats while its Debug section is open, and stops when it closes", "[editor][ui][renderer]") {
    RendererPanelImGui imgui;

    CHECK_FALSE(imgui.panel.isShowingStats());
    REQUIRE(imgui.frame());
    CHECK(imgui.panel.isShowingStats());

    imgui.setDebugOpen(false);
    REQUIRE(imgui.frame());
    CHECK_FALSE(imgui.panel.isShowingStats());

    imgui.setDebugOpen(true);
    REQUIRE(imgui.frame());
    CHECK(imgui.panel.isShowingStats());
}
