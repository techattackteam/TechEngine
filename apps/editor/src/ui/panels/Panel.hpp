#pragma once

#include <ui/ShortcutList.hpp>

#include <imgui.h>

#include <functional>
#include <string>
#include <variant>
#include <vector>

namespace TechEngine {
    struct EditorSnapshot;

    struct PanelStyleVar {
        ImGuiStyleVar var = ImGuiStyleVar_Alpha;
        std::variant<float, ImVec2> value;
    };

    class Panel {
    private:
        // ImGui keys the saved layout by this name, so renaming a panel loses its place in the dock.
        std::string m_name;
        std::vector<PanelStyleVar> m_styleVars;
        ShortcutList m_shortcuts;
        bool m_closable = false;
        bool m_open = true;

    public:
        explicit Panel(std::string name);

        virtual ~Panel() = default;

        Panel(const Panel&) = delete;
        Panel& operator=(const Panel&) = delete;

        // False when the panel is hidden, such as a tab behind another, or closed, and onDraw did not run
        bool draw(const EditorSnapshot& snapshot);

        // Opens a closed panel, and brings an open one to the front.
        void open();

        const std::string& getName() const;

    protected:
        // Pushed before the panel's Begin and popped before its End, so popups opened in onDraw get them too.
        void addStyleVar(ImGuiStyleVar var, float value);

        void addStyleVar(ImGuiStyleVar var, ImVec2 value);

        void addShortcut(ImGuiKeyChord chord, ShortcutScope scope, std::function<void(const EditorSnapshot&)> action);

        // Gives the panel a close button. A closable panel starts closed, and its open state is not saved with the layout.
        void makeClosable();

        virtual void onDraw(const EditorSnapshot& snapshot) = 0;

        // Runs once, at the end of the frame its close button is clicked.
        virtual void onClose();
    };
}
