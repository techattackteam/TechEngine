#include <edit/snapshot/EditorSnapshot.hpp>
#include <ui/panels/RendererPanel.hpp>

#include <imgui.h>

#include <algorithm>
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
        if (ImGui::Combo("Scene view mode", &selected, "Lit\0Unlit\0Wireframe\0Normals\0Roughness\0Metallic\0Occlusion\0Depth\0")) {
            m_sceneViewOptions->viewMode = static_cast<ViewMode>(selected);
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
        ImGui::Checkbox("Depth pre-pass", &m_sceneViewOptions->drawDepthPrePass);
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
