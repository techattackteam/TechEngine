#pragma once

#include <TechEngine/client/render/RenderView.hpp>
#include <TechEngine/core/renderer/AntiAliasing.hpp>
#include <TechEngine/core/renderer/Tonemap.hpp>

namespace TechEngine {
    // The Renderer panel's Debug section sets them and the scene view's record carries them. Nothing saves them.
    struct SceneViewOptions {
        ViewMode viewMode = ViewMode::Lit;
        bool overridesTonemap = false;
        Tonemap tonemap = Tonemap::PbrNeutral;
        bool overridesAntiAliasing = false;
        AntiAliasing antiAliasing = AntiAliasing::Msaa4x;
        bool drawDepthPrePass = true;
    };
}
