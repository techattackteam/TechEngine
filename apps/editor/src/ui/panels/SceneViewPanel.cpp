#include <TechEngine/core/components/Transform.hpp>
#include <TechEngine/core/scene/ComponentTypeId.hpp>
#include <TechEngine/core/scene/Entity.hpp>

#include <edit/EditorCommands.hpp>
#include <edit/assets/AssetDragPayload.hpp>
#include <edit/camera/FlyCamera.hpp>
#include <edit/snapshot/EditorSnapshot.hpp>
#include <ui/panels/SceneViewPanel.hpp>
#include <ui/widgets/AssetDragDrop.hpp>

#include <ImGuizmo.h>
#include <glm/gtc/type_ptr.hpp>
#include <glm/matrix.hpp>
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace TechEngine {
    static constexpr std::uint64_t SCENE_VIEW_TOKEN = VIEW_TEXTURE_TOKEN_BIT | 1;
    static constexpr float SNAP_MOVE_METRES = 1.0f;
    static constexpr float SNAP_ROTATE_DEGREES = 15.0f;
    static constexpr float SNAP_SCALE_STEP = 0.1f;
    static constexpr float SNAP_SHIFT_MULTIPLIER = 2.0f;
    static constexpr float SNAP_CTRL_MULTIPLIER = 0.5f;
    static constexpr ImGuiKeyChord MOVE_CHORD = ImGuiKey_W;
    static constexpr ImGuiKeyChord ROTATE_CHORD = ImGuiKey_E;
    static constexpr ImGuiKeyChord SCALE_CHORD = ImGuiKey_R;
    static constexpr ImGuiKeyChord FOCUS_CHORD = ImGuiKey_F;

    SceneViewPanel::SceneViewPanel(EditorCommands& commands, FlyCamera& camera, TransformSpace& transformSpace, const SceneViewOptions& options, std::uint64_t& gestureCounter)
        : ViewPanel("Scene", SCENE_VIEW_TOKEN), m_commands(&commands), m_camera(&camera), m_transformSpace(&transformSpace), m_gestureCounter(&gestureCounter), m_options(&options) {
        addShortcut(MOVE_CHORD, ShortcutScope::Global, [this](const EditorSnapshot&) {
            switchGizmoOperation(ImGuizmo::TRANSLATE);
        });
        addShortcut(ROTATE_CHORD, ShortcutScope::Global, [this](const EditorSnapshot&) {
            switchGizmoOperation(ImGuizmo::ROTATE);
        });
        addShortcut(SCALE_CHORD, ShortcutScope::Global, [this](const EditorSnapshot&) {
            switchGizmoOperation(ImGuizmo::SCALE);
        });
        addShortcut(FOCUS_CHORD, ShortcutScope::Global, [this](const EditorSnapshot& snapshot) {
            focusSelected(snapshot);
        });
    }

    void SceneViewPanel::updateCamera(const EditorSnapshot& snapshot, const ImVec2& imageSize, const bool imageHovered) {
        const ImGuiIO& io = ImGui::GetIO();
        trackDrags(imageHovered);

        FlyCameraInput input;
        float selectedRadius = 0.0f;
        input.hasPivot = findSelected(snapshot, input.pivot, selectedRadius);
        input.viewHeight = imageSize.y;
        input.fast = io.KeyShift;
        input.slow = io.KeyCtrl;
        if (m_panning) {
            input.panning = true;
            input.panDelta = Vec2(io.MouseDelta.x, io.MouseDelta.y);
        }
        if (m_looking) {
            input.looking = true;
            input.lookDelta = Vec2(io.MouseDelta.x, io.MouseDelta.y);
        }
        if (imageHovered) {
            input.zoom = io.MouseWheel;
        }
        m_camera->update(input, io.DeltaTime);
    }

    void SceneViewPanel::resetForScene() {
        m_gizmoDragging = false;
    }

    bool SceneViewPanel::wantsCursorLocked() const {
        return m_looking || m_panning;
    }

    bool SceneViewPanel::isCameraMoving() const {
        return m_looking || m_panning || m_camera->isMoving();
    }

    ImGuizmo::OPERATION SceneViewPanel::getGizmoOperation() const {
        return m_gizmoOperation;
    }

    void SceneViewPanel::describeView(const EditorSnapshot& snapshot, ViewRequest& request) const {
        request.cameraSource = ViewCameraSource::Pose;
        request.pose.world = m_camera->getWorld();
        request.pose.settings = m_camera->getSettings();
        request.pose.settings.exposure = snapshot.getSceneViewExposure();
        request.drawShapes = true;
        request.drawGrid = true;
        request.viewMode = m_options->viewMode;
        request.overridesTonemap = m_options->overridesTonemap;
        request.tonemap = m_options->tonemap;
        request.overridesAntiAliasing = m_options->overridesAntiAliasing;
        request.antiAliasing = m_options->antiAliasing;
        request.drawDepthPrePass = m_options->drawDepthPrePass;
        request.selection = snapshot.selection;
    }

    void SceneViewPanel::acceptDrop(const EditorSnapshot& snapshot) {
        if (!ImGui::BeginDragDropTarget()) {
            return;
        }
        std::vector<std::string> paths;
        std::vector<std::string> placeable;
        const bool dragging = peekAssetDrag(paths);
        if (dragging) {
            snapshot.collectPlaceable(paths, placeable);
        }
        if (!placeable.empty()) {
            const ImGuiPayload* accepted = ImGui::AcceptDragDropPayload(ASSET_DRAG_PAYLOAD);
            if (accepted != nullptr) {
                for (const std::string& path: placeable) {
                    m_commands->placeModel(path, Entity{});
                }
            }
        }
        ImGui::EndDragDropTarget();
    }

    void SceneViewPanel::drawOverImage(const EditorSnapshot& snapshot, const ImVec2& imageMin, const ImVec2& imageSize) {
        drawGizmo(snapshot, imageMin, imageSize);
        drawToolbar(imageMin);
    }

    void SceneViewPanel::trackDrags(const bool imageHovered) {
        const bool canStart = imageHovered && !ImGuizmo::IsUsing();
        if (!m_looking && canStart && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            m_looking = true;
        }
        if (m_looking && !ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
            m_looking = false;
        }
        if (!m_panning && canStart && ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) {
            m_panning = true;
        }
        if (m_panning && !ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
            m_panning = false;
        }
    }

    void SceneViewPanel::switchGizmoOperation(const ImGuizmo::OPERATION operation) {
        // A switch during a drag would hand ImGuizmo another operation than the one the drag started with.
        if (ImGuizmo::IsUsing()) {
            return;
        }
        m_gizmoOperation = operation;
    }

    void SceneViewPanel::focusSelected(const EditorSnapshot& snapshot) {
        Vec3 pivot(0.0f);
        float radius = 0.0f;
        const bool found = findSelected(snapshot, pivot, radius);
        if (found) {
            m_camera->focus(pivot, radius);
        }
    }

    void SceneViewPanel::drawToolbar(const ImVec2& imageMin) {
        const ImVec2 inset = ImGui::GetStyle().ItemSpacing;
        ImGui::SetCursorScreenPos(ImVec2(imageMin.x + inset.x, imageMin.y + inset.y));
        if (drawToolbarButton("Move", m_gizmoOperation == ImGuizmo::TRANSLATE)) {
            m_gizmoOperation = ImGuizmo::TRANSLATE;
        }
        ImGui::SetItemTooltip("Move the selection (%s)", ImGui::GetKeyChordName(MOVE_CHORD));
        ImGui::SameLine();
        if (drawToolbarButton("Rotate", m_gizmoOperation == ImGuizmo::ROTATE)) {
            m_gizmoOperation = ImGuizmo::ROTATE;
        }
        ImGui::SetItemTooltip("Rotate the selection (%s)", ImGui::GetKeyChordName(ROTATE_CHORD));
        ImGui::SameLine();
        if (drawToolbarButton("Scale", m_gizmoOperation == ImGuizmo::SCALE)) {
            m_gizmoOperation = ImGuizmo::SCALE;
        }
        ImGui::SetItemTooltip("Scale the selection (%s)", ImGui::GetKeyChordName(SCALE_CHORD));
        ImGui::SameLine();
        // ImGuizmo always scales in local space, whatever this shows.
        const bool world = *m_transformSpace == TransformSpace::World;
        if (ImGui::Button(world ? "World" : "Local")) {
            *m_transformSpace = world ? TransformSpace::Local : TransformSpace::World;
        }
        ImGui::SetItemTooltip("Local moves and rotates along the selection's own axes, World along the world's.\nThe inspector's Transform follows it too. A scale always uses the selection's own axes.");
        ImGui::SameLine();
        if (drawToolbarButton("Snap", m_snapping)) {
            m_snapping = !m_snapping;
        }
        ImGui::SetItemTooltip("Snaps a move to 1 m, a turn to 15 degrees and a scale to 0.1.\nHold Shift to double the step, or Ctrl to halve it.");
    }

    bool SceneViewPanel::drawToolbarButton(const char* label, const bool selected) {
        if (selected) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
        }
        const bool clicked = ImGui::Button(label);
        if (selected) {
            ImGui::PopStyleColor();
        }
        return clicked;
    }

    void SceneViewPanel::drawGizmo(const EditorSnapshot& snapshot, const ImVec2& imageMin, const ImVec2& imageSize) {
        if (!hasSelectedTransform(snapshot)) {
            return;
        }

        ImGuizmo::Enable(!m_looking && !m_panning);
        ImGuizmo::SetOrthographic(false);
        ImGuizmo::AllowAxisFlip(false);
        ImGuizmo::SetDrawlist();
        ImGuizmo::SetRect(imageMin.x, imageMin.y, imageSize.x, imageSize.y);

        const Mat4 view = glm::inverse(m_camera->getWorld());
        const Mat4 projection = m_camera->getSettings().getProjection(imageSize.x / imageSize.y);
        prepareGizmoMatrix(snapshot);
        const ImGuizmo::MODE mode = *m_transformSpace == TransformSpace::World ? ImGuizmo::WORLD : ImGuizmo::LOCAL;
        const float step = getSnapStep();
        const std::array<float, 3> snap = {step, step, step};
        const float* snapOrNone = m_snapping ? snap.data() : nullptr;
        const bool modified = ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(projection), m_gizmoOperation, mode, glm::value_ptr(m_gizmoMatrix), nullptr, snapOrNone);
        trackGizmoDrag();
        if (!modified) {
            return;
        }

        std::vector<Entity> topmost;
        snapshot.collectTopmost(snapshot.selection, topmost);
        m_commands->gizmoEdit(std::move(topmost), snapshot.active, m_gizmoMatrix, *m_gestureCounter);
    }

    float SceneViewPanel::getSnapStep() const {
        float step = SNAP_MOVE_METRES;
        if (m_gizmoOperation == ImGuizmo::ROTATE) {
            step = SNAP_ROTATE_DEGREES;
        } else if (m_gizmoOperation == ImGuizmo::SCALE) {
            step = SNAP_SCALE_STEP;
        }
        const ImGuiIO& io = ImGui::GetIO();
        if (io.KeyShift) {
            step *= SNAP_SHIFT_MULTIPLIER;
        } else if (io.KeyCtrl) {
            step *= SNAP_CTRL_MULTIPLIER;
        }
        return step;
    }

    void SceneViewPanel::prepareGizmoMatrix(const EditorSnapshot& snapshot) {
        if (m_gizmoDragging) {
            return;
        }
        m_gizmoMatrix = snapshot.world.matrix;
    }

    void SceneViewPanel::trackGizmoDrag() {
        if (ImGuizmo::IsUsing()) {
            if (!m_gizmoDragging) {
                (*m_gestureCounter)++;
                m_gizmoDragging = true;
            }
        } else {
            m_gizmoDragging = false;
        }
    }

    bool SceneViewPanel::hasSelectedTransform(const EditorSnapshot& snapshot) {
        if (!snapshot.active.valid()) {
            return false;
        }
        // The snapshot fills world only while the active entity's components list Transform.
        return std::any_of(snapshot.components.begin(), snapshot.components.end(), [](const ComponentRow& component) {
            return component.type == componentTypeId<Transform>();
        });
    }

    bool SceneViewPanel::findSelected(const EditorSnapshot& snapshot, Vec3& position, float& radius) {
        if (!hasSelectedTransform(snapshot)) {
            return false;
        }
        if (snapshot.subtreeBounds.isEmpty()) {
            position = snapshot.world.position;
            radius = 0.0f;
            return true;
        }
        position = snapshot.subtreeBounds.getCenter();
        radius = snapshot.subtreeBounds.getRadius();
        return true;
    }
}
