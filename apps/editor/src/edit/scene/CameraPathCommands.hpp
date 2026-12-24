#pragma once

#include <TechEngine/app/Command.hpp>
#include <TechEngine/client/render/FrameExtraction.hpp>
#include <TechEngine/core/cinematics/CameraPathEvaluator.hpp>
#include <TechEngine/core/scene/Entity.hpp>

#include <cstdint>

namespace TechEngine {
    class EditSession;

    // Positions in CameraPathKey's visit, so reordering it moves them.
    inline constexpr std::uint32_t CAMERA_PATH_KEY_TIME_FIELD = 0;
    inline constexpr std::uint32_t CAMERA_PATH_KEY_SPEED_UP_FIELD = 2;
    inline constexpr std::uint32_t CAMERA_PATH_KEY_SLOW_DOWN_FIELD = 3;
    inline constexpr std::uint32_t CAMERA_PATH_KEY_FIELD_OF_VIEW_FIELD = 4;
    inline constexpr std::uint32_t CAMERA_PATH_KEY_EXPOSURE_FIELD = 5;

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

    // One command for both ramps, so a preset is one edit.
    class SetCameraPathRampsCommand final : public Command {
    private:
        EditSession* m_session = nullptr;
        Entity m_key;
        float m_speedUp = 0.0f;
        float m_slowDown = 0.0f;

    public:
        SetCameraPathRampsCommand(EditSession& session, Entity key, float speedUp, float slowDown);

        void apply(Scene& scene) override;
    };

    enum class CameraPathTiming : std::uint8_t { TotalDuration, Speed };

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
