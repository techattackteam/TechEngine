#pragma once

#include <TechEngine/core/cinematics/CameraPathEvaluator.hpp>
#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/core/systems/ISystem.hpp>

#include <string_view>

namespace TechEngine {
    struct InputNotification;

    class CameraPathSystem final : public ISystem {
    private:
        CameraPathEvaluator m_evaluator;
        Entity m_path;
        float m_time = 0.0f;
        bool m_playing = false;
        bool m_warnedNoCamera = false;

    public:
        void init(ScheduleRegistration& registration) override;

        void tick(Scene& scene, const SimulationContext& context) override;

        std::string_view name() const override;

        Entity getPath() const;

        float getTime() const;

        bool isPlaying() const;

    private:
        void handleInput(const InputNotification& input);

        bool findTargetCamera(const Scene& scene, Entity path, Entity& out);

        void applySample(Scene& scene, Entity camera, const CameraPathSample& sample, bool cut) const;
    };
}
