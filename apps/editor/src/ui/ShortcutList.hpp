#pragma once

#include <imgui.h>

#include <cstdint>
#include <functional>
#include <vector>

namespace TechEngine {
    struct EditorSnapshot;

    enum class ShortcutScope : std::uint8_t { Focused, Global };

    struct Shortcut {
        ImGuiKeyChord chord = ImGuiKey_None;
        ShortcutScope scope = ShortcutScope::Focused;
        std::function<void(const EditorSnapshot&)> action;
    };

    class ShortcutList {
    private:
        std::vector<Shortcut> m_shortcuts;

    public:
        void add(ImGuiKeyChord chord, ShortcutScope scope, std::function<void(const EditorSnapshot&)> action);

        // A Focused shortcut belongs to the window being submitted, so call this between that window's Begin and End.
        void run(const EditorSnapshot& snapshot) const;
    };
}
