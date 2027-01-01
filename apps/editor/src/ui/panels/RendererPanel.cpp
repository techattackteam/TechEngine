#include <TechEngine/client/render/LightCountRamp.hpp>

#include <edit/snapshot/EditorSnapshot.hpp>
#include <ui/panels/RendererPanel.hpp>

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <span>
#include <string>
#include <string_view>

namespace TechEngine {
    static constexpr double STATS_REFRESH_SECONDS = 0.25;

    RendererPanel::RendererPanel(SceneViewOptions& sceneViewOptions, const RenderTiming& renderTiming) : Panel("Renderer"), m_sceneViewOptions(&sceneViewOptions), m_renderTiming(&renderTiming) {
    }

    bool RendererPanel::getStatsRefresh(double& seconds) const {
        if (!m_showingStats) {
            return false;
        }
        seconds = std::max(m_nextRefreshTime - ImGui::GetTime(), 0.0);
        return true;
    }

    const RenderTiming& RendererPanel::getShownTiming() const {
        return m_shownTiming;
    }

    void RendererPanel::onDraw(const EditorSnapshot& snapshot) {
        drawSettingsSection(snapshot);
        drawDebugSection(snapshot);
    }

    void RendererPanel::drawSettingsSection(const EditorSnapshot& snapshot) {
        if (!ImGui::CollapsingHeader("Settings", ImGuiTreeNodeFlags_DefaultOpen)) {
            return;
        }
        if (snapshot.hasRendererSettings) {
            const std::string_view tonemap = TONEMAP_NAMES[static_cast<std::size_t>(snapshot.rendererTonemap)];
            const std::string_view antiAliasing = ANTI_ALIASING_NAMES[static_cast<std::size_t>(snapshot.rendererAntiAliasing)];
            ImGui::Text("Tonemap: %.*s", static_cast<int>(tonemap.size()), tonemap.data());
            ImGui::Text("Anti-aliasing: %.*s", static_cast<int>(antiAliasing.size()), antiAliasing.data());
        } else {
            ImGui::TextDisabled("No renderer settings are loaded");
        }
    }

    void RendererPanel::drawDebugSection(const EditorSnapshot& snapshot) {
        m_showingStats = false;
        if (!ImGui::CollapsingHeader("Debug", ImGuiTreeNodeFlags_DefaultOpen)) {
            return;
        }
        int selected = static_cast<int>(m_sceneViewOptions->viewMode);
        if (ImGui::Combo("Scene view mode", &selected, "Lit\0Unlit\0Wireframe\0Normals\0Roughness\0Metallic\0Occlusion\0Depth\0Tile lights\0Depth bin lights\0Shaded lights\0")) {
            m_sceneViewOptions->viewMode = static_cast<ViewMode>(selected);
        }
        const ViewMode mode = m_sceneViewOptions->viewMode;
        if (mode == ViewMode::TileLights || mode == ViewMode::DepthBinLights || mode == ViewMode::ShadedLights) {
            drawLightCountRamp();
        }
        // With no settings loaded, render falls back to PBR Neutral, the Tonemap default.
        const Tonemap projectTonemap = snapshot.hasRendererSettings ? snapshot.rendererTonemap : Tonemap{};
        const Tonemap shownTonemap = m_sceneViewOptions->overridesTonemap ? m_sceneViewOptions->tonemap : projectTonemap;
        std::size_t pickedTonemap = 0;
        if (drawPreviewCombo("Scene view tonemap (preview)", TONEMAP_NAMES, static_cast<std::size_t>(shownTonemap), pickedTonemap)) {
            m_sceneViewOptions->tonemap = static_cast<Tonemap>(pickedTonemap);
            m_sceneViewOptions->overridesTonemap = m_sceneViewOptions->tonemap != projectTonemap;
        }
        // With no settings loaded, render falls back to MSAA 4x, but AntiAliasing{} is Off.
        const AntiAliasing projectAntiAliasing = snapshot.hasRendererSettings ? snapshot.rendererAntiAliasing : AntiAliasing::Msaa4x;
        const AntiAliasing shownAntiAliasing = m_sceneViewOptions->overridesAntiAliasing ? m_sceneViewOptions->antiAliasing : projectAntiAliasing;
        std::size_t pickedAntiAliasing = 0;
        if (drawPreviewCombo("Scene view anti-aliasing (preview)", ANTI_ALIASING_NAMES, static_cast<std::size_t>(shownAntiAliasing), pickedAntiAliasing)) {
            m_sceneViewOptions->antiAliasing = static_cast<AntiAliasing>(pickedAntiAliasing);
            m_sceneViewOptions->overridesAntiAliasing = m_sceneViewOptions->antiAliasing != projectAntiAliasing;
        }
        ImGui::Text("Scene view exposure: EV100 %.1f (%s)", snapshot.getSceneViewExposure(), snapshot.hasMainCamera ? "main camera" : "no main camera, default");
        drawStats();
    }

    bool RendererPanel::drawPreviewCombo(const char* label, const std::span<const std::string_view> names, const std::size_t shown, std::size_t& picked) {
        const std::string preview(names[shown]);
        if (!ImGui::BeginCombo(label, preview.c_str())) {
            return false;
        }
        bool changed = false;
        for (std::size_t i = 0; i < names.size(); i++) {
            const std::string name(names[i]);
            if (ImGui::Selectable(name.c_str(), i == shown)) {
                picked = i;
                changed = true;
            }
        }
        ImGui::EndCombo();
        return changed;
    }

    void RendererPanel::drawLightCountRamp() {
        constexpr std::size_t LAST_STOP = LIGHT_COUNT_RAMP.size() - 1;
        const auto colorOf = [](const std::size_t stop) {
            const std::array<float, 3>& color = LIGHT_COUNT_RAMP[stop];
            return ImGui::GetColorU32(ImVec4(color[0], color[1], color[2], 1.0f));
        };
        const auto labelOf = [](const std::size_t stop) {
            const float heat = static_cast<float>(stop) / static_cast<float>(LAST_STOP);
            return std::to_string(std::lround(std::pow(1.0f + LIGHT_COUNT_RAMP_MAX, heat) - 1.0f));
        };

        const ImVec2 barMin = ImGui::GetCursorScreenPos();
        const ImVec2 barSize(ImGui::CalcItemWidth(), ImGui::GetFrameHeight());
        const float stopWidth = barSize.x / static_cast<float>(LAST_STOP);
        ImGui::Dummy(barSize);
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        for (std::size_t i = 0; i < LAST_STOP; i++) {
            const float left = barMin.x + stopWidth * static_cast<float>(i);
            const ImU32 leftColor = colorOf(i);
            const ImU32 rightColor = colorOf(i + 1);
            drawList->AddRectFilledMultiColor(ImVec2(left, barMin.y), ImVec2(left + stopWidth, barMin.y + barSize.y), leftColor, rightColor, rightColor, leftColor);
        }

        const float labelY = ImGui::GetCursorScreenPos().y;
        const float gap = ImGui::GetStyle().ItemInnerSpacing.x;
        const float lastLabelX = barMin.x + barSize.x - ImGui::CalcTextSize(labelOf(LAST_STOP).c_str()).x;
        float nextFreeX = barMin.x;
        for (std::size_t i = 0; i < LAST_STOP; i++) {
            const std::string label = labelOf(i);
            const float labelWidth = ImGui::CalcTextSize(label.c_str()).x;
            const float labelX = std::max(barMin.x + stopWidth * static_cast<float>(i) - labelWidth * 0.5f, barMin.x);
            if (labelX < nextFreeX || labelX + labelWidth + gap > lastLabelX) {
                continue;
            }
            ImGui::SetCursorScreenPos(ImVec2(labelX, labelY));
            ImGui::TextUnformatted(label.c_str());
            nextFreeX = labelX + labelWidth + gap;
        }
        ImGui::SetCursorScreenPos(ImVec2(lastLabelX, labelY));
        ImGui::TextUnformatted(labelOf(LAST_STOP).c_str());
    }

    void RendererPanel::drawStats() {
        m_showingStats = true;
        const double now = ImGui::GetTime();
        if (now >= m_nextRefreshTime) {
            m_shownTiming = *m_renderTiming;
            m_nextRefreshTime = now + STATS_REFRESH_SECONDS;
        }
        const RenderStats& stats = m_shownTiming.stats;
        ImGui::SeparatorText("Stats");
        ImGui::Text("%.0f FPS, %.2f ms a frame", m_shownTiming.framesPerSecond, m_shownTiming.frameInterval * 1000.0);
        ImGui::Text("Views drawn: %u", stats.views);
        ImGui::Text("Draw commands per view: %u", stats.drawCommands);
        ImGui::Text("Instances per view: %u", stats.instances);
        ImGui::Text("Triangles per view: %llu", static_cast<unsigned long long>(stats.triangles));
        ImGui::Text("Lights: %u", stats.lights);
    }
}
