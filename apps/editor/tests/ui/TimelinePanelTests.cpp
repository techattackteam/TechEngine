#include <TechEngine/core/components/CameraPath.hpp>
#include <TechEngine/core/components/CameraPathKey.hpp>
#include <TechEngine/core/scene/ComponentRegistry.hpp>
#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/core/scene/Scene.hpp>
#include <TechEngine/testing/LogCapture.hpp>

#include <edit/camera/FlyCamera.hpp>
#include <edit/session/EditTestScene.hpp>
#include <edit/snapshot/EditorSnapshot.hpp>
#include <ui/ImGuiTestContext.hpp>
#include <ui/PanelAppProbe.hpp>
#include <ui/panels/HierarchyPanel.hpp>
#include <ui/panels/TimelinePanel.hpp>

#include <catch2/catch_test_macros.hpp>
#include <imgui.h>
#include <imgui_internal.h>

#include <string>
#include <vector>

using TechEngine::CameraPath;
using TechEngine::CameraPathEasing;
using TechEngine::CameraPathInterpolation;
using TechEngine::CameraPathKey;
using TechEngine::CameraPathRow;
using TechEngine::ComponentRegistry;
using TechEngine::EditorSnapshot;
using TechEngine::Entity;
using TechEngine::FlyCamera;
using TechEngine::HierarchyPanel;
using TechEngine::Scene;
using TechEngine::TimelinePanel;
using TechEngineTests::ImGuiTestContext;
using TechEngineTests::PanelAppProbe;

static ComponentRegistry& registerTimelineComponents(ComponentRegistry& registry) {
    TechEngineTests::registerEditComponents(registry);
    registry.registerComponent<CameraPath, &CameraPath::active>(CameraPath::tag);
    registry.registerComponent<CameraPathKey>(CameraPathKey::tag);
    return registry;
}

static CameraPathKey makeKey(const float time, const CameraPathInterpolation interpolation, const CameraPathEasing easing) {
    CameraPathKey key;
    key.time = time;
    key.interpolation = interpolation;
    key.easing = easing;
    return key;
}

struct HeadlessTimeline {
    ImGuiTestContext context;
    ComponentRegistry registry;
    Scene scene;
    PanelAppProbe app;
    FlyCamera camera;
    HierarchyPanel hierarchy{app.commands};
    TimelinePanel panel{app.commands, camera, hierarchy};
    EditorSnapshot snapshot;

    explicit HeadlessTimeline(const std::vector<CameraPathKey>& keys) : scene(registerTimelineComponents(registry)) {
        const Entity path = scene.createEntity();
        scene.addComponent<CameraPath>(path);
        for (const CameraPathKey& key: keys) {
            const Entity entity = scene.createEntity();
            REQUIRE(scene.setParent(entity, path, scene.getChildCount(path)));
            scene.addComponent<CameraPathKey>(entity, key);
            snapshot.active = entity;
        }
        CameraPathRow& row = snapshot.cameraPaths.emplace_back();
        row.entity = path;
        row.name = "Path";
        REQUIRE(row.evaluator.build(scene, path));
        snapshot.selection = {snapshot.active};
        ImGui::NewFrame();
        panel.open();
        ImGui::Render();
        frame();
    }

    void frame() {
        ImGui::NewFrame();
        draw();
        ImGui::Render();
    }

    void draw() {
        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(1000.0f, 300.0f));
        panel.draw(snapshot);
    }

    std::string hoverKeyAt(const float time) {
        const ImGuiWindow* window = ImGui::FindWindowByName("Timeline");
        REQUIRE(window != nullptr);
        // The panel opens at 100 pixels a second, and the markers sit in the row below the toolbar and the ruler.
        const ImVec2 start = window->DC.CursorStartPos;
        ImGui::GetIO().AddMousePosEvent(start.x + time * 100.0f, start.y + ImGui::GetFrameHeightWithSpacing() + 36.0f);
        // A tooltip waits for the mouse to rest.
        for (int i = 0; i < 60; i++) {
            frame();
        }
        ImGui::NewFrame();
        ImGui::LogToBuffer();
        draw();
        std::string text = ImGui::GetCurrentContext()->LogBuffer.c_str();
        ImGui::LogFinish();
        ImGui::Render();
        return text;
    }
};

TEST_CASE("a Timeline marker's tooltip names its key's time, interpolation and easing", "[editor][ui][timeline]") {
    const TechEngineTests::LogCaptureGuard logs;
    HeadlessTimeline timeline({
        makeKey(0.0f, CameraPathInterpolation::Smooth, CameraPathEasing::Linear),
        makeKey(1.0f, CameraPathInterpolation::Linear, CameraPathEasing::EaseIn),
        makeKey(2.0f, CameraPathInterpolation::Smooth, CameraPathEasing::EaseOut),
        makeKey(3.0f, CameraPathInterpolation::Step, CameraPathEasing::EaseInOut),
    });

    CHECK(timeline.hoverKeyAt(0.0f).find("0.00 s, Smooth, easing: Linear") != std::string::npos);
    CHECK(timeline.hoverKeyAt(1.0f).find("1.00 s, Linear, easing: Ease In") != std::string::npos);
    CHECK(timeline.hoverKeyAt(2.0f).find("2.00 s, Smooth, easing: Ease Out") != std::string::npos);
    CHECK(timeline.hoverKeyAt(3.0f).find("3.00 s, Step, easing: Ease In Out") != std::string::npos);
    CHECK(timeline.hoverKeyAt(0.5f).find("easing:") == std::string::npos);
}
