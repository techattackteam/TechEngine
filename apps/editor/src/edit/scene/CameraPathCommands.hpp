#pragma once

#include <TechEngine/app/Command.hpp>
#include <TechEngine/client/render/FrameExtraction.hpp>
#include <TechEngine/core/cinematics/CameraPathEvaluator.hpp>
#include <TechEngine/core/scene/Entity.hpp>

#include <cstdint>

namespace TechEngine {
    class EditSession;

    class SetCameraPathPreviewCommand final : public Command {
    private:
        EditSession* m_session = nullptr;
        CameraPathPreview m_preview;

    public:
        SetCameraPathPreviewCommand(EditSession& session, CameraPathPreview preview);

        void apply(Scene& scene) override;
    };

    // The new key is a child of path, at the pose's world position and rotation, with its lens.
    class AddCameraPathKeyCommand final : public Command {
    private:
        EditSession* m_session = nullptr;
        Entity m_path;
        float m_time = 0.0f;
        CameraPathSample m_pose;

    public:
        AddCameraPathKeyCommand(EditSession& session, Entity path, float time, CameraPathSample pose);

        void apply(Scene& scene) override;
    };

    // A key with a look-at target keeps aiming at it, so the pose's rotation shows only once the target is cleared.
    class UpdateCameraPathKeyCommand final : public Command {
    private:
        EditSession* m_session = nullptr;
        Entity m_key;
        CameraPathSample m_pose;

    public:
        UpdateCameraPathKeyCommand(EditSession& session, Entity key, CameraPathSample pose);

        void apply(Scene& scene) override;
    };

    enum class CameraPathTiming : std::uint8_t { TotalDuration, Speed };

    // Seconds for TotalDuration, metres per second for Speed. The first key keeps its time.
    class DistributeCameraPathTimesCommand final : public Command {
    private:
        EditSession* m_session = nullptr;
        Entity m_path;
        CameraPathTiming m_timing = CameraPathTiming::TotalDuration;
        float m_value = 0.0f;

    public:
        DistributeCameraPathTimesCommand(EditSession& session, Entity path, CameraPathTiming timing, float value);

        void apply(Scene& scene) override;
    };
}
