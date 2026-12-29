#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/core/components/Transform.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/core/scene/Scene.hpp>
#include <TechEngine/core/shader/Shader.hpp>
#include <TechEngine/testing/AppTestAccess.hpp>

#include <edit/fields/FieldValue.hpp>
#include <edit/snapshot/EditorSnapshot.hpp>
#include <ui/ImGuiTestContext.hpp>
#include <ui/PanelAppProbe.hpp>
#include <ui/TransformSpace.hpp>
#include <ui/panels/InspectorPanel.hpp>

#include <catch2/catch_test_macros.hpp>
#include <imgui.h>
#include <imgui_internal.h>

#include <cstddef>
#include <cstdint>
#include <string>

using TechEngine::EditorSnapshot;
using TechEngine::Entity;
using TechEngine::FieldRow;
using TechEngine::FieldValue;
using TechEngine::InspectorPanel;
using TechEngine::ResourceId;
using TechEngineTests::ImGuiTestContext;
using TechEngineTests::PanelAppProbe;

// Inside the X drag of a vector row, whose value column takes most of the window.
static constexpr float DRAG_X = 200.0f;
static constexpr float OUTSIDE_Y = 740.0f;

struct HeadlessInspector {
    ImGuiTestContext context;
    PanelAppProbe app;
    TechEngine::TransformSpace transformSpace = TechEngine::TransformSpace::Local;
    std::uint64_t gestureCounter = 0;
    InspectorPanel panel{app.commands, transformSpace, gestureCounter};
    EditorSnapshot snapshot;

    HeadlessInspector() {
        app.acceptCommands();
        // Two drags from one spot would be a double-click, which turns a drag field into a text field.
        ImGui::GetIO().MouseDoubleClickTime = 0.0f;
    }

    void frame() {
        ImGui::NewFrame();
        draw();
        ImGui::Render();
        snapshot = app.applyCommands();
    }

    std::string frameText() {
        ImGui::NewFrame();
        ImGui::LogToBuffer();
        draw();
        std::string text = ImGui::GetCurrentContext()->LogBuffer.c_str();
        ImGui::LogFinish();
        ImGui::Render();
        return text;
    }

    // In the last rendered frame.
    static bool drewColor(const ImU32 color) {
        for (const ImDrawList* drawList: ImGui::GetDrawData()->CmdLists) {
            for (const ImDrawVert& vertex: drawList->VtxBuffer) {
                if (vertex.col == color) {
                    return true;
                }
            }
        }
        return false;
    }

    void selectNewEntity() {
        const Entity entity = TechEngineTests::AppTestAccess::scene(app).createEntity();
        REQUIRE(entity.valid());
        app.session.setSelection({entity}, entity, 1);
        snapshot = app.applyCommands();
        frame();
        frame();
    }

    // Released outside the panel, so a press on a header does not also toggle it.
    void drag(const float y, const int steps = 4, const float stepWidth = 10.0f) {
        ImGuiIO& io = ImGui::GetIO();
        io.AddMousePosEvent(DRAG_X, y);
        frame();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frame();
        for (int i = 1; i <= steps; i++) {
            io.AddMousePosEvent(DRAG_X + static_cast<float>(i) * stepWidth, y);
            frame();
        }
        io.AddMousePosEvent(DRAG_X + static_cast<float>(steps) * stepWidth, OUTSIDE_Y);
        frame();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frame();
        frame();
    }

    // The topmost drag that edits, which is the translation's X.
    float findDragRow() {
        for (float y = 30.0f; y < 300.0f; y += 6.0f) {
            const std::size_t before = app.session.getRecords().size();
            drag(y);
            if (app.session.getRecords().size() > before) {
                return y;
            }
        }
        FAIL("No drag at x " << DRAG_X << " edits the entity");
        return 0.0f;
    }

private:
    void draw() {
        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(640.0f, 480.0f));
        panel.draw(snapshot);
    }
};

TEST_CASE("each drag of an Inspector field is one undo step, also when the same field is dragged again", "[editor][ui][inspector][transaction]") {
    HeadlessInspector inspector;
    inspector.selectNewEntity();
    const float row = inspector.findDragRow();
    const std::size_t transactions = inspector.app.session.getTransactions().size();
    const std::size_t records = inspector.app.session.getRecords().size();

    inspector.drag(row);
    CHECK(inspector.app.session.getTransactions().size() == transactions + 1);
    CHECK(inspector.app.session.getRecords().size() == records + 1);

    inspector.drag(row);
    REQUIRE(inspector.app.session.getTransactions().size() == transactions + 2);
    const std::uint64_t last = inspector.app.session.getTransactions()[transactions + 1].gesture;
    CHECK(last != 0);
    CHECK(last != inspector.app.session.getTransactions()[transactions].gesture);
    CHECK(inspector.gestureCounter == last);
}

// ImGui edits a drag field after 3 pixels, but IsMouseDragging is true only after 6, and a slow drag has frames in between.
TEST_CASE("a drag that moves one pixel a frame is one undo step", "[editor][ui][inspector][transaction]") {
    HeadlessInspector inspector;
    inspector.selectNewEntity();
    const float row = inspector.findDragRow();
    const std::size_t transactions = inspector.app.session.getTransactions().size();
    const std::size_t records = inspector.app.session.getRecords().size();

    inspector.drag(row, 20, 1.0f);

    REQUIRE(inspector.app.session.getTransactions().size() == transactions + 1);
    CHECK(inspector.app.session.getRecords().size() == records + 1);
    CHECK(inspector.app.session.getTransactions()[transactions].gesture != 0);
}

TEST_CASE("the Inspector shows the one selected asset's fields, and only the count of several", "[editor][ui][inspector][assets]") {
    HeadlessInspector inspector;
    EditorSnapshot& snapshot = inspector.snapshot;
    snapshot.selectedAssets = {ResourceId{0xA5}};
    snapshot.inspectedAsset.id = ResourceId{0xA5};
    snapshot.inspectedAsset.path = "project://assets/client/Paint.tematerial";
    FieldRow& field = snapshot.inspectedAsset.fields.emplace_back();
    field.name = "roughnessFactor";
    field.label = "Roughness";
    field.kind = TechEngine::FieldKind::Float;
    field.value = FieldValue{0.5f};

    SECTION("one") {
        inspector.frameText();
        const std::string text = inspector.frameText();

        CHECK(text.find("Paint") != std::string::npos);
        CHECK(text.find("Roughness") != std::string::npos);
    }

    SECTION("three") {
        snapshot.selectedAssets = {ResourceId{0xA5}, ResourceId{0xA6}, ResourceId{0xA7}};
        snapshot.inspectedAsset = {};
        inspector.frameText();
        const std::string text = inspector.frameText();

        CHECK(text.find('3') != std::string::npos);
        CHECK(text.find("Roughness") == std::string::npos);
    }
}

TEST_CASE("the Inspector lists a selected shader's stages with their source paths", "[editor][ui][inspector][assets][shader]") {
    HeadlessInspector inspector;
    EditorSnapshot& snapshot = inspector.snapshot;
    snapshot.selectedAssets = {ResourceId{0xA5}};
    snapshot.inspectedAsset.id = ResourceId{0xA5};

    SECTION("a vertex and a fragment stage") {
        snapshot.inspectedAsset.path = "project://assets/client/Forward.teshader";
        snapshot.inspectedAsset.shaderStages = {{TechEngine::ShaderStage::Vertex, "assets/client/Forward.vert.glsl"}, {TechEngine::ShaderStage::Fragment, "assets/client/Forward.frag.glsl"}};
        inspector.frameText();
        const std::string text = inspector.frameText();

        CHECK(text.find("Vertex") != std::string::npos);
        CHECK(text.find("assets/client/Forward.vert.glsl") != std::string::npos);
        CHECK(text.find("Fragment") != std::string::npos);
        CHECK(text.find("assets/client/Forward.frag.glsl") != std::string::npos);
        CHECK(text.find("Compute") == std::string::npos);
        CHECK(text.find("no fields to edit") == std::string::npos);
    }

    SECTION("a compute stage") {
        snapshot.inspectedAsset.path = "project://assets/client/Tiles.teshader";
        snapshot.inspectedAsset.shaderStages = {{TechEngine::ShaderStage::Compute, "assets/client/Tiles.comp.glsl"}};
        inspector.frameText();
        const std::string text = inspector.frameText();

        CHECK(text.find("Compute") != std::string::npos);
        CHECK(text.find("assets/client/Tiles.comp.glsl") != std::string::npos);
        CHECK(text.find("Vertex") == std::string::npos);
    }
}

TEST_CASE("a project asset's color swatch is drawn in its color", "[editor][ui][inspector][assets]") {
    HeadlessInspector inspector;
    EditorSnapshot& snapshot = inspector.snapshot;
    snapshot.selectedAssets = {ResourceId{0xA5}};
    snapshot.inspectedAsset.id = ResourceId{0xA5};
    snapshot.inspectedAsset.path = "project://assets/client/Paint.tematerial";
    FieldRow& field = snapshot.inspectedAsset.fields.emplace_back();
    field.name = "baseColorFactor";
    field.label = "Base Color";
    field.kind = TechEngine::FieldKind::Vec3;
    field.labels.color = true;
    field.value = FieldValue{TechEngine::Vec3(1.0f, 0.0f, 1.0f)};

    inspector.frameText();
    inspector.frameText();

    CHECK(HeadlessInspector::drewColor(IM_COL32(255, 0, 255, 255)));
}
