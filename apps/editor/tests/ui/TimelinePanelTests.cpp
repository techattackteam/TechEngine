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

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

using TechEngine::CameraPath;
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

static CameraPathKey makeKey(const float time, const CameraPathInterpolation interpolation, const float speedUp, const float slowDown) {
    CameraPathKey key;
    key.time = time;
    key.interpolation = interpolation;
    key.speedUp = speedUp;
    key.slowDown = slowDown;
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
        return hoverAt(time * 100.0f, 36.0f);
    }

    std::string hoverAt(const float x, const float belowToolbar) {
        const ImGuiWindow* window = ImGui::FindWindowByName("Timeline");
        REQUIRE(window != nullptr);
        // The panel opens at 100 pixels a second, so a second is 100 pixels of x.
        const ImVec2 start = window->DC.CursorStartPos;
        ImGui::GetIO().AddMousePosEvent(start.x + x, start.y + ImGui::GetFrameHeightWithSpacing() + belowToolbar);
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

TEST_CASE("a Timeline marker's tooltip names its key's time, interpolation and speed", "[editor][ui][timeline]") {
    const TechEngineTests::LogCaptureGuard logs;
    HeadlessTimeline timeline({
        makeKey(0.0f, CameraPathInterpolation::Smooth, 0.0f, 0.0f),
        makeKey(1.0f, CameraPathInterpolation::Linear, 1.0f, 0.0f),
        makeKey(2.0f, CameraPathInterpolation::Smooth, 0.2f, 0.35f),
        makeKey(3.0f, CameraPathInterpolation::Step, 0.0f, 0.0f),
    });

    CHECK(timeline.hoverKeyAt(0.0f).find("0.00 s, Smooth, Constant Speed") != std::string::npos);
    CHECK(timeline.hoverKeyAt(1.0f).find("1.00 s, Linear, Ease In") != std::string::npos);
    CHECK(timeline.hoverKeyAt(2.0f).find("2.00 s, Smooth, speeds up for 20%, slows down for 35%") != std::string::npos);
    CHECK(timeline.hoverKeyAt(3.0f).find("3.00 s, Step, ") == std::string::npos);
    CHECK(timeline.hoverKeyAt(0.5f).find(" s, ") == std::string::npos);
}

TEST_CASE("a Timeline ramp handle follows its drag, stops where the other ramp starts, and falls back when the edit is refused", "[editor][ui][timeline]") {
    const TechEngineTests::LogCaptureGuard logs;
    HeadlessTimeline timeline({
        makeKey(0.0f, CameraPathInterpolation::Smooth, 0.25f, 0.25f),
        makeKey(4.0f, CameraPathInterpolation::Smooth, 0.0f, 0.0f),
    });
    // The bar's top sits at 4/3 of the average speed, a third of the way down from the row's top.
    constexpr float HANDLE_Y = 22.0f + 28.0f + 6.0f + 32.0f / 3.0f;
    CHECK(timeline.hoverAt(100.0f, HANDLE_Y).find("Speeds up for 1.00 s (25%)") != std::string::npos);

    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    timeline.frame();
    CHECK(timeline.hoverAt(200.0f, HANDLE_Y).find("Speeds up for 2.00 s (50%)") != std::string::npos);
    const std::string stopped = timeline.hoverAt(390.0f, HANDLE_Y);
    CHECK(stopped.find("Speeds up for 3.00 s (75%)") != std::string::npos);
    CHECK(stopped.find("Top speed: 2.00x") != std::string::npos);

    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    timeline.frame();
    CHECK(timeline.hoverAt(100.0f, HANDLE_Y).find("Speeds up for 1.00 s (25%)") != std::string::npos);
    CHECK(timeline.hoverAt(300.0f, HANDLE_Y).find("Slows down for 1.00 s (25%)") != std::string::npos);
}

TEST_CASE("a right-click on a segment's bar offers the speed presets for the key that starts it, and choosing one sends an edit", "[editor][ui][timeline]") {
    const TechEngineTests::LogCaptureGuard logs;
    HeadlessTimeline timeline({
        makeKey(0.0f, CameraPathInterpolation::Smooth, 1.0f, 0.0f),
        makeKey(4.0f, CameraPathInterpolation::Smooth, 0.0f, 0.0f),
    });
    const auto countRefusals = [&logs] {
        return std::ranges::count_if(logs.getMessages(), [](const std::string& message) {
            return message.find("refused an edit") != std::string::npos;
        });
    };
    const ImGuiWindow* window = ImGui::FindWindowByName("Timeline");
    REQUIRE(window != nullptr);
    const ImVec2 start = window->DC.CursorStartPos;
    const ImVec2 bar(start.x + 200.0f, start.y + ImGui::GetFrameHeightWithSpacing() + 86.0f);
    TechEngineTests::clickAt(bar, ImGuiMouseButton_Right, [&timeline] {
        timeline.frame();
    });
    REQUIRE_FALSE(ImGui::GetCurrentContext()->OpenPopupStack.empty());
    ImGuiWindow* menu = ImGui::GetCurrentContext()->OpenPopupStack.back().Window;
    REQUIRE(menu != nullptr);

    const std::ptrdiff_t before = countRefusals();
    ImGui::ActivateItemByID(menu->GetID("Ease In"));
    timeline.frame();
    const std::ptrdiff_t afterChosen = countRefusals();
    CHECK(ImGui::GetCurrentContext()->OpenPopupStack.empty());

    TechEngineTests::clickAt(bar, ImGuiMouseButton_Right, [&timeline] {
        timeline.frame();
    });
    REQUIRE_FALSE(ImGui::GetCurrentContext()->OpenPopupStack.empty());
    const std::ptrdiff_t beforeOther = countRefusals();
    ImGui::ActivateItemByID(menu->GetID("Ease Out"));
    timeline.frame();
    // Each frame also resends the refused preview, so the preset is the one refusal the frame that chose Ease In lacks.
    CHECK(countRefusals() - beforeOther == afterChosen - before + 1);
}
