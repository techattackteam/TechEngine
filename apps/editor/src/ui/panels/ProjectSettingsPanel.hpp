#pragma once

#include <ui/panels/Panel.hpp>

namespace TechEngine {
    class EditorCommands;

    class ProjectSettingsPanel final : public Panel {
    private:
        EditorCommands* m_commands = nullptr;

    public:
        explicit ProjectSettingsPanel(EditorCommands& commands);

    protected:
        void onDraw(const EditorSnapshot& snapshot) override;
    };
}
