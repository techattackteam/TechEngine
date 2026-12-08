#include <ui/ShortcutList.hpp>

#include <imgui.h>

#include <utility>

namespace TechEngine {
    void ShortcutList::add(const ImGuiKeyChord chord, const ShortcutScope scope, std::function<void(const EditorSnapshot&)> action) {
        m_shortcuts.push_back(Shortcut{chord, scope, std::move(action)});
    }

    void ShortcutList::run(const EditorSnapshot& snapshot) const {
        for (const auto& shortcut: m_shortcuts) {
            if (ImGui::Shortcut(shortcut.chord, shortcut.scope == ShortcutScope::Global ? ImGuiInputFlags_RouteGlobal : ImGuiInputFlags_RouteFocused)) {
                shortcut.action(snapshot);
            }
        }
    }
}
