#pragma once

#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/scene/ComponentTypeId.hpp>
#include <TechEngine/core/scene/Entity.hpp>

#include <edit/fields/FieldValue.hpp>
#include <ui/TransformSpace.hpp>
#include <ui/panels/Panel.hpp>
#include <ui/widgets/TextEditField.hpp>

#include <imgui.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace TechEngine {
    class EditorCommands;
    struct AssetRow;
    struct ComponentChoice;
    struct ComponentRow;
    struct FieldRow;
    enum class TransformPart : std::uint8_t;

    class InspectorPanel final : public Panel {
    private:
        // Keyed by tag, not ComponentTypeId: the panel is built before the registry assigns the ids.
        struct ComponentDrawer {
            std::string_view tag;
            // A group before the slash, "Light/Point Light", is a submenu of Add Component.
            std::string_view menuPath;
            void (InspectorPanel::*draw)(const EditorSnapshot&, const ComponentRow&) = nullptr;
            bool separatorAbove = false;
        };

        // What a field's row edits: the selected entities' component, or the asset while it is valid.
        struct FieldOwner {
            ComponentTypeId component;
            ResourceId asset;
        };

        EditorCommands* m_commands = nullptr;
        std::vector<ComponentDrawer> m_drawers;

        const TransformSpace* m_transformSpace = nullptr;
        float m_labelWidth = 0.0f;

        // Shared with the gizmo, because the session takes an equal number for the same drag.
        std::uint64_t* m_gestureCounter = nullptr;
        ImGuiID m_dragWidget = 0;
        std::uint64_t m_dragGesture = 0;

        TextEditField m_nameField;
        std::vector<Entity> m_nameEntities;

        std::unordered_map<ImGuiID, TextEditField> m_textFields;
        Entity m_textFieldsEntity;

        // Euler angles are kept across frames, because decomposing the quaternion each frame can flip
        // them while a drag moves through them.
        Entity m_eulerEntity;
        TransformSpace m_eulerSpace = TransformSpace::Local;
        Vec3 m_euler = Vec3(0.0f);
        Quat m_eulerRotation = Quat(1.0f, 0.0f, 0.0f, 0.0f);
        bool m_rotationPending = false;

    public:
        InspectorPanel(EditorCommands& commands, const TransformSpace& transformSpace, std::uint64_t& gestureCounter);

        void resetForScene();

    protected:
        void onDraw(const EditorSnapshot& snapshot) override;

    private:
        float measureLabelWidth(const EditorSnapshot& snapshot) const;

        void drawAssets(const EditorSnapshot& snapshot);

        void drawShaderStages(const AssetRow& asset) const;

        void drawName(const EditorSnapshot& snapshot);

        const ComponentDrawer* findDrawer(std::string_view tag) const;

        void drawComponent(const EditorSnapshot& snapshot, const ComponentRow& component);

        void drawComponentMenu(const EditorSnapshot& snapshot, const ComponentRow& component, float rightX);

        void drawTransform(const EditorSnapshot& snapshot, const ComponentRow& component);

        void drawMeshRenderer(const EditorSnapshot& snapshot, const ComponentRow& component);

        static bool hasMeshRendererRows(const ComponentRow& component);

        void drawFields(const EditorSnapshot& snapshot, const ComponentRow& component);

        void drawField(const EditorSnapshot& snapshot, const FieldOwner& owner, const FieldRow& field);

        void drawVec3Field(const EditorSnapshot& snapshot, const FieldOwner& owner, const FieldRow& field);

        static bool drawOptionCombo(const FieldRow& field, std::int64_t current, std::size_t& chosen);

        static void drawReadOnlyField(const FieldRow& field);

        void drawAssetPicker(const EditorSnapshot& snapshot, const FieldOwner& owner, const FieldRow& field);

        void acceptAssetDrop(const EditorSnapshot& snapshot, const FieldOwner& owner, const FieldRow& field);

        void drawEntityPicker(const EditorSnapshot& snapshot, const FieldOwner& owner, const FieldRow& field);

        void acceptEntityDrop(const EditorSnapshot& snapshot, const FieldOwner& owner, const FieldRow& field);

        void drawAddMenu(const EditorSnapshot& snapshot);

        void drawAddMenuItem(const EditorSnapshot& snapshot, const ComponentChoice& choice, std::string_view itemName);

        bool hasEarlierMenuGroup(const EditorSnapshot& snapshot, std::size_t index, std::string_view group) const;

        std::string_view getMenuPath(const ComponentChoice& choice) const;

        static std::string_view getMenuGroup(std::string_view menuPath);

        static std::string_view getMenuItemName(std::string_view menuPath);

        void syncEuler(Entity entity, TransformSpace space, const Quat& rotation);

        bool isSentRotation(const Quat& rotation) const;

        void sendField(const EditorSnapshot& snapshot, const FieldOwner& owner, const FieldRow& field, FieldValue value);

        // Call it only when an edit is sent.
        std::uint64_t getDragGesture();

        void sendAxes(const EditorSnapshot& snapshot, TransformPart part, const Vec3& values, const std::array<bool, 3>& changedAxes);

        static std::array<bool, 3> getMixedAxes(const ComponentRow& component, std::uint32_t firstField);

        static std::string_view getDisplayName(std::string_view tag);

        static Vec3 roundNearZero(const Vec3& angles);
    };
}
