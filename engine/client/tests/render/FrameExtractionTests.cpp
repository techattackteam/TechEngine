#include <TechEngine/client/render/FrameExtraction.hpp>
#include <TechEngine/client/render/FramePacket.hpp>
#include <TechEngine/core/components/Camera.hpp>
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

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <vector>

using TechEngine::AssetRef;
using TechEngine::Camera;
using TechEngine::ComponentRegistry;
using TechEngine::DirectionalLight;
using TechEngine::Entity;
using TechEngine::FramePacket;
using TechEngine::Material;
using TechEngine::MaterialSlot;
using TechEngine::Mesh;
using TechEngine::MeshRenderer;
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
    registry.registerComponent<TechEngine::Hierarchy>(TechEngine::Hierarchy::tag);
    registry.registerComponent<Transform>(Transform::tag);
    registry.registerComponent<TechEngine::Name>(TechEngine::Name::tag);
    return registry;
}

static ComponentRegistry& registerFrameComponents(ComponentRegistry& registry) {
    registerSceneComponents(registry);
    registry.registerComponent<MeshRenderer>(MeshRenderer::tag);
    registry.registerComponent<Camera>(Camera::tag);
    registry.registerComponent<DirectionalLight>(DirectionalLight::tag);
    registry.registerComponent<PointLight>(PointLight::tag);
    registry.registerComponent<SpotLight>(SpotLight::tag);
    registry.registerComponent<SkyLight>(SkyLight::tag);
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
    const bool parented = scene.setParent(child, parent, scene.getChildren(parent).size());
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
    TechEngine::FrameExtraction::extractFramePacket(scene, warnedNoCamera, packet);

    REQUIRE(packet.instances.size() == 2);
    const PacketInstance* placed = findInstance(packet, child);
    REQUIRE(placed != nullptr);
    CHECK(placed->world == scene.getComponent<Transform>(child).getWorldMatrix());
    CHECK(placed->world[3].x == 10.0f);
    CHECK(placed->world[3].y == 2.0f);
    CHECK(placed->mesh == ResourceHandle<Mesh>{7, 1});
    REQUIRE(placed->materialCount == 2);
    REQUIRE(placed->firstMaterial + placed->materialCount <= packet.materials.size());
    CHECK(packet.materials[placed->firstMaterial] == ResourceHandle<Material>{3, 1});
    CHECK(packet.materials[placed->firstMaterial + 1] == ResourceHandle<Material>{5, 1});

    const PacketInstance* single = findInstance(packet, other);
    REQUIRE(single != nullptr);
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
    TechEngine::FrameExtraction::extractFramePacket(scene, warnedNoCamera, packet);
    CHECK(packet.instances.empty());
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
    TechEngine::FrameExtraction::extractFramePacket(scene, warnedNoCamera, packet);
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
    TechEngine::FrameExtraction::extractFramePacket(scene, warnedNoCamera, packet);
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
    TechEngine::FrameExtraction::extractFramePacket(scene, warnedNoCamera, packet);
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
    TechEngine::FrameExtraction::extractFramePacket(scene, warnedNoCamera, packet);
    REQUIRE(packet.instances.size() == 32);
    REQUIRE(packet.materials.size() == 64);
    const std::size_t instanceCapacity = packet.instances.capacity();
    const std::size_t materialCapacity = packet.materials.capacity();

    for (std::size_t i = 1; i < entities.size(); i++) {
        const bool destroyed = scene.destroyEntity(entities[i]);
        REQUIRE(destroyed);
    }
    TechEngine::FrameExtraction::extractFramePacket(scene, warnedNoCamera, packet);
    REQUIRE(packet.instances.size() == 1);
    CHECK(packet.instances.front().entity == entities.front());
    CHECK(packet.materials.size() == 2);
    CHECK(packet.instances.capacity() == instanceCapacity);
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
    TechEngine::FrameExtraction::extractFramePacket(scene, warnedNoCamera, packet);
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
    TechEngine::FrameExtraction::extractFramePacket(scene, warnedNoCamera, packet);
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
    TechEngine::FrameExtraction::extractFramePacket(scene, warnedNoCamera, packet);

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
    TechEngine::FrameExtraction::extractFramePacket(scene, warnedNoCamera, packet);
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
    TechEngine::FrameExtraction::extractFramePacket(scene, warnedNoCamera, packet);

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
    TechEngine::FrameExtraction::extractFramePacket(scene, warnedNoCamera, packet);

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
    TechEngine::FrameExtraction::extractFramePacket(scene, warnedNoCamera, packet);
    REQUIRE(packet.hasSun);
    CHECK(packet.directionalLights[packet.sunIndex].entity == morning);

    scene.getComponent<DirectionalLight>(morning).sun = false;
    scene.getComponent<DirectionalLight>(evening).sun = true;
    TechEngine::FrameExtraction::extractFramePacket(scene, warnedNoCamera, packet);

    REQUIRE(packet.hasSun);
    CHECK(packet.directionalLights[packet.sunIndex].entity == evening);
}

TEST_CASE("a scene whose registry has no camera or light types gives empty lists", "[client][extraction][light][camera]") {
    ComponentRegistry registry;
    Scene scene(registerSceneComponents(registry));
    scene.createEntity();

    FramePacket packet;
    bool warnedNoCamera = false;
    TechEngine::FrameExtraction::extractFramePacket(scene, warnedNoCamera, packet);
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
    TechEngine::FrameExtraction::extractFramePacket(scene, warnedNoCamera, packet);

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
    TechEngine::FrameExtraction::extractFramePacket(scene, warnedNoCamera, packet);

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
    TechEngine::FrameExtraction::extractFramePacket(scene, warnedNoCamera, packet);
    REQUIRE(packet.hasSkyLight);
    CHECK(packet.skyLight.intensity == 10000.0f);

    scene.getComponent<SkyLight>(day).active = false;
    scene.getComponent<SkyLight>(night).active = true;
    TechEngine::FrameExtraction::extractFramePacket(scene, warnedNoCamera, packet);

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
    TechEngine::FrameExtraction::extractFramePacket(scene, warnedNoCamera, packet);
    REQUIRE(packet.hasSkyLight);

    scene.removeComponent<SkyLight>(sky);
    TechEngine::FrameExtraction::extractFramePacket(scene, warnedNoCamera, packet);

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
    TechEngine::FrameExtraction::extractFramePacket(scene, warnedNoCamera, packet);
    REQUIRE(packet.cameras.size() == 2);
    REQUIRE(packet.pointLights.size() == 2);

    const bool destroyed = scene.destroyEntity(gone);
    REQUIRE(destroyed);
    TechEngine::FrameExtraction::extractFramePacket(scene, warnedNoCamera, packet);
    REQUIRE(packet.cameras.size() == 1);
    CHECK(packet.cameras.front().entity == kept);
    REQUIRE(packet.hasMainCamera);
    CHECK(packet.mainCamera == 0);
    CHECK(packet.directionalLights.empty());
    REQUIRE(packet.pointLights.size() == 1);
    CHECK(packet.pointLights.front().entity == kept);
    CHECK(packet.spotLights.empty());
}
