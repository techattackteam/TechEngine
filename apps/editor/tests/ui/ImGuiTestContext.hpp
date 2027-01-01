#pragma once

#include <imgui.h>
#include <imgui_internal.h>

#include <functional>
#include <string_view>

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

    inline const ImGuiWindow* findChildWindow(const std::string_view name) {
        for (const ImGuiWindow* window: ImGui::GetCurrentContext()->Windows) {
            if (std::string_view(window->Name).find(name) != std::string_view::npos) {
                return window;
            }
        }
        return nullptr;
    }

    // ImGui applies one change of each kind per frame, so the move, the press and the release each get a frame.
    inline void clickAt(const ImVec2 position, const ImGuiMouseButton button, const std::function<void()>& frame) {
        ImGui::GetIO().AddMousePosEvent(position.x, position.y);
        frame();
        ImGui::GetIO().AddMouseButtonEvent(button, true);
        frame();
        ImGui::GetIO().AddMouseButtonEvent(button, false);
        frame();
    }
}
