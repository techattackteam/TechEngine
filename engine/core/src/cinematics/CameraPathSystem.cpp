#include <TechEngine/core/SimulationContext.hpp>
#include <TechEngine/core/cinematics/CameraPathSystem.hpp>
#include <TechEngine/core/components/Camera.hpp>
#include <TechEngine/core/components/CameraPath.hpp>
#include <TechEngine/core/components/CameraPathKey.hpp>
#include <TechEngine/core/components/Transform.hpp>
#include <TechEngine/core/scene/Access.hpp>
#include <TechEngine/core/scene/ComponentFlag.hpp>
#include <TechEngine/core/scene/Scene.hpp>
#include <TechEngine/core/systems/InputNotification.hpp>
#include <TechEngine/core/systems/ScheduleAccess.hpp>
#include <TechEngine/core/systems/ScheduleRegistration.hpp>

namespace TechEngine {
    void CameraPathSystem::init(ScheduleRegistration& registration) {
        registration.access(DeclareAccess<Write<Transform, Camera>, Read<CameraPath, CameraPathKey>>{});
        registration.onInput([this](Scene&, const InputNotification& input) {
            handleInput(input);
        });
    }

    void CameraPathSystem::tick(Scene& scene, const SimulationContext& context) {
        Entity path;
        Entity camera;
        const bool pathFound = ComponentFlag::findFirst(scene, &CameraPath::active, path);
        const bool cameraFound = pathFound && findTargetCamera(scene, path, camera);
        if (!cameraFound) {
            m_path = Entity{};
            m_playing = false;
            return;
        }
        if (path != m_path) {
            m_path = path;
            m_playing = false;
            m_evaluator.build(scene, path);
            m_time = m_evaluator.getStartTime();
            CameraPathSample first;
            if (m_evaluator.evaluate(m_time, first)) {
                applySample(scene, camera, first, true);
            }
        }
        if (!m_playing) {
            return;
        }

        const bool rewound = !m_evaluator.isLooping() && m_time >= m_evaluator.getEndTime();
        if (rewound) {
            m_time = m_evaluator.getStartTime();
        }
        const float previousTime = m_time;
        m_time += static_cast<float>(context.fixedDeltaTime);
        if (!m_evaluator.isLooping() && m_time >= m_evaluator.getEndTime()) {
            m_time = m_evaluator.getEndTime();
            m_playing = false;
        }
        CameraPathSample sample;
        if (m_evaluator.evaluate(m_time, sample)) {
            applySample(scene, camera, sample, rewound || m_evaluator.crossesCut(previousTime, m_time));
        }
    }

    std::string_view CameraPathSystem::name() const {
        return "CameraPathSystem";
    }

    Entity CameraPathSystem::getPath() const {
        return m_path;
    }

    float CameraPathSystem::getTime() const {
        return m_time;
    }

    bool CameraPathSystem::isPlaying() const {
        return m_playing;
    }

    void CameraPathSystem::handleInput(const InputNotification& input) {
        if (input.kind != InputNotificationKind::Key || !input.pressed || input.firstLostSequence != 0 || input.lastLostSequence != 0) {
            return;
        }

        if (input.key == Key::Space) {
            m_playing = !m_playing;
        } else if (input.key == Key::R) {
            // Forgetting the path makes the next tick rebuild it, rewind to its first key, pause and count a cut.
            m_path = Entity{};
        }
    }

    bool CameraPathSystem::findTargetCamera(const Scene& scene, const Entity path, Entity& out) {
        const Entity named = scene.getComponent<CameraPath>(path).camera;
        if (named.valid() && scene.contains(named) && scene.hasComponent<Camera>(named)) {
            out = named;
            return true;
        }
        return Camera::findMainCamera(scene, out, m_warnedNoCamera);
    }

    void CameraPathSystem::applySample(Scene& scene, const Entity camera, const CameraPathSample& sample, const bool cut) const {
        Transform& transform = scene.getComponent<Transform>(camera);
        TransformValues values = transform.getWorld();
        values.position = sample.position;
        values.rotation = sample.rotation;
        transform.setWorld(values);
        Camera& settings = scene.getComponent<Camera>(camera);
        settings.verticalFieldOfView = sample.verticalFieldOfView;
        settings.exposure = sample.exposure;
        if (cut) {
            settings.cutCount++;
        }
    }
}
