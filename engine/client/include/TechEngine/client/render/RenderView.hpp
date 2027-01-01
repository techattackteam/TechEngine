#pragma once

#include <TechEngine/client/render/FramePacket.hpp>
#include <TechEngine/core/renderer/AntiAliasing.hpp>
#include <TechEngine/core/renderer/Tonemap.hpp>

#include <cstdint>
#include <vector>

namespace TechEngine {
    inline constexpr std::uint64_t VIEW_TEXTURE_TOKEN_BIT = std::uint64_t{1} << 63;

    enum class ViewCameraSource : std::uint8_t { MainCamera, Pose };

    // The forward shaders compare these values as numbers, in engine/assets/client/shaders/forward/ForwardCommon.glsl; change both together.
    enum class ViewMode : std::uint8_t { Lit, Unlit, Wireframe, Normals, Roughness, Metallic, Occlusion, Depth, TileLights, DepthBinLights, ShadedLights };

    struct ViewRequest {
        // Carries VIEW_TEXTURE_TOKEN_BIT; main passes it to ImGui::Image as the view's texture.
        std::uint64_t token = 0;
        int width = 0;
        int height = 0;
        bool visible = false;
        ViewCameraSource cameraSource = ViewCameraSource::MainCamera;
        // Read only when cameraSource is Pose.
        PacketCamera pose;
        bool drawShapes = false;
        bool drawGrid = false;
        ViewMode viewMode = ViewMode::Lit;
        bool overridesTonemap = false;
        Tonemap tonemap = Tonemap::PbrNeutral;
        bool overridesAntiAliasing = false;
        AntiAliasing antiAliasing = AntiAliasing::Msaa4x;
        // Whose visualizers the shape pass draws brighter.
        std::vector<Entity> selection;
    };
}
