#pragma once

#include <TechEngine/client/render/FrameExtraction.hpp>
#include <TechEngine/core/scene/Entity.hpp>

#include <edit/scene/CameraPathCommands.hpp>
#include <ui/panels/Panel.hpp>

#include <imgui.h>

#include <cstddef>
#include <cstdint>
#include <string>

namespace TechEngine {
    class EditorCommands;
    class FlyCamera;
    class HierarchyPanel;
    struct CameraPathRow;
    struct CameraPathSample;
    enum class CameraPathInterpolation : std::uint8_t;

    enum class SegmentRamp : std::uint8_t { SpeedUp, SlowDown };

    enum class TimelinePlayback : std::uint8_t { Stopped, Paused, Playing };

    class TimelinePanel final : public Panel {
    private:
        EditorCommands* m_commands = nullptr;
        FlyCamera* m_sceneCamera = nullptr;
        HierarchyPanel* m_hierarchy = nullptr;

        Entity m_path;
        float m_time = 0.0f;
        TimelinePlayback m_playback = TimelinePlayback::Stopped;
        CameraPathPreview m_sentPreview;

        // The active entity the playhead last parked on, so it parks once per selection and scrubbing never fights it.
        Entity m_parkedOn;
        float m_pixelsPerSecond = 0.0f;
        float m_viewStartTime = 0.0f;

        // While a marker is dragged only this moves; its time is sent once, on release.
        Entity m_draggedKey;
        float m_dragTime = 0.0f;

        // Set from the release until the snapshot shows m_dragTime, so the marker does not jump back while the edit is
        // on its way.
        bool m_dragSent = false;
        Entity m_menuKey;

        // The same drag, for a ramp handle: only m_draggedAmount moves until the release.
        Entity m_draggedRampKey;
        SegmentRamp m_draggedRamp = SegmentRamp::SpeedUp;
        float m_draggedAmount = 0.0f;
        bool m_rampSent = false;

        CameraPathTiming m_distributeTiming = CameraPathTiming::TotalDuration;
        float m_distributeValue = 0.0f;

    public:
        TimelinePanel(EditorCommands& commands, FlyCamera& sceneCamera, HierarchyPanel& hierarchy);

        // While true main must build a frame every frame, or playback stalls.
        bool isPlaying() const;

        // The session already dropped the preview, so this sends nothing.
        void resetForScene();

    protected:
        void onDraw(const EditorSnapshot& snapshot) override;

        // A preview left on would hold the game view on the path with no panel to end it.
        void onClose() override;

    private:
        void parkOnSelectedKey(const EditorSnapshot& snapshot);

        void drawPathSelector(const EditorSnapshot& snapshot);

        void drawToolbar(const EditorSnapshot& snapshot, const CameraPathRow& path);

        void drawDistributePopup(const CameraPathRow& path);

        void drawTrack(const EditorSnapshot& snapshot, const CameraPathRow& path);

        void drawScrollBar(const CameraPathRow& path, const ImVec2& min, const ImVec2& max);

        void drawRuler(ImDrawList& drawList, const ImVec2& origin, float width) const;

        void drawPlayhead(ImDrawList& drawList, const ImVec2& origin, float height) const;

        void drawSegments(ImDrawList& drawList, const CameraPathRow& path, const ImVec2& origin) const;

        // A bar per segment whose shape is the camera's speed, with a handle at the inner end of each ramp.
        void drawSpeedRow(const CameraPathRow& path, const ImVec2& origin, float width);

        void drawRampHandle(const CameraPathRow& path, std::size_t segment, SegmentRamp ramp, const ImVec2& centre, float segmentWidth);

        // The ramps of the segment as drawn, which while its handle is held are not the key's yet.
        void getShownRamps(const CameraPathRow& path, std::size_t segment, float& speedUp, float& slowDown) const;

        bool findSegmentAt(const CameraPathRow& path, float time, std::size_t& out) const;

        // A marker outside the track is not submitted, except the one held, which stays at the track's nearer edge.
        void drawKeyMarker(const EditorSnapshot& snapshot, const CameraPathRow& path, std::size_t key, const ImVec2& origin, float width);

        void drawKeyMenu(const EditorSnapshot& snapshot);

        void advancePlayback(const CameraPathRow& path, float deltaTime);

        void addKey(const CameraPathRow& path);

        void jumpSceneCameraToKey(const CameraPathRow& path, std::size_t key);

        void stop();

        // Sends only what differs from the last preview sent, so a paused playhead sends nothing.
        void sendPreview();

        float toTime(float x, const ImVec2& origin) const;

        float toX(float time, const ImVec2& origin) const;

        CameraPathSample captureSceneCamera() const;

        static const char* getInterpolationName(CameraPathInterpolation interpolation);

        static std::string describeRamps(float speedUp, float slowDown);
    };
}
