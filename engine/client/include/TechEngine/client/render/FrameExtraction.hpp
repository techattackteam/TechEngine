#pragma once

#include <vector>

namespace TechEngine {
    class Scene;
    struct FramePacket;

    template<typename Light>
    struct PacketLight;

    class FrameExtraction {
    public:
        // Writes the scene's half of the packet: its instances, their materials, its cameras and its
        // lights. The timing fields, the sequence and the input stay the caller's.
        static void extractFramePacket(const Scene& scene, bool& warnedNoCamera, FramePacket& out);

    private:
        static void extractCameras(const Scene& scene, bool& warnedNoCamera, FramePacket& out);

        template<typename Light>
        static void extractLights(const Scene& scene, std::vector<PacketLight<Light>>& out);

        // After the directional lights, because the sun is an index into them.
        static void extractSun(const Scene& scene, FramePacket& out);

        static void extractInstances(const Scene& scene, FramePacket& out);
    };
}
