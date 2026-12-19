#include <TechEngine/client/render/FrameExtraction.hpp>
#include <TechEngine/client/render/FramePacket.hpp>
#include <TechEngine/core/cinematics/CameraPathEvaluator.hpp>
#include <TechEngine/core/components/Camera.hpp>
#include <TechEngine/core/components/CameraPath.hpp>
#include <TechEngine/core/components/MeshRenderer.hpp>
#include <TechEngine/core/components/Transform.hpp>
#include <TechEngine/core/components/light/DirectionalLight.hpp>
#include <TechEngine/core/components/light/PointLight.hpp>
#include <TechEngine/core/components/light/SkyLight.hpp>
#include <TechEngine/core/components/light/SpotLight.hpp>
#include <TechEngine/core/scene/ComponentFlag.hpp>
#include <TechEngine/core/scene/Scene.hpp>

#include <glm/geometric.hpp>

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

    void FrameExtraction::applyCameraPathPreview(const Scene& scene, const CameraPathPreview& preview, bool& warnedNoCamera, FramePacket& out) {
        if (!preview.active) {
            return;
        }
        if (!scene.isRegistered(componentTypeId<CameraPath>())) {
            return;
        }
        if (!scene.contains(preview.path) || !scene.hasComponent<CameraPath>(preview.path)) {
            return;
        }
        Entity camera;
        const bool cameraFound = CameraPath::findCamera(scene, preview.path, camera, warnedNoCamera);
        if (!cameraFound) {
            return;
        }
        CameraPathEvaluator evaluator;
        if (!evaluator.build(scene, preview.path)) {
            return;
        }
        CameraPathSample sample;
        if (!evaluator.evaluate(preview.time, sample)) {
            return;
        }
        for (PacketSceneCamera& packetCamera: out.cameras) {
            if (packetCamera.entity == camera) {
                const Mat4& sceneWorld = packetCamera.camera.world;
                const Vec3 scale = Vec3(glm::length(Vec3(sceneWorld[0])), glm::length(Vec3(sceneWorld[1])), glm::length(Vec3(sceneWorld[2])));
                packetCamera.camera.world = glm::translate(Mat4(1.0f), sample.position) * glm::mat4_cast(sample.rotation) * glm::scale(Mat4(1.0f), scale);
                packetCamera.camera.settings.verticalFieldOfView = sample.verticalFieldOfView;
                packetCamera.camera.settings.exposure = sample.exposure;
                packetCamera.previewed = true;
                return;
            }
        }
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

    void FrameExtraction::extractCameraPaths(const Scene& scene, const bool extracts, FramePacket& out) {
        out.cameraPaths.clear();
        out.cameraPathKeys.clear();
        out.cameraPathPoints.clear();
        if (!extracts || !scene.isRegistered(componentTypeId<CameraPath>())) {
            return;
        }
        auto query = scene.query<Write<>, Read<Transform, CameraPath>>();
        query.each([&](const Entity path, const Transform&, const CameraPath&) {
            CameraPathEvaluator evaluator;
            if (!evaluator.build(scene, path)) {
                return;
            }
            const std::span<const CameraPathEvaluator::Key> keys = evaluator.getKeys();
            const std::size_t firstKey = out.cameraPathKeys.size();
            const std::size_t firstPoint = out.cameraPathPoints.size();
            for (std::size_t i = 0; i < keys.size(); i++) {
                const CameraPathEvaluator::Key& key = keys[i];
                out.cameraPathKeys.push_back(PacketCameraPathKey{
                    .entity = key.entity,
                    .world = glm::translate(Mat4(1.0f), key.position) * glm::mat4_cast(evaluator.getKeyRotation(key)),
                });
            }
            if (!keys.empty()) {
                out.cameraPathPoints.push_back(PacketCameraPathPoint{
                    .position = keys.front().position,
                    .cut = false,
                });
            }
            for (std::size_t i = 0; i + 1 < keys.size(); i++) {
                const CameraPathEvaluator::Key& key = keys[i];
                const CameraPathEvaluator::Key& next = keys[i + 1];
                if (evaluator.breaksAfter(i)) {
                    out.cameraPathPoints.push_back(PacketCameraPathPoint{
                        .position = next.position,
                        .cut = true,
                    });
                    continue;
                }
                if (key.interpolation == CameraPathInterpolation::Linear) {
                    out.cameraPathPoints.push_back(PacketCameraPathPoint{
                        .position = next.position,
                        .cut = false,
                    });
                    continue;
                }
                for (std::size_t sample = 1; sample <= CAMERA_PATH_CURVE_SUBDIVISIONS; sample++) {
                    const float alpha = static_cast<float>(sample) / static_cast<float>(CAMERA_PATH_CURVE_SUBDIVISIONS);
                    const float time = key.time + (next.time - key.time) * alpha;
                    CameraPathSample sampleValue;
                    if (!evaluator.evaluate(time, sampleValue)) {
                        continue;
                    }
                    out.cameraPathPoints.push_back(PacketCameraPathPoint{
                        .position = sampleValue.position,
                        .cut = false,
                    });
                }
            }

            out.cameraPaths.push_back(PacketCameraPath{
                .entity = path,
                .firstKey = static_cast<std::uint32_t>(firstKey),
                .keyCount = static_cast<std::uint32_t>(out.cameraPathKeys.size() - firstKey),
                .firstPoint = static_cast<std::uint32_t>(firstPoint),
                .pointCount = static_cast<std::uint32_t>(out.cameraPathPoints.size() - firstPoint),
            });
        });
    }

    void FrameExtraction::extractFramePacket(const Scene& scene, const FrameExtractionOptions& options, bool& warnedNoCamera, FramePacket& out) {
        extractInstances(scene, out);
        extractCameras(scene, warnedNoCamera, out);
        applyCameraPathPreview(scene, options.preview, warnedNoCamera, out);
        extractLights(scene, out.directionalLights);
        extractSun(scene, out);
        extractLights(scene, out.pointLights);
        extractLights(scene, out.spotLights);
        extractSkyLight(scene, out);
        extractCameraPaths(scene, options.extractsCameraPaths, out);
    }
}
