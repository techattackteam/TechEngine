#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/core/components/CameraPath.hpp>
#include <TechEngine/core/components/CameraPathKey.hpp>
#include <TechEngine/core/components/Transform.hpp>
#include <TechEngine/core/scene/ComponentTypeId.hpp>
#include <TechEngine/core/scene/Scene.hpp>

#include <edit/fields/FieldValue.hpp>
#include <edit/scene/CameraPathCommands.hpp>
#include <edit/scene/SceneEdit.hpp>
#include <edit/session/EditRecord.hpp>
#include <edit/session/EditSession.hpp>

#include <glm/geometric.hpp>

#include <cmath>
#include <cstddef>
#include <span>
#include <vector>

namespace TechEngine {
    SetCameraPathPreviewCommand::SetCameraPathPreviewCommand(EditSession& session, const CameraPathPreview preview) : m_session(&session), m_preview(preview) {
    }

    void SetCameraPathPreviewCommand::apply(Scene&) {
        m_session->setCameraPathPreview(m_preview);
    }

    AddCameraPathKeyCommand::AddCameraPathKeyCommand(EditSession& session, const Entity path, const float time, const CameraPathSample pose) : m_session(&session), m_path(path), m_time(time), m_pose(pose) {
    }

    void AddCameraPathKeyCommand::apply(Scene& scene) {
        if (!scene.isRegistered(componentTypeId<CameraPath>()) || !scene.isRegistered(componentTypeId<CameraPathKey>())) {
            TE_LOGGER_WARN("AddCameraPathKeyCommand applied with CameraPath or CameraPathKey unregistered");
            return;
        }
        if (!scene.contains(m_path) || !scene.hasComponent<CameraPath>(m_path)) {
            TE_LOGGER_WARN("AddCameraPathKeyCommand applied to entity {0}, which is not a live camera path", m_path);
            return;
        }
        SceneEdit edit(*m_session, scene, "AddCameraPathKeyCommand");
        const Entity key = scene.createEntity();
        if (!key.valid()) {
            TE_LOGGER_WARN("AddCameraPathKeyCommand could not create a key under camera path {0}", m_path);
            return;
        }
        TransformValues world;
        world.position = m_pose.position;
        world.rotation = m_pose.rotation;
        const bool parented = scene.setParent(key, m_path, scene.getChildren(m_path).size());
        const bool placed = parented && scene.getComponent<Transform>(key).setWorld(world);
        if (!placed) {
            TE_LOGGER_WARN("AddCameraPathKeyCommand could not place a key under camera path {0}, so none is added", m_path);
            const bool destroyed = scene.destroyEntity(key);
            if (!destroyed) {
                TE_LOGGER_WARN("AddCameraPathKeyCommand left entity {0} behind after a failed add", key);
            }
            return;
        }

        CameraPathKey value;
        value.time = m_time;
        value.verticalFieldOfView = m_pose.verticalFieldOfView;
        value.exposure = m_pose.exposure;
        scene.addComponent<CameraPathKey>(key, value);
        CameraPath::orderKeys(scene, m_path);
        edit.record(EntityCreatedRecord{key});
        edit.commit();
    }

    UpdateCameraPathKeyCommand::UpdateCameraPathKeyCommand(EditSession& session, const Entity key, const CameraPathSample pose) : m_session(&session), m_key(key), m_pose(pose) {
    }

    void UpdateCameraPathKeyCommand::apply(Scene& scene) {
        if (!scene.isRegistered(componentTypeId<CameraPathKey>())) {
            TE_LOGGER_WARN("UpdateCameraPathKeyCommand applied with CameraPathKey unregistered");
            return;
        }
        if (!scene.contains(m_key) || !scene.hasComponent<CameraPathKey>(m_key)) {
            TE_LOGGER_WARN("UpdateCameraPathKeyCommand applied to entity {0}, which is not a live camera path key", m_key);
            return;
        }
        SceneEdit edit(*m_session, scene, "UpdateCameraPathKeyCommand");
        Transform& transform = scene.getComponent<Transform>(m_key);
        TransformValues world = transform.getWorld();
        if (world.position != m_pose.position || world.rotation != m_pose.rotation) {
            world.position = m_pose.position;
            world.rotation = m_pose.rotation;
            // TODO(S14-T24): record the local transform from before this write, unless the write is refused.
            edit.record(LocalTransformRecord{m_key, transform.getLocal()});
            const bool moved = transform.setWorld(world);
            if (!moved) {
                TE_LOGGER_WARN("UpdateCameraPathKeyCommand could not move key {0}; only its lens is updated", m_key);
            }
        }

        CameraPathKey& key = scene.getComponent<CameraPathKey>(m_key);
        if (key.verticalFieldOfView != m_pose.verticalFieldOfView) {
            edit.record(FieldEditRecord{m_key, componentTypeId<CameraPathKey>(), CAMERA_PATH_KEY_FIELD_OF_VIEW_FIELD, FieldValue{key.verticalFieldOfView}});
            key.verticalFieldOfView = m_pose.verticalFieldOfView;
        }
        if (key.exposure != m_pose.exposure) {
            edit.record(FieldEditRecord{m_key, componentTypeId<CameraPathKey>(), CAMERA_PATH_KEY_EXPOSURE_FIELD, FieldValue{key.exposure}});
            key.exposure = m_pose.exposure;
        }
        edit.commit();
    }

    SetCameraPathRampsCommand::SetCameraPathRampsCommand(EditSession& session, const Entity key, const float speedUp, const float slowDown) : m_session(&session), m_key(key), m_speedUp(speedUp), m_slowDown(slowDown) {
    }

    void SetCameraPathRampsCommand::apply(Scene& scene) {
        if (!scene.isRegistered(componentTypeId<CameraPathKey>())) {
            TE_LOGGER_WARN("SetCameraPathRampsCommand applied with CameraPathKey unregistered");
            return;
        }
        if (!scene.contains(m_key) || !scene.hasComponent<CameraPathKey>(m_key)) {
            TE_LOGGER_WARN("SetCameraPathRampsCommand applied to entity {0}, which is not a live camera path key", m_key);
            return;
        }
        const bool inRange = m_speedUp >= 0.0f && m_speedUp <= 1.0f && m_slowDown >= 0.0f && m_slowDown <= 1.0f;
        if (!inRange) {
            TE_LOGGER_WARN("SetCameraPathRampsCommand needs both ramps between 0 and 1, not {0} and {1}", m_speedUp, m_slowDown);
            return;
        }

        CameraPathKey& key = scene.getComponent<CameraPathKey>(m_key);
        const ComponentTypeId keyType = componentTypeId<CameraPathKey>();
        SceneEdit edit(*m_session, scene, "SetCameraPathRampsCommand");
        const float oldSpeedUp = key.speedUp;
        const float oldSlowDown = key.slowDown;
        if (oldSpeedUp != m_speedUp) {
            key.speedUp = m_speedUp;
            edit.record(FieldEditRecord{m_key, keyType, CAMERA_PATH_KEY_SPEED_UP_FIELD, FieldValue{oldSpeedUp}});
        }
        if (oldSlowDown != m_slowDown) {
            key.slowDown = m_slowDown;
            edit.record(FieldEditRecord{m_key, keyType, CAMERA_PATH_KEY_SLOW_DOWN_FIELD, FieldValue{oldSlowDown}});
        }
        edit.commit();
    }

    DistributeCameraPathTimesCommand::DistributeCameraPathTimesCommand(EditSession& session, const Entity path, const CameraPathTiming timing, const float value) : m_session(&session), m_path(path), m_timing(timing), m_value(value) {
    }

    void DistributeCameraPathTimesCommand::apply(Scene& scene) {
        if (!(m_value > 0.0f) || !std::isfinite(m_value)) {
            TE_LOGGER_WARN("Distribute needs a duration or a speed above zero, not {0}", m_value);
            return;
        }
        if (!scene.isRegistered(componentTypeId<CameraPathKey>())) {
            TE_LOGGER_WARN("DistributeCameraPathTimesCommand applied with CameraPathKey unregistered");
            return;
        }
        CameraPathEvaluator evaluator;
        if (!evaluator.build(scene, m_path)) {
            TE_LOGGER_WARN("DistributeCameraPathTimesCommand applied to entity {0}, which is not a live camera path", m_path);
            return;
        }
        const std::span<const CameraPathEvaluator::Key> keys = evaluator.getKeys();
        if (keys.size() < 2) {
            return;
        }

        // A segment the camera cuts across or turns in place on has no distance to share out, so it keeps its duration.
        std::vector<float> lengths(keys.size() - 1);
        float movingLength = 0.0f;
        float fixedDuration = 0.0f;
        for (std::size_t i = 0; i < lengths.size(); i++) {
            const float curveLength = keys[i].arcLengths.back();
            const float length = curveLength > 0.0f ? curveLength : glm::distance(keys[i].position, keys[i + 1].position);
            lengths[i] = evaluator.breaksAfter(i) ? 0.0f : length;
            if (lengths[i] > 0.0f) {
                movingLength += lengths[i];
            } else {
                fixedDuration += keys[i + 1].time - keys[i].time;
            }
        }
        if (!(movingLength > 0.0f)) {
            TE_LOGGER_WARN("Camera path {0} has no segment that moves, so there is no distance to distribute", m_path);
            return;
        }

        float secondsPerMetre = 1.0f / m_value;
        if (m_timing == CameraPathTiming::TotalDuration) {
            const float movingDuration = m_value - fixedDuration;
            if (!(movingDuration > 0.0f)) {
                TE_LOGGER_WARN("A total of {0} s leaves camera path {1} no time to move: its cuts and turns in place already take {2} s", m_value, m_path, fixedDuration);
                return;
            }
            secondsPerMetre = movingDuration / movingLength;
        }

        const ComponentTypeId keyType = componentTypeId<CameraPathKey>();
        SceneEdit edit(*m_session, scene, "DistributeCameraPathTimesCommand");
        float newTime = keys[0].time;
        for (std::size_t i = 0; i < lengths.size(); i++) {
            newTime += lengths[i] > 0.0f ? lengths[i] * secondsPerMetre : keys[i + 1].time - keys[i].time;
            CameraPathKey& key = scene.getComponent<CameraPathKey>(keys[i + 1].entity);
            const float oldTime = key.time;
            if (newTime == oldTime) {
                continue;
            }
            key.time = newTime;
            edit.record(FieldEditRecord{keys[i + 1].entity, keyType, CAMERA_PATH_KEY_TIME_FIELD, FieldValue{oldTime}});
        }
        if (edit.hasChanged()) {
            CameraPath::orderKeys(scene, m_path);
        }
        edit.commit();
    }
}
