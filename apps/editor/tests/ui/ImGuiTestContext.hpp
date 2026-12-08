#pragma once

#include <imgui.h>

namespace TechEngineTests {
    inline constexpr float IMGUI_TEST_FRAME = 1.0f / 60.0f;

    struct ImGuiTestContext {
        ImGuiContext* previous = nullptr;
        ImGuiContext* context = nullptr;

        ImGuiTestContext() {
            previous = ImGui::GetCurrentContext();
            context = ImGui::CreateContext();
            // CreateContext leaves an earlier context current.
            ImGui::SetCurrentContext(context);
            ImGuiIO& io = ImGui::GetIO();
            io.IniFilename = nullptr;
            io.DisplaySize = ImVec2(1024.0f, 768.0f);
            io.DeltaTime = IMGUI_TEST_FRAME;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
        }

        ~ImGuiTestContext() {
            ImGui::DestroyContext(context);
            ImGui::SetCurrentContext(previous);
        }

        ImGuiTestContext(const ImGuiTestContext&) = delete;
        ImGuiTestContext& operator=(const ImGuiTestContext&) = delete;
    };

    // Sets each modifier to whether the chord holds it, so a release lifts them all.
    inline void addChordEvents(ImGuiIO& io, const ImGuiKeyChord chord, const bool down) {
        const ImGuiKeyChord mods = chord & ImGuiMod_Mask_;
        io.AddKeyEvent(ImGuiMod_Ctrl, down && (mods & ImGuiMod_Ctrl) != 0);
        io.AddKeyEvent(ImGuiMod_Shift, down && (mods & ImGuiMod_Shift) != 0);
        io.AddKeyEvent(ImGuiMod_Alt, down && (mods & ImGuiMod_Alt) != 0);
        io.AddKeyEvent(static_cast<ImGuiKey>(chord & ~ImGuiMod_Mask_), down);
    }
}
