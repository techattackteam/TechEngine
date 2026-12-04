#pragma once

#include <ui/panels/ViewPanel.hpp>

namespace TechEngine {
    class GameViewPanel final : public ViewPanel {
    public:
        GameViewPanel();

    protected:
        void describeView(const EditorSnapshot& snapshot, ViewRequest& request) const override;
    };
}
