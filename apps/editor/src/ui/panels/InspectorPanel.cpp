#include <TechEngine/core/components/Camera.hpp>
#include <TechEngine/core/components/CameraPath.hpp>
#include <TechEngine/core/components/CameraPathKey.hpp>
#include <TechEngine/core/components/MeshRenderer.hpp>
#include <TechEngine/core/components/Transform.hpp>
#include <TechEngine/core/components/light/DirectionalLight.hpp>
#include <TechEngine/core/components/light/PointLight.hpp>
#include <TechEngine/core/components/light/SkyLight.hpp>
#include <TechEngine/core/components/light/SpotLight.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/shader/Shader.hpp>

#include <assets/index/AssetPaths.hpp>
#include <edit/EditorCommands.hpp>
#include <edit/assets/AssetDragPayload.hpp>
#include <edit/fields/FieldRange.hpp>
#include <edit/fields/FieldValue.hpp>
#include <edit/scene/InspectorCommands.hpp>
#include <edit/snapshot/EditorSnapshot.hpp>
#include <ui/panels/InspectorPanel.hpp>
#include <ui/widgets/AssetDragDrop.hpp>
#include <ui/widgets/AssetPicker.hpp>
#include <ui/widgets/DragControls.hpp>
#include <ui/widgets/EntityDragDrop.hpp>
#include <ui/widgets/PropertyTable.hpp>

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace TechEngine {
    static constexpr const char* COMPONENT_MENU = "InspectorComponentMenu";
    static constexpr const char* ADD_COMPONENT_MENU = "InspectorAddComponentMenu";
    static constexpr std::array<const char*, 5> FIXED_LABELS = {"Translation", "Rotation", "Scale", "Mesh", "Materials"};
    // In ShaderStage order.
    static constexpr std::array<const char*, SHADER_STAGE_COUNT> SHADER_STAGE_LABELS = {"Vertex", "Fragment", "Compute"};
    // Half of the 0.01 that "%.2f" shows: anything closer to zero would print as -0.00.
    static constexpr float EULER_DISPLAY_EPSILON = 0.005f;
    // A world rotation comes back as parent times a decomposed local one, so it never matches the one sent exactly.
    static constexpr float WORLD_ROTATION_TOLERANCE = 1e-4f;
    static constexpr float FLOAT_DRAG_SPEED = 0.1f;
    static constexpr float INTEGER_DRAG_SPEED = 1.0f;

    // Positions in Transform's and MeshRenderer's visit, so reordering either visit moves them.
    static constexpr std::uint32_t TRANSFORM_POSITION_FIELD = 0;
    static constexpr std::uint32_t TRANSFORM_ROTATION_FIELD = 3;
    static constexpr std::uint32_t TRANSFORM_SCALE_FIELD = 7;
    static constexpr std::size_t TRANSFORM_FIELD_COUNT = 10;
    static constexpr std::size_t MESH_RENDERER_MESH_FIELD = 0;
    static constexpr std::size_t MESH_RENDERER_FIRST_SLOT_FIELD = 1;
    static constexpr std::size_t MESH_RENDERER_SLOT_FIELD_COUNT = 2;

    template<typename T>
    static ImGuiDataType toImGuiDataType() {
        if constexpr (std::is_same_v<T, std::int8_t>) {
            return ImGuiDataType_S8;
        } else if constexpr (std::is_same_v<T, std::uint8_t>) {
            return ImGuiDataType_U8;
        } else if constexpr (std::is_same_v<T, std::int16_t>) {
            return ImGuiDataType_S16;
        } else if constexpr (std::is_same_v<T, std::uint16_t>) {
            return ImGuiDataType_U16;
        } else if constexpr (std::is_same_v<T, std::int32_t>) {
            return ImGuiDataType_S32;
        } else if constexpr (std::is_same_v<T, std::uint32_t>) {
            return ImGuiDataType_U32;
        } else if constexpr (std::is_same_v<T, std::int64_t>) {
            return ImGuiDataType_S64;
        } else if constexpr (std::is_same_v<T, std::uint64_t>) {
            return ImGuiDataType_U64;
        } else if constexpr (std::is_same_v<T, float>) {
            return ImGuiDataType_Float;
        } else {
            static_assert(std::is_same_v<T, double>, "No ImGui data type for this field type");
            return ImGuiDataType_Double;
        }
    }

    InspectorPanel::InspectorPanel(EditorCommands& commands, const TransformSpace& transformSpace, std::uint64_t& gestureCounter) : Panel("Inspector"), m_commands(&commands), m_transformSpace(&transformSpace), m_gestureCounter(&gestureCounter) {
        m_drawers = {
            {Transform::tag, "Transform", &InspectorPanel::drawTransform},
            {MeshRenderer::tag, "Mesh/Mesh Renderer", &InspectorPanel::drawMeshRenderer},
            {DirectionalLight::tag, "Light/Directional Light", &InspectorPanel::drawFields},
            {PointLight::tag, "Light/Point Light", &InspectorPanel::drawFields},
            {SpotLight::tag, "Light/Spot Light", &InspectorPanel::drawFields},
            {SkyLight::tag, "Light/Sky Light", &InspectorPanel::drawFields},
            {Camera::tag, "Camera/Camera", &InspectorPanel::drawFields},
            {CameraPath::tag, "Camera/Camera Path", &InspectorPanel::drawFields},
            {CameraPathKey::tag, "Camera/Camera Path Key", &InspectorPanel::drawFields, true},
        };
    }

    void InspectorPanel::resetForScene() {
        m_eulerEntity = {};
        m_euler = Vec3(0.0f);
        m_eulerRotation = Quat(1.0f, 0.0f, 0.0f, 0.0f);
        m_rotationPending = false;
        m_nameEntities.clear();
        m_textFields.clear();
        m_textFieldsEntity = {};
        m_dragWidget = 0;
    }

    void InspectorPanel::onDraw(const EditorSnapshot& snapshot) {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            m_dragWidget = 0;
        }
        if (!snapshot.selectedAssets.empty()) {
            m_labelWidth = measureLabelWidth(snapshot);
            drawAssets(snapshot);
            return;
        }
        if (!snapshot.active.valid()) {
            return;
        }
        if (snapshot.active != m_textFieldsEntity) {
            m_textFields.clear();
            m_textFieldsEntity = snapshot.active;
        }

        m_labelWidth = measureLabelWidth(snapshot);
        drawName(snapshot);
        for (const ComponentRow& component: snapshot.components) {
            drawComponent(snapshot, component);
        }
        drawAddMenu(snapshot);
    }

    float InspectorPanel::measureLabelWidth(const EditorSnapshot& snapshot) const {
        float width = 0.0f;
        for (const char* label: FIXED_LABELS) {
            width = std::max(width, ImGui::CalcTextSize(label).x);
        }
        for (const ComponentRow& component: snapshot.components) {
            for (const FieldRow& field: component.fields) {
                width = std::max(width, ImGui::CalcTextSize(field.label.c_str()).x);
            }
        }
        for (const FieldRow& field: snapshot.inspectedAsset.fields) {
            width = std::max(width, ImGui::CalcTextSize(field.label.c_str()).x);
        }
        // The table already pads every cell, so the column needs only the text.
        return width;
    }

    void InspectorPanel::drawAssets(const EditorSnapshot& snapshot) {
        if (snapshot.selectedAssets.size() > 1) {
            ImGui::Text("%zu assets selected", snapshot.selectedAssets.size());
            return;
        }

        const AssetRow& asset = snapshot.inspectedAsset;
        if (asset.path.empty()) {
            ImGui::TextDisabled("This asset no longer exists");
            return;
        }
        const std::string_view name = AssetPaths::nameOf(asset.path);
        ImGui::TextUnformatted(name.data(), name.data() + name.size());
        if (asset.isEngineOwned) {
            ImGui::TextDisabled("Engine assets are read-only");
        }
        ImGui::Separator();
        if (!asset.shaderStages.empty()) {
            drawShaderStages(asset);
            return;
        }
        if (asset.fields.empty()) {
            ImGui::TextDisabled("This asset has no fields to edit");
            return;
        }

        // Two assets of one type draw the same fields, and ImGui would keep a half-typed value from one to the other.
        ImGui::PushID(asset.path.data(), asset.path.data() + asset.path.size());
        // BeginDisabled(false) is not a no-op: inside it ImGui draws color swatches and the color picker with an alpha of 0.
        if (asset.isEngineOwned) {
            ImGui::BeginDisabled();
        }
        if (beginPropertyTable("##properties", m_labelWidth)) {
            for (const FieldRow& field: asset.fields) {
                drawField(snapshot, FieldOwner{{}, asset.id}, field);
            }
            endPropertyTable();
        }
        if (asset.isEngineOwned) {
            ImGui::EndDisabled();
        }
        ImGui::PopID();
    }

    void InspectorPanel::drawShaderStages(const AssetRow& asset) const {
        if (!beginPropertyTable("##stages", m_labelWidth)) {
            return;
        }
        for (const ShaderStageRow& row: asset.shaderStages) {
            propertyRow(SHADER_STAGE_LABELS[static_cast<std::size_t>(row.stage)]);
            ImGui::TextUnformatted(row.sourcePath.c_str());
            ImGui::SetItemTooltip("%s", row.sourcePath.c_str());
        }
        endPropertyTable();
    }

    void InspectorPanel::drawName(const EditorSnapshot& snapshot) {
        std::size_t row = 0;
        const bool found = snapshot.findRow(snapshot.active, row);
        if (!found) {
            return;
        }

        const std::string& name = snapshot.hierarchy[row].name;
        // The selection can change while a name is being typed, so the rename goes to the entities the edit started on.
        const bool editing = m_nameField.isEditing();
        if (!editing) {
            m_nameEntities = snapshot.selection;
        }
        const bool mixed = snapshot.hasMixedNames();
        ImGui::SetNextItemWidth(-FLT_MIN);
        std::string edited;
        ImGui::BeginDisabled(!editing && snapshot.selectsOrderedByParent());
        const bool finished = m_nameField.draw("##EntityName", name, edited, mixed);
        ImGui::EndDisabled();
        if (finished && (mixed || edited != name)) {
            m_commands->rename(m_nameEntities, edited);
        }
        ImGui::Separator();
    }

    const InspectorPanel::ComponentDrawer* InspectorPanel::findDrawer(const std::string_view tag) const {
        const auto drawer = std::ranges::find(m_drawers, tag, &ComponentDrawer::tag);
        return drawer != m_drawers.end() ? &*drawer : nullptr;
    }

    void InspectorPanel::drawComponent(const EditorSnapshot& snapshot, const ComponentRow& component) {
        ImGui::PushID(component.tag.c_str());
        const float rightX = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
        // NoTreePushOnOpen keeps the body at the header's left edge instead of one indent in, and needs no TreePop.
        const ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_Framed | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_AllowOverlap | ImGuiTreeNodeFlags_FramePadding | ImGuiTreeNodeFlags_NoTreePushOnOpen;
        const std::string_view name = getDisplayName(component.tag);
        const bool open = ImGui::TreeNodeEx("##component", flags, "%.*s", static_cast<int>(name.size()), name.data());
        if (component.removable) {
            drawComponentMenu(snapshot, component, rightX);
        }

        if (open) {
            if (beginPropertyTable("##properties", m_labelWidth)) {
                const ComponentDrawer* drawer = findDrawer(component.tag);
                if (drawer != nullptr) {
                    (this->*drawer->draw)(snapshot, component);
                } else {
                    drawFields(snapshot, component);
                }
                endPropertyTable();
            }
        }
        ImGui::PopID();
    }

    void InspectorPanel::drawComponentMenu(const EditorSnapshot& snapshot, const ComponentRow& component, const float rightX) {
        const float buttonSize = ImGui::GetFrameHeight();
        ImGui::SameLine(rightX - buttonSize);
        if (ImGui::Button("-", ImVec2(buttonSize, buttonSize))) {
            ImGui::OpenPopup(COMPONENT_MENU);
        }
        if (!ImGui::BeginPopup(COMPONENT_MENU)) {
            return;
        }
        if (ImGui::MenuItem("Remove Component")) {
            m_commands->removeComponent(snapshot.selection, component.type);
        }
        ImGui::EndPopup();
    }

    void InspectorPanel::drawTransform(const EditorSnapshot& snapshot, const ComponentRow& component) {
        std::array<float, TRANSFORM_FIELD_COUNT> values{};
        if (component.fields.size() != TRANSFORM_FIELD_COUNT) {
            drawFields(snapshot, component);
            return;
        }
        for (std::size_t i = 0; i < TRANSFORM_FIELD_COUNT; i++) {
            const float* value = std::get_if<float>(&component.fields[i].value);
            if (value == nullptr) {
                drawFields(snapshot, component);
                return;
            }
            values[i] = *value;
        }

        const TransformSpace space = *m_transformSpace;
        TransformRow shown = snapshot.world;
        if (space == TransformSpace::Local) {
            shown.position = Vec3(values[TRANSFORM_POSITION_FIELD], values[TRANSFORM_POSITION_FIELD + 1], values[TRANSFORM_POSITION_FIELD + 2]);
            shown.rotation = Quat(values[TRANSFORM_ROTATION_FIELD], values[TRANSFORM_ROTATION_FIELD + 1], values[TRANSFORM_ROTATION_FIELD + 2], values[TRANSFORM_ROTATION_FIELD + 3]);
            shown.scale = Vec3(values[TRANSFORM_SCALE_FIELD], values[TRANSFORM_SCALE_FIELD + 1], values[TRANSFORM_SCALE_FIELD + 2]);
            shown.positionMixed = getMixedAxes(component, TRANSFORM_POSITION_FIELD);
            shown.rotationAxesMixed = snapshot.rotationAxesMixed;
            shown.scaleMixed = getMixedAxes(component, TRANSFORM_SCALE_FIELD);
        }

        std::array<bool, 3> changedAxes{};
        Vec3 position = shown.position;
        propertyRow("Translation");
        if (drawVec3Control("##translation", position, 0.0f, shown.positionMixed, changedAxes)) {
            sendAxes(snapshot, TransformPart::Position, position, changedAxes);
        }

        syncEuler(snapshot.active, space, shown.rotation);
        Vec3 euler = m_euler;
        propertyRow("Rotation");
        if (drawVec3Control("##rotation", euler, 0.0f, shown.rotationAxesMixed, changedAxes)) {
            m_euler = euler;
            m_eulerRotation = Transform::fromEulerDegrees(euler);
            m_rotationPending = true;
            sendAxes(snapshot, TransformPart::Rotation, euler, changedAxes);
        }

        Vec3 scale = shown.scale;
        propertyRow("Scale");
        if (drawVec3Control("##scale", scale, 1.0f, shown.scaleMixed, changedAxes)) {
            sendAxes(snapshot, TransformPart::Scale, scale, changedAxes);
        }
    }

    void InspectorPanel::drawMeshRenderer(const EditorSnapshot& snapshot, const ComponentRow& component) {
        if (!hasMeshRendererRows(component)) {
            drawFields(snapshot, component);
            return;
        }

        const FieldRow& mesh = component.fields[MESH_RENDERER_MESH_FIELD];
        ImGui::PushID(static_cast<int>(mesh.index));
        propertyRow("Mesh");
        ImGui::SetNextItemWidth(-FLT_MIN);
        drawAssetPicker(snapshot, FieldOwner{component.type, {}}, mesh);
        ImGui::PopID();

        const std::size_t slotCount = (component.fields.size() - MESH_RENDERER_FIRST_SLOT_FIELD) / MESH_RENDERER_SLOT_FIELD_COUNT;
        bool slotsDiffer = component.fieldCountMixed;
        for (std::size_t slot = 0; slot < slotCount; slot++) {
            slotsDiffer = slotsDiffer || component.fields[MESH_RENDERER_FIRST_SLOT_FIELD + slot * MESH_RENDERER_SLOT_FIELD_COUNT].mixed;
        }
        if (slotsDiffer) {
            propertyRow("Materials");
            ImGui::TextDisabled("Slots differ across the selection");
            return;
        }

        for (std::size_t slot = 0; slot < slotCount; slot++) {
            const std::size_t nameField = MESH_RENDERER_FIRST_SLOT_FIELD + slot * MESH_RENDERER_SLOT_FIELD_COUNT;
            const std::string* name = std::get_if<std::string>(&component.fields[nameField].value);
            const FieldRow& material = component.fields[nameField + 1];
            ImGui::PushID(static_cast<int>(material.index));
            propertyRow(name != nullptr ? name->c_str() : "");
            ImGui::SetNextItemWidth(-FLT_MIN);
            drawAssetPicker(snapshot, FieldOwner{component.type, {}}, material);
            ImGui::PopID();
        }
    }

    bool InspectorPanel::hasMeshRendererRows(const ComponentRow& component) {
        if (component.fields.size() <= MESH_RENDERER_MESH_FIELD || component.fields[MESH_RENDERER_MESH_FIELD].kind != FieldKind::Asset) {
            return false;
        }
        if ((component.fields.size() - MESH_RENDERER_FIRST_SLOT_FIELD) % MESH_RENDERER_SLOT_FIELD_COUNT != 0) {
            return false;
        }
        for (std::size_t i = MESH_RENDERER_FIRST_SLOT_FIELD; i < component.fields.size(); i += MESH_RENDERER_SLOT_FIELD_COUNT) {
            if (component.fields[i].kind != FieldKind::String || component.fields[i + 1].kind != FieldKind::Asset) {
                return false;
            }
        }
        return true;
    }

    void InspectorPanel::drawFields(const EditorSnapshot& snapshot, const ComponentRow& component) {
        for (const FieldRow& field: component.fields) {
            drawField(snapshot, FieldOwner{component.type, {}}, field);
        }
    }

    void InspectorPanel::drawField(const EditorSnapshot& snapshot, const FieldOwner& owner, const FieldRow& field) {
        ImGui::PushID(static_cast<int>(field.index));
        propertyRow(field.label.c_str(), field.tooltip.c_str());
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, field.mixed);

        switch (field.kind) {
            case FieldKind::Bool: {
                const bool* shown = std::get_if<bool>(&field.value);
                bool value = shown != nullptr && *shown;
                if (ImGui::Checkbox("##value", &value)) {
                    // A click on a mixed box would otherwise flip the active entity's value, so it checks every entity instead.
                    sendField(snapshot, owner, field, FieldValue{field.mixed || value});
                }
                break;
            }
            case FieldKind::Int8:
            case FieldKind::UInt8:
            case FieldKind::Int16:
            case FieldKind::UInt16:
            case FieldKind::Int32:
            case FieldKind::UInt32:
            case FieldKind::Int64:
            case FieldKind::UInt64:
            case FieldKind::Float:
            case FieldKind::Double: {
                std::visit(
                    [&](auto value) {
                        using T = decltype(value);
                        if constexpr (std::is_arithmetic_v<T> && !std::is_same_v<T, bool>) {
                            if constexpr (std::is_integral_v<T>) {
                                if (!field.options.empty()) {
                                    std::size_t chosen = 0;
                                    if (drawOptionCombo(field, static_cast<std::int64_t>(value), chosen)) {
                                        sendField(snapshot, owner, field, FieldValue{static_cast<T>(chosen)});
                                    }
                                    return;
                                }
                            }
                            const float defaultSpeed = std::is_floating_point_v<T> ? FLOAT_DRAG_SPEED : INTEGER_DRAG_SPEED;
                            const float speed = field.labels.speed > 0.0f ? field.labels.speed : defaultSpeed;
                            const bool ranged = field.labels.min < field.labels.max;
                            const T rangeMin = toRangeBound<T>(field.labels.min);
                            const T rangeMax = toRangeBound<T>(field.labels.max);
                            if (dragScalar("##value", toImGuiDataType<T>(), &value, speed, ranged ? &rangeMin : nullptr, ranged ? &rangeMax : nullptr)) {
                                sendField(snapshot, owner, field, FieldValue{value});
                            }
                        }
                    },
                    field.value);
                break;
            }
            case FieldKind::Vec3:
                drawVec3Field(snapshot, owner, field);
                break;
            case FieldKind::String: {
                const std::string* text = std::get_if<std::string>(&field.value);
                if (text == nullptr) {
                    break;
                }
                TextEditField& textField = m_textFields[ImGui::GetID("##value")];
                std::string edited;
                const bool finished = textField.draw("##value", *text, edited, field.mixed);
                if (finished && (field.mixed || edited != *text)) {
                    sendField(snapshot, owner, field, FieldValue{edited});
                }
                break;
            }
            case FieldKind::Asset:
                drawAssetPicker(snapshot, owner, field);
                break;
            case FieldKind::Entity:
                drawEntityPicker(snapshot, owner, field);
                break;
            case FieldKind::StringId:
            case FieldKind::Bulk:
                drawReadOnlyField(field);
                break;
        }
        ImGui::PopItemFlag();
        ImGui::PopID();
    }

    void InspectorPanel::drawVec3Field(const EditorSnapshot& snapshot, const FieldOwner& owner, const FieldRow& field) {
        const Vec3* shown = std::get_if<Vec3>(&field.value);
        Vec3 value = shown != nullptr ? *shown : Vec3(0.0f);
        bool changed = false;
        if (field.labels.color) {
            changed = colorEdit3("##value", value);
        } else {
            const std::array<bool, 3> mixedAxes = {field.mixed, field.mixed, field.mixed};
            std::array<bool, 3> changedAxes{};
            changed = drawVec3Control("##value", value, 0.0f, mixedAxes, changedAxes);
        }
        // The row has one mixed flag, not one per axis, so an edit sends all three axes to every selected entity.
        if (changed) {
            sendField(snapshot, owner, field, FieldValue{value});
        }
    }

    bool InspectorPanel::drawOptionCombo(const FieldRow& field, const std::int64_t current, std::size_t& chosen) {
        const bool known = current >= 0 && static_cast<std::uint64_t>(current) < field.options.size();
        std::string preview = std::to_string(current);
        if (field.mixed) {
            preview = "-";
        } else if (known) {
            preview = field.options[static_cast<std::size_t>(current)];
        }
        if (!ImGui::BeginCombo("##value", preview.c_str())) {
            return false;
        }
        bool changed = false;
        for (std::size_t i = 0; i < field.options.size(); i++) {
            const bool selected = !field.mixed && known && i == static_cast<std::size_t>(current);
            if (ImGui::Selectable(field.options[i].c_str(), selected) && !selected) {
                chosen = i;
                changed = true;
            }
            if (selected) {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
        return changed;
    }

    void InspectorPanel::drawAssetPicker(const EditorSnapshot& snapshot, const FieldOwner& owner, const FieldRow& field) {
        const ResourceId* shown = std::get_if<ResourceId>(&field.value);
        const ResourceId current = shown != nullptr ? *shown : ResourceId{};

        const std::string preview = field.mixed ? "-" : assetLabelOf(snapshot, current);

        // Open, the combo's popup is the last item, so only a closed one is a drop target.
        if (!ImGui::BeginCombo("##asset", preview.c_str())) {
            acceptAssetDrop(snapshot, owner, field);
            return;
        }
        // A component's asset field has no None entry, because SetAssetFieldCommand refuses a null id.
        if (owner.asset.valid()) {
            const bool noneSelected = !field.mixed && !current.valid();
            if (ImGui::Selectable("None", noneSelected) && !noneSelected) {
                sendField(snapshot, owner, field, FieldValue{ResourceId{}});
            }
        }
        ResourceId picked;
        const bool changed = drawAssetChoices(snapshot, field.assetType, field.mixed ? ResourceId{} : current, picked);
        if (changed) {
            sendField(snapshot, owner, field, FieldValue{picked});
        }
        ImGui::EndCombo();
    }

    void InspectorPanel::acceptAssetDrop(const EditorSnapshot& snapshot, const FieldOwner& owner, const FieldRow& field) {
        if (!ImGui::BeginDragDropTarget()) {
            return;
        }
        std::vector<std::string> paths;
        ResourceId dropped;
        const bool dragging = peekAssetDrag(paths);
        const bool taken = dragging && snapshot.findDroppedAsset(paths, field.assetType, dropped);
        if (taken) {
            const ImGuiPayload* accepted = ImGui::AcceptDragDropPayload(ASSET_DRAG_PAYLOAD);
            const ResourceId* shown = std::get_if<ResourceId>(&field.value);
            // As in the picker: choosing the asset every selected entity already has sends nothing.
            const bool unchanged = !field.mixed && shown != nullptr && *shown == dropped;
            if (accepted != nullptr && !unchanged) {
                sendField(snapshot, owner, field, FieldValue{dropped});
            }
        }
        ImGui::EndDragDropTarget();
    }

    void InspectorPanel::drawEntityPicker(const EditorSnapshot& snapshot, const FieldOwner& owner, const FieldRow& field) {
        const Entity* shown = std::get_if<Entity>(&field.value);
        const Entity current = shown != nullptr ? *shown : Entity{};

        std::string preview;
        if (field.mixed) {
            preview = "-";
        } else if (!current.valid()) {
            preview = "None";
        } else {
            preview = field.entityName.empty() ? std::format("Entity {0}", current) : field.entityName;
        }

        // Open, the combo's popup is the last item, so only a closed one is a drop target.
        if (!ImGui::BeginCombo("##entity", preview.c_str(), ImGuiComboFlags_HeightLarge)) {
            acceptEntityDrop(snapshot, owner, field);
            return;
        }
        const bool noneSelected = !field.mixed && !current.valid();
        if (ImGui::Selectable("None", noneSelected) && !noneSelected) {
            sendField(snapshot, owner, field, FieldValue{Entity{}});
        }
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(snapshot.hierarchy.size()));
        while (clipper.Step()) {
            for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; i++) {
                const HierarchyRow& row = snapshot.hierarchy[static_cast<std::size_t>(i)];
                const bool selected = !field.mixed && row.entity == current;
                const std::string label = std::string(static_cast<std::size_t>(row.depth) * 2, ' ') + (row.name.empty() ? std::format("Entity {0}", row.entity) : row.name);
                ImGui::PushID(i);
                if (ImGui::Selectable(label.c_str(), selected) && !selected) {
                    sendField(snapshot, owner, field, FieldValue{row.entity});
                }
                if (selected) {
                    ImGui::SetItemDefaultFocus();
                }
                ImGui::PopID();
            }
        }
        ImGui::EndCombo();
    }

    void InspectorPanel::acceptEntityDrop(const EditorSnapshot& snapshot, const FieldOwner& owner, const FieldRow& field) {
        if (!ImGui::BeginDragDropTarget()) {
            return;
        }
        std::vector<Entity> dragged;
        const bool dragging = peekEntityDrag(dragged);
        if (dragging && dragged.size() == 1) {
            const ImGuiPayload* accepted = ImGui::AcceptDragDropPayload(ENTITY_DRAG_PAYLOAD);
            const Entity* shown = std::get_if<Entity>(&field.value);
            // As in the picker: choosing the entity every selected entity already has sends nothing.
            const bool unchanged = !field.mixed && shown != nullptr && *shown == dragged[0];
            if (accepted != nullptr && !unchanged) {
                sendField(snapshot, owner, field, FieldValue{dragged[0]});
            }
        }
        ImGui::EndDragDropTarget();
    }

    void InspectorPanel::drawReadOnlyField(const FieldRow& field) {
        if (field.mixed) {
            ImGui::TextDisabled("-");
            return;
        }

        switch (field.kind) {
            case FieldKind::StringId: {
                const std::uint64_t* value = std::get_if<std::uint64_t>(&field.value);
                ImGui::TextDisabled("%016llx", static_cast<unsigned long long>(value != nullptr ? *value : 0));
                break;
            }
            case FieldKind::Bulk: {
                const std::uint64_t* count = std::get_if<std::uint64_t>(&field.value);
                ImGui::TextDisabled("%llu elements", static_cast<unsigned long long>(count != nullptr ? *count : 0));
                break;
            }
            default:
                break;
        }
    }

    void InspectorPanel::drawAddMenu(const EditorSnapshot& snapshot) {
        ImGui::Spacing();
        ImGui::BeginDisabled(snapshot.addable.empty());
        if (ImGui::Button("Add Component", ImVec2(-FLT_MIN, 0.0f))) {
            ImGui::OpenPopup(ADD_COMPONENT_MENU);
        }
        ImGui::EndDisabled();
        const bool rightClickedBelow = !snapshot.addable.empty() && ImGui::IsWindowHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Right) && ImGui::GetMousePos().y > ImGui::GetItemRectMax().y;
        if (rightClickedBelow) {
            ImGui::OpenPopup(ADD_COMPONENT_MENU);
        }

        if (!ImGui::BeginPopup(ADD_COMPONENT_MENU)) {
            return;
        }
        for (std::size_t i = 0; i < snapshot.addable.size(); i++) {
            const ComponentChoice& choice = snapshot.addable[i];
            const std::string_view menuPath = getMenuPath(choice);
            const std::string_view group = getMenuGroup(menuPath);
            if (group.empty()) {
                drawAddMenuItem(snapshot, choice, menuPath);
                continue;
            }
            if (hasEarlierMenuGroup(snapshot, i, group)) {
                continue;
            }

            const std::string groupName(group);
            if (!ImGui::BeginMenu(groupName.c_str())) {
                continue;
            }
            bool drewMember = false;
            for (std::size_t j = i; j < snapshot.addable.size(); j++) {
                const ComponentChoice& member = snapshot.addable[j];
                const std::string_view memberPath = getMenuPath(member);
                if (getMenuGroup(memberPath) != group) {
                    continue;
                }
                const ComponentDrawer* drawer = findDrawer(member.tag);
                if (drewMember && drawer != nullptr && drawer->separatorAbove) {
                    ImGui::Separator();
                }
                drawAddMenuItem(snapshot, member, getMenuItemName(memberPath));
                drewMember = true;
            }
            ImGui::EndMenu();
        }
        ImGui::EndPopup();
    }

    void InspectorPanel::drawAddMenuItem(const EditorSnapshot& snapshot, const ComponentChoice& choice, const std::string_view itemName) {
        ImGui::PushID(choice.tag.c_str());
        const std::string name(itemName);
        if (ImGui::MenuItem(name.c_str())) {
            m_commands->addComponent(snapshot.selection, choice.type);
        }
        ImGui::PopID();
    }

    bool InspectorPanel::hasEarlierMenuGroup(const EditorSnapshot& snapshot, const std::size_t index, const std::string_view group) const {
        for (std::size_t i = 0; i < index; i++) {
            if (getMenuGroup(getMenuPath(snapshot.addable[i])) == group) {
                return true;
            }
        }
        return false;
    }

    std::string_view InspectorPanel::getMenuPath(const ComponentChoice& choice) const {
        const ComponentDrawer* drawer = findDrawer(choice.tag);
        return drawer != nullptr ? drawer->menuPath : getDisplayName(choice.tag);
    }

    std::string_view InspectorPanel::getMenuGroup(const std::string_view menuPath) {
        const std::size_t separator = menuPath.find('/');
        return separator != std::string_view::npos ? menuPath.substr(0, separator) : std::string_view();
    }

    std::string_view InspectorPanel::getMenuItemName(const std::string_view menuPath) {
        const std::size_t separator = menuPath.find('/');
        return separator != std::string_view::npos ? menuPath.substr(separator + 1) : menuPath;
    }

    void InspectorPanel::syncEuler(const Entity entity, const TransformSpace space, const Quat& rotation) {
        // The cache holds one space's angles, so a switch of space takes the other space's rotation afresh.
        if (entity != m_eulerEntity || space != m_eulerSpace) {
            m_eulerEntity = entity;
            m_eulerSpace = space;
            m_eulerRotation = rotation;
            m_euler = roundNearZero(Transform::toEulerDegrees(rotation));
            m_rotationPending = false;
            return;
        }
        // Until the snapshot shows the rotation that was sent, an older one is only the simulation lagging behind.
        if (m_rotationPending) {
            if (isSentRotation(rotation)) {
                m_rotationPending = false;
                m_eulerRotation = rotation;
            }
            return;
        }
        if (rotation != m_eulerRotation) {
            m_eulerRotation = rotation;
            m_euler = roundNearZero(Transform::toEulerDegrees(rotation));
        }
    }

    bool InspectorPanel::isSentRotation(const Quat& rotation) const {
        if (m_eulerSpace == TransformSpace::Local) {
            return rotation == m_eulerRotation;
        }
        // q and -q are the same rotation.
        const float sign = glm::dot(rotation, m_eulerRotation) < 0.0f ? -1.0f : 1.0f;
        for (int i = 0; i < 4; i++) {
            if (std::abs(rotation[i] - sign * m_eulerRotation[i]) > WORLD_ROTATION_TOLERANCE) {
                return false;
            }
        }
        return true;
    }

    void InspectorPanel::sendField(const EditorSnapshot& snapshot, const FieldOwner& owner, const FieldRow& field, FieldValue value) {
        if (owner.asset.valid()) {
            m_commands->editAssetField(owner.asset, field.index, std::move(value), getDragGesture());
            return;
        }
        // No gesture: a mesh change records the slots it dropped beside the mesh, and a gesture keeps only one record of an
        // entity.
        const ResourceId* asset = std::get_if<ResourceId>(&value);
        if (asset != nullptr) {
            m_commands->setAssetField(snapshot.selection, owner.component, field.index, *asset);
            return;
        }
        m_commands->setField(snapshot.selection, owner.component, field.index, std::move(value), getDragGesture());
    }

    std::uint64_t InspectorPanel::getDragGesture() {
        const ImGuiID active = ImGui::GetActiveID();
        // A press on one widget also ends the text edit of another, and that edit must not join the press's gesture.
        const bool isTextEditEnding = ImGui::GetCurrentContext()->DeactivatedItemData.ID != 0;
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) || active == 0 || isTextEditEnding) {
            return 0;
        }

        if (m_dragWidget != active) {
            (*m_gestureCounter)++;
            m_dragWidget = active;
            m_dragGesture = *m_gestureCounter;
        }
        return m_dragGesture;
    }

    void InspectorPanel::sendAxes(const EditorSnapshot& snapshot, const TransformPart part, const Vec3& values, const std::array<bool, 3>& changedAxes) {
        const std::uint64_t gesture = getDragGesture();
        for (std::uint32_t axis = 0; axis < changedAxes.size(); axis++) {
            if (!changedAxes[axis]) {
                continue;
            }
            const float value = values[static_cast<int>(axis)];
            if (*m_transformSpace == TransformSpace::World) {
                m_commands->setWorldAxis(snapshot.selection, snapshot.active, m_eulerRotation, part, axis, value, gesture);
                continue;
            }
            switch (part) {
                case TransformPart::Position:
                    m_commands->setField(snapshot.selection, componentTypeId<Transform>(), TRANSFORM_POSITION_FIELD + axis, FieldValue{value}, gesture);
                    break;
                case TransformPart::Rotation:
                    m_commands->setRotationAxis(snapshot.selection, snapshot.active, m_eulerRotation, axis, value, gesture);
                    break;
                case TransformPart::Scale:
                    m_commands->setField(snapshot.selection, componentTypeId<Transform>(), TRANSFORM_SCALE_FIELD + axis, FieldValue{value}, gesture);
                    break;
            }
        }
    }

    std::array<bool, 3> InspectorPanel::getMixedAxes(const ComponentRow& component, const std::uint32_t firstField) {
        std::array<bool, 3> mixed{};
        for (std::size_t axis = 0; axis < mixed.size(); axis++) {
            mixed[axis] = component.fields[firstField + axis].mixed;
        }
        return mixed;
    }

    Vec3 InspectorPanel::roundNearZero(const Vec3& angles) {
        Vec3 rounded = angles;
        for (int axis = 0; axis < 3; axis++) {
            if (std::abs(rounded[axis]) < EULER_DISPLAY_EPSILON) {
                rounded[axis] = 0.0f;
            }
        }
        return rounded;
    }

    std::string_view InspectorPanel::getDisplayName(const std::string_view tag) {
        const std::size_t separator = tag.rfind("::");
        if (separator == std::string_view::npos) {
            return tag;
        }
        return tag.substr(separator + 2);
    }
}
