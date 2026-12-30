#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/core/components/Transform.hpp>
#include <TechEngine/core/mesh/Bounds.hpp>
#include <TechEngine/core/renderer/AntiAliasing.hpp>
#include <TechEngine/core/scene/ComponentTypeId.hpp>
#include <TechEngine/core/scene/Entity.hpp>

#include <edit/camera/FlyCamera.hpp>
#include <edit/snapshot/EditorSnapshot.hpp>
#include <ui/ImGuiTestContext.hpp>
#include <ui/PanelAppProbe.hpp>
#include <ui/SceneViewOptions.hpp>
#include <ui/panels/GameViewPanel.hpp>
#include <ui/panels/SceneViewPanel.hpp>

#include <ImGuizmo.h>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <glm/geometric.hpp>
#include <imgui.h>

#include <cstdint>
#include <functional>
#include <initializer_list>

using Catch::Approx;
using TechEngine::ComponentRow;
using TechEngine::EditorSnapshot;
using TechEngine::Entity;
using TechEngine::SceneViewPanel;
using TechEngine::Transform;
using TechEngine::Vec3;
using TechEngine::ViewRequest;
using TechEngineTests::ImGuiTestContext;
using TechEngineTests::PanelAppProbe;

static constexpr ImVec2 PANEL_POSITION(0.0f, 0.0f);
static constexpr ImVec2 PANEL_SIZE(640.0f, 480.0f);
static constexpr ImVec2 IN_VIEW(320.0f, 240.0f);
static constexpr ImVec2 OUTSIDE_VIEW(900.0f, 700.0f);

struct HeadlessImGui {
    ImGuiTestContext context;
    PanelAppProbe app;
    TechEngine::TransformSpace transformSpace = TechEngine::TransformSpace::Local;
    TechEngine::SceneViewOptions options;
    TechEngine::FlyCamera camera;
    std::uint64_t gestureCounter = 0;
    SceneViewPanel panel{app.commands, camera, transformSpace, options, gestureCounter};
    EditorSnapshot snapshot;
    bool otherWindowFocused = false;

    HeadlessImGui() {
        frame([](ImGuiIO& events) {
            events.AddMousePosEvent(OUTSIDE_VIEW.x, OUTSIDE_VIEW.y);
        });
        frame();
        frame();
    }

    void frame(const std::function<void(ImGuiIO&)>& events = {}) {
        ImGuiIO& io = ImGui::GetIO();
        if (events) {
            events(io);
        }
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(PANEL_POSITION);
        ImGui::SetNextWindowSize(PANEL_SIZE);
        panel.draw(snapshot);
        if (otherWindowFocused) {
            ImGui::SetNextWindowFocus();
            ImGui::SetNextWindowPos(ImVec2(700.0f, 0.0f));
            ImGui::SetNextWindowSize(ImVec2(200.0f, 200.0f));
            ImGui::Begin("Hierarchy");
            ImGui::End();
        }
        ImGui::Render();
    }

    void settle(const int frames = 120) {
        for (int i = 0; i < frames; i++) {
            frame();
        }
    }

    ViewRequest describe() const {
        return panel.describe(snapshot, true);
    }

    void press(const ImGuiKeyChord chord) {
        frame([chord](ImGuiIO& io) {
            TechEngineTests::addChordEvents(io, chord, true);
        });
        frame([chord](ImGuiIO& io) {
            TechEngineTests::addChordEvents(io, chord, false);
        });
    }
};

static Vec3 positionOf(const ViewRequest& request) {
    return Vec3(request.pose.world[3]);
}

static Vec3 forwardOf(const ViewRequest& request) {
    return -Vec3(request.pose.world[2]);
}

static void selectEntityAt(EditorSnapshot& snapshot, const Vec3& position) {
    snapshot.active = Entity{0, 0};
    snapshot.selection = {snapshot.active};
    ComponentRow transform;
    transform.type = TechEngine::componentTypeId<Transform>();
    snapshot.components = {transform};
    snapshot.world.position = position;
    snapshot.world.scale = Vec3(1.0f);
}

TEST_CASE("the scene view's record asks for the shape pass and the grid, and the game view's asks for neither", "[editor][ui]") {
    const HeadlessImGui imgui;
    const TechEngine::GameViewPanel gameView;

    const ViewRequest scene = imgui.describe();
    const ViewRequest game = gameView.describe(imgui.snapshot, true);
    CHECK(scene.drawShapes);
    CHECK(scene.drawGrid);
    CHECK_FALSE(game.drawShapes);
    CHECK_FALSE(game.drawGrid);
}

TEST_CASE("the scene view's record follows the editor's scene view mode as it changes, and the game view's always names Lit", "[editor][ui]") {
    HeadlessImGui imgui;
    const TechEngine::GameViewPanel gameView;
    CHECK(imgui.describe().viewMode == TechEngine::ViewMode::Lit);

    for (const TechEngine::ViewMode mode:
         {TechEngine::ViewMode::Unlit, TechEngine::ViewMode::Wireframe, TechEngine::ViewMode::Normals, TechEngine::ViewMode::Roughness, TechEngine::ViewMode::Metallic, TechEngine::ViewMode::Occlusion, TechEngine::ViewMode::Depth, TechEngine::ViewMode::Lit}) {
        imgui.options.viewMode = mode;
        imgui.frame();
        CHECK(imgui.describe().viewMode == mode);
        CHECK(gameView.describe(imgui.snapshot, true).viewMode == TechEngine::ViewMode::Lit);
    }
}

TEST_CASE("the scene view's record carries the editor's tonemap override as it changes, and the game view's never overrides", "[editor][ui]") {
    HeadlessImGui imgui;
    const TechEngine::GameViewPanel gameView;
    CHECK_FALSE(imgui.describe().overridesTonemap);

    for (const TechEngine::Tonemap tonemap: {TechEngine::Tonemap::Reinhard, TechEngine::Tonemap::AcesFitted, TechEngine::Tonemap::None, TechEngine::Tonemap::PbrNeutral}) {
        imgui.options.overridesTonemap = true;
        imgui.options.tonemap = tonemap;
        imgui.frame();
        const ViewRequest scene = imgui.describe();
        CHECK(scene.overridesTonemap);
        CHECK(scene.tonemap == tonemap);
        CHECK_FALSE(gameView.describe(imgui.snapshot, true).overridesTonemap);
    }

    imgui.options.overridesTonemap = false;
    imgui.frame();
    CHECK_FALSE(imgui.describe().overridesTonemap);
}

TEST_CASE("the scene view's record carries the editor's anti-aliasing preview as it changes, and the game view's never overrides", "[editor][ui]") {
    HeadlessImGui imgui;
    const TechEngine::GameViewPanel gameView;
    CHECK_FALSE(imgui.describe().overridesAntiAliasing);

    for (const TechEngine::AntiAliasing antiAliasing: {TechEngine::AntiAliasing::Off, TechEngine::AntiAliasing::Msaa2x, TechEngine::AntiAliasing::Msaa8x, TechEngine::AntiAliasing::Msaa4x}) {
        imgui.options.overridesAntiAliasing = true;
        imgui.options.antiAliasing = antiAliasing;
        imgui.frame();
        const ViewRequest scene = imgui.describe();
        CHECK(scene.overridesAntiAliasing);
        CHECK(scene.antiAliasing == antiAliasing);
        CHECK_FALSE(scene.overridesTonemap);
        CHECK_FALSE(gameView.describe(imgui.snapshot, true).overridesAntiAliasing);
    }

    imgui.options.overridesAntiAliasing = false;
    imgui.frame();
    CHECK_FALSE(imgui.describe().overridesAntiAliasing);
}

TEST_CASE("the scene view's record follows the editor's depth pre-pass switch, which starts on, and the game view's always asks for it", "[editor][ui]") {
    HeadlessImGui imgui;
    const TechEngine::GameViewPanel gameView;
    CHECK(imgui.describe().drawDepthPrePass);

    for (const bool drawDepthPrePass: {false, true, false}) {
        imgui.options.drawDepthPrePass = drawDepthPrePass;
        imgui.frame();
        CHECK(imgui.describe().drawDepthPrePass == drawDepthPrePass);
        CHECK(gameView.describe(imgui.snapshot, true).drawDepthPrePass);
    }
}

TEST_CASE("the scene view's record takes the main camera's exposure from the snapshot, and 0 when the scene has no main camera", "[editor][ui]") {
    HeadlessImGui imgui;
    imgui.snapshot.hasMainCamera = true;
    imgui.snapshot.mainCameraExposure = 14.5f;
    CHECK(imgui.describe().pose.settings.exposure == Approx(14.5f));

    imgui.snapshot.mainCameraExposure = -2.0f;
    CHECK(imgui.describe().pose.settings.exposure == Approx(-2.0f));

    imgui.snapshot.hasMainCamera = false;
    CHECK(imgui.describe().pose.settings.exposure == Approx(0.0f));
}

TEST_CASE("the scene view's record carries the whole selection for its visualizers, and the game view's carries none", "[editor][ui]") {
    HeadlessImGui imgui;
    const TechEngine::GameViewPanel gameView;
    CHECK(imgui.describe().selection.empty());

    imgui.snapshot.active = Entity{4, 1};
    imgui.snapshot.selection = {Entity{2, 0}, Entity{4, 1}, Entity{9, 3}};
    const ViewRequest scene = imgui.describe();
    const ViewRequest game = gameView.describe(imgui.snapshot, true);
    CHECK(scene.selection == imgui.snapshot.selection);
    CHECK(game.selection.empty());

    imgui.snapshot.selection.clear();
    CHECK(imgui.describe().selection.empty());
}

TEST_CASE("dragging with the right mouse button turns the scene view's camera in place", "[editor][ui]") {
    HeadlessImGui imgui;
    const ViewRequest before = imgui.describe();

    imgui.frame([](ImGuiIO& io) {
        io.AddMousePosEvent(IN_VIEW.x, IN_VIEW.y);
    });
    imgui.frame([](ImGuiIO& io) {
        io.AddMouseButtonEvent(ImGuiMouseButton_Right, true);
    });
    CHECK(imgui.panel.wantsCursorLocked());
    for (int i = 1; i <= 20; i++) {
        imgui.frame([i](ImGuiIO& io) {
            io.AddMousePosEvent(IN_VIEW.x + 10.0f * static_cast<float>(i), IN_VIEW.y);
        });
        CHECK(imgui.panel.wantsCursorLocked());
    }
    imgui.frame([](ImGuiIO& io) {
        io.AddMouseButtonEvent(ImGuiMouseButton_Right, false);
    });
    CHECK_FALSE(imgui.panel.wantsCursorLocked());
    imgui.settle();

    const ViewRequest after = imgui.describe();
    CHECK(forwardOf(after).x > forwardOf(before).x + 0.1f);
    CHECK(glm::length(positionOf(after) - positionOf(before)) == Approx(0.0f).margin(0.0001f));
}

TEST_CASE("the right mouse button does nothing when it is pressed outside the scene view", "[editor][ui]") {
    HeadlessImGui imgui;
    const ViewRequest before = imgui.describe();

    imgui.frame([](ImGuiIO& io) {
        io.AddMouseButtonEvent(ImGuiMouseButton_Right, true);
    });
    for (int i = 1; i <= 10; i++) {
        imgui.frame([i](ImGuiIO& io) {
            io.AddMousePosEvent(IN_VIEW.x + 10.0f * static_cast<float>(i), IN_VIEW.y);
        });
    }
    CHECK_FALSE(imgui.panel.wantsCursorLocked());
    imgui.settle();
    CHECK(forwardOf(imgui.describe()).x == Approx(forwardOf(before).x).margin(0.0001f));
}

TEST_CASE("dragging with the middle mouse button pans the scene view's camera without turning it, cursor hidden", "[editor][ui]") {
    HeadlessImGui imgui;
    const ViewRequest before = imgui.describe();

    imgui.frame([](ImGuiIO& io) {
        io.AddMousePosEvent(IN_VIEW.x, IN_VIEW.y);
    });
    CHECK_FALSE(imgui.panel.wantsCursorLocked());
    imgui.frame([](ImGuiIO& io) {
        io.AddMouseButtonEvent(ImGuiMouseButton_Middle, true);
    });
    CHECK(imgui.panel.wantsCursorLocked());
    for (int i = 1; i <= 10; i++) {
        imgui.frame([i](ImGuiIO& io) {
            io.AddMousePosEvent(IN_VIEW.x + 10.0f * static_cast<float>(i), IN_VIEW.y);
        });
        CHECK(imgui.panel.wantsCursorLocked());
    }
    imgui.frame([](ImGuiIO& io) {
        io.AddMouseButtonEvent(ImGuiMouseButton_Middle, false);
    });
    CHECK_FALSE(imgui.panel.wantsCursorLocked());
    CHECK(imgui.panel.isCameraMoving());
    imgui.settle();
    CHECK_FALSE(imgui.panel.isCameraMoving());

    const ViewRequest after = imgui.describe();
    const Vec3 right = Vec3(before.pose.world[0]);
    CHECK(glm::dot(positionOf(after) - positionOf(before), right) < -0.1f);
    CHECK(glm::length(forwardOf(after) - forwardOf(before)) == Approx(0.0f).margin(0.0001f));
}

TEST_CASE("the wheel zooms the scene view's camera, which asks for frames until the zoom arrives", "[editor][ui]") {
    HeadlessImGui imgui;
    const ViewRequest before = imgui.describe();
    CHECK_FALSE(imgui.panel.isCameraMoving());

    imgui.frame([](ImGuiIO& io) {
        io.AddMousePosEvent(IN_VIEW.x, IN_VIEW.y);
    });
    imgui.frame([](ImGuiIO& io) {
        io.AddMouseWheelEvent(0.0f, 1.0f);
    });
    CHECK(imgui.panel.isCameraMoving());

    imgui.settle();
    CHECK_FALSE(imgui.panel.isCameraMoving());
    const ViewRequest after = imgui.describe();
    const float travel = glm::dot(positionOf(after) - positionOf(before), forwardOf(before));
    CHECK(travel > 0.5f);
    CHECK(glm::length(forwardOf(after) - forwardOf(before)) == Approx(0.0f).margin(0.0001f));
}

TEST_CASE("the wheel does nothing while the mouse is outside the scene view", "[editor][ui]") {
    HeadlessImGui imgui;
    const ViewRequest before = imgui.describe();

    imgui.frame([](ImGuiIO& io) {
        io.AddMouseWheelEvent(0.0f, 1.0f);
    });
    imgui.settle();
    CHECK(glm::length(positionOf(imgui.describe()) - positionOf(before)) == Approx(0.0f).margin(0.0001f));
}

TEST_CASE("F flies to the selected entity while another panel has focus and no mouse button is held", "[editor][ui]") {
    HeadlessImGui imgui;
    const Vec3 target(8.0f, 0.0f, -12.0f);
    selectEntityAt(imgui.snapshot, target);
    imgui.otherWindowFocused = true;
    imgui.frame();
    imgui.frame();

    imgui.frame([](ImGuiIO& io) {
        io.AddKeyEvent(ImGuiKey_F, true);
    });
    CHECK(imgui.panel.isCameraMoving());
    imgui.frame([](ImGuiIO& io) {
        io.AddKeyEvent(ImGuiKey_F, false);
    });
    imgui.settle();

    const ViewRequest after = imgui.describe();
    CHECK(glm::dot(forwardOf(after), glm::normalize(target - positionOf(after))) == Approx(1.0f).margin(0.0001f));
    CHECK_FALSE(imgui.panel.isCameraMoving());
}

TEST_CASE("F frames the subtree's bounds, not the entity's position or scale", "[editor][ui][bounds]") {
    HeadlessImGui imgui;
    selectEntityAt(imgui.snapshot, Vec3(8.0f, 0.0f, -12.0f));
    imgui.snapshot.world.scale = Vec3(50.0f);
    imgui.snapshot.subtreeBounds = TechEngine::Bounds{Vec3(98.0f, 19.0f, -32.0f), Vec3(102.0f, 21.0f, -28.0f)};
    const Vec3 center(100.0f, 20.0f, -30.0f);
    const float radius = 3.0f;

    imgui.press(ImGuiKey_F);
    imgui.settle();

    const ViewRequest after = imgui.describe();
    CHECK(glm::length(center - positionOf(after)) == Approx(radius * TechEngine::FlyCamera::FOCUS_DISTANCE_PER_RADIUS).epsilon(0.0001));
    CHECK(glm::dot(forwardOf(after), glm::normalize(center - positionOf(after))) == Approx(1.0f).margin(0.0001f));
}

TEST_CASE("F stops at the minimum distance from an entity with no mesh in its subtree, whatever its scale", "[editor][ui][bounds]") {
    HeadlessImGui imgui;
    const Vec3 target(8.0f, 0.0f, -12.0f);
    selectEntityAt(imgui.snapshot, target);
    imgui.snapshot.world.scale = Vec3(50.0f);

    imgui.press(ImGuiKey_F);
    imgui.settle();

    CHECK(glm::length(target - positionOf(imgui.describe())) == Approx(TechEngine::FlyCamera::MIN_FOCUS_DISTANCE).epsilon(0.0001));
}

TEST_CASE("a zoom step follows the distance to the subtree's bounds, not to a pivot far from them", "[editor][ui][bounds]") {
    HeadlessImGui imgui;
    selectEntityAt(imgui.snapshot, Vec3(0.0f, 0.0f, -1000.0f));
    const Vec3 center = imgui.camera.getPosition() + imgui.camera.getForward() * 10.0f;
    imgui.snapshot.subtreeBounds = TechEngine::Bounds{center - Vec3(1.0f), center + Vec3(1.0f)};
    const ViewRequest before = imgui.describe();

    imgui.frame([](ImGuiIO& io) {
        io.AddMousePosEvent(IN_VIEW.x, IN_VIEW.y);
    });
    imgui.frame([](ImGuiIO& io) {
        io.AddMouseWheelEvent(0.0f, 1.0f);
    });
    imgui.settle();

    const float travel = glm::dot(positionOf(imgui.describe()) - positionOf(before), forwardOf(before));
    CHECK(travel == Approx(10.0f * TechEngine::FlyCamera::ZOOM_STEP_PER_METRE).epsilon(0.001));
}

TEST_CASE("F does nothing with no selection", "[editor][ui]") {
    HeadlessImGui imgui;
    const ViewRequest before = imgui.describe();

    imgui.frame([](ImGuiIO& io) {
        io.AddKeyEvent(ImGuiKey_F, true);
    });
    imgui.frame([](ImGuiIO& io) {
        io.AddKeyEvent(ImGuiKey_F, false);
    });
    CHECK_FALSE(imgui.panel.isCameraMoving());
    CHECK(glm::length(positionOf(imgui.describe()) - positionOf(before)) == Approx(0.0f).margin(0.0001f));
}

static float zoomTravelWith(const ImGuiKey modifier) {
    HeadlessImGui imgui;
    const ViewRequest before = imgui.describe();
    imgui.frame([](ImGuiIO& io) {
        io.AddMousePosEvent(IN_VIEW.x, IN_VIEW.y);
    });
    if (modifier != ImGuiKey_None) {
        imgui.frame([modifier](ImGuiIO& io) {
            io.AddKeyEvent(modifier, true);
        });
    }
    imgui.frame([](ImGuiIO& io) {
        io.AddMouseWheelEvent(0.0f, 1.0f);
    });
    imgui.settle();
    return glm::dot(positionOf(imgui.describe()) - positionOf(before), forwardOf(before));
}

TEST_CASE("shift speeds up and ctrl slows down the scene view's zoom", "[editor][ui]") {
    const float normal = zoomTravelWith(ImGuiKey_None);
    REQUIRE(normal > 0.5f);
    CHECK(zoomTravelWith(ImGuiMod_Shift) == Approx(normal * TechEngine::FlyCamera::FAST_MULTIPLIER).margin(0.001f));
    CHECK(zoomTravelWith(ImGuiMod_Ctrl) == Approx(normal * TechEngine::FlyCamera::SLOW_MULTIPLIER).margin(0.001f));
}

TEST_CASE("W, E and R switch the gizmo's operation while another panel has focus", "[editor][ui]") {
    HeadlessImGui imgui;
    imgui.otherWindowFocused = true;
    imgui.frame();
    imgui.frame();
    REQUIRE(imgui.panel.getGizmoOperation() == ImGuizmo::TRANSLATE);

    imgui.press(ImGuiKey_E);
    CHECK(imgui.panel.getGizmoOperation() == ImGuizmo::ROTATE);
    imgui.press(ImGuiKey_R);
    CHECK(imgui.panel.getGizmoOperation() == ImGuizmo::SCALE);
    imgui.press(ImGuiKey_R);
    CHECK(imgui.panel.getGizmoOperation() == ImGuizmo::SCALE);
    imgui.press(ImGuiKey_W);
    CHECK(imgui.panel.getGizmoOperation() == ImGuizmo::TRANSLATE);
}

TEST_CASE("W, E and R leave the gizmo's operation alone while Ctrl or Alt is held", "[editor][ui]") {
    HeadlessImGui imgui;
    imgui.otherWindowFocused = true;
    imgui.frame();
    imgui.frame();

    imgui.press(ImGuiMod_Ctrl | ImGuiKey_E);
    CHECK(imgui.panel.getGizmoOperation() == ImGuizmo::TRANSLATE);
    imgui.press(ImGuiMod_Alt | ImGuiKey_R);
    CHECK(imgui.panel.getGizmoOperation() == ImGuizmo::TRANSLATE);

    imgui.press(ImGuiKey_E);
    REQUIRE(imgui.panel.getGizmoOperation() == ImGuizmo::ROTATE);
    imgui.press(ImGuiMod_Ctrl | ImGuiKey_W);
    CHECK(imgui.panel.getGizmoOperation() == ImGuizmo::ROTATE);
}
