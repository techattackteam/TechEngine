#include <TechEngine/core/scene/Entity.hpp>

#include <edit/snapshot/EditorSnapshot.hpp>
#include <ui/ImGuiTestContext.hpp>
#include <ui/ShortcutList.hpp>

#include <catch2/catch_test_macros.hpp>
#include <imgui.h>

#include <array>
#include <functional>
#include <vector>

using TechEngine::EditorSnapshot;
using TechEngine::Entity;
using TechEngine::ShortcutList;
using TechEngine::ShortcutScope;
using TechEngineTests::ImGuiTestContext;

// Runs `list` inside the window "Owner", beside a window "Other" that can hold a text field.
struct ShortcutWindows {
    ImGuiTestContext context;
    ShortcutList list;
    EditorSnapshot snapshot;
    bool ownerFocused = true;
    bool startTyping = false;
    std::array<char, 64> text{};

    void frame(const std::function<void(ImGuiIO&)>& events = {}) {
        if (events) {
            events(ImGui::GetIO());
        }
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(300.0f, 300.0f));
        if (ownerFocused) {
            ImGui::SetNextWindowFocus();
        }
        ImGui::Begin("Owner");
        list.run(snapshot);
        ImGui::End();

        ImGui::SetNextWindowPos(ImVec2(400.0f, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(300.0f, 300.0f));
        if (!ownerFocused) {
            ImGui::SetNextWindowFocus();
        }
        ImGui::Begin("Other");
        if (startTyping) {
            ImGui::SetKeyboardFocusHere();
            startTyping = false;
        }
        ImGui::InputText("##text", text.data(), text.size());
        ImGui::End();
        ImGui::Render();
    }

    // ImGui grants a route one frame after it is asked for.
    void settle() {
        for (int i = 0; i < 3; i++) {
            frame();
        }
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

static std::function<void(const EditorSnapshot&)> counter(int& count) {
    return [&count](const EditorSnapshot&) {
        count++;
    };
}

TEST_CASE("a Focused shortcut fires while its window has focus, and not while another window has it", "[editor][ui]") {
    int fired = 0;
    ShortcutWindows windows;
    windows.list.add(ImGuiKey_Delete, ShortcutScope::Focused, counter(fired));
    windows.settle();

    windows.press(ImGuiKey_Delete);
    CHECK(fired == 1);

    windows.ownerFocused = false;
    windows.settle();
    windows.press(ImGuiKey_Delete);
    CHECK(fired == 1);

    windows.ownerFocused = true;
    windows.settle();
    windows.press(ImGuiKey_Delete);
    CHECK(fired == 2);
}

TEST_CASE("a Global shortcut fires whichever window has focus", "[editor][ui]") {
    int fired = 0;
    ShortcutWindows windows;
    windows.list.add(ImGuiKey_F, ShortcutScope::Global, counter(fired));
    windows.settle();

    windows.press(ImGuiKey_F);
    CHECK(fired == 1);

    windows.ownerFocused = false;
    windows.settle();
    windows.press(ImGuiKey_F);
    CHECK(fired == 2);
}

TEST_CASE("a chord fires only with exactly its modifiers held", "[editor][ui]") {
    int plain = 0;
    int save = 0;
    ShortcutWindows windows;
    windows.list.add(ImGuiKey_W, ShortcutScope::Global, counter(plain));
    windows.list.add(ImGuiMod_Ctrl | ImGuiKey_S, ShortcutScope::Global, counter(save));
    windows.settle();

    windows.press(ImGuiMod_Ctrl | ImGuiKey_W);
    windows.press(ImGuiMod_Alt | ImGuiKey_W);
    windows.press(ImGuiMod_Shift | ImGuiKey_W);
    CHECK(plain == 0);
    windows.press(ImGuiKey_W);
    CHECK(plain == 1);

    windows.press(ImGuiKey_S);
    windows.press(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_S);
    CHECK(save == 0);
    windows.press(ImGuiMod_Ctrl | ImGuiKey_S);
    CHECK(save == 1);
}

TEST_CASE("a held key fires its shortcut once, past ImGui's key repeat delay", "[editor][ui]") {
    int fired = 0;
    ShortcutWindows windows;
    windows.list.add(ImGuiKey_E, ShortcutScope::Global, counter(fired));
    windows.settle();

    windows.frame([](ImGuiIO& io) {
        io.AddKeyEvent(ImGuiKey_E, true);
    });
    for (int i = 0; i < 60; i++) {
        windows.frame();
    }
    windows.frame([](ImGuiIO& io) {
        io.AddKeyEvent(ImGuiKey_E, false);
    });
    CHECK(fired == 1);
}

TEST_CASE("a letter shortcut does not fire while a text field takes typing, and a Ctrl chord still does", "[editor][ui]") {
    int letter = 0;
    int save = 0;
    ShortcutWindows windows;
    windows.list.add(ImGuiKey_R, ShortcutScope::Global, counter(letter));
    windows.list.add(ImGuiMod_Ctrl | ImGuiKey_S, ShortcutScope::Global, counter(save));
    windows.ownerFocused = false;
    windows.startTyping = true;
    windows.settle();
    REQUIRE(ImGui::GetIO().WantTextInput);

    windows.press(ImGuiKey_R);
    CHECK(letter == 0);
    windows.press(ImGuiMod_Ctrl | ImGuiKey_S);
    CHECK(save == 1);
}

TEST_CASE("each shortcut fires only on its own chord, with the snapshot the list was run with", "[editor][ui]") {
    std::vector<Entity> seenByMove;
    int rotate = 0;
    ShortcutWindows windows;
    windows.list.add(ImGuiKey_W, ShortcutScope::Global, [&seenByMove](const EditorSnapshot& snapshot) {
        seenByMove.push_back(snapshot.active);
    });
    windows.list.add(ImGuiKey_E, ShortcutScope::Global, counter(rotate));
    windows.snapshot.active = Entity{3, 2};
    windows.settle();

    windows.press(ImGuiKey_E);
    CHECK(rotate == 1);
    CHECK(seenByMove.empty());

    windows.press(ImGuiKey_W);
    CHECK(rotate == 1);
    REQUIRE(seenByMove.size() == 1);
    CHECK(seenByMove.front() == Entity{3, 2});
}
