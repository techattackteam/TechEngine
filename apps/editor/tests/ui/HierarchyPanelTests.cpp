#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/testing/LogCapture.hpp>

#include <edit/snapshot/EditorSnapshot.hpp>
#include <ui/ImGuiTestContext.hpp>
#include <ui/PanelAppProbe.hpp>
#include <ui/panels/HierarchyPanel.hpp>

#include <catch2/catch_test_macros.hpp>
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

using TechEngine::EditorSnapshot;
using TechEngine::Entity;
using TechEngine::HierarchyPanel;
using TechEngine::HierarchyRow;
using TechEngineTests::ImGuiTestContext;
using TechEngineTests::PanelAppProbe;

static constexpr Entity FIRST{0, 0};
static constexpr Entity SECOND{1, 0};

struct HeadlessHierarchy {
    ImGuiTestContext context;
    PanelAppProbe app;
    HierarchyPanel panel{app.commands};
    EditorSnapshot snapshot;

    HeadlessHierarchy() {
        HierarchyRow& first = snapshot.hierarchy.emplace_back();
        first.entity = FIRST;
        first.name = "First";
        HierarchyRow& second = snapshot.hierarchy.emplace_back();
        second.entity = SECOND;
        second.name = "Second";
        // When the window appears, ImGui's multi-select clears the selection and then selects the first row, and the
        // panel sends both.
        snapshot.selection = {FIRST};
        snapshot.active = FIRST;
        frame();
        frame();
    }

    void frame() {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(640.0f, 480.0f));
        panel.draw(snapshot);
        ImGui::Render();
    }

    void ctrlClickFirstRow() {
        const ImGuiWindow* window = ImGui::FindWindowByName("Hierarchy");
        REQUIRE(window != nullptr);
        const ImVec2 rowStart = window->DC.CursorStartPos;
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
        TechEngineTests::clickAt(ImVec2(rowStart.x + 30.0f, rowStart.y + 4.0f), ImGuiMouseButton_Left, [this] {
            frame();
        });
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
    }
};

static std::ptrdiff_t countRefusals(const TechEngineTests::LogCaptureGuard& logs) {
    return std::ranges::count_if(logs.getMessages(), [](const std::string& message) {
        return message.find("refused an edit") != std::string::npos;
    });
}

TEST_CASE("a refused selection leaves the hierarchy on the selection the session last confirmed", "[editor][ui][hierarchy]") {
    const TechEngineTests::LogCaptureGuard logs;
    HeadlessHierarchy hierarchy;
    const std::ptrdiff_t refusedBefore = countRefusals(logs);
    REQUIRE(hierarchy.panel.getSelection() == std::vector<Entity>{FIRST});

    hierarchy.ctrlClickFirstRow();
    REQUIRE(countRefusals(logs) == refusedBefore + 1);
    hierarchy.frame();

    CHECK(hierarchy.panel.getSelection() == std::vector<Entity>{FIRST});
}

TEST_CASE("after a refused selection the hierarchy adopts the next snapshot's selection without a second click", "[editor][ui][hierarchy]") {
    const TechEngineTests::LogCaptureGuard logs;
    HeadlessHierarchy hierarchy;
    const std::ptrdiff_t refusedBefore = countRefusals(logs);

    hierarchy.ctrlClickFirstRow();
    REQUIRE(countRefusals(logs) == refusedBefore + 1);
    hierarchy.snapshot.selection = {FIRST, SECOND};
    hierarchy.snapshot.active = SECOND;
    hierarchy.frame();

    CHECK(hierarchy.panel.getSelection() == std::vector<Entity>{FIRST, SECOND});
    CHECK(countRefusals(logs) == refusedBefore + 1);
}

TEST_CASE("an asset selection takes the next sequence after the entity selections, and clears the rows", "[editor][ui][hierarchy][assets]") {
    PanelAppProbe app;
    app.acceptCommands();
    HierarchyPanel panel{app.commands};
    panel.selectOnly(FIRST);
    const std::uint64_t entitySequence = panel.getSentSequence();

    panel.selectAssets({TechEngine::ResourceId{0xA5}});

    CHECK(panel.getSentSequence() == entitySequence + 1);
    CHECK(panel.getSelection().empty());
    const EditorSnapshot snapshot = app.applyCommands();
    CHECK(snapshot.selectedAssets == std::vector<TechEngine::ResourceId>{TechEngine::ResourceId{0xA5}});
    CHECK(snapshot.selection.empty());
    CHECK(snapshot.selectionSequence == panel.getSentSequence());
}

TEST_CASE("a refused asset selection does not take a sequence", "[editor][ui][hierarchy][assets]") {
    const TechEngineTests::LogCaptureGuard logs;
    PanelAppProbe app;
    HierarchyPanel panel{app.commands};

    panel.selectAssets({TechEngine::ResourceId{0xA5}});

    CHECK(countRefusals(logs) == 1);
    CHECK(panel.getSentSequence() == 0);
}
