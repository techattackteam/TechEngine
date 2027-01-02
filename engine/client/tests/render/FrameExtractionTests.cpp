#include <TechEngine/client/render/FrameExtraction.hpp>
#include <TechEngine/client/render/FramePacket.hpp>
#include <TechEngine/core/components/Camera.hpp>
#include <TechEngine/core/components/CameraPath.hpp>
#include <TechEngine/core/components/CameraPathKey.hpp>
#include <TechEngine/core/components/Hierarchy.hpp>
#include <TechEngine/core/components/MeshRenderer.hpp>
#include <TechEngine/core/components/Name.hpp>
#include <TechEngine/core/components/Transform.hpp>
#include <TechEngine/core/components/light/DirectionalLight.hpp>
#include <TechEngine/core/components/light/PointLight.hpp>
#include <TechEngine/core/components/light/SkyLight.hpp>
#include <TechEngine/core/components/light/SpotLight.hpp>
#include <TechEngine/core/resources/AssetRef.hpp>
#include <TechEngine/core/resources/ResourceHandle.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/scene/ComponentRegistry.hpp>
#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/core/scene/Scene.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <glm/geometric.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

using Catch::Approx;
using TechEngine::AssetRef;
using TechEngine::Camera;
using TechEngine::CameraPath;
using TechEngine::CameraPathInterpolation;
using TechEngine::CameraPathKey;
using TechEngine::CameraPathPreview;
using TechEngine::ComponentRegistry;
using TechEngine::DirectionalLight;
using TechEngine::Entity;
using TechEngine::FrameExtractionOptions;
using TechEngine::FramePacket;
using TechEngine::Mat4;
using TechEngine::Material;
using TechEngine::MaterialSlot;
using TechEngine::Mesh;
using TechEngine::MeshRenderer;
using TechEngine::PacketCameraPath;
using TechEngine::PacketCameraPathPoint;
using TechEngine::PacketInstance;
using TechEngine::PacketLight;
using TechEngine::PacketSceneCamera;
using TechEngine::PointLight;
using TechEngine::ResourceHandle;
using TechEngine::ResourceId;
using TechEngine::Scene;
using TechEngine::SkyLight;
using TechEngine::SpotLight;
using TechEngine::Texture;
using TechEngine::Transform;
using TechEngine::TransformValues;
using TechEngine::Vec3;

static ComponentRegistry& registerSceneComponents(ComponentRegistry& registry) {
    registry.registerComponent<TechEngine::Hierarchy>();
    registry.registerComponent<Transform>();
    registry.registerComponent<TechEngine::Name>();
    return registry;
}

static ComponentRegistry& registerFrameComponents(ComponentRegistry& registry) {
    registerSceneComponents(registry);
    registry.registerComponent<MeshRenderer>();
    registry.registerComponent<Camera>();
    registry.registerComponent<DirectionalLight>();
    registry.registerComponent<PointLight>();
    registry.registerComponent<SpotLight>();
    registry.registerComponent<SkyLight>();
    return registry;
}

static void place(Scene& scene, const Entity entity, const Vec3 position) {
    TransformValues local;
    local.position = position;
    const bool placed = scene.getComponent<Transform>(entity).setLocal(local);
    REQUIRE(placed);
}

static Entity createChild(Scene& scene, const Entity parent) {
    const Entity child = scene.createEntity();
    const bool parented = scene.setParent(child, parent, scene.getChildCount(parent));
    REQUIRE(parented);
    return child;
}

static MeshRenderer renderer(const std::uint32_t meshIndex, const std::vector<std::uint32_t>& materialIndices) {
    MeshRenderer value;
    value.mesh = AssetRef<Mesh>{ResourceId{0x1000 + meshIndex}, ResourceHandle<Mesh>{meshIndex, 1}};
    for (const std::uint32_t index: materialIndices) {
        MaterialSlot slot;
        slot.name = "slot";
        slot.material = AssetRef<Material>{ResourceId{0x2000 + index}, ResourceHandle<Material>{index, 1}};
        value.slots.push_back(slot);
    }
    return value;
}

static const PacketInstance* findInstance(const FramePacket& packet, const Entity entity) {
    for (const PacketInstance& instance: packet.instances) {
        if (instance.entity == entity) {
            return &instance;
        }
    }
    return nullptr;
}

static const Mat4& worldOf(const FramePacket& packet, const PacketInstance& instance) {
    return packet.instanceWorlds[static_cast<std::size_t>(&instance - packet.instances.data())];
}

static const PacketSceneCamera* findCamera(const FramePacket& packet, const Entity entity) {
    for (const PacketSceneCamera& camera: packet.cameras) {
        if (camera.entity == entity) {
            return &camera;
        }
    }
    return nullptr;
}

template<typename Light>
static const PacketLight<Light>* findLight(const std::vector<PacketLight<Light>>& lights, const Entity entity) {
    for (const PacketLight<Light>& light: lights) {
        if (light.entity == entity) {
            return &light;
        }
    }
    return nullptr;
}

TEST_CASE("a packet carries each MeshRenderer's world transform, mesh and slot materials", "[client][extraction]") {
    ComponentRegistry registry;
    Scene scene(registerFrameComponents(registry));
    const Entity parent = scene.createEntity();
    place(scene, parent, Vec3(10.0f, 0.0f, 0.0f));
    const Entity child = createChild(scene, parent);
    place(scene, child, Vec3(0.0f, 2.0f, 0.0f));
    scene.addComponent<MeshRenderer>(child, renderer(7, {3, 5}));
    const Entity other = scene.createEntity();
    scene.addComponent<MeshRenderer>(other, renderer(8, {4}));

    FramePacket packet;
    bool warnedNoCamera = false;
    TechEngine::FrameExtraction::extractFramePacket(scene, {}, warnedNoCamera, packet);

    REQUIRE(packet.instances.size() == 2);
    REQUIRE(packet.instanceWorlds.size() == 2);
    const PacketInstance* placed = findInstance(packet, child);
    REQUIRE(placed != nullptr);
    CHECK(worldOf(packet, *placed) == scene.getComponent<Transform>(child).getWorldMatrix());
    CHECK(worldOf(packet, *placed)[3].x == 10.0f);
    CHECK(worldOf(packet, *placed)[3].y == 2.0f);
    CHECK(placed->mesh == ResourceHandle<Mesh>{7, 1});
    REQUIRE(placed->materialCount == 2);
    REQUIRE(placed->firstMaterial + placed->materialCount <= packet.materials.size());
    CHECK(packet.materials[placed->firstMaterial] == ResourceHandle<Material>{3, 1});
    CHECK(packet.materials[placed->firstMaterial + 1] == ResourceHandle<Material>{5, 1});

    const PacketInstance* single = findInstance(packet, other);
    REQUIRE(single != nullptr);
    CHECK(worldOf(packet, *single) == Mat4(1.0f));
    REQUIRE(single->materialCount == 1);
    CHECK(packet.materials[single->firstMaterial] == ResourceHandle<Material>{4, 1});
}

TEST_CASE("an entity with no MeshRenderer is not an instance", "[client][extraction]") {
    ComponentRegistry registry;
    Scene scene(registerFrameComponents(registry));
    const Entity root = scene.createEntity();
    createChild(scene, root);

    FramePacket packet;
    bool warnedNoCamera = false;
    TechEngine::FrameExtraction::extractFramePacket(scene, {}, warnedNoCamera, packet);
    CHECK(packet.instances.empty());
    CHECK(packet.instanceWorlds.empty());
    CHECK(packet.materials.empty());
}

TEST_CASE("a slot with no material is carried as a null handle in its place", "[client][extraction]") {
    ComponentRegistry registry;
    Scene scene(registerFrameComponents(registry));
    const Entity entity = scene.createEntity();
    MeshRenderer value = renderer(2, {6, 9});
    value.slots[0].material = AssetRef<Material>{};
    scene.addComponent<MeshRenderer>(entity, value);

    FramePacket packet;
    bool warnedNoCamera = false;
    TechEngine::FrameExtraction::extractFramePacket(scene, {}, warnedNoCamera, packet);
    REQUIRE(packet.instances.size() == 1);
    const PacketInstance& instance = packet.instances.front();
    REQUIRE(instance.materialCount == 2);
    CHECK_FALSE(packet.materials[instance.firstMaterial].valid());
    CHECK(packet.materials[instance.firstMaterial + 1] == ResourceHandle<Material>{9, 1});
}

TEST_CASE("a packet carries the main active camera's settings and world", "[client][extraction][camera]") {
    ComponentRegistry registry;
    Scene scene(registerFrameComponents(registry));
    const Entity inactive = scene.createEntity();
    Camera side;
    side.main = false;
    side.verticalFieldOfView = 30.0f;
    scene.addComponent<Camera>(inactive, side);
    const Entity rig = scene.createEntity();
    place(scene, rig, Vec3(0.0f, 0.0f, 5.0f));
    const Entity eye = createChild(scene, rig);
    Camera main;
    main.verticalFieldOfView = 75.0f;
    main.nearPlane = 0.5f;
    main.farPlane = 400.0f;
    main.exposure = 2.0f;
    scene.addComponent<Camera>(eye, main);

    FramePacket packet;
    bool warnedNoCamera = false;
    TechEngine::FrameExtraction::extractFramePacket(scene, {}, warnedNoCamera, packet);
    REQUIRE(packet.hasMainCamera);
    REQUIRE(packet.mainCamera < packet.cameras.size());
    const PacketSceneCamera& mainCamera = packet.cameras[packet.mainCamera];
    CHECK(mainCamera.entity == eye);
    CHECK(mainCamera.camera.world == scene.getComponent<Transform>(eye).getWorldMatrix());
    CHECK(mainCamera.camera.settings.verticalFieldOfView == 75.0f);
    CHECK(mainCamera.camera.settings.nearPlane == 0.5f);
    CHECK(mainCamera.camera.settings.farPlane == 400.0f);
    CHECK(mainCamera.camera.settings.exposure == 2.0f);
    CHECK_FALSE(warnedNoCamera);
}

TEST_CASE("a scene with no main camera gives a packet with no camera and sets the warn-once flag", "[client][extraction][camera]") {
    ComponentRegistry registry;
    Scene scene(registerFrameComponents(registry));
    scene.createEntity();

    FramePacket packet;
    packet.hasMainCamera = true;
    bool warnedNoCamera = false;
    TechEngine::FrameExtraction::extractFramePacket(scene, {}, warnedNoCamera, packet);
    CHECK_FALSE(packet.hasMainCamera);
    CHECK(warnedNoCamera);
}

TEST_CASE("extracting again replaces the packet's contents and keeps its capacity", "[client][extraction]") {
    ComponentRegistry registry;
    Scene scene(registerFrameComponents(registry));
    std::vector<Entity> entities;
    for (std::uint32_t i = 0; i < 32; i++) {
        const Entity entity = scene.createEntity();
        scene.addComponent<MeshRenderer>(entity, renderer(i, {i, i + 1}));
        entities.push_back(entity);
    }
    FramePacket packet;
    bool warnedNoCamera = false;
    TechEngine::FrameExtraction::extractFramePacket(scene, {}, warnedNoCamera, packet);
    REQUIRE(packet.instances.size() == 32);
    REQUIRE(packet.materials.size() == 64);
    const std::size_t instanceCapacity = packet.instances.capacity();
    const std::size_t worldCapacity = packet.instanceWorlds.capacity();
    const std::size_t materialCapacity = packet.materials.capacity();

    for (std::size_t i = 1; i < entities.size(); i++) {
        const bool destroyed = scene.destroyEntity(entities[i]);
        REQUIRE(destroyed);
    }
    TechEngine::FrameExtraction::extractFramePacket(scene, {}, warnedNoCamera, packet);
    REQUIRE(packet.instances.size() == 1);
    CHECK(packet.instances.front().entity == entities.front());
    CHECK(packet.materials.size() == 2);
    CHECK(packet.instanceWorlds.size() == 1);
    CHECK(packet.instances.capacity() == instanceCapacity);
    CHECK(packet.instanceWorlds.capacity() == worldCapacity);
    CHECK(packet.materials.capacity() == materialCapacity);
}

TEST_CASE("a packet holds every Camera of its scene with its world, not only the main one", "[client][extraction][camera]") {
    ComponentRegistry registry;
    Scene scene(registerFrameComponents(registry));
    const Entity rig = scene.createEntity();
    place(scene, rig, Vec3(0.0f, 0.0f, 5.0f));
    const Entity side = createChild(scene, rig);
    place(scene, side, Vec3(3.0f, 0.0f, 0.0f));
    Camera sideCamera;
    sideCamera.main = false;
    sideCamera.verticalFieldOfView = 30.0f;
    scene.addComponent<Camera>(side, sideCamera);
    const Entity eye = scene.createEntity();
    scene.addComponent<Camera>(eye, Camera{});

    FramePacket packet;
    bool warnedNoCamera = false;
    TechEngine::FrameExtraction::extractFramePacket(scene, {}, warnedNoCamera, packet);
    REQUIRE(packet.cameras.size() == 2);
    const PacketSceneCamera* sideFound = findCamera(packet, side);
    REQUIRE(sideFound != nullptr);
    CHECK(sideFound->camera.world == scene.getComponent<Transform>(side).getWorldMatrix());
    CHECK(sideFound->camera.world[3].x == 3.0f);
    CHECK(sideFound->camera.world[3].z == 5.0f);
    CHECK(sideFound->camera.settings.verticalFieldOfView == 30.0f);
    CHECK_FALSE(sideFound->camera.settings.main);
    REQUIRE(packet.hasMainCamera);
    CHECK(packet.cameras[packet.mainCamera].entity == eye);
}

TEST_CASE("cameras with none set as main are all carried, and the packet has no main camera", "[client][extraction][camera]") {
    ComponentRegistry registry;
    Scene scene(registerFrameComponents(registry));
    Camera off;
    off.main = false;
    scene.addComponent<Camera>(scene.createEntity(), off);
    scene.addComponent<Camera>(scene.createEntity(), off);

    FramePacket packet;
    bool warnedNoCamera = false;
    TechEngine::FrameExtraction::extractFramePacket(scene, {}, warnedNoCamera, packet);
    CHECK(packet.cameras.size() == 2);
    CHECK_FALSE(packet.hasMainCamera);
    CHECK(warnedNoCamera);
}

TEST_CASE("a packet holds each light of its scene with its entity, world and values", "[client][extraction][light]") {
    ComponentRegistry registry;
    Scene scene(registerFrameComponents(registry));
    const Entity parent = scene.createEntity();
    place(scene, parent, Vec3(10.0f, 0.0f, 0.0f));

    const Entity sun = scene.createEntity();
    DirectionalLight sunLight;
    sunLight.color = Vec3(1.0f, 0.9f, 0.8f);
    sunLight.illuminance = 100000.0f;
    scene.addComponent<DirectionalLight>(sun, sunLight);

    const Entity bulb = createChild(scene, parent);
    place(scene, bulb, Vec3(0.0f, 2.0f, 0.0f));
    PointLight bulbLight;
    bulbLight.luminousPower = 1200.0f;
    bulbLight.range = 4.0f;
    scene.addComponent<PointLight>(bulb, bulbLight);

    const Entity torch = scene.createEntity();
    place(scene, torch, Vec3(0.0f, 0.0f, -3.0f));
    SpotLight torchLight;
    torchLight.range = 6.0f;
    torchLight.innerConeAngle = 10.0f;
    torchLight.outerConeAngle = 25.0f;
    scene.addComponent<SpotLight>(torch, torchLight);

    FramePacket packet;
    bool warnedNoCamera = false;
    TechEngine::FrameExtraction::extractFramePacket(scene, {}, warnedNoCamera, packet);

    REQUIRE(packet.directionalLights.size() == 1);
    const PacketLight<DirectionalLight>* sunFound = findLight(packet.directionalLights, sun);
    REQUIRE(sunFound != nullptr);
    CHECK(sunFound->world == scene.getComponent<Transform>(sun).getWorldMatrix());
    CHECK(sunFound->light.color == Vec3(1.0f, 0.9f, 0.8f));
    CHECK(sunFound->light.illuminance == 100000.0f);

    REQUIRE(packet.pointLights.size() == 1);
    const PacketLight<PointLight>* bulbFound = findLight(packet.pointLights, bulb);
    REQUIRE(bulbFound != nullptr);
    CHECK(bulbFound->world == scene.getComponent<Transform>(bulb).getWorldMatrix());
    CHECK(bulbFound->world[3].x == 10.0f);
    CHECK(bulbFound->world[3].y == 2.0f);
    CHECK(bulbFound->light.luminousPower == 1200.0f);
    CHECK(bulbFound->light.range == 4.0f);

    REQUIRE(packet.spotLights.size() == 1);
    const PacketLight<SpotLight>* torchFound = findLight(packet.spotLights, torch);
    REQUIRE(torchFound != nullptr);
    CHECK(torchFound->world[3].z == -3.0f);
    CHECK(torchFound->light.range == 6.0f);
    CHECK(torchFound->light.innerConeAngle == 10.0f);
    CHECK(torchFound->light.outerConeAngle == 25.0f);
}

TEST_CASE("an entity holding two light kinds appears once in each kind's list", "[client][extraction][light]") {
    ComponentRegistry registry;
    Scene scene(registerFrameComponents(registry));
    const Entity both = scene.createEntity();
    scene.addComponent<PointLight>(both, PointLight{});
    scene.addComponent<SpotLight>(both, SpotLight{});

    FramePacket packet;
    bool warnedNoCamera = false;
    TechEngine::FrameExtraction::extractFramePacket(scene, {}, warnedNoCamera, packet);
    CHECK(packet.directionalLights.empty());
    REQUIRE(packet.pointLights.size() == 1);
    CHECK(packet.pointLights.front().entity == both);
    REQUIRE(packet.spotLights.size() == 1);
    CHECK(packet.spotLights.front().entity == both);
}

static void addDirectionalLight(Scene& scene, const Entity entity, const bool sun, const float illuminance) {
    DirectionalLight light;
    light.sun = sun;
    light.illuminance = illuminance;
    scene.addComponent<DirectionalLight>(entity, light);
}

TEST_CASE("a packet's sun indexes the first directional light in hierarchy order whose sun is set", "[client][extraction][light]") {
    ComponentRegistry registry;
    Scene scene(registerFrameComponents(registry));
    const Entity first = scene.createEntity();
    const Entity notSun = scene.createEntity();
    const Entity laterRoot = scene.createEntity();
    const Entity child = createChild(scene, first);
    addDirectionalLight(scene, notSun, false, 5.0f);
    addDirectionalLight(scene, laterRoot, true, 20.0f);
    addDirectionalLight(scene, child, true, 100000.0f);

    FramePacket packet;
    bool warnedNoCamera = false;
    TechEngine::FrameExtraction::extractFramePacket(scene, {}, warnedNoCamera, packet);

    REQUIRE(packet.directionalLights.size() == 3);
    REQUIRE(packet.hasSun);
    REQUIRE(packet.sunIndex < packet.directionalLights.size());
    const PacketLight<DirectionalLight>& sun = packet.directionalLights[packet.sunIndex];
    CHECK(sun.entity == child);
    CHECK(sun.light.illuminance == 100000.0f);
    CHECK(sun.world == scene.getComponent<Transform>(child).getWorldMatrix());
}

TEST_CASE("a scene with no directional light set as sun gives a packet with no sun, even when the packet had one", "[client][extraction][light]") {
    ComponentRegistry registry;
    Scene scene(registerFrameComponents(registry));
    addDirectionalLight(scene, scene.createEntity(), false, 10.0f);
    addDirectionalLight(scene, scene.createEntity(), false, 10.0f);

    FramePacket packet;
    packet.hasSun = true;
    packet.sunIndex = 5;
    bool warnedNoCamera = false;
    TechEngine::FrameExtraction::extractFramePacket(scene, {}, warnedNoCamera, packet);

    CHECK(packet.directionalLights.size() == 2);
    CHECK_FALSE(packet.hasSun);
    CHECK(packet.sunIndex == 0);
}

TEST_CASE("extracting again moves the packet's sun when the flagged light changes", "[client][extraction][light]") {
    ComponentRegistry registry;
    Scene scene(registerFrameComponents(registry));
    const Entity morning = scene.createEntity();
    const Entity evening = scene.createEntity();
    addDirectionalLight(scene, morning, true, 100000.0f);
    addDirectionalLight(scene, evening, false, 400.0f);

    FramePacket packet;
    bool warnedNoCamera = false;
    TechEngine::FrameExtraction::extractFramePacket(scene, {}, warnedNoCamera, packet);
    REQUIRE(packet.hasSun);
    CHECK(packet.directionalLights[packet.sunIndex].entity == morning);

    scene.getComponent<DirectionalLight>(morning).sun = false;
    scene.getComponent<DirectionalLight>(evening).sun = true;
    TechEngine::FrameExtraction::extractFramePacket(scene, {}, warnedNoCamera, packet);

    REQUIRE(packet.hasSun);
    CHECK(packet.directionalLights[packet.sunIndex].entity == evening);
}

TEST_CASE("a scene whose registry has no camera or light types gives empty lists", "[client][extraction][light][camera]") {
    ComponentRegistry registry;
    Scene scene(registerSceneComponents(registry));
    scene.createEntity();

    FramePacket packet;
    bool warnedNoCamera = false;
    TechEngine::FrameExtraction::extractFramePacket(scene, {}, warnedNoCamera, packet);
    CHECK(packet.cameras.empty());
    CHECK_FALSE(packet.hasMainCamera);
    CHECK(packet.directionalLights.empty());
    CHECK_FALSE(packet.hasSun);
    CHECK(packet.pointLights.empty());
    CHECK(packet.spotLights.empty());
    CHECK_FALSE(packet.hasSkyLight);
}

static void addSkyLight(Scene& scene, const Entity entity, const bool active, const float intensity, const std::uint32_t imageIndex) {
    SkyLight light;
    light.active = active;
    light.intensity = intensity;
    light.image = AssetRef<Texture>{ResourceId{0x3000 + imageIndex}, ResourceHandle<Texture>{imageIndex, 1}};
    scene.addComponent<SkyLight>(entity, light);
}

TEST_CASE("a packet carries the first SkyLight in hierarchy order whose active is set, with its image, intensity and flag", "[client][extraction][light][sky]") {
    ComponentRegistry registry;
    Scene scene(registerFrameComponents(registry));
    const Entity first = scene.createEntity();
    const Entity inactive = scene.createEntity();
    const Entity laterRoot = scene.createEntity();
    const Entity child = createChild(scene, first);
    addSkyLight(scene, inactive, false, 5.0f, 1);
    addSkyLight(scene, laterRoot, true, 20.0f, 2);
    addSkyLight(scene, child, true, 30000.0f, 3);
    scene.getComponent<SkyLight>(child).drawAsBackground = false;

    FramePacket packet;
    bool warnedNoCamera = false;
    TechEngine::FrameExtraction::extractFramePacket(scene, {}, warnedNoCamera, packet);

    REQUIRE(packet.hasSkyLight);
    CHECK(packet.skyLight.intensity == 30000.0f);
    CHECK(packet.skyLight.image.id == ResourceId{0x3003});
    CHECK(packet.skyLight.image.handle == ResourceHandle<Texture>{3, 1});
    CHECK_FALSE(packet.skyLight.drawAsBackground);
    CHECK(packet.skyLight.active);
}

TEST_CASE("a scene with no SkyLight set as active gives a packet with no sky light, even when the packet had one", "[client][extraction][light][sky]") {
    ComponentRegistry registry;
    Scene scene(registerFrameComponents(registry));
    addSkyLight(scene, scene.createEntity(), false, 10.0f, 1);
    addSkyLight(scene, scene.createEntity(), false, 10.0f, 2);

    FramePacket packet;
    packet.hasSkyLight = true;
    packet.skyLight.intensity = 9.0f;
    bool warnedNoCamera = false;
    TechEngine::FrameExtraction::extractFramePacket(scene, {}, warnedNoCamera, packet);

    CHECK_FALSE(packet.hasSkyLight);
}

TEST_CASE("extracting again moves the packet's sky light when the active flag moves", "[client][extraction][light][sky]") {
    ComponentRegistry registry;
    Scene scene(registerFrameComponents(registry));
    const Entity day = scene.createEntity();
    const Entity night = scene.createEntity();
    addSkyLight(scene, day, true, 10000.0f, 1);
    addSkyLight(scene, night, false, 0.5f, 2);

    FramePacket packet;
    bool warnedNoCamera = false;
    TechEngine::FrameExtraction::extractFramePacket(scene, {}, warnedNoCamera, packet);
    REQUIRE(packet.hasSkyLight);
    CHECK(packet.skyLight.intensity == 10000.0f);

    scene.getComponent<SkyLight>(day).active = false;
    scene.getComponent<SkyLight>(night).active = true;
    TechEngine::FrameExtraction::extractFramePacket(scene, {}, warnedNoCamera, packet);

    REQUIRE(packet.hasSkyLight);
    CHECK(packet.skyLight.intensity == 0.5f);
    CHECK(packet.skyLight.image.id == ResourceId{0x3002});
}

TEST_CASE("removing the only active SkyLight takes the sky light out of the next packet", "[client][extraction][light][sky]") {
    ComponentRegistry registry;
    Scene scene(registerFrameComponents(registry));
    const Entity sky = scene.createEntity();
    addSkyLight(scene, sky, true, 10000.0f, 1);

    FramePacket packet;
    bool warnedNoCamera = false;
    TechEngine::FrameExtraction::extractFramePacket(scene, {}, warnedNoCamera, packet);
    REQUIRE(packet.hasSkyLight);

    scene.removeComponent<SkyLight>(sky);
    TechEngine::FrameExtraction::extractFramePacket(scene, {}, warnedNoCamera, packet);

    CHECK_FALSE(packet.hasSkyLight);
}

TEST_CASE("extracting again drops the cameras and lights the scene no longer holds", "[client][extraction][light][camera]") {
    ComponentRegistry registry;
    Scene scene(registerFrameComponents(registry));
    const Entity kept = scene.createEntity();
    scene.addComponent<Camera>(kept, Camera{});
    scene.addComponent<PointLight>(kept, PointLight{});
    const Entity gone = scene.createEntity();
    Camera off;
    off.main = false;
    scene.addComponent<Camera>(gone, off);
    scene.addComponent<DirectionalLight>(gone, DirectionalLight{});
    scene.addComponent<PointLight>(gone, PointLight{});
    scene.addComponent<SpotLight>(gone, SpotLight{});

    FramePacket packet;
    bool warnedNoCamera = false;
    TechEngine::FrameExtraction::extractFramePacket(scene, {}, warnedNoCamera, packet);
    REQUIRE(packet.cameras.size() == 2);
    REQUIRE(packet.pointLights.size() == 2);

    const bool destroyed = scene.destroyEntity(gone);
    REQUIRE(destroyed);
    TechEngine::FrameExtraction::extractFramePacket(scene, {}, warnedNoCamera, packet);
    REQUIRE(packet.cameras.size() == 1);
    CHECK(packet.cameras.front().entity == kept);
    REQUIRE(packet.hasMainCamera);
    CHECK(packet.mainCamera == 0);
    CHECK(packet.directionalLights.empty());
    REQUIRE(packet.pointLights.size() == 1);
    CHECK(packet.pointLights.front().entity == kept);
    CHECK(packet.spotLights.empty());
}

static ComponentRegistry& registerCameraPathFrameComponents(ComponentRegistry& registry) {
    registerFrameComponents(registry);
    registry.registerComponent<CameraPath, &CameraPath::active>();
    registry.registerComponent<CameraPathKey>();
    return registry;
}

static Entity addCameraPath(Scene& scene) {
    const Entity path = scene.createEntity();
    scene.addComponent<CameraPath>(path, CameraPath{});
    return path;
}

static Entity addPathKey(Scene& scene, const Entity path, const float time, const Vec3 position, const CameraPathInterpolation interpolation, const float verticalFieldOfView = 60.0f, const float exposure = 0.0f) {
    const Entity key = createChild(scene, path);
    place(scene, key, position);
    CameraPathKey settings;
    settings.time = time;
    settings.interpolation = interpolation;
    settings.verticalFieldOfView = verticalFieldOfView;
    settings.exposure = exposure;
    scene.addComponent<CameraPathKey>(key, settings);
    return key;
}

static Entity addSceneCamera(Scene& scene, const bool main, const Vec3 position) {
    const Entity camera = scene.createEntity();
    place(scene, camera, position);
    Camera settings;
    settings.main = main;
    settings.verticalFieldOfView = 30.0f;
    settings.exposure = -1.0f;
    settings.nearPlane = 0.5f;
    settings.farPlane = 50.0f;
    scene.addComponent<Camera>(camera, settings);
    return camera;
}

static FrameExtractionOptions withCameraPaths() {
    FrameExtractionOptions options;
    options.extractsCameraPaths = true;
    return options;
}

static FrameExtractionOptions previewing(const Entity path, const float time) {
    FrameExtractionOptions options;
    options.preview = CameraPathPreview{.active = true, .path = path, .time = time};
    return options;
}

static const PacketCameraPath* findPath(const FramePacket& packet, const Entity entity) {
    for (const PacketCameraPath& path: packet.cameraPaths) {
        if (path.entity == entity) {
            return &path;
        }
    }
    return nullptr;
}

static std::vector<PacketCameraPathPoint> pointsOf(const FramePacket& packet, const PacketCameraPath& path) {
    REQUIRE(path.firstPoint + path.pointCount <= packet.cameraPathPoints.size());
    const auto first = packet.cameraPathPoints.begin() + path.firstPoint;
    return std::vector<PacketCameraPathPoint>(first, first + path.pointCount);
}

static bool nearPoint(const Vec3& left, const Vec3& right) {
    return glm::length(left - right) < 1e-3f;
}

TEST_CASE("a packet carries no camera path unless the options ask for them, and a reused packet drops the previous ones", "[client][extraction][camera][path]") {
    ComponentRegistry registry;
    Scene scene(registerCameraPathFrameComponents(registry));
    const Entity path = addCameraPath(scene);
    addPathKey(scene, path, 0.0f, Vec3(0.0f), CameraPathInterpolation::Linear);
    addPathKey(scene, path, 1.0f, Vec3(4.0f, 0.0f, 0.0f), CameraPathInterpolation::Linear);

    FramePacket packet;
    bool warnedNoCamera = false;
    TechEngine::FrameExtraction::extractFramePacket(scene, {}, warnedNoCamera, packet);
    CHECK(packet.cameraPaths.empty());
    CHECK(packet.cameraPathKeys.empty());
    CHECK(packet.cameraPathPoints.empty());

    TechEngine::FrameExtraction::extractFramePacket(scene, withCameraPaths(), warnedNoCamera, packet);
    CHECK(packet.cameraPaths.size() == 1);
    CHECK(packet.cameraPathKeys.size() == 2);
    CHECK_FALSE(packet.cameraPathPoints.empty());

    TechEngine::FrameExtraction::extractFramePacket(scene, {}, warnedNoCamera, packet);
    CHECK(packet.cameraPaths.empty());
    CHECK(packet.cameraPathKeys.empty());
    CHECK(packet.cameraPathPoints.empty());
}

TEST_CASE("a scene that does not register CameraPath gives no camera path even when they are asked for", "[client][extraction][camera][path]") {
    ComponentRegistry registry;
    Scene scene(registerFrameComponents(registry));
    scene.createEntity();

    FramePacket packet;
    bool warnedNoCamera = false;
    TechEngine::FrameExtraction::extractFramePacket(scene, withCameraPaths(), warnedNoCamera, packet);
    CHECK(packet.cameraPaths.empty());
    CHECK(packet.cameraPathKeys.empty());
    CHECK(packet.cameraPathPoints.empty());
}

TEST_CASE("each camera path carries its keys in time order with their entities and positions, in its own range", "[client][extraction][camera][path]") {
    ComponentRegistry registry;
    Scene scene(registerCameraPathFrameComponents(registry));
    const Entity first = addCameraPath(scene);
    const Entity late = addPathKey(scene, first, 2.0f, Vec3(20.0f, 0.0f, 0.0f), CameraPathInterpolation::Linear);
    const Entity early = addPathKey(scene, first, 0.0f, Vec3(0.0f, 1.0f, 0.0f), CameraPathInterpolation::Linear);
    const Entity middle = addPathKey(scene, first, 1.0f, Vec3(10.0f, 0.0f, 0.0f), CameraPathInterpolation::Linear);
    const Entity second = addCameraPath(scene);
    const Entity only = addPathKey(scene, second, 0.0f, Vec3(0.0f, 0.0f, 9.0f), CameraPathInterpolation::Linear);
    const Entity empty = addCameraPath(scene);

    FramePacket packet;
    bool warnedNoCamera = false;
    TechEngine::FrameExtraction::extractFramePacket(scene, withCameraPaths(), warnedNoCamera, packet);

    REQUIRE(packet.cameraPaths.size() == 3);
    const PacketCameraPath* firstPath = findPath(packet, first);
    const PacketCameraPath* secondPath = findPath(packet, second);
    const PacketCameraPath* emptyPath = findPath(packet, empty);
    REQUIRE(firstPath != nullptr);
    REQUIRE(secondPath != nullptr);
    REQUIRE(emptyPath != nullptr);

    REQUIRE(firstPath->keyCount == 3);
    REQUIRE(firstPath->firstKey + firstPath->keyCount <= packet.cameraPathKeys.size());
    CHECK(packet.cameraPathKeys[firstPath->firstKey].entity == early);
    CHECK(packet.cameraPathKeys[firstPath->firstKey + 1].entity == middle);
    CHECK(packet.cameraPathKeys[firstPath->firstKey + 2].entity == late);
    CHECK(nearPoint(Vec3(packet.cameraPathKeys[firstPath->firstKey].world[3]), Vec3(0.0f, 1.0f, 0.0f)));
    CHECK(nearPoint(Vec3(packet.cameraPathKeys[firstPath->firstKey + 2].world[3]), Vec3(20.0f, 0.0f, 0.0f)));

    REQUIRE(secondPath->keyCount == 1);
    CHECK(packet.cameraPathKeys[secondPath->firstKey].entity == only);
    const bool keyRangesApart = firstPath->firstKey + firstPath->keyCount <= secondPath->firstKey || secondPath->firstKey + secondPath->keyCount <= firstPath->firstKey;
    CHECK(keyRangesApart);
    const bool pointRangesApart = firstPath->firstPoint + firstPath->pointCount <= secondPath->firstPoint || secondPath->firstPoint + secondPath->pointCount <= firstPath->firstPoint;
    CHECK(pointRangesApart);

    CHECK(emptyPath->keyCount == 0);
    CHECK(emptyPath->pointCount == 0);
}

TEST_CASE("a path's line starts on its first key, a Linear segment adds its next key and a Smooth one adds a curve that ends on it", "[client][extraction][camera][path]") {
    ComponentRegistry registry;
    Scene scene(registerCameraPathFrameComponents(registry));
    const Entity path = addCameraPath(scene);
    addPathKey(scene, path, 0.0f, Vec3(0.0f), CameraPathInterpolation::Smooth);
    addPathKey(scene, path, 1.0f, Vec3(10.0f, 0.0f, 0.0f), CameraPathInterpolation::Linear);
    addPathKey(scene, path, 2.0f, Vec3(20.0f, 0.0f, 0.0f), CameraPathInterpolation::Linear);

    FramePacket packet;
    bool warnedNoCamera = false;
    TechEngine::FrameExtraction::extractFramePacket(scene, withCameraPaths(), warnedNoCamera, packet);

    const PacketCameraPath* extracted = findPath(packet, path);
    REQUIRE(extracted != nullptr);
    const std::vector<PacketCameraPathPoint> points = pointsOf(packet, *extracted);
    const std::size_t curve = TechEngine::CAMERA_PATH_CURVE_SUBDIVISIONS;
    REQUIRE(points.size() == 1 + curve + 1);
    CHECK(nearPoint(points.front().position, Vec3(0.0f)));
    CHECK(nearPoint(points[curve].position, Vec3(10.0f, 0.0f, 0.0f)));
    CHECK(nearPoint(points.back().position, Vec3(20.0f, 0.0f, 0.0f)));
    for (std::size_t i = 0; i < points.size(); i++) {
        INFO("point " << i);
        CHECK_FALSE(points[i].cut);
        CHECK(std::isfinite(points[i].position.x));
        CHECK(points[i].position.y == Approx(0.0f).margin(1e-3));
        CHECK(points[i].position.z == Approx(0.0f).margin(1e-3));
        if (i > 0) {
            CHECK(points[i].position.x > points[i - 1].position.x);
        }
    }
}

TEST_CASE("a Step segment and two keys at one time each add one cut point on the next key and no curve", "[client][extraction][camera][path]") {
    ComponentRegistry registry;
    Scene scene(registerCameraPathFrameComponents(registry));
    const Entity path = addCameraPath(scene);
    addPathKey(scene, path, 0.0f, Vec3(0.0f), CameraPathInterpolation::Linear);
    addPathKey(scene, path, 1.0f, Vec3(10.0f, 0.0f, 0.0f), CameraPathInterpolation::Step);
    addPathKey(scene, path, 2.0f, Vec3(0.0f, 0.0f, 10.0f), CameraPathInterpolation::Linear);
    addPathKey(scene, path, 2.0f, Vec3(0.0f, 5.0f, 10.0f), CameraPathInterpolation::Linear);

    FramePacket packet;
    bool warnedNoCamera = false;
    TechEngine::FrameExtraction::extractFramePacket(scene, withCameraPaths(), warnedNoCamera, packet);

    const PacketCameraPath* extracted = findPath(packet, path);
    REQUIRE(extracted != nullptr);
    const std::vector<PacketCameraPathPoint> points = pointsOf(packet, *extracted);
    REQUIRE(points.size() == 4);
    CHECK_FALSE(points[0].cut);
    CHECK_FALSE(points[1].cut);
    CHECK(points[2].cut);
    CHECK(nearPoint(points[2].position, Vec3(0.0f, 0.0f, 10.0f)));
    CHECK(points[3].cut);
    CHECK(nearPoint(points[3].position, Vec3(0.0f, 5.0f, 10.0f)));
}

TEST_CASE("a Smooth segment that ends on a Step key still curves into it, and the Step's cut follows", "[client][extraction][camera][path]") {
    ComponentRegistry registry;
    Scene scene(registerCameraPathFrameComponents(registry));
    const Entity path = addCameraPath(scene);
    addPathKey(scene, path, 0.0f, Vec3(0.0f), CameraPathInterpolation::Smooth);
    addPathKey(scene, path, 1.0f, Vec3(10.0f, 0.0f, 0.0f), CameraPathInterpolation::Step);
    addPathKey(scene, path, 2.0f, Vec3(10.0f, 0.0f, 10.0f), CameraPathInterpolation::Smooth);
    addPathKey(scene, path, 3.0f, Vec3(20.0f, 0.0f, 10.0f), CameraPathInterpolation::Smooth);

    FramePacket packet;
    bool warnedNoCamera = false;
    TechEngine::FrameExtraction::extractFramePacket(scene, withCameraPaths(), warnedNoCamera, packet);

    const PacketCameraPath* extracted = findPath(packet, path);
    REQUIRE(extracted != nullptr);
    const std::vector<PacketCameraPathPoint> points = pointsOf(packet, *extracted);
    const std::size_t curve = TechEngine::CAMERA_PATH_CURVE_SUBDIVISIONS;
    REQUIRE(points.size() == 1 + curve + 1 + curve);
    std::size_t cuts = 0;
    for (const PacketCameraPathPoint& point: points) {
        cuts += point.cut ? 1 : 0;
    }
    CHECK(cuts == 1);
    CHECK(nearPoint(points[curve].position, Vec3(10.0f, 0.0f, 0.0f)));
    CHECK(points[curve + 1].cut);
    CHECK(nearPoint(points[curve + 1].position, Vec3(10.0f, 0.0f, 10.0f)));
    CHECK(nearPoint(points.back().position, Vec3(20.0f, 0.0f, 10.0f)));
}

TEST_CASE("an active preview puts the main camera's packet entry on the path at the preview time, and the Scene keeps its pose and lens", "[client][extraction][camera][path][preview]") {
    ComponentRegistry registry;
    Scene scene(registerCameraPathFrameComponents(registry));
    const Entity camera = addSceneCamera(scene, true, Vec3(0.0f, 0.0f, 5.0f));
    TransformValues scaled = scene.getComponent<Transform>(camera).getLocal();
    scaled.scale = Vec3(2.0f);
    REQUIRE(scene.getComponent<Transform>(camera).setLocal(scaled));
    const TechEngine::Mat4 sceneWorld = scene.getComponent<Transform>(camera).getWorldMatrix();
    const Entity path = addCameraPath(scene);
    addPathKey(scene, path, 0.0f, Vec3(0.0f), CameraPathInterpolation::Linear, 40.0f, 2.0f);
    addPathKey(scene, path, 2.0f, Vec3(10.0f, 0.0f, 0.0f), CameraPathInterpolation::Linear, 80.0f, 6.0f);

    FramePacket packet;
    bool warnedNoCamera = false;
    TechEngine::FrameExtraction::extractFramePacket(scene, previewing(path, 1.0f), warnedNoCamera, packet);

    REQUIRE(packet.hasMainCamera);
    const PacketSceneCamera& previewed = packet.cameras[packet.mainCamera];
    CHECK(previewed.entity == camera);
    CHECK(previewed.previewed);
    CHECK(nearPoint(Vec3(previewed.camera.world[3]), Vec3(5.0f, 0.0f, 0.0f)));
    CHECK(glm::length(Vec3(previewed.camera.world[0])) == Approx(2.0f));
    CHECK(previewed.camera.settings.verticalFieldOfView == Approx(60.0f));
    CHECK(previewed.camera.settings.exposure == Approx(4.0f));
    CHECK(previewed.camera.settings.nearPlane == 0.5f);
    CHECK(previewed.camera.settings.farPlane == 50.0f);

    CHECK(scene.getComponent<Transform>(camera).getWorldMatrix() == sceneWorld);
    CHECK(scene.getComponent<Camera>(camera).verticalFieldOfView == 30.0f);
    CHECK(scene.getComponent<Camera>(camera).exposure == -1.0f);
}

TEST_CASE("a preview needs no camera path extracted, and extracting them does not change what it previews", "[client][extraction][camera][path][preview]") {
    ComponentRegistry registry;
    Scene scene(registerCameraPathFrameComponents(registry));
    addSceneCamera(scene, true, Vec3(0.0f, 0.0f, 5.0f));
    const Entity path = addCameraPath(scene);
    addPathKey(scene, path, 0.0f, Vec3(0.0f), CameraPathInterpolation::Linear);
    addPathKey(scene, path, 2.0f, Vec3(10.0f, 0.0f, 0.0f), CameraPathInterpolation::Linear);

    FrameExtractionOptions both = previewing(path, 1.0f);
    both.extractsCameraPaths = true;
    FramePacket alone;
    FramePacket withPaths;
    bool warnedNoCamera = false;
    TechEngine::FrameExtraction::extractFramePacket(scene, previewing(path, 1.0f), warnedNoCamera, alone);
    TechEngine::FrameExtraction::extractFramePacket(scene, both, warnedNoCamera, withPaths);

    CHECK(alone.cameraPaths.empty());
    CHECK(withPaths.cameraPaths.size() == 1);
    REQUIRE(alone.hasMainCamera);
    REQUIRE(withPaths.hasMainCamera);
    CHECK(alone.cameras[alone.mainCamera].camera.world == withPaths.cameras[withPaths.mainCamera].camera.world);
    CHECK(alone.cameras[alone.mainCamera].previewed);
}

TEST_CASE("an inactive preview, or one whose path is dead, holds no CameraPath or has no keys, leaves every camera as the scene has it", "[client][extraction][camera][path][preview]") {
    ComponentRegistry registry;
    Scene scene(registerCameraPathFrameComponents(registry));
    const Entity camera = addSceneCamera(scene, true, Vec3(0.0f, 0.0f, 5.0f));
    const Entity path = addCameraPath(scene);
    addPathKey(scene, path, 0.0f, Vec3(0.0f), CameraPathInterpolation::Linear);
    addPathKey(scene, path, 2.0f, Vec3(10.0f, 0.0f, 0.0f), CameraPathInterpolation::Linear);

    FrameExtractionOptions options = previewing(path, 1.0f);
    SECTION("inactive") {
        options.preview.active = false;
    }

    SECTION("a dead path") {
        REQUIRE(scene.destroyEntity(path));
    }

    SECTION("an entity with no CameraPath") {
        options.preview.path = camera;
    }

    SECTION("no path named") {
        options.preview.path = Entity{};
    }

    SECTION("a path with no keys") {
        options.preview.path = addCameraPath(scene);
    }

    FramePacket packet;
    bool warnedNoCamera = false;
    TechEngine::FrameExtraction::extractFramePacket(scene, options, warnedNoCamera, packet);

    const PacketSceneCamera* extracted = findCamera(packet, camera);
    REQUIRE(extracted != nullptr);
    CHECK_FALSE(extracted->previewed);
    CHECK(extracted->camera.world == scene.getComponent<Transform>(camera).getWorldMatrix());
    CHECK(extracted->camera.settings.verticalFieldOfView == 30.0f);
    CHECK(extracted->camera.settings.exposure == -1.0f);
}

TEST_CASE("a preview of a path that names a camera moves that camera's entry and leaves the main camera's alone", "[client][extraction][camera][path][preview]") {
    ComponentRegistry registry;
    Scene scene(registerCameraPathFrameComponents(registry));
    const Entity main = addSceneCamera(scene, true, Vec3(0.0f, 0.0f, 5.0f));
    const Entity named = addSceneCamera(scene, false, Vec3(0.0f, 3.0f, 0.0f));
    const Entity path = addCameraPath(scene);
    scene.getComponent<CameraPath>(path).camera = named;
    addPathKey(scene, path, 0.0f, Vec3(0.0f), CameraPathInterpolation::Linear);
    addPathKey(scene, path, 2.0f, Vec3(10.0f, 0.0f, 0.0f), CameraPathInterpolation::Linear);

    FramePacket packet;
    bool warnedNoCamera = false;
    TechEngine::FrameExtraction::extractFramePacket(scene, previewing(path, 1.0f), warnedNoCamera, packet);

    const PacketSceneCamera* namedCamera = findCamera(packet, named);
    const PacketSceneCamera* mainCamera = findCamera(packet, main);
    REQUIRE(namedCamera != nullptr);
    REQUIRE(mainCamera != nullptr);
    CHECK(namedCamera->previewed);
    CHECK(nearPoint(Vec3(namedCamera->camera.world[3]), Vec3(5.0f, 0.0f, 0.0f)));
    CHECK_FALSE(mainCamera->previewed);
    CHECK(mainCamera->camera.world == scene.getComponent<Transform>(main).getWorldMatrix());
}

TEST_CASE("a preview past the last key of a path that does not loop holds the last key", "[client][extraction][camera][path][preview]") {
    ComponentRegistry registry;
    Scene scene(registerCameraPathFrameComponents(registry));
    addSceneCamera(scene, true, Vec3(0.0f, 0.0f, 5.0f));
    const Entity path = addCameraPath(scene);
    addPathKey(scene, path, 0.0f, Vec3(0.0f), CameraPathInterpolation::Linear);
    addPathKey(scene, path, 2.0f, Vec3(10.0f, 0.0f, 0.0f), CameraPathInterpolation::Linear, 80.0f, 6.0f);

    FramePacket packet;
    bool warnedNoCamera = false;
    TechEngine::FrameExtraction::extractFramePacket(scene, previewing(path, 50.0f), warnedNoCamera, packet);

    REQUIRE(packet.hasMainCamera);
    const PacketSceneCamera& previewed = packet.cameras[packet.mainCamera];
    CHECK(nearPoint(Vec3(previewed.camera.world[3]), Vec3(10.0f, 0.0f, 0.0f)));
    CHECK(previewed.camera.settings.verticalFieldOfView == Approx(80.0f));
    CHECK(previewed.camera.settings.exposure == Approx(6.0f));
}

TEST_CASE("a camera's packet entry is not previewed after the preview ends, in a reused packet", "[client][extraction][camera][path][preview]") {
    ComponentRegistry registry;
    Scene scene(registerCameraPathFrameComponents(registry));
    const Entity camera = addSceneCamera(scene, true, Vec3(0.0f, 0.0f, 5.0f));
    const Entity path = addCameraPath(scene);
    addPathKey(scene, path, 0.0f, Vec3(0.0f), CameraPathInterpolation::Linear);
    addPathKey(scene, path, 2.0f, Vec3(10.0f, 0.0f, 0.0f), CameraPathInterpolation::Linear);

    FramePacket packet;
    bool warnedNoCamera = false;
    TechEngine::FrameExtraction::extractFramePacket(scene, previewing(path, 1.0f), warnedNoCamera, packet);
    TechEngine::FrameExtraction::extractFramePacket(scene, {}, warnedNoCamera, packet);

    const PacketSceneCamera* extracted = findCamera(packet, camera);
    REQUIRE(extracted != nullptr);
    CHECK_FALSE(extracted->previewed);
    CHECK(extracted->camera.world == scene.getComponent<Transform>(camera).getWorldMatrix());
}

TEST_CASE("a look-at key's marker faces the key's target, not the key entity's own rotation", "[client][extraction][camera][path]") {
    ComponentRegistry registry;
    Scene scene(registerCameraPathFrameComponents(registry));
    const Entity target = scene.createEntity();
    place(scene, target, Vec3(10.0f, 0.0f, 0.0f));
    const Entity path = addCameraPath(scene);
    const Entity aimed = addPathKey(scene, path, 0.0f, Vec3(0.0f), CameraPathInterpolation::Linear);
    scene.getComponent<CameraPathKey>(aimed).lookAtTarget = target;
    addPathKey(scene, path, 1.0f, Vec3(0.0f, 0.0f, 5.0f), CameraPathInterpolation::Linear);

    FramePacket packet;
    bool warnedNoCamera = false;
    TechEngine::FrameExtraction::extractFramePacket(scene, withCameraPaths(), warnedNoCamera, packet);

    const PacketCameraPath* extracted = findPath(packet, path);
    REQUIRE(extracted != nullptr);
    REQUIRE(extracted->keyCount == 2);
    const TechEngine::PacketCameraPathKey& key = packet.cameraPathKeys[extracted->firstKey];
    REQUIRE(key.entity == aimed);
    const Vec3 forward = glm::normalize(-Vec3(key.world[2]));
    CHECK(nearPoint(forward, Vec3(1.0f, 0.0f, 0.0f)));
    CHECK(nearPoint(Vec3(key.world[3]), Vec3(0.0f)));
}
