#pragma once

#include <TechEngine/core/scene/Entity.hpp>

#include <cstddef>
#include <vector>

namespace TechEngine {
    class Scene;
    struct FramePacket;

    template<typename Light>
    struct PacketLight;

    inline constexpr std::size_t CAMERA_PATH_CURVE_SUBDIVISIONS = 16;

    struct CameraPathPreview {
        bool active = false;
        Entity path;
        float time = 0.0f;
    };

    struct FrameExtractionOptions {
        bool extractsCameraPaths = false;
        CameraPathPreview preview;
    };

    class FrameExtraction {
    public:
        // Writes the scene's half of the packet: its instances, their materials, its cameras, its lights and, when asked,
        // its camera paths. The timing fields, the sequence and the input stay the caller's.
        static void extractFramePacket(const Scene& scene, const FrameExtractionOptions& options, bool& warnedNoCamera, FramePacket& out);

    private:
        static void extractCameras(const Scene& scene, bool& warnedNoCamera, FramePacket& out);

        static void applyCameraPathPreview(const Scene& scene, const CameraPathPreview& preview, bool& warnedNoCamera, FramePacket& out);

        template<typename Light>
        static void extractLights(const Scene& scene, std::vector<PacketLight<Light>>& out);

        static void extractSun(const Scene& scene, FramePacket& out);

        static void extractSkyLight(const Scene& scene, FramePacket& out);

        static void extractInstances(const Scene& scene, FramePacket& out);

        static void extractCameraPaths(const Scene& scene, bool extracts, FramePacket& out);
    };
}
