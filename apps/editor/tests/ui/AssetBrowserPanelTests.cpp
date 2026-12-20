#include <TechEngine/core/resources/Side.hpp>
#include <TechEngine/testing/LogCapture.hpp>

#include <assets/index/AssetIndex.hpp>
#include <edit/snapshot/EditorSnapshot.hpp>
#include <ui/ImGuiTestContext.hpp>
#include <ui/PanelAppProbe.hpp>
#include <ui/panels/AssetBrowserPanel.hpp>

#include <catch2/catch_test_macros.hpp>
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

using TechEngine::AssetBrowserPanel;
using TechEngine::EditorSnapshot;
using TechEngine::ListedEntry;
using TechEngine::ListedKind;
using TechEngine::Side;
using TechEngineTests::ImGuiTestContext;
using TechEngineTests::PanelAppProbe;

static constexpr std::string_view CLIENT_FOLDER = "project://assets/client";
static constexpr std::string_view SPONZA_FOLDER = "project://assets/client/Sponza";
static constexpr std::string_view MESHES_FOLDER = "project://assets/client/Sponza/Meshes";

static std::string rememberedLayout(const std::string_view folder) {
    return "[AssetBrowser][Panel]\nOpenFolder=" + std::string(folder) + "\n";
}

static EditorSnapshot listedFolders(const std::uint64_t revision, const std::initializer_list<std::string_view> folders) {
    EditorSnapshot snapshot;
    snapshot.sideFolders = {
        {Side::Common, "project://assets/common"},
        {Side::Client, std::string(CLIENT_FOLDER)},
        {Side::Server, "project://assets/server"},
    };
    for (const std::string_view folder: folders) {
        ListedEntry& entry = snapshot.listing.emplace_back();
        entry.path = std::string(folder);
        entry.side = Side::Client;
        entry.kind = ListedKind::Folder;
    }
    std::ranges::sort(snapshot.listing, {}, &ListedEntry::path);
    snapshot.listingRevision = revision;
    return snapshot;
}

struct HeadlessBrowser {
    ImGuiTestContext context;
    PanelAppProbe app;
    AssetBrowserPanel panel{app.commands, [](TechEngine::ResourceId, std::string) {
                            }};

    explicit HeadlessBrowser(const std::string_view layout = {}) {
        panel.registerSettings();
        if (!layout.empty()) {
            ImGui::LoadIniSettingsFromMemory(layout.data(), layout.size());
        }
    }

    void frame(const EditorSnapshot& snapshot) {
        ImGui::NewFrame();
        draw(snapshot);
        ImGui::Render();
    }

    std::string frameText(const EditorSnapshot& snapshot) {
        ImGui::NewFrame();
        ImGui::LogToBuffer();
        draw(snapshot);
        std::string text = ImGui::GetCurrentContext()->LogBuffer.c_str();
        ImGui::LogFinish();
        ImGui::Render();
        return text;
    }

    std::string savedLayout() const {
        std::size_t size = 0;
        const char* text = ImGui::SaveIniSettingsToMemory(&size);
        return std::string(text, size);
    }

private:
    void draw(const EditorSnapshot& snapshot) {
        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(640.0f, 480.0f));
        panel.draw(snapshot);
    }
};

static const ImGuiWindow* findChildWindow(const std::string_view name) {
    for (const ImGuiWindow* window: ImGui::GetCurrentContext()->Windows) {
        if (std::string_view(window->Name).find(name) != std::string_view::npos) {
            return window;
        }
    }
    return nullptr;
}

TEST_CASE("the remembered open folder is read from the layout before the first frame", "[editor][ui][browser]") {
    const HeadlessBrowser browser(rememberedLayout(SPONZA_FOLDER));

    CHECK(browser.panel.getOpenFolder() == SPONZA_FOLDER);
}

TEST_CASE("with no remembered folder the browser opens the client side once the first listing arrives", "[editor][ui][browser]") {
    HeadlessBrowser browser;

    browser.frame(listedFolders(1, {SPONZA_FOLDER}));

    CHECK(browser.panel.getOpenFolder() == CLIENT_FOLDER);
}

TEST_CASE("a remembered folder waits for the first listing before it is checked", "[editor][ui][browser]") {
    HeadlessBrowser browser(rememberedLayout(MESHES_FOLDER));

    browser.frame(EditorSnapshot{});
    browser.frame(EditorSnapshot{});
    CHECK(browser.panel.getOpenFolder() == MESHES_FOLDER);

    browser.frame(listedFolders(1, {SPONZA_FOLDER, MESHES_FOLDER}));
    CHECK(browser.panel.getOpenFolder() == MESHES_FOLDER);
}

TEST_CASE("a remembered folder that is gone opens its nearest listed ancestor", "[editor][ui][browser]") {
    HeadlessBrowser browser(rememberedLayout(MESHES_FOLDER));

    browser.frame(listedFolders(1, {SPONZA_FOLDER}));

    CHECK(browser.panel.getOpenFolder() == SPONZA_FOLDER);
}

TEST_CASE("a remembered folder under no side opens the client side", "[editor][ui][browser]") {
    HeadlessBrowser browser(rememberedLayout("project://assets/clientele/Sponza"));

    browser.frame(listedFolders(1, {SPONZA_FOLDER}));

    CHECK(browser.panel.getOpenFolder() == CLIENT_FOLDER);
}

TEST_CASE("a refresh that removes the open folder opens its nearest listed ancestor", "[editor][ui][browser]") {
    HeadlessBrowser browser(rememberedLayout(MESHES_FOLDER));
    browser.frame(listedFolders(1, {SPONZA_FOLDER, MESHES_FOLDER}));
    REQUIRE(browser.panel.getOpenFolder() == MESHES_FOLDER);

    browser.frame(listedFolders(2, {SPONZA_FOLDER}));

    CHECK(browser.panel.getOpenFolder() == SPONZA_FOLDER);
}

TEST_CASE("the open folder is saved in the layout and read back from it", "[editor][ui][browser]") {
    std::string saved;
    {
        HeadlessBrowser browser(rememberedLayout(MESHES_FOLDER));
        browser.frame(listedFolders(1, {SPONZA_FOLDER}));
        REQUIRE(browser.panel.getOpenFolder() == SPONZA_FOLDER);
        saved = browser.savedLayout();
    }

    CHECK(saved.find("[AssetBrowser][Panel]") != std::string::npos);
    CHECK(saved.find("OpenFolder=" + std::string(SPONZA_FOLDER)) != std::string::npos);
    const HeadlessBrowser reopened(saved);
    CHECK(reopened.panel.getOpenFolder() == SPONZA_FOLDER);
}

TEST_CASE("a refused delete preview shows the refusal in the dialog instead of waiting for an answer", "[editor][ui][browser]") {
    const TechEngineTests::LogCaptureGuard logs;
    HeadlessBrowser browser;
    EditorSnapshot snapshot = listedFolders(1, {});
    ListedEntry& file = snapshot.listing.emplace_back();
    file.path = std::string(CLIENT_FOLDER) + "/Notes.txt";
    file.side = Side::Client;
    file.kind = ListedKind::Other;
    browser.frame(snapshot);
    browser.frame(snapshot);
    REQUIRE(browser.panel.getOpenFolder() == CLIENT_FOLDER);
    const auto frame = [&browser, &snapshot] {
        browser.frame(snapshot);
    };

    const ImGuiWindow* files = findChildWindow("##files");
    REQUIRE(files != nullptr);
    const ImVec2 tile = files->DC.CursorStartPos;
    TechEngineTests::clickAt(ImVec2(tile.x + 20.0f, tile.y + 20.0f), ImGuiMouseButton_Right, frame);
    frame();
    REQUIRE_FALSE(ImGui::GetCurrentContext()->OpenPopupStack.empty());
    const ImGuiWindow* menu = ImGui::GetCurrentContext()->OpenPopupStack.back().Window;
    REQUIRE(menu != nullptr);
    const ImVec2 deleteItem = menu->DC.CursorStartPos;
    TechEngineTests::clickAt(ImVec2(deleteItem.x + 10.0f, deleteItem.y + ImGui::GetFontSize() * 0.5f), ImGuiMouseButton_Left, frame);
    frame();
    const std::string text = browser.frameText(snapshot);

    const auto refusals = std::ranges::count_if(logs.getMessages(), [](const std::string& message) {
        return message.find("refused an edit") != std::string::npos;
    });
    CHECK(refusals == 1);
    CHECK(text.find("Delete this file or folder?") != std::string::npos);
    CHECK(text.find("Cannot find the files that use it: command queue is closed") != std::string::npos);
    CHECK(text.find("Finding the files that use it...") == std::string::npos);
}
