#pragma once

#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/client/render/RenderView.hpp>

#include <ui/SceneViewOptions.hpp>
#include <ui/TransformSpace.hpp>
#include <ui/panels/ViewPanel.hpp>

#include <ImGuizmo.h>
#include <imgui.h>

#include <cstdint>

namespace TechEngine {
    class EditorCommands;
    class FlyCamera;

    class SceneViewPanel final : public ViewPanel {
    private:
        EditorCommands* m_commands = nullptr;
        FlyCamera* m_camera = nullptr;
        bool m_looking = false;
        bool m_panning = false;
        TransformSpace* m_transformSpace = nullptr;
        ImGuizmo::OPERATION m_gizmoOperation = ImGuizmo::TRANSLATE;
        // While a drag lasts the gizmo edits this copy, not the snapshot's matrix, which lags the commands main sent.
        Mat4 m_gizmoMatrix = Mat4(1.0f);
        bool m_gizmoDragging = false;
        bool m_snapping = false;
        // Shared with the Inspector, because the session takes an equal number for the same drag.
        std::uint64_t* m_gestureCounter = nullptr;
        const SceneViewOptions* m_options = nullptr;

    public:
        SceneViewPanel(EditorCommands& commands, FlyCamera& camera, TransformSpace& transformSpace, const SceneViewOptions& options, std::uint64_t& gestureCounter);

        // While true the window's cursor must be hidden and locked, so a rotation or a pan never stops at the screen's
        // edge. ImGui's TeleportMousePos cannot do it: ImGui drops every mouse position event in the frame after a
        // teleport.
        bool wantsCursorLocked() const;

        // While true main must build a frame even with no input, or an easing zoom, focus or rotation stalls.
        bool isCameraMoving() const;

        ImGuizmo::OPERATION getGizmoOperation() const;

        void resetForScene();

    protected:
        void updateCamera(const EditorSnapshot& snapshot, const ImVec2& imageSize, bool imageHovered) override;

        void describeView(const EditorSnapshot& snapshot, ViewRequest& request) const override;

        void acceptDrop(const EditorSnapshot& snapshot) override;

        void drawOverImage(const EditorSnapshot& snapshot, const ImVec2& imageMin, const ImVec2& imageSize) override;

    private:
        void trackDrags(bool imageHovered);

        void switchGizmoOperation(ImGuizmo::OPERATION operation);

        void focusSelected(const EditorSnapshot& snapshot);

        void drawToolbar(const ImVec2& imageMin);

        static bool drawToolbarButton(const char* label, bool selected);

        float getSnapStep() const;

        void drawGizmo(const EditorSnapshot& snapshot, const ImVec2& imageMin, const ImVec2& imageSize);

        void prepareGizmoMatrix(const EditorSnapshot& snapshot);

        void trackGizmoDrag();

        static bool hasSelectedTransform(const EditorSnapshot& snapshot);

        static bool findSelected(const EditorSnapshot& snapshot, Vec3& position, float& radius);
    };
}
