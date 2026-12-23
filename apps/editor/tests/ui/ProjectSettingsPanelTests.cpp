#include <TechEngine/core/mesh/Mesh.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/resources/Side.hpp>
#include <TechEngine/core/scene/SceneAsset.hpp>
#include <TechEngine/testing/LogCapture.hpp>

#include <assets/index/AssetIndex.hpp>
#include <edit/snapshot/EditorSnapshot.hpp>
#include <ui/ImGuiTestContext.hpp>
#include <ui/PanelAppProbe.hpp>
#include <ui/panels/ProjectSettingsPanel.hpp>

#include <catch2/catch_test_macros.hpp>
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cstddef>
#include <string>

using TechEngine::AssetRecord;
using TechEngine::ProjectSettingsPanel;
using TechEngine::ResourceId;
using TechEngine::Side;
using TechEngineTests::ImGuiTestContext;
using TechEngineTests::PanelAppProbe;

static constexpr ResourceId START_ID{0x5E77000000000001};
static constexpr ResourceId MENU_ID{0x5E77000000000002};
static constexpr ResourceId ARENA_ID{0x5E77000000000003};
static constexpr ResourceId CRATE_ID{0x5E77000000000004};
static constexpr const char* START_PATH = "project://assets/common/Start.tescene";
static constexpr const char* MENU_PATH = "project://assets/client/Menu.tescene";
static constexpr const char* ARENA_PATH = "project://assets/server/Arena.tescene";
static constexpr const char* CRATE_PATH = "project://assets/client/Crate.temesh";

struct ProjectSettingsImGui {
    ImGuiTestContext context;
    PanelAppProbe app;
    ProjectSettingsPanel panel{app.commands};
    TechEngine::EditorSnapshot snapshot;

    ProjectSettingsImGui() {
        snapshot.assets = {
            AssetRecord{START_ID, TechEngine::SCENE_TYPE_TAG, Side::Common, START_PATH},
            AssetRecord{MENU_ID, TechEngine::SCENE_TYPE_TAG, Side::Client, MENU_PATH},
            AssetRecord{ARENA_ID, TechEngine::SCENE_TYPE_TAG, Side::Server, ARENA_PATH},
            AssetRecord{CRATE_ID, TechEngine::MESH_TYPE_TAG, Side::Client, CRATE_PATH},
        };
        snapshot.startupScene = START_ID;
    }

    bool draw() {
        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(800.0f, 300.0f));
        return panel.draw(snapshot);
    }

    bool frame() {
        ImGui::NewFrame();
        const bool drawn = draw();
        ImGui::Render();
        return drawn;
    }

    void open() {
        ImGui::NewFrame();
        panel.open();
        ImGui::Render();
        frame();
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

    ImGuiWindow* openPicker() {
        frame();
        ImGuiWindow* window = ImGui::FindWindowByName(panel.getName().c_str());
        REQUIRE(window != nullptr);
        ImGui::ActivateItemByID(window->GetID("Startup scene"));
        frame();
        REQUIRE_FALSE(ImGui::GetCurrentContext()->OpenPopupStack.empty());
        ImGuiWindow* popup = ImGui::GetCurrentContext()->OpenPopupStack.back().Window;
        REQUIRE(popup != nullptr);
        return popup;
    }

    void pick(const char* path) {
        ImGuiWindow* popup = openPicker();
        ImGui::ActivateItemByID(popup->GetID(path));
        frame();
        REQUIRE(ImGui::GetCurrentContext()->OpenPopupStack.empty());
    }
};

static bool contains(const std::string& text, const char* part) {
    return text.find(part) != std::string::npos;
}

static std::ptrdiff_t sentCommands(const TechEngineTests::LogCaptureGuard& logs) {
    return std::ranges::count_if(logs.getMessages(), [](const std::string& message) {
        return message.find("refused an edit") != std::string::npos;
    });
}

TEST_CASE("the Project Settings panel starts closed, and opens", "[editor][ui][projectsettings]") {
    ProjectSettingsImGui imgui;

    CHECK_FALSE(imgui.frame());

    imgui.open();
    CHECK(imgui.frame());
}

TEST_CASE("the startup scene is shown by path, and by id when the index does not hold it", "[editor][ui][projectsettings]") {
    ProjectSettingsImGui imgui;
    imgui.open();

    CHECK(contains(imgui.frameText(), START_PATH));

    imgui.snapshot.startupScene = ResourceId{0x5E770000000000FF};
    const std::string unindexed = imgui.frameText();
    CHECK(contains(unindexed, "5e770000000000ff"));
    CHECK_FALSE(contains(unindexed, START_PATH));
}

TEST_CASE("the startup scene picker offers the client and common scenes only, and no None", "[editor][ui][projectsettings]") {
    ProjectSettingsImGui imgui;
    imgui.open();
    imgui.openPicker();

    const std::string text = imgui.frameText();

    CHECK(contains(text, START_PATH));
    CHECK(contains(text, MENU_PATH));
    CHECK_FALSE(contains(text, ARENA_PATH));
    CHECK_FALSE(contains(text, CRATE_PATH));
    CHECK_FALSE(contains(text, "None"));
}

TEST_CASE("picking another startup scene sends one command, and picking the current one sends none", "[editor][ui][projectsettings]") {
    ProjectSettingsImGui imgui;
    imgui.open();
    const TechEngineTests::LogCaptureGuard logs;

    imgui.pick(START_PATH);
    CHECK(sentCommands(logs) == 0);

    imgui.pick(MENU_PATH);
    CHECK(sentCommands(logs) == 1);
}
