#include <TechEngine/client/render/RenderView.hpp>
#include <TechEngine/core/TimingMetrics.hpp>
#include <TechEngine/core/renderer/AntiAliasing.hpp>
#include <TechEngine/core/renderer/Tonemap.hpp>

#include <edit/snapshot/EditorSnapshot.hpp>
#include <ui/ImGuiTestContext.hpp>
#include <ui/SceneViewOptions.hpp>
#include <ui/panels/RendererPanel.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <imgui.h>
#include <imgui_internal.h>

#include <array>
#include <cstddef>
#include <string>
#include <utility>

using Catch::Approx;
using TechEngine::AntiAliasing;
using TechEngine::RendererPanel;
using TechEngine::Tonemap;
using TechEngine::ViewMode;
using TechEngineTests::IMGUI_TEST_FRAME;
using TechEngineTests::ImGuiTestContext;

static constexpr const char* TONEMAP_COMBO = "Scene view tonemap (preview)";
static constexpr const char* ANTI_ALIASING_COMBO = "Scene view anti-aliasing (preview)";

struct RendererPanelImGui {
    ImGuiTestContext context;
    TechEngine::SceneViewOptions options;
    TechEngine::RenderTiming timing;
    RendererPanel panel{options, timing};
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

    std::string frameText() {
        ImGui::NewFrame();
        ImGui::LogToBuffer();
        panel.draw(snapshot);
        std::string text = ImGui::GetCurrentContext()->LogBuffer.c_str();
        ImGui::LogFinish();
        ImGui::Render();
        return text;
    }

    void pick(const char* combo, const char* value) {
        frame();
        ImGuiWindow* window = ImGui::FindWindowByName(panel.getName().c_str());
        REQUIRE(window != nullptr);
        ImGui::ActivateItemByID(window->GetID(combo));
        frame();
        REQUIRE_FALSE(ImGui::GetCurrentContext()->OpenPopupStack.empty());
        ImGuiWindow* popup = ImGui::GetCurrentContext()->OpenPopupStack.back().Window;
        REQUIRE(popup != nullptr);
        ImGui::ActivateItemByID(popup->GetID(value));
        frame();
        REQUIRE(ImGui::GetCurrentContext()->OpenPopupStack.empty());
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

TEST_CASE("the Settings section names the project's anti-aliasing beside its tonemap, and neither when no settings are loaded", "[editor][ui][renderer]") {
    RendererPanelImGui imgui;
    imgui.frame();
    const std::string unloaded = imgui.frameText();
    CHECK(unloaded.find("No renderer settings are loaded") != std::string::npos);
    CHECK(unloaded.find("Anti-aliasing: ") == std::string::npos);

    imgui.snapshot.hasRendererSettings = true;
    imgui.snapshot.rendererTonemap = Tonemap::AcesFitted;
    constexpr std::array<const char*, TechEngine::ANTI_ALIASING_COUNT> LINES{"Anti-aliasing: Off", "Anti-aliasing: MSAA 2x", "Anti-aliasing: MSAA 4x", "Anti-aliasing: MSAA 8x"};
    for (std::size_t i = 0; i < LINES.size(); i++) {
        CAPTURE(LINES[i]);
        imgui.snapshot.rendererAntiAliasing = static_cast<AntiAliasing>(i);
        const std::string loaded = imgui.frameText();
        CHECK(loaded.find(LINES[i]) != std::string::npos);
        CHECK(loaded.find("Tonemap: ACES fitted") != std::string::npos);
    }
}

TEST_CASE("the Debug section previews another anti-aliasing for the scene view, and picking the project's value ends the preview", "[editor][ui][renderer]") {
    RendererPanelImGui imgui;
    imgui.snapshot.hasRendererSettings = true;
    imgui.snapshot.rendererAntiAliasing = AntiAliasing::Msaa2x;

    imgui.pick(ANTI_ALIASING_COMBO, "Off");
    CHECK(imgui.options.overridesAntiAliasing);
    CHECK(imgui.options.antiAliasing == AntiAliasing::Off);

    imgui.pick(ANTI_ALIASING_COMBO, "MSAA 8x");
    CHECK(imgui.options.overridesAntiAliasing);
    CHECK(imgui.options.antiAliasing == AntiAliasing::Msaa8x);

    imgui.pick(ANTI_ALIASING_COMBO, "MSAA 2x");
    CHECK_FALSE(imgui.options.overridesAntiAliasing);
    CHECK_FALSE(imgui.options.overridesTonemap);
    CHECK(imgui.snapshot.rendererAntiAliasing == AntiAliasing::Msaa2x);
}

TEST_CASE("with no renderer settings loaded the anti-aliasing preview starts from MSAA 4x, which render falls back to", "[editor][ui][renderer]") {
    RendererPanelImGui imgui;

    imgui.pick(ANTI_ALIASING_COMBO, "Off");
    CHECK(imgui.options.overridesAntiAliasing);
    CHECK(imgui.options.antiAliasing == AntiAliasing::Off);

    imgui.pick(ANTI_ALIASING_COMBO, "MSAA 4x");
    CHECK_FALSE(imgui.options.overridesAntiAliasing);
}

TEST_CASE("the Debug section previews another tonemap for the scene view, and picking the project's value ends the preview", "[editor][ui][renderer]") {
    RendererPanelImGui imgui;
    imgui.snapshot.hasRendererSettings = true;
    imgui.snapshot.rendererTonemap = Tonemap::Reinhard;

    imgui.pick(TONEMAP_COMBO, "ACES fitted");
    CHECK(imgui.options.overridesTonemap);
    CHECK(imgui.options.tonemap == Tonemap::AcesFitted);

    imgui.pick(TONEMAP_COMBO, "Reinhard");
    CHECK_FALSE(imgui.options.overridesTonemap);
    CHECK_FALSE(imgui.options.overridesAntiAliasing);
}

TEST_CASE("the Debug section names every scene view mode, and shows the light count ramp with its last number in the three light views only", "[editor][ui][renderer]") {
    constexpr std::array<std::pair<ViewMode, const char*>, 11> MODES{
        std::pair{ViewMode::Lit, "Lit"},
        std::pair{ViewMode::Unlit, "Unlit"},
        std::pair{ViewMode::Wireframe, "Wireframe"},
        std::pair{ViewMode::Normals, "Normals"},
        std::pair{ViewMode::Roughness, "Roughness"},
        std::pair{ViewMode::Metallic, "Metallic"},
        std::pair{ViewMode::Occlusion, "Occlusion"},
        std::pair{ViewMode::Depth, "Depth"},
        std::pair{ViewMode::TileLights, "Tile lights"},
        std::pair{ViewMode::DepthBinLights, "Depth bin lights"},
        std::pair{ViewMode::ShadedLights, "Shaded lights"},
    };
    RendererPanelImGui imgui;
    imgui.frame();
    for (const auto& [mode, name]: MODES) {
        CAPTURE(name);
        imgui.options.viewMode = mode;
        const std::string text = imgui.frameText();
        CHECK(text.find(std::string("{ ") + name + " }") != std::string::npos);
        const bool isLightView = mode == ViewMode::TileLights || mode == ViewMode::DepthBinLights || mode == ViewMode::ShadedLights;
        CHECK((text.find("512") != std::string::npos) == isLightView);
    }
}
