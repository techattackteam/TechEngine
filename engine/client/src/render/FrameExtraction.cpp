#include <TechEngine/client/render/FrameExtraction.hpp>
#include <TechEngine/client/render/FramePacket.hpp>
#include <TechEngine/core/components/Camera.hpp>
#include <TechEngine/core/components/MeshRenderer.hpp>
#include <TechEngine/core/components/Transform.hpp>
#include <TechEngine/core/components/light/DirectionalLight.hpp>
#include <TechEngine/core/components/light/PointLight.hpp>
#include <TechEngine/core/components/light/SkyLight.hpp>
#include <TechEngine/core/components/light/SpotLight.hpp>
#include <TechEngine/core/scene/ComponentFlag.hpp>
#include <TechEngine/core/scene/Scene.hpp>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace TechEngine {
    void FrameExtraction::extractCameras(const Scene& scene, bool& warnedNoCamera, FramePacket& out) {
        out.cameras.clear();
        out.mainCamera = 0;
        Entity mainEntity = Entity{};
        out.hasMainCamera = Camera::findMainCamera(scene, mainEntity, warnedNoCamera);
        if (!scene.isRegistered(componentTypeId<Camera>())) {
            return;
        }
        auto query = scene.query<Write<>, Read<Transform, Camera>>();
        query.each([&](const Entity entity, const Transform& transform, const Camera& camera) {
            if (out.hasMainCamera && entity == mainEntity) {
                out.mainCamera = static_cast<std::uint32_t>(out.cameras.size());
            }
            out.cameras.push_back(PacketSceneCamera{
                .entity = entity,
                .camera = PacketCamera{.world = transform.getWorldMatrix(), .settings = camera},
            });
        });
    }

    void FrameExtraction::extractInstances(const Scene& scene, FramePacket& out) {
        out.instances.clear();
        out.materials.clear();
        if (scene.isRegistered(componentTypeId<MeshRenderer>())) {
            auto query = scene.query<Write<>, Read<Transform, MeshRenderer>>();
            query.each([&](const Entity entity, const Transform& transform, const MeshRenderer& meshRenderer) {
                const std::uint32_t firstMaterial = static_cast<std::uint32_t>(out.materials.size());
                out.instances.push_back(PacketInstance{
                    .entity = entity,
                    .world = transform.getWorldMatrix(),
                    .mesh = meshRenderer.mesh.handle,
                    .firstMaterial = firstMaterial,
                    .materialCount = static_cast<std::uint32_t>(meshRenderer.slots.size()),
                });
                for (const auto& material: meshRenderer.slots) {
                    out.materials.push_back(material.material.handle);
                }
            });
        }
    }

    template<typename Light>
    void FrameExtraction::extractLights(const Scene& scene, std::vector<PacketLight<Light>>& out) {
        out.clear();
        if (scene.isRegistered(componentTypeId<Light>())) {
            auto query = scene.query<Write<>, Read<Transform, Light>>();
            query.each([&](const Entity entity, const Transform& transform, const Light& light) {
                out.push_back(PacketLight<Light>{
                    .entity = entity,
                    .world = transform.getWorldMatrix(),
                    .light = light,
                });
            });
        }
    }

    void FrameExtraction::extractSun(const Scene& scene, FramePacket& out) {
        out.hasSun = false;
        out.sunIndex = 0;
        Entity sunEntity;
        const bool found = ComponentFlag::findFirst(scene, &DirectionalLight::sun, sunEntity);
        if (!found) {
            return;
        }
        for (std::size_t i = 0; i < out.directionalLights.size(); i++) {
            if (out.directionalLights[i].entity == sunEntity) {
                out.hasSun = true;
                out.sunIndex = static_cast<std::uint32_t>(i);
                return;
            }
        }
    }

    void FrameExtraction::extractSkyLight(const Scene& scene, FramePacket& out) {
        out.hasSkyLight = false;
        out.skyLight = SkyLight{};
        Entity skyLightEntity;
        const bool found = ComponentFlag::findFirst(scene, &SkyLight::active, skyLightEntity);
        if (!found) {
            return;
        }
        out.hasSkyLight = true;
        out.skyLight = scene.getComponent<SkyLight>(skyLightEntity);
    }

    void FrameExtraction::extractFramePacket(const Scene& scene, bool& warnedNoCamera, FramePacket& out) {
        extractInstances(scene, out);
        extractCameras(scene, warnedNoCamera, out);
        extractLights(scene, out.directionalLights);
        extractSun(scene, out);
        extractLights(scene, out.pointLights);
        extractLights(scene, out.spotLights);
        extractSkyLight(scene, out);
    }
}
