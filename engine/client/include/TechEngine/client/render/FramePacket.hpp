#pragma once

#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/base/time/Clock.hpp>
#include <TechEngine/core/components/Camera.hpp>
#include <TechEngine/core/components/light/DirectionalLight.hpp>
#include <TechEngine/core/components/light/PointLight.hpp>
#include <TechEngine/core/components/light/SkyLight.hpp>
#include <TechEngine/core/components/light/SpotLight.hpp>
#include <TechEngine/core/resources/ResourceHandle.hpp>
#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/platform/input/InputBuffer.hpp>

#include <array>
#include <cstdint>
#include <vector>

namespace TechEngine {
    struct Material;
    struct Mesh;

    struct PacketCamera {
        Mat4 world = Mat4(1.0f);
        Camera settings;
    };

    struct PacketSceneCamera {
        Entity entity;
        PacketCamera camera;
    };

    template<typename Light>
    struct PacketLight {
        Entity entity;
        Mat4 world = Mat4(1.0f);
        Light light;
    };

    struct PacketInstance {
        Entity entity;
        Mat4 world = Mat4(1.0f);
        ResourceHandle<Mesh> mesh;
        std::uint32_t firstMaterial = 0;
        std::uint32_t materialCount = 0;
    };

    struct FramePacket {
        std::array<float, 4> clearColor{};
        std::uint64_t tick = 0;
        Clock::TimePoint tickTime{};
        double fixedDeltaTime = 1.0 / 60.0;
        std::uint64_t timeline = 0;
        std::uint64_t sequence = 0;
        InputState input;
        bool hasMainCamera = false;
        // An index into cameras, read only when hasMainCamera is set.
        std::uint32_t mainCamera = 0;
        std::vector<PacketSceneCamera> cameras;
        bool hasSun = false;
        // An index into directionalLights, read only when hasSun is set.
        std::uint32_t sunIndex = 0;
        std::vector<PacketLight<DirectionalLight>> directionalLights;
        std::vector<PacketLight<PointLight>> pointLights;
        std::vector<PacketLight<SpotLight>> spotLights;
        bool hasSkyLight = false;
        // Read only when hasSkyLight is set.
        SkyLight skyLight;
        std::vector<PacketInstance> instances;
        std::vector<ResourceHandle<Material>> materials;
    };
}
