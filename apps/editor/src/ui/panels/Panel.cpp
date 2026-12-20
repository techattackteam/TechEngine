#include <ui/panels/Panel.hpp>

#include <imgui.h>

#include <utility>
#include <variant>

namespace TechEngine {
    Panel::Panel(std::string name) : m_name(std::move(name)) {
    }

    bool Panel::draw(const EditorSnapshot& snapshot) {
        if (!m_open) {
            return false;
        }
        for (const PanelStyleVar& styleVar: m_styleVars) {
            std::visit(
                [&](const auto& value) {
                    ImGui::PushStyleVar(styleVar.var, value);
                },
                styleVar.value);
        }
        const bool visible = ImGui::Begin(m_name.c_str(), m_closable ? &m_open : nullptr, ImGuiWindowFlags_NoCollapse);
        if (visible) {
            m_shortcuts.run(snapshot);
            onDraw(snapshot);
        }
        ImGui::PopStyleVar(static_cast<int>(m_styleVars.size()));
        // Unlike BeginMenu or BeginPopup, Begin needs its End even when it returns false.
        ImGui::End();
        if (!m_open) {
            onClose();
        }
        return visible;
    }

    void Panel::onClose() {
    }

    void Panel::addStyleVar(const ImGuiStyleVar var, const float value) {
        m_styleVars.push_back(PanelStyleVar{var, value});
    }

    void Panel::addStyleVar(const ImGuiStyleVar var, const ImVec2 value) {
        m_styleVars.push_back(PanelStyleVar{var, value});
    }

    void Panel::addShortcut(const ImGuiKeyChord chord, const ShortcutScope scope, std::function<void(const EditorSnapshot&)> action) {
        m_shortcuts.add(chord, scope, std::move(action));
    }

    void Panel::open() {
        m_open = true;
        ImGui::SetWindowFocus(m_name.c_str());
    }

    void Panel::makeClosable() {
        m_closable = true;
        m_open = false;
    }

    const std::string& Panel::getName() const {
        return m_name;
    }
}
