#include <TechEngine/base/diagnostics/Assert.hpp>
#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/core/components/Camera.hpp>
#include <TechEngine/core/components/CameraPath.hpp>
#include <TechEngine/core/components/Hierarchy.hpp>
#include <TechEngine/core/components/Name.hpp>
#include <TechEngine/core/components/Transform.hpp>
#include <TechEngine/core/scene/ComponentRegistry.hpp>
#include <TechEngine/core/scene/Scene.hpp>

#include "TechEngine/base/diagnostics/Log.hpp"
#include <edit/fields/FieldCollector.hpp>
#include <edit/session/EditSession.hpp>
#include <edit/snapshot/EditorSnapshot.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <variant>

namespace TechEngine {
    // Must match the inspector's EULER_DISPLAY_EPSILON: half of the 0.01 that "%.2f" shows, so angles that print the same are never mixed.
    static constexpr float EULER_MIXED_EPSILON = 0.005f;

    void EditSession::setSelection(std::vector<Entity> selection, const Entity active, const std::uint64_t sequence) {
        if (sequence < m_selectionSequence) {
            return;
        }
        m_selection = std::move(selection);
        m_active = active;
        m_selectionSequence = sequence;
    }

    std::span<const Entity> EditSession::getSelection() const {
        return m_selection;
    }

    Entity EditSession::getActive() const {
        return m_active;
    }

    std::uint64_t EditSession::getSelectionSequence() const {
        return m_selectionSequence;
    }

    void EditSession::removeDeadFromSelection(const Scene& scene) {
        std::erase_if(m_selection, [&](const Entity entity) {
            return !scene.contains(entity);
        });
        if (!scene.contains(m_active)) {
            m_active = {};
        }
    }

    void EditSession::recordSceneChange() {
        m_editRevision++;
    }

    void EditSession::recordSave() {
        m_savedRevision = m_editRevision;
    }

    bool EditSession::hasUnsavedEdits() const {
        return m_editRevision != m_savedRevision;
    }

    void EditSession::markAssetUnsaved(const ResourceId id) {
        m_unsavedAssets.insert(id);
    }

    void EditSession::recordAssetSave(const ResourceId id) {
        m_unsavedAssets.erase(id);
    }

    const std::unordered_set<ResourceId>& EditSession::getUnsavedAssets() const {
        return m_unsavedAssets;
    }

    void EditSession::setPlayState(const PlayState state) {
        m_playState = state;
    }

    PlayState EditSession::getPlayState() const {
        return m_playState;
    }

    void EditSession::setCameraPathPreview(const CameraPathPreview preview) {
        m_cameraPathPreview = preview;
    }

    const CameraPathPreview& EditSession::getCameraPathPreview() const {
        return m_cameraPathPreview;
    }

    void EditSession::setSceneFile(SceneFile file) {
        m_sceneFile = std::move(file);
    }

    void EditSession::switchScene(SceneFile file) {
        m_sceneFile = std::move(file);
        m_selection.clear();
        m_active = {};
        m_records.clear();
        m_transactions.clear();
        m_gesture = 0;
        m_gestureEntities.clear();
        m_cameraPathPreview = {};
        m_deletePreview = {};
        m_editRevision++;
        m_savedRevision = m_editRevision;
        m_sceneRevision++;
    }

    bool EditSession::getSceneFile(SceneFile& out) const {
        if (m_sceneFile.path.empty()) {
            return false;
        }
        out = m_sceneFile;
        return true;
    }

    void EditSession::beginTransaction(const std::uint64_t gesture) {
        TE_CHECK(!m_isTransactionOpen, "A transaction is already open");
        m_isTransactionOpen = true;
        m_openTransaction.firstRecord = m_records.size();
        m_openTransaction.recordCount = 0;
        m_openTransaction.gesture = gesture;
        if (gesture != 0 && gesture != m_gesture) {
            m_gesture = gesture;
            m_gestureEntities.clear();
        }
    }

    void EditSession::record(EditRecord record) {
        TE_CHECK(m_isTransactionOpen, "A record needs an open transaction");
        if (m_openTransaction.gesture != 0) {
            Entity entity;
            const bool hasEntity = findEntity(record, entity);
            TE_CHECK(hasEntity, "A gesture keeps one record per entity, so it cannot hold an asset edit");
            const bool firstInGesture = m_gestureEntities.insert(entity).second;
            if (!firstInGesture) {
                return;
            }
        }
        m_records.push_back(std::move(record));
        m_openTransaction.recordCount++;
    }

    void EditSession::commitTransaction() {
        TE_CHECK(m_isTransactionOpen, "A transaction must be open to commit it");
        m_isTransactionOpen = false;
        if (m_openTransaction.recordCount > 0) {
            if (!m_transactions.empty() && m_transactions.back().gesture != 0 && m_transactions.back().gesture == m_openTransaction.gesture) {
                m_transactions.back().recordCount += m_openTransaction.recordCount;
            } else {
                m_transactions.push_back(m_openTransaction);
            }
        }
    }

    void EditSession::rollbackTransaction() {
        TE_CHECK(m_isTransactionOpen, "A transaction must be open to rollback it");
        m_isTransactionOpen = false;
        if (m_openTransaction.gesture != 0) {
            // Otherwise the gesture's next frame would skip these entities, and their old values would be lost.
            for (std::size_t i = m_openTransaction.firstRecord; i < m_records.size(); i++) {
                Entity entity;
                const bool hasEntity = findEntity(m_records[i], entity);
                if (hasEntity) {
                    m_gestureEntities.erase(entity);
                }
            }
        }
        m_records.resize(m_openTransaction.firstRecord);
    }

    std::span<const EditRecord> EditSession::getRecords() const {
        return m_records;
    }

    std::span<const EditTransaction> EditSession::getTransactions() const {
        return m_transactions;
    }

    void EditSession::setDeletePreview(DeletePreview preview) {
        m_deletePreview = std::move(preview);
    }

    void EditSession::buildSnapshot(const Scene& scene, const ComponentRegistry& registry, EditorSnapshot& out) const {
        out.hierarchy.clear();

        std::size_t depth = 0;
        for (Entity entity = scene.getFirstRoot(); entity.valid(); entity = scene.getNextInTreeOrder(entity, depth)) {
            HierarchyRow& row = out.hierarchy.emplace_back();
            row.entity = entity;
            row.depth = static_cast<std::uint32_t>(depth);
            row.name = scene.getComponent<Name>(entity).value;
            row.orderedByParent = registry.findOrderedByParent(scene, entity) != nullptr;
            row.childCount = scene.getChildCount(entity);
        }

        out.selection = m_selection;
        out.active = m_active;
        out.selectionSequence = m_selectionSequence;
        collectComponents(scene, registry, out);
        collectCameraPaths(scene, out);

        Entity mainCamera;
        bool warnedNone = true;
        out.hasMainCamera = Camera::findMainCamera(scene, mainCamera, warnedNone);
        out.mainCameraExposure = out.hasMainCamera ? scene.getComponent<Camera>(mainCamera).exposure : 0.0f;
        out.editRevision = m_editRevision;
        out.savedRevision = m_savedRevision;
        out.openScene = m_sceneFile;
        out.sceneRevision = m_sceneRevision;
        out.deletePreview = m_deletePreview;
    }

    bool EditSession::findEntity(const EditRecord& record, Entity& out) {
        return std::visit(
            [&out](const auto& typed) {
                if constexpr (requires { typed.entity; }) {
                    out = typed.entity;
                    return true;
                } else {
                    return false;
                }
            },
            record);
    }

    void EditSession::collectComponents(const Scene& scene, const ComponentRegistry& registry, EditorSnapshot& out) const {
        out.components.clear();
        out.rotationAxesMixed = {};
        out.world = {};
        out.addable.clear();
        // contains(), not valid(): a selection whose entity died would otherwise offer every type to add.
        if (!scene.contains(m_active)) {
            return;
        }

        const ComponentTypeId hierarchyType = componentTypeId<Hierarchy>();
        const ComponentTypeId transformType = componentTypeId<Transform>();
        const ComponentTypeId nameType = componentTypeId<Name>();
        for (const ComponentTypeRecord& record: registry.records()) {
            if (!record.visitFields || record.id == hierarchyType || record.id == nameType) {
                continue;
            }

            bool allHave = true;
            for (const Entity entity: m_selection) {
                if (scene.contains(entity) && scene.componentRaw(entity, record.id) == nullptr) {
                    allHave = false;
                    break;
                }
            }

            const void* activeComponent = scene.componentRaw(m_active, record.id);
            if (!allHave || activeComponent == nullptr) {
                if (record.id != transformType) {
                    out.addable.push_back({record.id, record.tag});
                }
                continue;
            }

            ComponentRow& row = out.components.emplace_back();
            row.type = record.id;
            row.tag = record.tag;
            row.removable = record.id != transformType;

            FieldCollector collector(scene, row.fields);
            record.visitFields(collector, const_cast<void*>(activeComponent));
            markMixedFields(scene, record, row);
            if (record.id == transformType) {
                markMixedRotationAxes(scene, false, out.rotationAxesMixed);
                collectWorldTransform(scene, out);
            }
        }
    }

    void EditSession::markMixedFields(const Scene& scene, const ComponentTypeRecord& record, ComponentRow& row) const {
        std::vector<FieldRow> otherFields;
        for (const Entity entity: m_selection) {
            if (entity == m_active || !scene.contains(entity)) {
                continue;
            }

            otherFields.clear();
            FieldCollector collector(scene, otherFields);
            record.visitFields(collector, const_cast<void*>(scene.componentRaw(entity, record.id)));
            if (otherFields.size() != row.fields.size()) {
                row.fieldCountMixed = true;
            }
            for (std::size_t i = 0; i < row.fields.size() && i < otherFields.size(); i++) {
                if (otherFields[i].value != row.fields[i].value) {
                    row.fields[i].mixed = true;
                }
            }
        }
    }

    void EditSession::collectWorldTransform(const Scene& scene, EditorSnapshot& out) const {
        const TransformValues& active = scene.getComponent<Transform>(m_active).getWorld();
        out.world.position = active.position;
        out.world.rotation = active.rotation;
        out.world.scale = active.scale;
        out.world.matrix = scene.getComponent<Transform>(m_active).getWorldMatrix();
        for (const Entity entity: m_selection) {
            if (entity == m_active || !scene.contains(entity)) {
                continue;
            }

            const TransformValues& world = scene.getComponent<Transform>(entity).getWorld();
            for (int axis = 0; axis < 3; axis++) {
                const std::size_t index = static_cast<std::size_t>(axis);
                if (world.position[axis] != active.position[axis]) {
                    out.world.positionMixed[index] = true;
                }
                if (world.scale[axis] != active.scale[axis]) {
                    out.world.scaleMixed[index] = true;
                }
            }
        }
        markMixedRotationAxes(scene, true, out.world.rotationAxesMixed);
    }

    void EditSession::collectCameraPaths(const Scene& scene, EditorSnapshot& out) const {
        out.cameraPaths.clear();
        if (!scene.isRegistered(componentTypeId<CameraPath>())) {
            return;
        }
        for (const HierarchyRow& hierarchyRow: out.hierarchy) {
            if (!scene.hasComponent<CameraPath>(hierarchyRow.entity)) {
                continue;
            }
            CameraPathRow& row = out.cameraPaths.emplace_back();
            row.entity = hierarchyRow.entity;
            row.name = hierarchyRow.name;
            row.evaluator.build(scene, hierarchyRow.entity);
        }
    }

    void EditSession::markMixedRotationAxes(const Scene& scene, const bool world, std::array<bool, 3>& out) const {
        const Transform& activeTransform = scene.getComponent<Transform>(m_active);
        const Quat& activeRotation = world ? activeTransform.getWorld().rotation : activeTransform.getLocal().rotation;
        const Vec3 activeAngles = Transform::toEulerDegrees(activeRotation);
        for (const Entity entity: m_selection) {
            if (entity == m_active || !scene.contains(entity)) {
                continue;
            }

            const Transform& transform = scene.getComponent<Transform>(entity);
            const Quat& rotation = world ? transform.getWorld().rotation : transform.getLocal().rotation;
            const Vec3 angles = Transform::toEulerDegrees(rotation);
            for (int axis = 0; axis < 3; axis++) {
                const float difference = std::fmod(std::abs(angles[axis] - activeAngles[axis]), 360.0f);
                if (std::min(difference, 360.0f - difference) >= EULER_MIXED_EPSILON) {
                    out[static_cast<std::size_t>(axis)] = true;
                }
            }
        }
    }
}
