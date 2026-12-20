#include <TechEngine/core/components/CameraPath.hpp>
#include <TechEngine/core/components/CameraPathKey.hpp>
#include <TechEngine/core/components/Transform.hpp>
#include <TechEngine/core/scene/ComponentTypeId.hpp>
#include <TechEngine/core/scene/Scene.hpp>

#include <edit/fields/FieldValue.hpp>
#include <edit/scene/CameraPathCommands.hpp>
#include <edit/session/EditRecord.hpp>
#include <edit/session/EditSession.hpp>

#include <glm/geometric.hpp>

#include <cmath>
#include <cstddef>
#include <span>
#include <vector>

namespace TechEngine {
    // time's position in CameraPathKey's visit, so reordering that visit moves it.
    static constexpr std::uint32_t KEY_TIME_FIELD = 0;

    SetCameraPathPreviewCommand::SetCameraPathPreviewCommand(EditSession& session, const CameraPathPreview preview) : m_session(&session), m_preview(preview) {
    }

    void SetCameraPathPreviewCommand::apply(Scene&) {
        m_session->setCameraPathPreview(m_preview);
    }

    AddCameraPathKeyCommand::AddCameraPathKeyCommand(EditSession& session, const Entity path, const float time, const CameraPathSample pose) : m_session(&session), m_path(path), m_time(time), m_pose(pose) {
    }

    void AddCameraPathKeyCommand::apply(Scene& scene) {
        if (!scene.isRegistered(componentTypeId<CameraPath>()) || !scene.isRegistered(componentTypeId<CameraPathKey>()) || !scene.contains(m_path) || !scene.hasComponent<CameraPath>(m_path)) {
            return;
        }
        const Entity key = scene.createEntity();
        if (!key.valid()) {
            return;
        }
        if (!scene.setParent(key, m_path, scene.getChildren(m_path).size())) {
            scene.destroyEntity(key);
            return;
        }
        TransformValues world;
        world.position = m_pose.position;
        world.rotation = m_pose.rotation;
        scene.getComponent<Transform>(key).setWorld(world);

        CameraPathKey value;
        value.time = m_time;
        value.verticalFieldOfView = m_pose.verticalFieldOfView;
        value.exposure = m_pose.exposure;
        scene.addComponent<CameraPathKey>(key, value);
        m_session->recordSceneChange();
    }

    UpdateCameraPathKeyCommand::UpdateCameraPathKeyCommand(EditSession& session, const Entity key, const CameraPathSample pose) : m_session(&session), m_key(key), m_pose(pose) {
    }

    void UpdateCameraPathKeyCommand::apply(Scene& scene) {
        if (!scene.isRegistered(componentTypeId<CameraPathKey>()) || !scene.contains(m_key) || !scene.hasComponent<CameraPathKey>(m_key)) {
            return;
        }
        Transform& transform = scene.getComponent<Transform>(m_key);
        TransformValues world = transform.getWorld();
        bool transformChanged = false;
        if (world.position != m_pose.position || world.rotation != m_pose.rotation) {
            world.position = m_pose.position;
            world.rotation = m_pose.rotation;
            transformChanged = transform.setWorld(world);
        }

        CameraPathKey& key = scene.getComponent<CameraPathKey>(m_key);
        const bool lensChanged = key.verticalFieldOfView != m_pose.verticalFieldOfView || key.exposure != m_pose.exposure;
        if (lensChanged) {
            key.verticalFieldOfView = m_pose.verticalFieldOfView;
            key.exposure = m_pose.exposure;
        }

        if (transformChanged || lensChanged) {
            m_session->recordSceneChange();
        }
    }

    DistributeCameraPathTimesCommand::DistributeCameraPathTimesCommand(EditSession& session, const Entity path, const CameraPathTiming timing, const float value) : m_session(&session), m_path(path), m_timing(timing), m_value(value) {
    }

    void DistributeCameraPathTimesCommand::apply(Scene& scene) {
        if (!(m_value > 0.0f) || !std::isfinite(m_value) || !scene.isRegistered(componentTypeId<CameraPathKey>())) {
            return;
        }
        CameraPathEvaluator evaluator;
        if (!evaluator.build(scene, m_path)) {
            return;
        }
        const std::span<const CameraPathEvaluator::Key> keys = evaluator.getKeys();
        if (keys.size() < 2) {
            return;
        }

        std::vector<float> lengths(keys.size() - 1);
        float totalLength = 0.0f;
        for (std::size_t i = 0; i < lengths.size(); i++) {
            const float curveLength = keys[i].arcLengths.back();
            lengths[i] = curveLength > 0.0f ? curveLength : glm::distance(keys[i].position, keys[i + 1].position);
            totalLength += lengths[i];
        }

        if (m_timing == CameraPathTiming::TotalDuration && !(totalLength > 0.0f)) {
            return;
        }
        const float secondsPerMetre = m_timing == CameraPathTiming::TotalDuration ? m_value / totalLength : 1.0f / m_value;
        const ComponentTypeId keyType = componentTypeId<CameraPathKey>();
        const float startTime = keys[0].time;
        float distance = 0.0f;
        bool changed = false;
        for (std::size_t i = 1; i < keys.size(); i++) {
            distance += lengths[i - 1];
            const float newTime = startTime + distance * secondsPerMetre;
            CameraPathKey& key = scene.getComponent<CameraPathKey>(keys[i].entity);
            const float oldTime = key.time;
            if (newTime == oldTime) {
                continue;
            }
            key.time = newTime;
            m_session->record(FieldEditRecord{keys[i].entity, keyType, KEY_TIME_FIELD, FieldValue{oldTime}});
            changed = true;
        }
        if (changed) {
            m_session->recordSceneChange();
        }
    }
}
