#include <TechEngine/core/cinematics/CameraPathEvaluator.hpp>
#include <TechEngine/core/components/CameraPath.hpp>
#include <TechEngine/core/components/CameraPathKey.hpp>
#include <TechEngine/core/scene/ComponentTypeId.hpp>

#include <edit/EditorCommands.hpp>
#include <edit/camera/FlyCamera.hpp>
#include <edit/fields/FieldValue.hpp>
#include <edit/snapshot/EditorSnapshot.hpp>
#include <ui/panels/HierarchyPanel.hpp>
#include <ui/panels/TimelinePanel.hpp>

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <system_error>

namespace TechEngine {
    static constexpr float DEFAULT_PIXELS_PER_SECOND = 100.0f;
    static constexpr float MIN_PIXELS_PER_SECOND = 5.0f;
    static constexpr float MAX_PIXELS_PER_SECOND = 2000.0f;
    static constexpr float ZOOM_PER_WHEEL_STEP = 1.2f;
    static constexpr float DEFAULT_DISTRIBUTE_SECONDS = 10.0f;
    static constexpr float PATH_SELECTOR_WIDTH = 160.0f;
    static constexpr float TIME_INPUT_WIDTH = 80.0f;
    static constexpr float DISTRIBUTE_INPUT_WIDTH = 120.0f;
    static constexpr float RULER_HEIGHT = 22.0f;
    static constexpr float KEY_ROW_HEIGHT = 28.0f;
    static constexpr float SPEED_ROW_HEIGHT = 44.0f;
    static constexpr float SPEED_BAR_PADDING = 6.0f;
    static constexpr float MARKER_RADIUS = 6.0f;
    static constexpr float RAMP_HANDLE_RADIUS = 5.0f;
    static constexpr float RAMP_MATCH_MARGIN = 0.005f;
    // Above it a segment has room for both handles side by side.
    static constexpr float MIN_RAMP_SEGMENT_WIDTH = 4.0f * RAMP_HANDLE_RADIUS;
    static constexpr float MAX_TOP_SPEED = 2.0f;
    static constexpr float EDGE_MARGIN_PIXELS = 2.0f * MARKER_RADIUS;
    static constexpr float MIN_LABEL_SPACING = 60.0f;
    static constexpr float TICK_HEIGHT = 8.0f;
    static constexpr float PLAYHEAD_HANDLE_SIZE = 5.0f;
    static constexpr std::array<float, 11> RULER_STEPS = {0.05f, 0.1f, 0.25f, 0.5f, 1.0f, 2.0f, 5.0f, 10.0f, 30.0f, 60.0f, 300.0f};
    static constexpr std::array<CameraPathInterpolation, 3> INTERPOLATIONS = {CameraPathInterpolation::Smooth, CameraPathInterpolation::Linear, CameraPathInterpolation::Step};
    struct RampPreset {
        const char* name = nullptr;
        float speedUp = 0.0f;
        float slowDown = 0.0f;
    };

    static constexpr std::array<RampPreset, 4> RAMP_PRESETS = {{{"Constant Speed", 0.0f, 0.0f}, {"Ease In", 1.0f, 0.0f}, {"Ease Out", 0.0f, 1.0f}, {"Ease In Out", 1.0f / 3.0f, 1.0f / 3.0f}}};
    static constexpr const char* KEY_MENU = "TimelineKeyMenu";
    static constexpr const char* DISTRIBUTE_POPUP = "TimelineDistribute";

    // Positions in CameraPath's and CameraPathKey's visit, so reordering either visit moves them. The key's other
    // fields are beside the commands.
    static constexpr std::uint32_t CAMERA_PATH_LOOP_FIELD = 1;
    static constexpr std::uint32_t CAMERA_PATH_KEY_INTERPOLATION_FIELD = 1;

    TimelinePanel::TimelinePanel(EditorCommands& commands, FlyCamera& sceneCamera, HierarchyPanel& hierarchy)
        : Panel("Timeline"), m_commands(&commands), m_sceneCamera(&sceneCamera), m_hierarchy(&hierarchy), m_pixelsPerSecond(DEFAULT_PIXELS_PER_SECOND), m_distributeValue(DEFAULT_DISTRIBUTE_SECONDS) {
        makeClosable();
    }

    bool TimelinePanel::isPlaying() const {
        return m_playback == TimelinePlayback::Playing;
    }

    void TimelinePanel::resetForScene() {
        m_path = {};
        m_time = 0.0f;
        m_playback = TimelinePlayback::Stopped;
        m_parkedOn = {};
        m_distributeValue = DEFAULT_DISTRIBUTE_SECONDS;
        m_draggedKey = {};
        m_draggedRampKey = {};
        m_sentPreview = {};
    }

    void TimelinePanel::onDraw(const EditorSnapshot& snapshot) {
        parkOnSelectedKey(snapshot);
        drawPathSelector(snapshot);

        std::size_t pathIndex = 0;
        const bool hasPath = snapshot.findCameraPath(m_path, pathIndex);
        if (!hasPath) {
            stop();
            ImGui::TextDisabled("No camera path selected");
            return;
        }
        const CameraPathRow& path = snapshot.cameraPaths[pathIndex];
        advancePlayback(path, ImGui::GetIO().DeltaTime);
        drawToolbar(snapshot, path);
        drawTrack(snapshot, path);
        drawKeyMenu(snapshot);
        sendPreview();
    }

    void TimelinePanel::onClose() {
        stop();
    }

    void TimelinePanel::parkOnSelectedKey(const EditorSnapshot& snapshot) {
        if (snapshot.active == m_parkedOn) {
            return;
        }
        m_parkedOn = snapshot.active;
        std::size_t pathIndex = 0;
        std::size_t keyIndex = 0;
        if (!snapshot.findCameraPathKey(snapshot.active, pathIndex, keyIndex)) {
            return;
        }
        const CameraPathRow& path = snapshot.cameraPaths[pathIndex];
        m_path = path.entity;
        m_time = path.evaluator.getKeys()[keyIndex].time;
        m_playback = TimelinePlayback::Paused;
    }

    void TimelinePanel::drawPathSelector(const EditorSnapshot& snapshot) {
        std::size_t shownIndex = 0;
        const bool shown = snapshot.findCameraPath(m_path, shownIndex);
        const std::string preview = shown ? snapshot.cameraPaths[shownIndex].name : std::string("None");
        ImGui::SetNextItemWidth(PATH_SELECTOR_WIDTH);
        if (!ImGui::BeginCombo("##path", preview.c_str())) {
            return;
        }
        if (snapshot.cameraPaths.empty()) {
            ImGui::TextDisabled("No camera path in the scene");
        }
        for (std::size_t i = 0; i < snapshot.cameraPaths.size(); i++) {
            const CameraPathRow& row = snapshot.cameraPaths[i];
            const bool selected = row.entity == m_path;
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::Selectable(row.name.empty() ? "Unnamed path" : row.name.c_str(), selected) && !selected) {
                stop();
                m_path = row.entity;
                m_time = row.evaluator.getStartTime();
            }
            if (selected) {
                ImGui::SetItemDefaultFocus();
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }

    void TimelinePanel::drawToolbar(const EditorSnapshot& snapshot, const CameraPathRow& path) {
        const CameraPathEvaluator& evaluator = path.evaluator;

        ImGui::SameLine();
        const bool playing = m_playback == TimelinePlayback::Playing;
        if (ImGui::Button(playing ? "Pause" : "Play")) {
            if (playing) {
                m_playback = TimelinePlayback::Paused;
            } else {
                const bool atEnd = !evaluator.isLooping() && m_time >= evaluator.getEndTime();
                if (atEnd) {
                    m_time = evaluator.getStartTime();
                }
                m_playback = TimelinePlayback::Playing;
            }
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(m_playback == TimelinePlayback::Stopped);
        if (ImGui::Button("Stop")) {
            stop();
        }
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("Ends the preview, so the game view shows the camera as the scene has it.");

        ImGui::SameLine();
        bool loop = evaluator.isLooping();
        if (ImGui::Checkbox("Loop", &loop)) {
            m_commands->setField({path.entity}, componentTypeId<CameraPath>(), CAMERA_PATH_LOOP_FIELD, FieldValue{loop});
        }

        ImGui::SameLine();
        ImGui::SetNextItemWidth(TIME_INPUT_WIDTH);
        float time = m_time;
        if (ImGui::DragFloat("##time", &time, 0.01f, 0.0f, FLT_MAX, "%.2f s", ImGuiSliderFlags_AlwaysClamp)) {
            m_time = time;
            m_playback = TimelinePlayback::Paused;
        }

        // A second key at a key's time is a hard cut, and selecting a key parks the playhead exactly there.
        const bool onKey = std::ranges::any_of(evaluator.getKeys(), [&](const CameraPathEvaluator::Key& key) {
            return key.time == m_time;
        });
        const char* onKeyTooltip = "A key already sits at the playhead. Use Update to change it, or move the playhead first.";
        ImGui::SameLine();
        ImGui::BeginDisabled(onKey);
        if (ImGui::Button("Add Key")) {
            addKey(path);
        }
        ImGui::SetItemTooltip("%s", onKey ? onKeyTooltip : "Adds a key at the playhead, where the path already passes. On a path with no keys it captures the scene camera.");
        ImGui::SameLine();
        if (ImGui::Button("Capture")) {
            m_commands->addCameraPathKey(path.entity, m_time, captureSceneCamera());
        }
        ImGui::SetItemTooltip("%s", onKey ? onKeyTooltip : "Capture from Scene Camera: adds a key at the playhead with the scene view camera's position, rotation and lens.");
        ImGui::EndDisabled();

        std::size_t keyPath = 0;
        std::size_t keyIndex = 0;
        const bool keyFound = snapshot.findCameraPathKey(snapshot.active, keyPath, keyIndex);
        const bool keySelected = keyFound && snapshot.cameraPaths[keyPath].entity == path.entity;
        ImGui::SameLine();
        ImGui::BeginDisabled(!keySelected);
        if (ImGui::Button("Update")) {
            m_commands->updateCameraPathKey(snapshot.active, captureSceneCamera());
        }
        ImGui::SetItemTooltip("Update from Scene Camera: moves the selected key to the scene view camera, with its lens.");
        ImGui::SameLine();
        if (ImGui::Button("Jump to Key")) {
            jumpSceneCameraToKey(path, keyIndex);
        }
        ImGui::SetItemTooltip("Jump Scene Camera to Key: moves the scene view camera to the selected key. Double-clicking a key does it too.");
        ImGui::EndDisabled();

        ImGui::SameLine();
        ImGui::BeginDisabled(evaluator.getKeyCount() < 2);
        if (ImGui::Button("Distribute")) {
            ImGui::OpenPopup(DISTRIBUTE_POPUP);
        }
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("Distribute Times by Distance: retimes the keys so the camera moves at an even speed.");
        drawDistributePopup(path);
    }

    void TimelinePanel::drawDistributePopup(const CameraPathRow& path) {
        if (!ImGui::BeginPopup(DISTRIBUTE_POPUP)) {
            return;
        }
        if (ImGui::RadioButton("Total duration", m_distributeTiming == CameraPathTiming::TotalDuration)) {
            m_distributeTiming = CameraPathTiming::TotalDuration;
        }
        ImGui::SameLine();
        if (ImGui::RadioButton("Speed", m_distributeTiming == CameraPathTiming::Speed)) {
            m_distributeTiming = CameraPathTiming::Speed;
        }
        const char* format = m_distributeTiming == CameraPathTiming::TotalDuration ? "%.2f s" : "%.2f m/s";
        ImGui::SetNextItemWidth(DISTRIBUTE_INPUT_WIDTH);
        ImGui::DragFloat("##value", &m_distributeValue, 0.1f, 0.0f, FLT_MAX, format, ImGuiSliderFlags_AlwaysClamp);

        ImGui::BeginDisabled(m_distributeValue <= 0.0f);
        if (ImGui::Button("Apply")) {
            m_commands->distributeCameraPathTimes(path.entity, m_distributeTiming, m_distributeValue);
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    void TimelinePanel::drawTrack(const EditorSnapshot& snapshot, const CameraPathRow& path) {
        const ImGuiIO& io = ImGui::GetIO();
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const float width = std::max(ImGui::GetContentRegionAvail().x, 1.0f);
        const ImVec2 keysOrigin(origin.x, origin.y + RULER_HEIGHT);
        const ImGuiButtonFlags buttons = ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle;

        ImGui::InvisibleButton("##ruler", ImVec2(width, RULER_HEIGHT), buttons);
        const bool rulerHovered = ImGui::IsItemHovered();
        const bool rulerHeld = ImGui::IsItemActive();
        // The markers are submitted after this row and must win its hover.
        ImGui::SetNextItemAllowOverlap();
        ImGui::InvisibleButton("##keys", ImVec2(width, KEY_ROW_HEIGHT + SPEED_ROW_HEIGHT), buttons);
        const bool keysHovered = ImGui::IsItemHovered();
        const bool keysHeld = ImGui::IsItemActive();
        const ImVec2 trackEnd = ImGui::GetItemRectMax();

        if ((rulerHovered || keysHovered) && io.MouseWheel != 0.0f) {
            const float cursorTime = toTime(io.MousePos.x, origin);
            m_pixelsPerSecond = std::clamp(m_pixelsPerSecond * std::pow(ZOOM_PER_WHEEL_STEP, io.MouseWheel), MIN_PIXELS_PER_SECOND, MAX_PIXELS_PER_SECOND);
            m_viewStartTime = cursorTime - (io.MousePos.x - origin.x) / m_pixelsPerSecond;
        }
        const bool held = rulerHeld || keysHeld;
        if (held && ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
            m_viewStartTime -= io.MouseDelta.x / m_pixelsPerSecond;
        }
        m_viewStartTime = std::max(m_viewStartTime, -EDGE_MARGIN_PIXELS / m_pixelsPerSecond);
        if (held && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            m_time = std::max(toTime(io.MousePos.x, origin), 0.0f);
            m_playback = TimelinePlayback::Paused;
        }
        const ImVec2 scrollBarEnd(trackEnd.x, trackEnd.y + ImGui::GetStyle().ScrollbarSize);
        drawScrollBar(path, ImVec2(origin.x, trackEnd.y), scrollBarEnd);

        ImDrawList& drawList = *ImGui::GetWindowDrawList();
        drawList.PushClipRect(origin, trackEnd, true);
        drawList.AddRectFilled(origin, ImVec2(trackEnd.x, keysOrigin.y), ImGui::GetColorU32(ImGuiCol_FrameBg));
        drawList.AddRectFilled(keysOrigin, trackEnd, ImGui::GetColorU32(ImGuiCol_TitleBg));
        drawRuler(drawList, origin, width);
        drawSegments(drawList, path, keysOrigin);
        drawList.PopClipRect();

        std::size_t segment = 0;
        if (keysHovered && !held && findSegmentAt(path, toTime(io.MousePos.x, origin), segment)) {
            const CameraPathEvaluator::Key& key = path.evaluator.getKeys()[segment];
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                m_menuKey = key.entity;
                ImGui::OpenPopup(KEY_MENU);
            }
        }
        drawSpeedRow(path, ImVec2(keysOrigin.x, keysOrigin.y + KEY_ROW_HEIGHT), width);
        for (std::size_t key = 0; key < path.evaluator.getKeyCount(); key++) {
            drawKeyMarker(snapshot, path, key, keysOrigin, width);
        }

        drawList.PushClipRect(origin, trackEnd, true);
        drawPlayhead(drawList, origin, RULER_HEIGHT + KEY_ROW_HEIGHT + SPEED_ROW_HEIGHT);
        drawList.PopClipRect();
        // ImGui asserts when the cursor is moved past the content with no item after it, hence the Dummy.
        ImGui::SetCursorScreenPos(ImVec2(origin.x, scrollBarEnd.y));
        ImGui::Dummy(ImVec2(0.0f, 0.0f));
    }

    void TimelinePanel::drawScrollBar(const CameraPathRow& path, const ImVec2& min, const ImVec2& max) {
        const float width = max.x - min.x;
        const float margin = EDGE_MARGIN_PIXELS / m_pixelsPerSecond;
        const float firstTime = -margin;
        const float viewEndTime = m_viewStartTime + width / m_pixelsPerSecond;
        // The view may sit past the path's end, after a pan or a scrub there; the bar must still reach it.
        const float lastTime = std::max({path.evaluator.getEndTime() + margin, m_time + margin, viewEndTime});
        const auto contentPixels = static_cast<ImS64>(std::ceil((lastTime - firstTime) * m_pixelsPerSecond));
        auto scrollPixels = static_cast<ImS64>(std::round((m_viewStartTime - firstTime) * m_pixelsPerSecond));
        const bool held = ImGui::ScrollbarEx(ImRect(min, max), ImGui::GetID("##scroll"), ImGuiAxis_X, &scrollPixels, static_cast<ImS64>(width), contentPixels, ImDrawFlags_RoundCornersNone);
        if (held) {
            m_viewStartTime = firstTime + static_cast<float>(scrollPixels) / m_pixelsPerSecond;
        }
    }

    void TimelinePanel::drawRuler(ImDrawList& drawList, const ImVec2& origin, const float width) const {
        float step = RULER_STEPS.back();
        for (const float candidate: RULER_STEPS) {
            if (candidate * m_pixelsPerSecond >= MIN_LABEL_SPACING) {
                step = candidate;
                break;
            }
        }

        const ImU32 tickColor = ImGui::GetColorU32(ImGuiCol_TextDisabled);
        const ImU32 labelColor = ImGui::GetColorU32(ImGuiCol_Text);
        const float bottom = origin.y + RULER_HEIGHT;
        const float endTime = toTime(origin.x + width, origin);
        const auto firstStep = static_cast<std::int64_t>(std::ceil(std::max(m_viewStartTime, 0.0f) / step));
        for (std::int64_t i = firstStep; static_cast<float>(i) * step <= endTime; i++) {
            const float time = static_cast<float>(i) * step;
            const float x = toX(time, origin);
            drawList.AddLine(ImVec2(x, bottom - TICK_HEIGHT), ImVec2(x, bottom), tickColor);
            const std::string label = std::format("{0:g}", time);
            drawList.AddText(ImVec2(x + 2.0f, origin.y + 1.0f), labelColor, label.c_str());
        }
        drawList.AddLine(ImVec2(origin.x, bottom), ImVec2(origin.x + width, bottom), tickColor);
    }

    void TimelinePanel::drawPlayhead(ImDrawList& drawList, const ImVec2& origin, const float height) const {
        const bool previewing = m_playback != TimelinePlayback::Stopped;
        const ImU32 color = ImGui::GetColorU32(previewing ? ImGuiCol_PlotLinesHovered : ImGuiCol_TextDisabled);
        const float x = toX(m_time, origin);
        drawList.AddLine(ImVec2(x, origin.y), ImVec2(x, origin.y + height), color, 2.0f);
        drawList.AddTriangleFilled(ImVec2(x - PLAYHEAD_HANDLE_SIZE, origin.y), ImVec2(x + PLAYHEAD_HANDLE_SIZE, origin.y), ImVec2(x, origin.y + PLAYHEAD_HANDLE_SIZE * 1.5f), color);
    }

    void TimelinePanel::drawSegments(ImDrawList& drawList, const CameraPathRow& path, const ImVec2& origin) const {
        const std::span<const CameraPathEvaluator::Key> keys = path.evaluator.getKeys();
        const float y = origin.y + KEY_ROW_HEIGHT * 0.5f;
        const ImU32 color = ImGui::GetColorU32(ImGuiCol_TextDisabled);
        for (std::size_t i = 0; i + 1 < keys.size(); i++) {
            if (path.evaluator.breaksAfter(i)) {
                continue;
            }
            drawList.AddLine(ImVec2(toX(keys[i].time, origin), y), ImVec2(toX(keys[i + 1].time, origin), y), color, 2.0f);
        }
    }

    void TimelinePanel::drawSpeedRow(const CameraPathRow& path, const ImVec2& origin, const float width) {
        const std::span<const CameraPathEvaluator::Key> keys = path.evaluator.getKeys();
        ImDrawList& drawList = *ImGui::GetWindowDrawList();
        const float bottom = origin.y + SPEED_ROW_HEIGHT - SPEED_BAR_PADDING;
        const float fullHeight = SPEED_ROW_HEIGHT - 2.0f * SPEED_BAR_PADDING;
        const ImU32 fill = ImGui::GetColorU32(ImGuiCol_Button);
        const ImU32 line = ImGui::GetColorU32(ImGuiCol_CheckMark);
        for (std::size_t i = 0; i + 1 < keys.size(); i++) {
            if (path.evaluator.breaksAfter(i)) {
                continue;
            }
            const float left = toX(keys[i].time, origin);
            const float right = toX(keys[i + 1].time, origin);
            if (right < origin.x || left > origin.x + width) {
                continue;
            }
            const float keyAmount = m_draggedRamp == SegmentRamp::SpeedUp ? keys[i].speedUp : keys[i].slowDown;
            if (m_rampSent && m_draggedRampKey == keys[i].entity && std::abs(keyAmount - m_draggedAmount) < RAMP_MATCH_MARGIN) {
                m_draggedRampKey = {};
                m_rampSent = false;
            }
            float speedUp = 0.0f;
            float slowDown = 0.0f;
            getShownRamps(path, i, speedUp, slowDown);
            const float segmentWidth = right - left;
            const float top = bottom - fullHeight * CameraPathEvaluator::getTopSpeed(speedUp, slowDown) / MAX_TOP_SPEED;
            const float rampEnd = left + speedUp * segmentWidth;
            const float rampStart = right - slowDown * segmentWidth;
            const std::array<ImVec2, 4> shape = {ImVec2(left, bottom), ImVec2(rampEnd, top), ImVec2(rampStart, top), ImVec2(right, bottom)};

            drawList.PushClipRect(origin, ImVec2(origin.x + width, origin.y + SPEED_ROW_HEIGHT), true);
            drawList.AddQuadFilled(shape[0], shape[1], shape[2], shape[3], fill);
            drawList.AddPolyline(shape.data(), static_cast<int>(shape.size()), line, 1.5f);
            drawList.PopClipRect();
            if (segmentWidth < MIN_RAMP_SEGMENT_WIDTH) {
                continue;
            }
            // Held inside the segment and apart, so a handle never covers its neighbour's or the next segment's.
            const float upX = std::clamp(rampEnd, left + RAMP_HANDLE_RADIUS, right - 3.0f * RAMP_HANDLE_RADIUS);
            const float downX = std::clamp(rampStart, upX + 2.0f * RAMP_HANDLE_RADIUS, right - RAMP_HANDLE_RADIUS);
            ImGui::PushID(static_cast<int>(i));
            for (const SegmentRamp ramp: {SegmentRamp::SpeedUp, SegmentRamp::SlowDown}) {
                const float x = ramp == SegmentRamp::SpeedUp ? upX : downX;
                const bool held = m_draggedRampKey == keys[i].entity && m_draggedRamp == ramp;
                const bool visible = x >= origin.x && x <= origin.x + width;
                // A held handle stays submitted when the view moves it out of the track, or ImGui would drop the drag.
                if (visible || held) {
                    drawRampHandle(path, i, ramp, ImVec2(std::clamp(x, origin.x, origin.x + width), top), segmentWidth);
                }
            }
            ImGui::PopID();
        }
    }

    void TimelinePanel::drawRampHandle(const CameraPathRow& path, const std::size_t segment, const SegmentRamp ramp, const ImVec2& centre, const float segmentWidth) {
        const std::span<const CameraPathEvaluator::Key> keys = path.evaluator.getKeys();
        const CameraPathEvaluator::Key& key = keys[segment];
        const bool speedsUp = ramp == SegmentRamp::SpeedUp;
        const float amount = speedsUp ? key.speedUp : key.slowDown;
        const float other = speedsUp ? key.slowDown : key.speedUp;

        ImGui::SetCursorScreenPos(ImVec2(centre.x - RAMP_HANDLE_RADIUS, centre.y - RAMP_HANDLE_RADIUS));
        ImGui::InvisibleButton(speedsUp ? "##speedUp" : "##slowDown", ImVec2(RAMP_HANDLE_RADIUS * 2.0f, RAMP_HANDLE_RADIUS * 2.0f));
        const bool hovered = ImGui::IsItemHovered();
        const bool active = ImGui::IsItemActive();
        if (ImGui::IsItemActivated()) {
            m_draggedRampKey = key.entity;
            m_draggedRamp = ramp;
            m_draggedAmount = amount;
            m_rampSent = false;
        }
        if (active && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
            const float moved = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left).x / segmentWidth;
            m_draggedAmount = std::clamp(speedsUp ? amount + moved : amount - moved, 0.0f, 1.0f - other);
        }
        if (ImGui::IsItemDeactivated()) {
            const bool changed = m_draggedAmount != amount;
            const std::error_code submitError = changed ? m_commands->setCameraPathRamps(key.entity, speedsUp ? m_draggedAmount : other, speedsUp ? other : m_draggedAmount) : std::error_code{};
            m_rampSent = changed && !submitError;
            if (!m_rampSent) {
                m_draggedRampKey = {};
            }
        }

        if (hovered || active) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
            float speedUp = 0.0f;
            float slowDown = 0.0f;
            getShownRamps(path, segment, speedUp, slowDown);
            const float shown = speedsUp ? speedUp : slowDown;
            const float seconds = shown * (keys[segment + 1].time - key.time);
            ImGui::SetTooltip("%s for %.2f s (%.0f%%)\nTop speed: %.2fx the average", speedsUp ? "Speeds up" : "Slows down", seconds, shown * 100.0f, CameraPathEvaluator::getTopSpeed(speedUp, slowDown));
        }
        ImDrawList& drawList = *ImGui::GetWindowDrawList();
        drawList.AddCircleFilled(centre, RAMP_HANDLE_RADIUS, ImGui::GetColorU32(hovered || active ? ImGuiCol_ButtonHovered : ImGuiCol_CheckMark));
        drawList.AddCircle(centre, RAMP_HANDLE_RADIUS, ImGui::GetColorU32(ImGuiCol_Text));
    }

    void TimelinePanel::getShownRamps(const CameraPathRow& path, const std::size_t segment, float& speedUp, float& slowDown) const {
        const CameraPathEvaluator::Key& key = path.evaluator.getKeys()[segment];
        speedUp = key.speedUp;
        slowDown = key.slowDown;
        if (key.entity != m_draggedRampKey) {
            return;
        }
        if (m_draggedRamp == SegmentRamp::SpeedUp) {
            speedUp = m_draggedAmount;
        } else {
            slowDown = m_draggedAmount;
        }
    }

    bool TimelinePanel::findSegmentAt(const CameraPathRow& path, const float time, std::size_t& out) const {
        const std::span<const CameraPathEvaluator::Key> keys = path.evaluator.getKeys();
        for (std::size_t i = 0; i + 1 < keys.size(); i++) {
            if (time >= keys[i].time && time < keys[i + 1].time) {
                out = i;
                return true;
            }
        }
        return false;
    }

    void TimelinePanel::drawKeyMarker(const EditorSnapshot& snapshot, const CameraPathRow& path, const std::size_t key, const ImVec2& origin, const float width) {
        const CameraPathEvaluator::Key& value = path.evaluator.getKeys()[key];
        const bool tracked = value.entity == m_draggedKey;
        if (tracked && m_dragSent && value.time == m_dragTime) {
            m_draggedKey = {};
            m_dragSent = false;
        }
        const bool held = value.entity == m_draggedKey;
        const float time = held ? m_dragTime : value.time;
        float x = toX(time, origin);
        const bool outside = x < origin.x - MARKER_RADIUS || x > origin.x + width + MARKER_RADIUS;
        if (outside && !held) {
            return;
        }
        x = std::clamp(x, origin.x, origin.x + width);
        const ImVec2 centre(x, origin.y + KEY_ROW_HEIGHT * 0.5f);

        ImGui::PushID(static_cast<int>(key));
        ImGui::SetCursorScreenPos(ImVec2(centre.x - MARKER_RADIUS, centre.y - MARKER_RADIUS));
        ImGui::InvisibleButton("##key", ImVec2(MARKER_RADIUS * 2.0f, MARKER_RADIUS * 2.0f));
        const bool hovered = ImGui::IsItemHovered();
        if (ImGui::IsItemActivated()) {
            m_draggedKey = value.entity;
            m_dragTime = value.time;
            m_dragSent = false;
            if (snapshot.active != value.entity) {
                m_hierarchy->selectOnly(value.entity);
            }
        }
        if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
            m_dragTime = std::max(value.time + ImGui::GetMouseDragDelta(ImGuiMouseButton_Left).x / m_pixelsPerSecond, 0.0f);
        }
        if (ImGui::IsItemDeactivated()) {
            const bool moved = m_dragTime != value.time;
            const std::error_code submitError = moved ? m_commands->setField({value.entity}, componentTypeId<CameraPathKey>(), CAMERA_PATH_KEY_TIME_FIELD, FieldValue{m_dragTime}) : std::error_code{};
            m_dragSent = moved && !submitError;
            if (!m_dragSent) {
                m_draggedKey = {};
            }
        }
        if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            jumpSceneCameraToKey(path, key);
        }
        const bool openMenu = ImGui::IsItemClicked(ImGuiMouseButton_Right);
        const std::string speed = value.interpolation == CameraPathInterpolation::Step ? std::string() : ", " + describeRamps(value.speedUp, value.slowDown);
        ImGui::SetItemTooltip("%.2f s, %s%s", time, getInterpolationName(value.interpolation), speed.c_str());
        ImGui::PopID();
        // Outside the pushed id, so the popup id matches the one drawKeyMenu begins.
        if (openMenu) {
            m_menuKey = value.entity;
            ImGui::OpenPopup(KEY_MENU);
        }

        const bool selected = std::ranges::find(snapshot.selection, value.entity) != snapshot.selection.end();
        ImGuiCol colorIndex = ImGuiCol_Text;
        if (selected) {
            colorIndex = ImGuiCol_CheckMark;
        } else if (hovered) {
            colorIndex = ImGuiCol_ButtonHovered;
        }
        const ImU32 color = ImGui::GetColorU32(colorIndex);
        ImDrawList& drawList = *ImGui::GetWindowDrawList();
        switch (value.interpolation) {
            case CameraPathInterpolation::Smooth:
                drawList.AddCircleFilled(centre, MARKER_RADIUS, color);
                break;
            case CameraPathInterpolation::Linear:
                drawList.AddQuadFilled(ImVec2(centre.x, centre.y - MARKER_RADIUS), ImVec2(centre.x + MARKER_RADIUS, centre.y), ImVec2(centre.x, centre.y + MARKER_RADIUS), ImVec2(centre.x - MARKER_RADIUS, centre.y), color);
                break;
            case CameraPathInterpolation::Step: {
                const float half = MARKER_RADIUS * 0.8f;
                drawList.AddRectFilled(ImVec2(centre.x - half, centre.y - half), ImVec2(centre.x + half, centre.y + half), color);
                break;
            }
        }
    }

    void TimelinePanel::drawKeyMenu(const EditorSnapshot& snapshot) {
        if (!ImGui::BeginPopup(KEY_MENU)) {
            return;
        }
        std::size_t pathIndex = 0;
        std::size_t keyIndex = 0;
        const bool found = snapshot.findCameraPathKey(m_menuKey, pathIndex, keyIndex);
        if (!found) {
            ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
            return;
        }
        const CameraPathEvaluator::Key& key = snapshot.cameraPaths[pathIndex].evaluator.getKeys()[keyIndex];
        ImGui::TextDisabled("Path to the next key");
        for (const CameraPathInterpolation interpolation: INTERPOLATIONS) {
            const bool chosen = interpolation == key.interpolation;
            if (ImGui::MenuItem(getInterpolationName(interpolation), nullptr, chosen) && !chosen) {
                m_commands->setField({m_menuKey}, componentTypeId<CameraPathKey>(), CAMERA_PATH_KEY_INTERPOLATION_FIELD, FieldValue{static_cast<std::uint8_t>(interpolation)});
            }
        }
        ImGui::Separator();
        ImGui::TextDisabled("Speed to the next key");
        ImGui::BeginDisabled(key.interpolation == CameraPathInterpolation::Step);
        for (const RampPreset& preset: RAMP_PRESETS) {
            const bool chosen = describeRamps(key.speedUp, key.slowDown) == preset.name;
            if (ImGui::MenuItem(preset.name, nullptr, chosen) && !chosen) {
                m_commands->setCameraPathRamps(m_menuKey, preset.speedUp, preset.slowDown);
            }
        }
        ImGui::EndDisabled();
        ImGui::EndPopup();
    }

    void TimelinePanel::advancePlayback(const CameraPathRow& path, const float deltaTime) {
        if (m_playback != TimelinePlayback::Playing) {
            return;
        }
        const CameraPathEvaluator& evaluator = path.evaluator;
        const float end = evaluator.getEndTime();
        m_time += std::max(deltaTime, 0.0f);
        if (m_time < end) {
            return;
        }
        if (evaluator.isLooping() && end > evaluator.getStartTime()) {
            m_time = evaluator.toPathTime(m_time);
            return;
        }
        m_time = end;
        m_playback = TimelinePlayback::Paused;
    }

    void TimelinePanel::addKey(const CameraPathRow& path) {
        CameraPathSample pose;
        if (!path.evaluator.evaluate(m_time, pose)) {
            pose = captureSceneCamera();
        }
        m_commands->addCameraPathKey(path.entity, m_time, pose);
    }

    void TimelinePanel::jumpSceneCameraToKey(const CameraPathRow& path, const std::size_t key) {
        const std::span<const CameraPathEvaluator::Key> keys = path.evaluator.getKeys();
        if (key >= keys.size()) {
            return;
        }
        const CameraPathEvaluator::Key& target = keys[key];
        m_sceneCamera->setPose(target.position, path.evaluator.getKeyRotation(target), target.verticalFieldOfView, target.exposure);
    }

    void TimelinePanel::stop() {
        m_playback = TimelinePlayback::Stopped;
        sendPreview();
    }

    void TimelinePanel::sendPreview() {
        CameraPathPreview preview;
        preview.active = m_playback != TimelinePlayback::Stopped && m_path.valid();
        preview.path = preview.active ? m_path : Entity{};
        preview.time = preview.active ? m_time : 0.0f;
        const bool unchanged = preview.active == m_sentPreview.active && preview.path == m_sentPreview.path && preview.time == m_sentPreview.time;
        if (unchanged) {
            return;
        }
        const std::error_code submitError = m_commands->setCameraPathPreview(preview);
        if (!submitError) {
            m_sentPreview = preview;
        }
    }

    float TimelinePanel::toTime(const float x, const ImVec2& origin) const {
        return m_viewStartTime + (x - origin.x) / m_pixelsPerSecond;
    }

    float TimelinePanel::toX(const float time, const ImVec2& origin) const {
        return origin.x + (time - m_viewStartTime) * m_pixelsPerSecond;
    }

    CameraPathSample TimelinePanel::captureSceneCamera() const {
        CameraPathSample pose;
        pose.position = m_sceneCamera->getPosition();
        pose.rotation = m_sceneCamera->getRotation();
        pose.verticalFieldOfView = m_sceneCamera->getSettings().verticalFieldOfView;
        pose.exposure = m_sceneCamera->getSettings().exposure;
        return pose;
    }

    const char* TimelinePanel::getInterpolationName(const CameraPathInterpolation interpolation) {
        // The names are string literals, so data() ends in a null.
        return CAMERA_PATH_INTERPOLATION_NAMES[static_cast<std::size_t>(interpolation)].data();
    }

    std::string TimelinePanel::describeRamps(const float speedUp, const float slowDown) {
        for (const RampPreset& preset: RAMP_PRESETS) {
            if (std::abs(speedUp - preset.speedUp) < RAMP_MATCH_MARGIN && std::abs(slowDown - preset.slowDown) < RAMP_MATCH_MARGIN) {
                return preset.name;
            }
        }
        return std::format("speeds up for {0:.0f}%, slows down for {1:.0f}%", speedUp * 100.0f, slowDown * 100.0f);
    }
}
