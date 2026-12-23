#include <TechEngine/core/components/Camera.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/scene/ComponentFlag.hpp>
#include <TechEngine/core/scene/ComponentRegistry.hpp>
#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/core/scene/Scene.hpp>
#include <TechEngine/core/scene/SceneAsset.hpp>
#include <TechEngine/core/serialization/FieldLabels.hpp>
#include <TechEngine/testing/LogCapture.hpp>

#include <scene/SceneTestRegistry.hpp>
#include <serialization/FieldRecorder.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <string>
#include <system_error>
#include <vector>

using TechEngine::Camera;
using TechEngine::ClipPlanes;
using TechEngine::ComponentFlag;
using TechEngine::ComponentRegistry;
using TechEngine::Entity;
using TechEngine::FieldLabels;
using TechEngine::ResourceId;
using TechEngine::Scene;
using TechEngine::SceneAsset;
using TechEngineTests::FieldRecorder;
using TechEngineTests::RecordedField;

static constexpr ResourceId CAMERA_SCENE_ID{0x5EC0FFEE0000CA01};
static constexpr const char* NO_CAMERA_WARNING = "No entity has a Camera with main set";

static ComponentRegistry& registerCameraComponents(ComponentRegistry& registry) {
    TechEngineTests::registerBuiltInSceneComponents(registry);
    registry.registerComponent<Camera, &Camera::main>(Camera::tag);
    return registry;
}

static Entity createChild(Scene& scene, const Entity parent) {
    const Entity child = scene.createEntity();
    const bool parented = scene.setParent(child, parent, scene.getChildren(parent).size());
    REQUIRE(parented);
    return child;
}

static void addCamera(Scene& scene, const Entity entity, const bool main) {
    Camera camera;
    camera.main = main;
    scene.addComponent<Camera>(entity, camera);
}

static std::size_t countNoCameraWarnings(const TechEngineTests::LogCaptureGuard& logs) {
    std::size_t count = 0;
    for (const std::string& message: logs.getMessages()) {
        if (message.find(NO_CAMERA_WARNING) != std::string::npos) {
            count++;
        }
    }
    return count;
}

TEST_CASE("the first entity in hierarchy order whose Camera is main is the main camera", "[core][camera]") {
    ComponentRegistry registry;
    Scene scene(registerCameraComponents(registry));
    const Entity first = scene.createEntity();
    const Entity second = scene.createEntity();
    const Entity notMain = createChild(scene, first);
    const Entity deep = createChild(scene, createChild(scene, first));
    const Entity laterSibling = createChild(scene, first);
    addCamera(scene, notMain, false);
    addCamera(scene, laterSibling, true);
    addCamera(scene, second, true);

    SECTION("a later child of the first root wins over the second root") {
        Entity camera;
        bool warnedNone = false;
        CHECK(Camera::findMainCamera(scene, camera, warnedNone));
        CHECK(camera == laterSibling);
    }

    SECTION("a camera deeper in an earlier subtree wins over a later sibling of its ancestor") {
        addCamera(scene, deep, true);

        Entity camera;
        bool warnedNone = false;
        CHECK(Camera::findMainCamera(scene, camera, warnedNone));
        CHECK(camera == deep);
    }

    SECTION("a root before every other camera wins") {
        addCamera(scene, first, true);

        Entity camera;
        bool warnedNone = false;
        CHECK(Camera::findMainCamera(scene, camera, warnedNone));
        CHECK(camera == first);
    }
}

TEST_CASE("a scene whose only Camera is not main has no main camera", "[core][camera]") {
    ComponentRegistry registry;
    Scene scene(registerCameraComponents(registry));
    addCamera(scene, scene.createEntity(), false);
    const TechEngineTests::LogCaptureGuard logs{TechEngine::Level::Warn};

    Entity camera;
    bool warnedNone = false;
    CHECK_FALSE(Camera::findMainCamera(scene, camera, warnedNone));
    CHECK_FALSE(camera.valid());
}

TEST_CASE("a scene with no main camera returns none and warns once for the same flag", "[core][camera]") {
    ComponentRegistry registry;
    Scene scene(registerCameraComponents(registry));
    scene.createEntity();
    const TechEngineTests::LogCaptureGuard logs{TechEngine::Level::Warn};

    Entity camera;
    bool warnedNone = false;
    CHECK_FALSE(Camera::findMainCamera(scene, camera, warnedNone));
    CHECK_FALSE(Camera::findMainCamera(scene, camera, warnedNone));
    CHECK_FALSE(Camera::findMainCamera(scene, camera, warnedNone));

    CHECK_FALSE(camera.valid());
    CHECK(warnedNone);
    CHECK(countNoCameraWarnings(logs) == 1);
}

TEST_CASE("an empty scene has no main camera and warns", "[core][camera]") {
    ComponentRegistry registry;
    const Scene scene(registerCameraComponents(registry));
    const TechEngineTests::LogCaptureGuard logs{TechEngine::Level::Warn};

    Entity camera;
    bool warnedNone = false;
    CHECK_FALSE(Camera::findMainCamera(scene, camera, warnedNone));
    CHECK(countNoCameraWarnings(logs) == 1);
}

TEST_CASE("finding a main camera clears the flag, so a scene that loses it warns again", "[core][camera]") {
    ComponentRegistry registry;
    Scene scene(registerCameraComponents(registry));
    const Entity entity = scene.createEntity();
    const TechEngineTests::LogCaptureGuard logs{TechEngine::Level::Warn};
    Entity camera;
    bool warnedNone = false;
    CHECK_FALSE(Camera::findMainCamera(scene, camera, warnedNone));

    addCamera(scene, entity, true);
    CHECK(Camera::findMainCamera(scene, camera, warnedNone));
    CHECK_FALSE(warnedNone);

    scene.getComponent<Camera>(entity).main = false;
    CHECK_FALSE(Camera::findMainCamera(scene, camera, warnedNone));
    CHECK(countNoCameraWarnings(logs) == 2);
}

TEST_CASE("a scene saves and loads every Camera field", "[core][camera][scene]") {
    Camera saved;
    saved.verticalFieldOfView = 45.0f;
    saved.nearPlane = 0.25f;
    saved.farPlane = 250.0f;
    saved.exposure = 9.5f;
    saved.main = false;
    std::vector<std::byte> bytes;
    {
        ComponentRegistry registry;
        Scene source(registerCameraComponents(registry));
        source.addComponent<Camera>(source.createEntity(), saved);
        SceneAsset{CAMERA_SCENE_ID}.write(source, bytes);
    }

    ComponentRegistry registry;
    Scene loaded(registerCameraComponents(registry));
    SceneAsset asset;
    const std::error_code readError = asset.read(bytes, loaded);
    REQUIRE(!readError);
    const std::vector<Entity> roots = loaded.getRoots();
    REQUIRE(roots.size() == 1);
    REQUIRE(loaded.hasComponent<Camera>(roots[0]));
    const Camera& camera = loaded.getComponent<Camera>(roots[0]);
    CHECK(camera.verticalFieldOfView == saved.verticalFieldOfView);
    CHECK(camera.nearPlane == saved.nearPlane);
    CHECK(camera.farPlane == saved.farPlane);
    CHECK(camera.exposure == saved.exposure);
    CHECK(camera.main == saved.main);
}

TEST_CASE("a scene does not save a camera's cut count, so a loaded camera starts at zero", "[core][camera][scene]") {
    Camera saved;
    saved.cutCount = 7;
    std::vector<std::byte> bytes;
    {
        ComponentRegistry registry;
        Scene source(registerCameraComponents(registry));
        source.addComponent<Camera>(source.createEntity(), saved);
        SceneAsset{CAMERA_SCENE_ID}.write(source, bytes);
    }

    ComponentRegistry registry;
    Scene loaded(registerCameraComponents(registry));
    SceneAsset asset;
    const std::error_code readError = asset.read(bytes, loaded);
    REQUIRE(!readError);
    const std::vector<Entity> roots = loaded.getRoots();
    REQUIRE(roots.size() == 1);
    CHECK(loaded.getComponent<Camera>(roots[0]).cutCount == 0);
}

static bool contains(const std::vector<Entity>& entities, const Entity entity) {
    for (const Entity candidate: entities) {
        if (candidate == entity) {
            return true;
        }
    }
    return false;
}

TEST_CASE("setting a camera main turns main off on every other camera and lists each one", "[core][camera][flag]") {
    ComponentRegistry registry;
    Scene scene(registerCameraComponents(registry));
    const Entity first = scene.createEntity();
    const Entity second = createChild(scene, first);
    const Entity off = scene.createEntity();
    const Entity target = scene.createEntity();
    addCamera(scene, first, true);
    addCamera(scene, second, true);
    addCamera(scene, off, false);
    addCamera(scene, target, false);

    bool wasSet = true;
    std::vector<Entity> cleared;
    CHECK(ComponentFlag::setOnly(scene, &Camera::main, target, wasSet, cleared));

    CHECK_FALSE(wasSet);
    CHECK(scene.getComponent<Camera>(target).main);
    CHECK_FALSE(scene.getComponent<Camera>(first).main);
    CHECK_FALSE(scene.getComponent<Camera>(second).main);
    CHECK_FALSE(scene.getComponent<Camera>(off).main);
    CHECK(cleared.size() == 2);
    CHECK(contains(cleared, first));
    CHECK(contains(cleared, second));
    CHECK(ComponentFlag::count(scene, &Camera::main) == 1);
}

TEST_CASE("setting the camera that is already main changes nothing, clears nothing and reports it was set", "[core][camera][flag]") {
    ComponentRegistry registry;
    Scene scene(registerCameraComponents(registry));
    const Entity only = scene.createEntity();
    const Entity off = scene.createEntity();
    addCamera(scene, only, true);
    addCamera(scene, off, false);

    bool wasSet = false;
    std::vector<Entity> cleared;
    CHECK(ComponentFlag::setOnly(scene, &Camera::main, only, wasSet, cleared));
    CHECK(wasSet);
    CHECK(scene.getComponent<Camera>(only).main);
    CHECK_FALSE(scene.getComponent<Camera>(off).main);
    CHECK(cleared.empty());
}

TEST_CASE("setting main on an entity with no Camera is refused and changes nothing", "[core][camera][flag]") {
    ComponentRegistry registry;
    Scene scene(registerCameraComponents(registry));
    const Entity camera = scene.createEntity();
    const Entity bare = scene.createEntity();
    addCamera(scene, camera, true);

    bool wasSet = false;
    std::vector<Entity> cleared;
    CHECK_FALSE(ComponentFlag::setOnly(scene, &Camera::main, bare, wasSet, cleared));
    CHECK_FALSE(ComponentFlag::setOnly(scene, &Camera::main, Entity{}, wasSet, cleared));
    CHECK(scene.getComponent<Camera>(camera).main);
    CHECK_FALSE(scene.hasComponent<Camera>(bare));
    CHECK(cleared.empty());
}

TEST_CASE("only cameras with main set are counted, and a scene without the Camera type has none", "[core][camera]") {
    SECTION("cameras with and without main") {
        ComponentRegistry registry;
        Scene scene(registerCameraComponents(registry));
        CHECK(ComponentFlag::count(scene, &Camera::main) == 0);
        addCamera(scene, scene.createEntity(), false);
        CHECK(ComponentFlag::count(scene, &Camera::main) == 0);
        addCamera(scene, createChild(scene, scene.createEntity()), true);
        addCamera(scene, scene.createEntity(), true);
        CHECK(ComponentFlag::count(scene, &Camera::main) == 2);
    }

    SECTION("a registry that never registered Camera") {
        ComponentRegistry registry;
        TechEngineTests::registerBuiltInSceneComponents(registry);
        Scene scene(registry);
        scene.createEntity();
        CHECK(ComponentFlag::count(scene, &Camera::main) == 0);
    }
}

static std::vector<std::byte> twoMainCameraScene() {
    std::vector<std::byte> bytes;
    ComponentRegistry registry;
    Scene source(registerCameraComponents(registry));
    const Entity first = source.createEntity();
    const Entity second = source.createEntity();
    addCamera(source, first, true);
    addCamera(source, second, true);
    SceneAsset{CAMERA_SCENE_ID}.write(source, bytes);
    return bytes;
}

TEST_CASE("a loaded scene with two main cameras warns once, keeps both, and the first in hierarchy order wins", "[core][camera][scene]") {
    const std::vector<std::byte> bytes = twoMainCameraScene();
    ComponentRegistry registry;
    Scene loaded(registerCameraComponents(registry));
    const TechEngineTests::LogCaptureGuard logs{TechEngine::Level::Warn};

    SceneAsset asset;
    const std::error_code readError = asset.read(bytes, loaded);
    REQUIRE(!readError);
    CHECK(logs.getMessages().size() == 1);
    CHECK(ComponentFlag::count(loaded, &Camera::main) == 2);

    const std::vector<Entity> roots = loaded.getRoots();
    REQUIRE(roots.size() == 2);
    Entity camera;
    bool warnedNone = false;
    CHECK(Camera::findMainCamera(loaded, camera, warnedNone));
    CHECK(camera == roots[0]);
}

TEST_CASE("a loaded scene with one main camera does not warn", "[core][camera][scene]") {
    std::vector<std::byte> bytes;
    {
        ComponentRegistry registry;
        Scene source(registerCameraComponents(registry));
        addCamera(source, source.createEntity(), true);
        addCamera(source, source.createEntity(), false);
        SceneAsset{CAMERA_SCENE_ID}.write(source, bytes);
    }
    ComponentRegistry registry;
    Scene loaded(registerCameraComponents(registry));
    const TechEngineTests::LogCaptureGuard logs{TechEngine::Level::Warn};

    SceneAsset asset;
    const std::error_code readError = asset.read(bytes, loaded);
    REQUIRE(!readError);
    CHECK(logs.getMessages().empty());
}

TEST_CASE("a camera's projection puts its near plane at depth -1 and its field of view's top edge at the top of the view", "[core][camera]") {
    Camera camera;
    camera.verticalFieldOfView = 90.0f;
    camera.nearPlane = 0.5f;
    camera.farPlane = 100.0f;

    const TechEngine::Mat4 projection = camera.getProjection(2.0f);

    const TechEngine::Vec4 nearTopRight = projection * TechEngine::Vec4(1.0f, 0.5f, -0.5f, 1.0f);
    CHECK(nearTopRight.x / nearTopRight.w == Catch::Approx(1.0f));
    CHECK(nearTopRight.y / nearTopRight.w == Catch::Approx(1.0f));
    CHECK(nearTopRight.z / nearTopRight.w == Catch::Approx(-1.0f));
    const TechEngine::Vec4 farCentre = projection * TechEngine::Vec4(0.0f, 0.0f, -100.0f, 1.0f);
    CHECK(farCentre.z / farCentre.w == Catch::Approx(1.0f));
}

static Camera cameraWithPlanes(const float nearPlane, const float farPlane) {
    Camera camera;
    camera.nearPlane = nearPlane;
    camera.farPlane = farPlane;
    return camera;
}

static float depthAt(const TechEngine::Mat4& projection, const float distance) {
    const TechEngine::Vec4 clip = projection * TechEngine::Vec4(0.0f, 0.0f, -distance, 1.0f);
    return clip.z / clip.w;
}

TEST_CASE("a camera's clip planes are its own when the far one is already beyond the near one", "[core][camera][planes]") {
    const ClipPlanes usual = cameraWithPlanes(0.1f, 1000.0f).getClipPlanes();
    CHECK(usual.nearPlane == 0.1f);
    CHECK(usual.farPlane == 1000.0f);

    const ClipPlanes nearest = cameraWithPlanes(Camera::MIN_NEAR_PLANE, 0.5f).getClipPlanes();
    CHECK(nearest.nearPlane == Camera::MIN_NEAR_PLANE);
    CHECK(nearest.farPlane == 0.5f);
}

TEST_CASE("a camera's far plane at or before its near plane moves just beyond it, and the near plane does not move", "[core][camera][planes]") {
    for (const float farPlane: {5.0f, 5.01f, 1.0f, 0.0f, -10.0f}) {
        INFO("far " << farPlane);
        const ClipPlanes planes = cameraWithPlanes(5.0f, farPlane).getClipPlanes();
        CHECK(planes.nearPlane == 5.0f);
        CHECK(planes.farPlane == Catch::Approx(5.0f * Camera::MIN_FAR_TO_NEAR_RATIO));
    }
}

TEST_CASE("a camera's near plane at zero or behind the camera counts as the nearest one allowed", "[core][camera][planes]") {
    for (const float nearPlane: {0.0f, -1.0f, 0.001f}) {
        INFO("near " << nearPlane);
        const ClipPlanes planes = cameraWithPlanes(nearPlane, 100.0f).getClipPlanes();
        CHECK(planes.nearPlane == Camera::MIN_NEAR_PLANE);
        CHECK(planes.farPlane == 100.0f);
    }
}

TEST_CASE("whatever a camera's two planes hold, its projection is finite and depth grows from the near plane to the far one", "[core][camera][planes]") {
    const std::vector<float> distances{-10.0f, 0.0f, 0.01f, 0.1f, 5.0f, 1000.0f, 1e6f};
    for (const float nearPlane: distances) {
        for (const float farPlane: distances) {
            INFO("near " << nearPlane << ", far " << farPlane);
            const Camera camera = cameraWithPlanes(nearPlane, farPlane);
            const ClipPlanes planes = camera.getClipPlanes();
            const TechEngine::Mat4 projection = camera.getProjection(1.0f);

            CHECK(planes.nearPlane > 0.0f);
            CHECK(planes.farPlane > planes.nearPlane);
            CHECK(std::isfinite(projection[2][2]));
            CHECK(std::isfinite(projection[3][2]));
            CHECK(depthAt(projection, planes.nearPlane) == Catch::Approx(-1.0f).margin(0.001));
            CHECK(depthAt(projection, planes.farPlane) == Catch::Approx(1.0f).margin(0.001));
        }
    }
}

TEST_CASE("a scene keeps a camera's reversed planes as written, and the loaded camera still projects", "[core][camera][planes][scene]") {
    std::vector<std::byte> bytes;
    {
        ComponentRegistry registry;
        Scene source(registerCameraComponents(registry));
        source.addComponent<Camera>(source.createEntity(), cameraWithPlanes(10.0f, 1.0f));
        SceneAsset{CAMERA_SCENE_ID}.write(source, bytes);
    }

    ComponentRegistry registry;
    Scene loaded(registerCameraComponents(registry));
    SceneAsset asset;
    const std::error_code readError = asset.read(bytes, loaded);
    REQUIRE(!readError);
    const std::vector<Entity> roots = loaded.getRoots();
    REQUIRE(roots.size() == 1);
    const Camera& camera = loaded.getComponent<Camera>(roots[0]);
    CHECK(camera.nearPlane == 10.0f);
    CHECK(camera.farPlane == 1.0f);
    CHECK(depthAt(camera.getProjection(1.0f), 10.0f) == Catch::Approx(-1.0f).margin(0.001));
}

TEST_CASE("a camera's near and far ranges stop at each other, and never close whatever the two planes hold", "[core][camera][planes][labels]") {
    Camera camera = cameraWithPlanes(10.0f, 70.0f);
    FieldRecorder recorder;
    visit(recorder, camera);
    REQUIRE(recorder.recordedLabels.size() == 5);
    CHECK(recorder.recordedLabels[1].max == Catch::Approx(70.0f / Camera::MIN_FAR_TO_NEAR_RATIO));
    CHECK(recorder.recordedLabels[2].min == Catch::Approx(10.0f * Camera::MIN_FAR_TO_NEAR_RATIO));

    const std::vector<float> distances{-10.0f, 0.0f, 0.01f, 0.02f, 1000.0f, 1e6f};
    for (const float nearPlane: distances) {
        for (const float farPlane: distances) {
            INFO("near " << nearPlane << ", far " << farPlane);
            Camera extreme = cameraWithPlanes(nearPlane, farPlane);
            FieldRecorder extremeRecorder;
            visit(extremeRecorder, extreme);
            CHECK(extremeRecorder.recordedLabels[1].min < extremeRecorder.recordedLabels[1].max);
            CHECK(extremeRecorder.recordedLabels[2].min < extremeRecorder.recordedLabels[2].max);
        }
    }
}

TEST_CASE("a camera's labels keep its field of view inside a half turn and its near plane above zero", "[core][camera][labels]") {
    Camera camera;
    FieldRecorder recorder;

    visit(recorder, camera);

    REQUIRE(recorder.fields.size() == 5);
    REQUIRE(recorder.recordedLabels.size() == 5);
    CHECK(recorder.fields[0] == RecordedField{"verticalFieldOfView", "float"});
    const FieldLabels& fieldOfView = recorder.recordedLabels[0];
    CHECK(fieldOfView.min > 0.0f);
    CHECK(fieldOfView.max < 180.0f);
    CHECK(fieldOfView.min < fieldOfView.max);

    CHECK(recorder.fields[1] == RecordedField{"nearPlane", "float"});
    const FieldLabels& nearPlane = recorder.recordedLabels[1];
    CHECK(nearPlane.min > 0.0f);
    CHECK(nearPlane.min < nearPlane.max);

    CHECK(recorder.fields[2] == RecordedField{"farPlane", "float"});
    const FieldLabels& farPlane = recorder.recordedLabels[2];
    CHECK(farPlane.min > 0.0f);
    CHECK(farPlane.max > nearPlane.max);

    CHECK(recorder.fields[3] == RecordedField{"exposure", "float"});
    CHECK(recorder.recordedLabels[3].min < recorder.recordedLabels[3].max);

    for (std::size_t i = 0; i < recorder.fields.size(); i++) {
        INFO(recorder.fields[i].name);
        CHECK_FALSE(recorder.recordedLabels[i].tooltip.empty());
    }

    CHECK(camera.verticalFieldOfView >= fieldOfView.min);
    CHECK(camera.verticalFieldOfView <= fieldOfView.max);
    CHECK(camera.nearPlane >= nearPlane.min);
    CHECK(camera.farPlane <= farPlane.max);
}
