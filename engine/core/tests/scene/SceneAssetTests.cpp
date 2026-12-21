#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/base/stringid/StringId.hpp>
#include <TechEngine/core/components/Hierarchy.hpp>
#include <TechEngine/core/components/Name.hpp>
#include <TechEngine/core/components/Transform.hpp>
#include <TechEngine/core/jobs/JobSystem.hpp>
#include <TechEngine/core/resources/AssetRef.hpp>
#include <TechEngine/core/resources/ResourceCache.hpp>
#include <TechEngine/core/resources/ResourceHandle.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/scene/ComponentRegistry.hpp>
#include <TechEngine/core/scene/Scene.hpp>
#include <TechEngine/core/scene/SceneAsset.hpp>
#include <TechEngine/core/serialization/BlobHeader.hpp>
#include <TechEngine/core/serialization/ReadError.hpp>
#include <TechEngine/core/serialization/Reader.hpp>
#include <TechEngine/core/serialization/Writer.hpp>
#include <TechEngine/testing/AssertCapture.hpp>
#include <TechEngine/testing/LogCapture.hpp>
#include <TechEngine/testing/MemoryAssetSource.hpp>

#include <scene/SceneTestRegistry.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

using TechEngine::AssetRef;
using TechEngine::ComponentRegistry;
using TechEngine::Entity;
using TechEngine::Name;
using TechEngine::ReadError;
using TechEngine::ResourceCache;
using TechEngine::ResourceHandle;
using TechEngine::ResourceId;
using TechEngine::ResourceState;
using TechEngine::Scene;
using TechEngine::SceneAsset;
using TechEngine::SceneBytes;
using TechEngine::Transform;
using TechEngine::TransformValues;
using TechEngine::Vec3;

struct SceneAssetHealth {
    std::uint32_t value = 0;

    template<typename Archive>
    friend void visit(Archive& archive, SceneAssetHealth& health) {
        archive.field("value", health.value);
    }
};

struct SceneAssetNarrowHealth {
    std::uint16_t value = 0;

    template<typename Archive>
    friend void visit(Archive& archive, SceneAssetNarrowHealth& health) {
        archive.field("value", health.value);
    }
};

static constexpr ResourceId SCENE_ASSET_ID{0x5EC0FFEE12345678};

static TransformValues makeLocal(const float seed) {
    TransformValues values;
    values.position = Vec3(seed, seed * 2.0f, -seed);
    values.rotation = Transform::fromEulerDegrees(Vec3(seed * 10.0f, seed * 20.0f, seed * 30.0f));
    values.scale = Vec3(1.0f + seed, 2.0f, 0.5f + seed);
    return values;
}

static bool sameLocal(const TransformValues& left, const TransformValues& right) {
    return left.position == right.position && left.rotation == right.rotation && left.scale == right.scale;
}

struct SmallHierarchy {
    Entity root;
    Entity first;
    Entity second;
    Entity third;
    Entity grandchild;
};

// Children are created in one order and linked in another, so a writer that walks storage
// order instead of sibling order fails the round-trip.
static SmallHierarchy buildSmallHierarchy(Scene& scene) {
    SmallHierarchy hierarchy;
    hierarchy.root = scene.createEntity();
    hierarchy.third = scene.createEntity();
    hierarchy.first = scene.createEntity();
    hierarchy.grandchild = scene.createEntity();
    hierarchy.second = scene.createEntity();

    REQUIRE(scene.setParent(hierarchy.first, hierarchy.root, 0));
    REQUIRE(scene.setParent(hierarchy.second, hierarchy.root, 1));
    REQUIRE(scene.setParent(hierarchy.third, hierarchy.root, 2));
    REQUIRE(scene.setParent(hierarchy.grandchild, hierarchy.second, 0));

    REQUIRE(scene.getComponent<Transform>(hierarchy.root).setLocal(makeLocal(1.0f)));
    REQUIRE(scene.getComponent<Transform>(hierarchy.first).setLocal(makeLocal(2.0f)));
    REQUIRE(scene.getComponent<Transform>(hierarchy.second).setLocal(makeLocal(3.0f)));
    REQUIRE(scene.getComponent<Transform>(hierarchy.third).setLocal(makeLocal(4.0f)));
    REQUIRE(scene.getComponent<Transform>(hierarchy.grandchild).setLocal(makeLocal(5.0f)));
    return hierarchy;
}

static std::vector<std::byte> writeSmallHierarchyWithHealth(ComponentRegistry& registry) {
    Scene source(registry);
    const SmallHierarchy hierarchy = buildSmallHierarchy(source);
    source.addComponent<SceneAssetHealth>(hierarchy.first, SceneAssetHealth{77});

    std::vector<std::byte> bytes;
    SceneAsset{SCENE_ASSET_ID}.write(source, bytes);
    return bytes;
}

TEST_CASE("Transform carries payload and reference adapters and Hierarchy does not", "[core][scene]") {
    ComponentRegistry registry;
    TechEngineTests::registerBuiltInSceneComponents(registry);

    const TechEngine::ComponentTypeRecord* transform = registry.find(TechEngine::componentTypeId<Transform>());
    const TechEngine::ComponentTypeRecord* hierarchy = registry.find(TechEngine::componentTypeId<TechEngine::Hierarchy>());

    REQUIRE(transform != nullptr);
    REQUIRE(hierarchy != nullptr);
    CHECK(transform->writePayload != nullptr);
    CHECK(transform->readPayload != nullptr);
    CHECK(transform->visitReferences != nullptr);
    CHECK(hierarchy->writePayload == nullptr);
    CHECK(hierarchy->readPayload == nullptr);
    CHECK(hierarchy->visitReferences == nullptr);
}

TEST_CASE("a small hierarchy round-trips through a scene asset", "[core][scene]") {
    ComponentRegistry writeRegistry;
    TechEngineTests::registerBuiltInSceneComponents(writeRegistry);
    Scene source(writeRegistry);
    const SmallHierarchy written = buildSmallHierarchy(source);

    std::vector<std::byte> bytes;
    SceneAsset{SCENE_ASSET_ID}.write(source, bytes);
    REQUIRE(!bytes.empty());

    ComponentRegistry readRegistry;
    TechEngineTests::registerBuiltInSceneComponents(readRegistry);
    Scene loaded(readRegistry);
    SceneAsset asset;
    const std::error_code readError = asset.read(bytes, loaded);

    REQUIRE(!readError);
    REQUIRE(asset.id == SCENE_ASSET_ID);

    const std::vector<Entity> roots = loaded.getRoots();
    REQUIRE(roots.size() == 1);
    const std::vector<Entity> children = loaded.getChildren(roots[0]);
    REQUIRE(children.size() == 3);
    REQUIRE(loaded.getChildren(children[0]).empty());
    REQUIRE(loaded.getChildren(children[2]).empty());
    const std::vector<Entity> grandchildren = loaded.getChildren(children[1]);
    REQUIRE(grandchildren.size() == 1);
    REQUIRE(loaded.getParent(grandchildren[0]) == children[1]);

    const std::array<Entity, 5> writtenEntities{written.root, written.first, written.second, written.third, written.grandchild};
    const std::array<Entity, 5> readEntities{roots[0], children[0], children[1], children[2], grandchildren[0]};
    for (std::size_t i = 0; i < writtenEntities.size(); i++) {
        const Transform& writtenTransform = source.getComponent<Transform>(writtenEntities[i]);
        const Transform& readTransform = loaded.getComponent<Transform>(readEntities[i]);
        CHECK(sameLocal(writtenTransform.getLocal(), readTransform.getLocal()));
        CHECK(writtenTransform.getWorldMatrix() == readTransform.getWorldMatrix());
    }
}

TEST_CASE("an empty scene round-trips through a scene asset", "[core][scene]") {
    ComponentRegistry registry;
    TechEngineTests::registerBuiltInSceneComponents(registry);
    const Scene source(registry);

    std::vector<std::byte> bytes;
    SceneAsset{SCENE_ASSET_ID}.write(source, bytes);

    Scene loaded(registry);
    SceneAsset asset;
    const std::error_code readError = asset.read(bytes, loaded);

    REQUIRE(!readError);
    REQUIRE(asset.id == SCENE_ASSET_ID);
    REQUIRE(loaded.getRoots().empty());
}

TEST_CASE("every truncation of a scene asset fails soft and leaves the Scene empty", "[core][scene]") {
    ComponentRegistry registry;
    TechEngineTests::registerBuiltInSceneComponents(registry);
    registry.registerComponent<SceneAssetHealth>("Tests.SceneAssetHealth");
    const std::vector<std::byte> bytes = writeSmallHierarchyWithHealth(registry);
    REQUIRE(!bytes.empty());

    for (std::size_t length = 0; length < bytes.size(); length++) {
        INFO("truncated to " << length << " of " << bytes.size() << " bytes");
        Scene loaded(registry);
        SceneAsset asset;
        const std::error_code readError = asset.read(std::span<const std::byte>{bytes}.first(length), loaded);

        REQUIRE(readError == ReadError::Truncated);
        REQUIRE(loaded.getRoots().empty());
    }
}

TEST_CASE("a scene asset of another kind or version is rejected and leaves the Scene empty", "[core][scene]") {
    ComponentRegistry registry;
    TechEngineTests::registerBuiltInSceneComponents(registry);
    Scene loaded(registry);
    SceneAsset asset;
    std::vector<std::byte> bytes;
    TechEngine::Writer writer{bytes};

    SECTION("another kind's magic") {
        writer.writeHeader(TechEngine::BlobKind{TechEngine::SCENE_KIND.magic + 1, TechEngine::SCENE_KIND.version});

        REQUIRE(asset.read(bytes, loaded) == ReadError::BadMagic);
    }

    SECTION("another version") {
        writer.writeHeader(TechEngine::BlobKind{TechEngine::SCENE_KIND.magic, static_cast<std::uint16_t>(TechEngine::SCENE_KIND.version + 1)});

        REQUIRE(asset.read(bytes, loaded) == ReadError::BadVersion);
    }

    REQUIRE(loaded.getRoots().empty());
}

TEST_CASE("a block with an unregistered tag is skipped and the rest of the asset loads", "[core][scene]") {
    ComponentRegistry writeRegistry;
    TechEngineTests::registerBuiltInSceneComponents(writeRegistry);
    writeRegistry.registerComponent<SceneAssetHealth>("Tests.SceneAssetHealth");
    const std::vector<std::byte> bytes = writeSmallHierarchyWithHealth(writeRegistry);

    ComponentRegistry readRegistry;
    TechEngineTests::registerBuiltInSceneComponents(readRegistry);
    Scene loaded(readRegistry);
    SceneAsset asset;
    const std::error_code readError = asset.read(bytes, loaded);

    REQUIRE(!readError);
    const std::vector<Entity> roots = loaded.getRoots();
    REQUIRE(roots.size() == 1);
    const std::vector<Entity> children = loaded.getChildren(roots[0]);
    REQUIRE(children.size() == 3);
    CHECK(sameLocal(loaded.getComponent<Transform>(children[0]).getLocal(), makeLocal(2.0f)));
    CHECK(sameLocal(loaded.getComponent<Transform>(children[1]).getLocal(), makeLocal(3.0f)));
    CHECK(sameLocal(loaded.getComponent<Transform>(children[2]).getLocal(), makeLocal(4.0f)));
}

TEST_CASE("a registered block whose payload does not fill its length is skipped", "[core][scene]") {
    ComponentRegistry writeRegistry;
    TechEngineTests::registerBuiltInSceneComponents(writeRegistry);
    writeRegistry.registerComponent<SceneAssetHealth>("Tests.SceneAssetHealth");
    const std::vector<std::byte> bytes = writeSmallHierarchyWithHealth(writeRegistry);

    ComponentRegistry readRegistry;
    TechEngineTests::registerBuiltInSceneComponents(readRegistry);
    readRegistry.registerComponent<SceneAssetNarrowHealth>("Tests.SceneAssetHealth");
    Scene loaded(readRegistry);
    SceneAsset asset;
    const std::error_code readError = asset.read(bytes, loaded);

    REQUIRE(!readError);
    const std::vector<Entity> roots = loaded.getRoots();
    REQUIRE(roots.size() == 1);
    const std::vector<Entity> children = loaded.getChildren(roots[0]);
    REQUIRE(children.size() == 3);
    CHECK(!loaded.hasComponent<SceneAssetNarrowHealth>(children[0]));
    CHECK(sameLocal(loaded.getComponent<Transform>(children[0]).getLocal(), makeLocal(2.0f)));
    CHECK(sameLocal(loaded.getComponent<Transform>(children[1]).getLocal(), makeLocal(3.0f)));
}

TEST_CASE("reading into a Scene that already holds entities is a programmer error", "[core][scene]") {
    ComponentRegistry registry;
    TechEngineTests::registerBuiltInSceneComponents(registry);
    const Scene source(registry);
    std::vector<std::byte> bytes;
    SceneAsset{SCENE_ASSET_ID}.write(source, bytes);

    Scene loaded(registry);
    loaded.createEntity();
    SceneAsset asset;

    const TechEngineTests::FatalAssertGuard guard;
    REQUIRE_THROWS_AS(asset.read(bytes, loaded), TechEngineTests::AssertFired);
}

struct SceneAssetRow {
    std::uint32_t authoringId = 0;
    std::uint32_t parentId = 0;
};

static constexpr std::uint32_t SCENE_ASSET_NO_PARENT = 0xFFFFFFFF;

static std::vector<std::byte> writeRows(const std::vector<SceneAssetRow>& rows) {
    std::vector<std::byte> bytes;
    TechEngine::Writer writer{bytes};
    writer.writeHeader(TechEngine::SCENE_KIND);
    writer.write(SCENE_ASSET_ID.value());
    writer.write(static_cast<std::uint32_t>(rows.size()));
    for (const SceneAssetRow& row: rows) {
        writer.write(row.authoringId);
        writer.write(row.parentId);
        writer.write(static_cast<std::uint32_t>(0));
    }
    return bytes;
}

static std::vector<std::uint32_t> readParentRows(const std::vector<std::byte>& bytes) {
    TechEngine::Reader reader{bytes};
    TechEngine::BlobHeader header;
    reader.readHeader(TechEngine::SCENE_KIND, header);
    std::uint64_t id = 0;
    reader.read(id);
    std::uint32_t entityCount = 0;
    reader.read(entityCount);

    std::vector<std::uint32_t> parents;
    std::vector<std::byte> payload;
    for (std::uint32_t row = 0; row < entityCount; row++) {
        std::uint32_t authoringId = 0;
        std::uint32_t parentId = 0;
        std::uint32_t blockCount = 0;
        reader.read(authoringId);
        reader.read(parentId);
        reader.read(blockCount);
        parents.push_back(parentId);
        for (std::uint32_t block = 0; block < blockCount; block++) {
            TechEngine::StringId tag;
            std::uint32_t length = 0;
            reader.read(tag);
            reader.read(length);
            payload.resize(length);
            reader.readBytes(payload);
        }
    }
    REQUIRE(reader.ok());
    return parents;
}

static std::vector<std::string> getTreeOrderNames(const Scene& scene) {
    std::vector<std::string> names;
    for (Entity entity = scene.getFirstRoot(); entity.valid(); entity = scene.getNextInTreeOrder(entity)) {
        names.push_back(scene.getComponent<Name>(entity).value);
    }
    return names;
}

TEST_CASE("a scene asset lists its rows in tree order, and a read keeps that order", "[core][scene][tree]") {
    ComponentRegistry registry;
    TechEngineTests::registerBuiltInSceneComponents(registry);
    Scene source(registry);
    const Entity laterRoot = source.createEntity();
    const Entity deep = source.createEntity();
    const Entity root = source.createEntity();
    const Entity sibling = source.createEntity();
    const Entity branch = source.createEntity();
    const Entity laterChild = source.createEntity();
    source.getComponent<Name>(root).value = "Root";
    source.getComponent<Name>(branch).value = "Branch";
    source.getComponent<Name>(deep).value = "Deep";
    source.getComponent<Name>(sibling).value = "Sibling";
    source.getComponent<Name>(laterRoot).value = "LaterRoot";
    source.getComponent<Name>(laterChild).value = "LaterChild";
    REQUIRE(source.setParent(branch, root, 0));
    REQUIRE(source.setParent(sibling, root, 1));
    REQUIRE(source.setParent(deep, branch, 0));
    REQUIRE(source.setParent(laterChild, laterRoot, 0));
    REQUIRE(source.reorderChild(root, 0));
    const std::vector<std::string> expectedNames{"Root", "Branch", "Deep", "Sibling", "LaterRoot", "LaterChild"};
    REQUIRE(getTreeOrderNames(source) == expectedNames);

    std::vector<std::byte> bytes;
    SceneAsset{SCENE_ASSET_ID}.write(source, bytes);
    const std::vector<std::uint32_t> expectedParents{SCENE_ASSET_NO_PARENT, 0, 1, 0, SCENE_ASSET_NO_PARENT, 4};
    CHECK(readParentRows(bytes) == expectedParents);

    Scene loaded(registry);
    SceneAsset asset;
    const std::error_code readError = asset.read(bytes, loaded);
    REQUIRE(!readError);
    CHECK(getTreeOrderNames(loaded) == expectedNames);

    std::vector<std::byte> rewritten;
    SceneAsset{SCENE_ASSET_ID}.write(loaded, rewritten);
    CHECK(rewritten == bytes);
}

TEST_CASE("a scene asset with a broken entity table is Malformed and leaves the Scene empty", "[core][scene]") {
    ComponentRegistry registry;
    TechEngineTests::registerBuiltInSceneComponents(registry);
    Scene loaded(registry);
    SceneAsset asset;
    std::vector<std::byte> bytes;

    SECTION("a parent id that names no entity") {
        bytes = writeRows({{0, SCENE_ASSET_NO_PARENT}, {1, 7}});
    }

    SECTION("a parent that comes after its child") {
        bytes = writeRows({{0, 1}, {1, SCENE_ASSET_NO_PARENT}});
    }

    SECTION("an entity that is its own parent") {
        bytes = writeRows({{0, 0}});
    }

    SECTION("an authoring id that is not its row") {
        bytes = writeRows({{0, SCENE_ASSET_NO_PARENT}, {2, 0}});
    }

    SECTION("bytes after the last entity") {
        bytes = writeRows({{0, SCENE_ASSET_NO_PARENT}});
        bytes.push_back(std::byte{0});
    }

    REQUIRE(asset.read(bytes, loaded) == ReadError::Malformed);
    REQUIRE(loaded.getRoots().empty());
    REQUIRE(asset.id == ResourceId{});
}

class SceneLoadHarness {
public:
    TechEngine::JobSystem jobs;
    TechEngineTests::MemoryAssetSource source;
    ResourceCache cache{jobs};

    SceneLoadHarness() {
        cache.setSource(source);
        cache.registerLoader<SceneBytes>(TechEngine::SCENE_KIND, TechEngine::SCENE_TYPE_TAG, &SceneBytes::loadPayload);
    }

    std::uint32_t acquireCount(const ResourceHandle<SceneBytes> handle) const {
        std::uint32_t out = 0;
        REQUIRE(cache.getAcquireCount(handle, out));
        return out;
    }

    std::uint32_t countAfterRequestingAgain(const ResourceId id) {
        ResourceHandle<SceneBytes> again;
        REQUIRE(cache.request(id, again) == std::error_code{});
        return acquireCount(again);
    }
};

static std::vector<std::byte> writeSmallHierarchy(const ResourceId id = SCENE_ASSET_ID) {
    ComponentRegistry registry;
    TechEngineTests::registerBuiltInSceneComponents(registry);
    Scene source(registry);
    buildSmallHierarchy(source);

    std::vector<std::byte> bytes;
    SceneAsset{id}.write(source, bytes);
    return bytes;
}

static void checkSmallHierarchyShape(const Scene& scene) {
    const std::vector<Entity> roots = scene.getRoots();
    REQUIRE(roots.size() == 1);
    const std::vector<Entity> children = scene.getChildren(roots.front());
    REQUIRE(children.size() == 3);
    CHECK(scene.getChildren(children[0]).empty());
    CHECK(scene.getChildren(children[1]).size() == 1);
    CHECK(scene.getChildren(children[2]).empty());
}

TEST_CASE("the scene loader keeps the bytes as its payload and names no dependencies", "[core][scene][resources]") {
    const std::vector<std::byte> bytes = writeSmallHierarchy();
    SceneBytes payload;
    std::vector<ResourceId> dependencies;

    REQUIRE(SceneBytes::loadPayload(bytes, &payload, dependencies) == std::error_code{});

    REQUIRE(payload.bytes == bytes);
    REQUIRE(dependencies.empty());
}

TEST_CASE("load streams a scene into the live Scene and returns a Ready handle that holds it", "[core][scene][resources]") {
    SceneLoadHarness harness;
    harness.source.addAsset(SCENE_ASSET_ID, writeSmallHierarchy());
    ComponentRegistry registry;
    TechEngineTests::registerBuiltInSceneComponents(registry);
    Scene scene(registry);
    ResourceHandle<SceneBytes> handle;

    REQUIRE(SceneAsset{SCENE_ASSET_ID}.load(harness.cache, scene, handle) == std::error_code{});

    REQUIRE(handle.valid());
    ResourceState state = ResourceState::Pending;
    REQUIRE(harness.cache.getState(handle, state));
    REQUIRE(state == ResourceState::Ready);
    REQUIRE(harness.acquireCount(handle) == 1);
    checkSmallHierarchyShape(scene);
}

TEST_CASE("load frees the scene's bytes once they are streamed", "[core][scene][resources]") {
    SceneLoadHarness harness;
    harness.source.addAsset(SCENE_ASSET_ID, writeSmallHierarchy());
    ComponentRegistry registry;
    TechEngineTests::registerBuiltInSceneComponents(registry);
    Scene scene(registry);
    ResourceHandle<SceneBytes> handle;

    REQUIRE(SceneAsset{SCENE_ASSET_ID}.load(harness.cache, scene, handle) == std::error_code{});

    const SceneBytes* left = harness.cache.resolve(handle);
    REQUIRE(left != nullptr);
    REQUIRE(left->bytes.empty());
    REQUIRE(left->bytes.capacity() == 0);
}

TEST_CASE("releasing a loaded scene's handle frees its entry in the next drain", "[core][scene][resources]") {
    SceneLoadHarness harness;
    harness.source.addAsset(SCENE_ASSET_ID, writeSmallHierarchy());
    ComponentRegistry registry;
    TechEngineTests::registerBuiltInSceneComponents(registry);
    Scene scene(registry);
    ResourceHandle<SceneBytes> handle;
    REQUIRE(SceneAsset{SCENE_ASSET_ID}.load(harness.cache, scene, handle) == std::error_code{});

    harness.cache.release(handle);
    harness.cache.drainFrees();

    ResourceState state = ResourceState::Pending;
    REQUIRE_FALSE(harness.cache.getState(handle, state));
}

TEST_CASE("a scene the source does not know fails the load with UnknownResource and holds nothing", "[core][scene][resources]") {
    SceneLoadHarness harness;
    ComponentRegistry registry;
    TechEngineTests::registerBuiltInSceneComponents(registry);
    Scene scene(registry);
    ResourceHandle<SceneBytes> handle;

    REQUIRE(SceneAsset{SCENE_ASSET_ID}.load(harness.cache, scene, handle) == ReadError::UnknownResource);

    REQUIRE_FALSE(handle.valid());
    REQUIRE(scene.getRoots().empty());
}

TEST_CASE("a scene absent for this role fails the load, leaves the Scene empty and holds nothing", "[core][scene][resources]") {
    SceneLoadHarness harness;
    harness.source.addAbsentForRole(SCENE_ASSET_ID);
    ComponentRegistry registry;
    TechEngineTests::registerBuiltInSceneComponents(registry);
    Scene scene(registry);
    ResourceHandle<SceneBytes> handle;

    const std::error_code loadError = SceneAsset{SCENE_ASSET_ID}.load(harness.cache, scene, handle);

    REQUIRE(loadError != std::error_code{});
    REQUIRE_FALSE(handle.valid());
    REQUIRE(scene.getRoots().empty());
    REQUIRE(harness.countAfterRequestingAgain(SCENE_ASSET_ID) == 1);
}

TEST_CASE("a scene whose bytes do not parse fails the load with its read error and holds nothing", "[core][scene][resources]") {
    SceneLoadHarness harness;
    std::vector<std::byte> bytes = writeSmallHierarchy();
    bytes.resize(bytes.size() - 1);
    harness.source.addAsset(SCENE_ASSET_ID, std::move(bytes));
    ComponentRegistry registry;
    TechEngineTests::registerBuiltInSceneComponents(registry);
    Scene scene(registry);
    ResourceHandle<SceneBytes> handle;

    REQUIRE(SceneAsset{SCENE_ASSET_ID}.load(harness.cache, scene, handle) == ReadError::Truncated);

    REQUIRE_FALSE(handle.valid());
    REQUIRE(scene.getRoots().empty());
    REQUIRE(harness.countAfterRequestingAgain(SCENE_ASSET_ID) == 1);
}

static constexpr ResourceId SECOND_SCENE_ASSET_ID{0x5EC0FFEE87654321};

static bool sceneLoadLogNames(const TechEngineTests::LogCaptureGuard& logs, const ResourceId id) {
    return logs.contains(std::format("{:#018x}", id.value()));
}

TEST_CASE("a scene released but not yet drained loads again from its source", "[core][scene][resources]") {
    SceneLoadHarness harness;
    harness.source.addAsset(SCENE_ASSET_ID, writeSmallHierarchy(SCENE_ASSET_ID));
    harness.source.addAsset(SECOND_SCENE_ASSET_ID, writeSmallHierarchy(SECOND_SCENE_ASSET_ID));
    ComponentRegistry registry;
    TechEngineTests::registerBuiltInSceneComponents(registry);
    Scene first(registry);
    Scene second(registry);
    Scene firstAgain(registry);
    ResourceHandle<SceneBytes> firstHandle;
    ResourceHandle<SceneBytes> secondHandle;
    ResourceHandle<SceneBytes> firstAgainHandle;
    REQUIRE(SceneAsset{SCENE_ASSET_ID}.load(harness.cache, first, firstHandle) == std::error_code{});
    REQUIRE(SceneAsset{SECOND_SCENE_ASSET_ID}.load(harness.cache, second, secondHandle) == std::error_code{});
    harness.cache.release(firstHandle);

    REQUIRE(SceneAsset{SCENE_ASSET_ID}.load(harness.cache, firstAgain, firstAgainHandle) == std::error_code{});

    REQUIRE(firstAgainHandle.valid());
    REQUIRE(harness.acquireCount(firstAgainHandle) == 1);
    checkSmallHierarchyShape(firstAgain);
    REQUIRE(harness.acquireCount(secondHandle) == 1);
}

TEST_CASE("loading a scene that is still held warns, returns AlreadyLoaded and leaves the held handle alone", "[core][scene][resources]") {
    TechEngineTests::LogCaptureGuard logs;
    SceneLoadHarness harness;
    harness.source.addAsset(SCENE_ASSET_ID, writeSmallHierarchy());
    ComponentRegistry registry;
    TechEngineTests::registerBuiltInSceneComponents(registry);
    Scene first(registry);
    Scene second(registry);
    ResourceHandle<SceneBytes> held;
    REQUIRE(SceneAsset{SCENE_ASSET_ID}.load(harness.cache, first, held) == std::error_code{});
    const ResourceHandle<SceneBytes> original = held;
    logs.clear();

    REQUIRE(SceneAsset{SCENE_ASSET_ID}.load(harness.cache, second, held) == ReadError::AlreadyLoaded);

    REQUIRE(sceneLoadLogNames(logs, SCENE_ASSET_ID));
    REQUIRE(held == original);
    REQUIRE(harness.acquireCount(held) == 1);
    REQUIRE(second.getRoots().empty());
    checkSmallHierarchyShape(first);

    harness.cache.release(held);
    harness.cache.drainFrees();

    ResourceState state = ResourceState::Pending;
    REQUIRE_FALSE(harness.cache.getState(held, state));
}

struct SceneAssetLinkedAsset {
    static std::error_code loadPayload(std::span<const std::byte>, void*, std::vector<ResourceId>& dependencies) {
        dependencies.clear();
        return {};
    }
};

static constexpr TechEngine::BlobKind LINKED_ASSET_KIND{0x4B4E4C54, 1};

static constexpr TechEngine::StringId LINKED_ASSET_TYPE_TAG{"Tests.SceneAssetLinkedAsset"};

struct SceneAssetLink {
    std::uint32_t value = 0;
    Entity target;
    AssetRef<SceneAssetLinkedAsset> asset;

    template<typename Archive>
    friend void visit(Archive& archive, SceneAssetLink& link) {
        archive.field("value", link.value);
        archive.field("target", link.target);
        archive.field("asset", link.asset);
    }
};

static constexpr std::string_view SCENE_ASSET_LINK_TAG = "Tests.SceneAssetLink";

static constexpr ResourceId LINKED_ASSET_ID{0xA55E7000000000A1};

static constexpr ResourceId SECOND_LINKED_ASSET_ID{0xA55E7000000000A2};

static void registerLinkComponents(ComponentRegistry& registry) {
    TechEngineTests::registerBuiltInSceneComponents(registry);
    registry.registerComponent<SceneAssetLink>(SCENE_ASSET_LINK_TAG);
}

// Recycled slots give every loaded entity an index that is not its row and a generation above
// zero, so a read that leaves a raw Entity{row, 0} in a field never equals the entity it names.
static void recycleEntitySlots(Scene& scene, const std::size_t count) {
    std::vector<Entity> created;
    for (std::size_t i = 0; i < count; i++) {
        created.push_back(scene.createEntity());
    }
    for (const Entity entity: created) {
        REQUIRE(scene.destroyEntity(entity));
    }
}

static SmallHierarchy getLoadedSmallHierarchy(const Scene& scene) {
    const std::vector<Entity> roots = scene.getRoots();
    REQUIRE(roots.size() == 1);
    const std::vector<Entity> children = scene.getChildren(roots[0]);
    REQUIRE(children.size() == 3);
    const std::vector<Entity> grandchildren = scene.getChildren(children[1]);
    REQUIRE(grandchildren.size() == 1);
    return SmallHierarchy{roots[0], children[0], children[1], children[2], grandchildren[0]};
}

static SmallHierarchy readIntoRecycledScene(const std::vector<std::byte>& bytes, Scene& loaded) {
    recycleEntitySlots(loaded, 8);
    SceneAsset asset;
    const std::error_code readError = asset.read(bytes, loaded);
    REQUIRE(!readError);
    return getLoadedSmallHierarchy(loaded);
}

static std::vector<std::byte> writeLinkedSmallHierarchy(ComponentRegistry& registry) {
    Scene source(registry);
    const SmallHierarchy hierarchy = buildSmallHierarchy(source);
    source.addComponent<SceneAssetLink>(hierarchy.root, SceneAssetLink{1, hierarchy.grandchild, {LINKED_ASSET_ID, {}}});
    source.addComponent<SceneAssetLink>(hierarchy.first, SceneAssetLink{2, Entity{}, {}});
    source.addComponent<SceneAssetLink>(hierarchy.second, SceneAssetLink{3, hierarchy.second, {SECOND_LINKED_ASSET_ID, {}}});
    source.addComponent<SceneAssetLink>(hierarchy.grandchild, SceneAssetLink{5, hierarchy.root, {LINKED_ASSET_ID, {}}});

    std::vector<std::byte> bytes;
    SceneAsset{SCENE_ASSET_ID}.write(source, bytes);
    return bytes;
}

TEST_CASE("an Entity field saves its target's row and reads back as that loaded entity", "[core][scene]") {
    ComponentRegistry writeRegistry;
    registerLinkComponents(writeRegistry);
    const std::vector<std::byte> bytes = writeLinkedSmallHierarchy(writeRegistry);

    ComponentRegistry readRegistry;
    registerLinkComponents(readRegistry);
    Scene loaded(readRegistry);
    const SmallHierarchy hierarchy = readIntoRecycledScene(bytes, loaded);

    SECTION("a reference to a later row") {
        const SceneAssetLink& link = loaded.getComponent<SceneAssetLink>(hierarchy.root);
        CHECK(link.value == 1);
        CHECK(link.target == hierarchy.grandchild);
    }

    SECTION("a reference to an earlier row, row zero") {
        const SceneAssetLink& link = loaded.getComponent<SceneAssetLink>(hierarchy.grandchild);
        CHECK(link.value == 5);
        CHECK(link.target == hierarchy.root);
    }

    SECTION("a reference to its own entity") {
        const SceneAssetLink& link = loaded.getComponent<SceneAssetLink>(hierarchy.second);
        CHECK(link.value == 3);
        CHECK(link.target == hierarchy.second);
    }

    SECTION("an entity that had no link still has none") {
        CHECK_FALSE(loaded.hasComponent<SceneAssetLink>(hierarchy.third));
    }
}

TEST_CASE("an AssetRef field saves its id and reads back with that id and an empty handle", "[core][scene]") {
    ComponentRegistry writeRegistry;
    registerLinkComponents(writeRegistry);
    const std::vector<std::byte> bytes = writeLinkedSmallHierarchy(writeRegistry);

    ComponentRegistry readRegistry;
    registerLinkComponents(readRegistry);
    Scene loaded(readRegistry);
    const SmallHierarchy hierarchy = readIntoRecycledScene(bytes, loaded);

    const SceneAssetLink& rootLink = loaded.getComponent<SceneAssetLink>(hierarchy.root);
    const SceneAssetLink& secondLink = loaded.getComponent<SceneAssetLink>(hierarchy.second);
    const SceneAssetLink& grandchildLink = loaded.getComponent<SceneAssetLink>(hierarchy.grandchild);
    CHECK(rootLink.asset.id == LINKED_ASSET_ID);
    CHECK(secondLink.asset.id == SECOND_LINKED_ASSET_ID);
    CHECK(grandchildLink.asset.id == LINKED_ASSET_ID);
    CHECK_FALSE(rootLink.asset.handle.valid());
    CHECK_FALSE(secondLink.asset.handle.valid());
    CHECK_FALSE(grandchildLink.asset.handle.valid());
}

TEST_CASE("an AssetRef's handle never reaches the scene asset's bytes", "[core][scene]") {
    ComponentRegistry registry;
    registerLinkComponents(registry);
    Scene source(registry);
    const Entity entity = source.createEntity();
    source.addComponent<SceneAssetLink>(entity, SceneAssetLink{1, Entity{}, {LINKED_ASSET_ID, {}}});

    std::vector<std::byte> withoutHandle;
    SceneAsset{SCENE_ASSET_ID}.write(source, withoutHandle);
    source.getComponent<SceneAssetLink>(entity).asset.handle = ResourceHandle<SceneAssetLinkedAsset>{3, 1};
    std::vector<std::byte> withHandle;
    SceneAsset{SCENE_ASSET_ID}.write(source, withHandle);

    REQUIRE(withHandle == withoutHandle);
}

TEST_CASE("empty Entity and AssetRef fields round-trip as empty", "[core][scene]") {
    ComponentRegistry writeRegistry;
    registerLinkComponents(writeRegistry);
    const std::vector<std::byte> bytes = writeLinkedSmallHierarchy(writeRegistry);

    ComponentRegistry readRegistry;
    registerLinkComponents(readRegistry);
    Scene loaded(readRegistry);
    const SmallHierarchy hierarchy = readIntoRecycledScene(bytes, loaded);

    const SceneAssetLink& link = loaded.getComponent<SceneAssetLink>(hierarchy.first);
    CHECK(link.value == 2);
    CHECK(link.target == Entity{});
    CHECK(link.asset == AssetRef<SceneAssetLinkedAsset>{});
}

TEST_CASE("writing a scene leaves the live scene's reference fields untouched", "[core][scene]") {
    ComponentRegistry registry;
    registerLinkComponents(registry);
    Scene source(registry);
    const SmallHierarchy hierarchy = buildSmallHierarchy(source);
    const ResourceHandle<SceneAssetLinkedAsset> liveHandle{3, 1};
    source.addComponent<SceneAssetLink>(hierarchy.first, SceneAssetLink{2, hierarchy.grandchild, {LINKED_ASSET_ID, liveHandle}});

    std::vector<std::byte> bytes;
    SceneAsset{SCENE_ASSET_ID}.write(source, bytes);

    const SceneAssetLink& link = source.getComponent<SceneAssetLink>(hierarchy.first);
    CHECK(link.target == hierarchy.grandchild);
    CHECK(link.asset.id == LINKED_ASSET_ID);
    CHECK(link.asset.handle == liveHandle);
}

TEST_CASE("an Entity field whose target is not in the scene saves as empty and warns", "[core][scene]") {
    const TechEngineTests::LogCaptureGuard logs;
    ComponentRegistry registry;
    registerLinkComponents(registry);
    Scene source(registry);
    const SmallHierarchy written = buildSmallHierarchy(source);
    const Entity gone = source.createEntity();
    REQUIRE(source.destroyEntity(gone));
    source.addComponent<SceneAssetLink>(written.root, SceneAssetLink{1, gone, {}});

    std::vector<std::byte> bytes;
    SceneAsset{SCENE_ASSET_ID}.write(source, bytes);

    REQUIRE(sceneLoadLogNames(logs, SCENE_ASSET_ID));
    Scene loaded(registry);
    const SmallHierarchy hierarchy = readIntoRecycledScene(bytes, loaded);
    const SceneAssetLink& link = loaded.getComponent<SceneAssetLink>(hierarchy.root);
    CHECK(link.value == 1);
    CHECK(link.target == Entity{});
}

static std::vector<std::byte> writeOneLinkRow(const std::uint32_t entityCount, const std::uint32_t targetRow) {
    std::vector<std::byte> payload;
    TechEngine::Writer payloadWriter{payload};
    payloadWriter.write(static_cast<std::uint32_t>(0));
    payloadWriter.write(targetRow);
    payloadWriter.write(static_cast<std::uint64_t>(0));

    std::vector<std::byte> bytes;
    TechEngine::Writer writer{bytes};
    writer.writeHeader(TechEngine::SCENE_KIND);
    writer.write(SCENE_ASSET_ID.value());
    writer.write(entityCount);
    for (std::uint32_t row = 0; row < entityCount; row++) {
        writer.write(row);
        writer.write(SCENE_ASSET_NO_PARENT);
        if (row == 0) {
            writer.write(static_cast<std::uint32_t>(1));
            writer.write(TechEngine::StringId{SCENE_ASSET_LINK_TAG});
            writer.write(static_cast<std::uint32_t>(payload.size()));
            writer.writeBytes(payload);
        } else {
            writer.write(static_cast<std::uint32_t>(0));
        }
    }
    return bytes;
}

TEST_CASE("an Entity row past the last entity is Malformed and leaves the Scene empty", "[core][scene]") {
    ComponentRegistry registry;
    registerLinkComponents(registry);
    Scene loaded(registry);
    SceneAsset asset;
    std::vector<std::byte> bytes;

    SECTION("the row one past the last entity") {
        bytes = writeOneLinkRow(2, 2);
    }

    SECTION("a row far past the last entity") {
        bytes = writeOneLinkRow(2, 100);
    }

    REQUIRE(asset.read(bytes, loaded) == ReadError::Malformed);
    REQUIRE(loaded.getRoots().empty());
    REQUIRE(asset.id == ResourceId{});
}

TEST_CASE("a hand-written null row reads back as an empty Entity", "[core][scene]") {
    ComponentRegistry registry;
    registerLinkComponents(registry);
    Scene loaded(registry);
    SceneAsset asset;
    const std::vector<std::byte> bytes = writeOneLinkRow(2, SCENE_ASSET_NO_PARENT);

    const std::error_code readError = asset.read(bytes, loaded);

    REQUIRE(!readError);
    const std::vector<Entity> roots = loaded.getRoots();
    REQUIRE(roots.size() == 2);
    const auto linked = std::ranges::find_if(roots, [&loaded](const Entity entity) {
        return loaded.hasComponent<SceneAssetLink>(entity);
    });
    REQUIRE(linked != roots.end());
    CHECK(loaded.getComponent<SceneAssetLink>(*linked).target == Entity{});
}

TEST_CASE("every truncation of a scene asset with reference fields fails soft and leaves the Scene empty", "[core][scene]") {
    ComponentRegistry registry;
    registerLinkComponents(registry);
    const std::vector<std::byte> bytes = writeLinkedSmallHierarchy(registry);
    REQUIRE(!bytes.empty());

    for (std::size_t length = 0; length < bytes.size(); length++) {
        INFO("truncated to " << length << " of " << bytes.size() << " bytes");
        Scene loaded(registry);
        SceneAsset asset;
        const std::error_code readError = asset.read(std::span<const std::byte>{bytes}.first(length), loaded);

        REQUIRE(readError == ReadError::Truncated);
        REQUIRE(loaded.getRoots().empty());
    }
}

static std::vector<std::byte> writeLinkedAsset() {
    std::vector<std::byte> bytes;
    TechEngine::Writer writer{bytes};
    writer.writeHeader(LINKED_ASSET_KIND);
    return bytes;
}

static std::vector<std::byte> writeLinkedScene() {
    ComponentRegistry registry;
    registerLinkComponents(registry);
    return writeLinkedSmallHierarchy(registry);
}

static void registerLinkedAssetLoader(ResourceCache& cache) {
    cache.registerLoader<SceneAssetLinkedAsset>(LINKED_ASSET_KIND, LINKED_ASSET_TYPE_TAG, &SceneAssetLinkedAsset::loadPayload);
}

static std::uint32_t linkedAcquireCount(const ResourceCache& cache, const ResourceHandle<SceneAssetLinkedAsset> handle) {
    std::uint32_t out = 0;
    REQUIRE(cache.getAcquireCount(handle, out));
    return out;
}

static ResourceState linkedState(const ResourceCache& cache, const ResourceHandle<SceneAssetLinkedAsset> handle) {
    ResourceState out = ResourceState::Pending;
    REQUIRE(cache.getState(handle, out));
    return out;
}

TEST_CASE("load acquires each distinct referenced id once, as a dependency of the scene", "[core][scene][resources]") {
    SceneLoadHarness harness;
    registerLinkedAssetLoader(harness.cache);
    harness.source.addAsset(SCENE_ASSET_ID, writeLinkedScene());
    harness.source.addAsset(LINKED_ASSET_ID, writeLinkedAsset());
    harness.source.addAsset(SECOND_LINKED_ASSET_ID, writeLinkedAsset());
    ComponentRegistry registry;
    registerLinkComponents(registry);
    Scene scene(registry);
    ResourceHandle<SceneBytes> handle;

    REQUIRE(SceneAsset{SCENE_ASSET_ID}.load(harness.cache, scene, handle) == std::error_code{});

    const SmallHierarchy hierarchy = getLoadedSmallHierarchy(scene);
    const ResourceHandle<SceneAssetLinkedAsset> linked = scene.getComponent<SceneAssetLink>(hierarchy.root).asset.handle;
    const ResourceHandle<SceneAssetLinkedAsset> secondLinked = scene.getComponent<SceneAssetLink>(hierarchy.second).asset.handle;
    REQUIRE(linkedAcquireCount(harness.cache, linked) == 1);
    REQUIRE(linkedAcquireCount(harness.cache, secondLinked) == 1);
    REQUIRE(harness.acquireCount(handle) == 1);
}

TEST_CASE("load fills each AssetRef handle with its Ready entry and leaves empty fields empty", "[core][scene][resources]") {
    SceneLoadHarness harness;
    registerLinkedAssetLoader(harness.cache);
    harness.source.addAsset(SCENE_ASSET_ID, writeLinkedScene());
    harness.source.addAsset(LINKED_ASSET_ID, writeLinkedAsset());
    harness.source.addAsset(SECOND_LINKED_ASSET_ID, writeLinkedAsset());
    ComponentRegistry registry;
    registerLinkComponents(registry);
    Scene scene(registry);
    ResourceHandle<SceneBytes> handle;

    REQUIRE(SceneAsset{SCENE_ASSET_ID}.load(harness.cache, scene, handle) == std::error_code{});

    const SmallHierarchy hierarchy = getLoadedSmallHierarchy(scene);
    const SceneAssetLink& rootLink = scene.getComponent<SceneAssetLink>(hierarchy.root);
    const SceneAssetLink& firstLink = scene.getComponent<SceneAssetLink>(hierarchy.first);
    const SceneAssetLink& secondLink = scene.getComponent<SceneAssetLink>(hierarchy.second);
    const SceneAssetLink& grandchildLink = scene.getComponent<SceneAssetLink>(hierarchy.grandchild);

    CHECK(rootLink.asset.id == LINKED_ASSET_ID);
    REQUIRE(rootLink.asset.handle.valid());
    REQUIRE(secondLink.asset.handle.valid());
    CHECK(grandchildLink.asset.handle == rootLink.asset.handle);
    CHECK(secondLink.asset.handle != rootLink.asset.handle);
    CHECK(linkedState(harness.cache, rootLink.asset.handle) == ResourceState::Ready);
    CHECK(linkedState(harness.cache, secondLink.asset.handle) == ResourceState::Ready);
    CHECK(harness.cache.resolve(rootLink.asset.handle) != nullptr);
    CHECK(harness.cache.resolve(secondLink.asset.handle) != nullptr);
    CHECK(firstLink.asset == AssetRef<SceneAssetLinkedAsset>{});
    CHECK(rootLink.target == hierarchy.grandchild);
}

TEST_CASE("releasing a loaded scene releases its references in the same drain, and shutdown names none of them", "[core][scene][resources]") {
    TechEngineTests::LogCaptureGuard logs;
    SceneLoadHarness harness;
    registerLinkedAssetLoader(harness.cache);
    harness.source.addAsset(SCENE_ASSET_ID, writeLinkedScene());
    harness.source.addAsset(LINKED_ASSET_ID, writeLinkedAsset());
    harness.source.addAsset(SECOND_LINKED_ASSET_ID, writeLinkedAsset());
    ComponentRegistry registry;
    registerLinkComponents(registry);
    Scene scene(registry);
    ResourceHandle<SceneBytes> handle;
    REQUIRE(SceneAsset{SCENE_ASSET_ID}.load(harness.cache, scene, handle) == std::error_code{});
    const SmallHierarchy hierarchy = getLoadedSmallHierarchy(scene);
    const ResourceHandle<SceneAssetLinkedAsset> linked = scene.getComponent<SceneAssetLink>(hierarchy.root).asset.handle;
    const ResourceHandle<SceneAssetLinkedAsset> secondLinked = scene.getComponent<SceneAssetLink>(hierarchy.second).asset.handle;

    harness.cache.release(handle);
    harness.cache.drainFrees();

    ResourceState state = ResourceState::Pending;
    REQUIRE_FALSE(harness.cache.getState(handle, state));
    REQUIRE_FALSE(harness.cache.getState(linked, state));
    REQUIRE_FALSE(harness.cache.getState(secondLinked, state));

    logs.clear();
    harness.cache.shutdown();

    REQUIRE_FALSE(sceneLoadLogNames(logs, SCENE_ASSET_ID));
    REQUIRE_FALSE(sceneLoadLogNames(logs, LINKED_ASSET_ID));
    REQUIRE_FALSE(sceneLoadLogNames(logs, SECOND_LINKED_ASSET_ID));
}

TEST_CASE("a reference that fails to load fails the load, leaves the Scene empty and holds nothing", "[core][scene][resources]") {
    SceneLoadHarness harness;
    registerLinkedAssetLoader(harness.cache);
    harness.source.addAsset(SCENE_ASSET_ID, writeLinkedScene());
    harness.source.addAsset(LINKED_ASSET_ID, {});
    harness.source.addAsset(SECOND_LINKED_ASSET_ID, writeLinkedAsset());
    ComponentRegistry registry;
    registerLinkComponents(registry);
    Scene scene(registry);
    ResourceHandle<SceneBytes> handle;

    REQUIRE(SceneAsset{SCENE_ASSET_ID}.load(harness.cache, scene, handle) == ReadError::BadMagic);

    REQUIRE_FALSE(handle.valid());
    REQUIRE(scene.getRoots().empty());

    harness.cache.drainFrees();

    REQUIRE(harness.countAfterRequestingAgain(SCENE_ASSET_ID) == 1);
    for (const ResourceId id: {LINKED_ASSET_ID, SECOND_LINKED_ASSET_ID}) {
        INFO("reference " << id.value());
        ResourceHandle<SceneAssetLinkedAsset> again;
        REQUIRE(harness.cache.request(id, again) == std::error_code{});
        CHECK(linkedAcquireCount(harness.cache, again) == 1);
        CHECK(linkedState(harness.cache, again) == ResourceState::Pending);
    }
}

// A scene whose reference fails is never held, so the held scene takes the reference with
// addDependency, the way a refused placement leaves one on the live scene's entry.
static ResourceHandle<SceneAssetLinkedAsset> holdUnderSecondScene(SceneLoadHarness& harness, Scene& heldScene, ResourceHandle<SceneBytes>& held) {
    harness.source.addAsset(SECOND_SCENE_ASSET_ID, writeSmallHierarchy(SECOND_SCENE_ASSET_ID));
    REQUIRE(SceneAsset{SECOND_SCENE_ASSET_ID}.load(harness.cache, heldScene, held) == std::error_code{});
    TechEngine::ResourceSlotId slot;
    REQUIRE(harness.cache.addDependency(held, LINKED_ASSET_ID, slot) == std::error_code{});
    harness.cache.runLoadingPhase();
    return ResourceHandle<SceneAssetLinkedAsset>{slot.index, slot.generation};
}

TEST_CASE("a reference that already Failed under a held scene fails the load with that entry's error and leaves the Scene empty", "[core][scene][resources]") {
    SceneLoadHarness harness;
    registerLinkedAssetLoader(harness.cache);
    harness.source.addAsset(SCENE_ASSET_ID, writeLinkedScene());
    harness.source.addAsset(LINKED_ASSET_ID, {});
    harness.source.addAsset(SECOND_LINKED_ASSET_ID, writeLinkedAsset());
    ComponentRegistry registry;
    registerLinkComponents(registry);
    Scene heldScene(registry);
    Scene scene(registry);
    ResourceHandle<SceneBytes> held;
    const ResourceHandle<SceneAssetLinkedAsset> failed = holdUnderSecondScene(harness, heldScene, held);
    REQUIRE(linkedState(harness.cache, failed) == ResourceState::Failed);
    ResourceHandle<SceneBytes> handle;

    REQUIRE(SceneAsset{SCENE_ASSET_ID}.load(harness.cache, scene, handle) == ReadError::BadMagic);

    REQUIRE_FALSE(handle.valid());
    REQUIRE(scene.getRoots().empty());

    harness.cache.drainFrees();

    REQUIRE(harness.countAfterRequestingAgain(SCENE_ASSET_ID) == 1);
    CHECK(linkedAcquireCount(harness.cache, failed) == 1);
    CHECK(linkedState(harness.cache, failed) == ResourceState::Failed);
    CHECK(harness.acquireCount(held) == 1);
    checkSmallHierarchyShape(heldScene);
}

TEST_CASE("a reference that is Ready under a held scene still loads, and both scenes hold its one entry", "[core][scene][resources]") {
    SceneLoadHarness harness;
    registerLinkedAssetLoader(harness.cache);
    harness.source.addAsset(SCENE_ASSET_ID, writeLinkedScene());
    harness.source.addAsset(LINKED_ASSET_ID, writeLinkedAsset());
    harness.source.addAsset(SECOND_LINKED_ASSET_ID, writeLinkedAsset());
    ComponentRegistry registry;
    registerLinkComponents(registry);
    Scene heldScene(registry);
    Scene scene(registry);
    ResourceHandle<SceneBytes> held;
    const ResourceHandle<SceneAssetLinkedAsset> shared = holdUnderSecondScene(harness, heldScene, held);
    REQUIRE(linkedState(harness.cache, shared) == ResourceState::Ready);
    ResourceHandle<SceneBytes> handle;

    REQUIRE(SceneAsset{SCENE_ASSET_ID}.load(harness.cache, scene, handle) == std::error_code{});

    REQUIRE(handle.valid());
    const SmallHierarchy hierarchy = getLoadedSmallHierarchy(scene);
    CHECK(scene.getComponent<SceneAssetLink>(hierarchy.root).asset.handle == shared);
    CHECK(linkedAcquireCount(harness.cache, shared) == 2);
    CHECK(linkedState(harness.cache, shared) == ResourceState::Ready);
}

TEST_CASE("a referenced id no file holds does not fail the load, warns, and its handle names a Missing entry", "[core][scene][resources]") {
    const TechEngineTests::LogCaptureGuard logs;
    SceneLoadHarness harness;
    registerLinkedAssetLoader(harness.cache);
    harness.source.addAsset(SCENE_ASSET_ID, writeLinkedScene());
    harness.source.addAsset(LINKED_ASSET_ID, writeLinkedAsset());
    ComponentRegistry registry;
    registerLinkComponents(registry);
    Scene scene(registry);
    ResourceHandle<SceneBytes> handle;

    REQUIRE(SceneAsset{SCENE_ASSET_ID}.load(harness.cache, scene, handle) == std::error_code{});

    REQUIRE(handle.valid());
    const SmallHierarchy hierarchy = getLoadedSmallHierarchy(scene);
    const AssetRef<SceneAssetLinkedAsset>& missing = scene.getComponent<SceneAssetLink>(hierarchy.second).asset;
    CHECK(missing.id == SECOND_LINKED_ASSET_ID);
    REQUIRE(missing.handle.valid());
    CHECK(linkedState(harness.cache, missing.handle) == ResourceState::Missing);
    CHECK(linkedAcquireCount(harness.cache, missing.handle) == 1);
    CHECK(harness.cache.resolve(missing.handle) == nullptr);
    const std::string idText = std::format("{:#018x}", SECOND_LINKED_ASSET_ID.value());
    CHECK(std::ranges::any_of(logs.getMessages(), [&idText](const std::string& message) {
        return message.find(idText) != std::string::npos && message.find("no file holds") != std::string::npos;
    }));

    const ResourceHandle<SceneAssetLinkedAsset> missingHandle = missing.handle;
    harness.cache.release(handle);
    harness.cache.drainFrees();

    ResourceState freed = ResourceState::Pending;
    CHECK_FALSE(harness.cache.getState(missingHandle, freed));
}

TEST_CASE("a scene that references itself fails the load with CyclicReference and leaves the Scene empty", "[core][scene][resources]") {
    ComponentRegistry writeRegistry;
    registerLinkComponents(writeRegistry);
    Scene source(writeRegistry);
    const Entity root = source.createEntity();
    source.addComponent<SceneAssetLink>(root, SceneAssetLink{1, Entity{}, {SCENE_ASSET_ID, {}}});
    std::vector<std::byte> bytes;
    SceneAsset{SCENE_ASSET_ID}.write(source, bytes);

    SceneLoadHarness harness;
    registerLinkedAssetLoader(harness.cache);
    harness.source.addAsset(SCENE_ASSET_ID, std::move(bytes));
    ComponentRegistry registry;
    registerLinkComponents(registry);
    Scene scene(registry);
    ResourceHandle<SceneBytes> handle;

    REQUIRE(SceneAsset{SCENE_ASSET_ID}.load(harness.cache, scene, handle) == ReadError::CyclicReference);

    REQUIRE_FALSE(handle.valid());
    REQUIRE(scene.getRoots().empty());

    harness.cache.drainFrees();

    REQUIRE(harness.countAfterRequestingAgain(SCENE_ASSET_ID) == 1);
}

TEST_CASE("a reference absent for this role does not fail the load, and its handle names the absent entry", "[core][scene][resources]") {
    SceneLoadHarness harness;
    registerLinkedAssetLoader(harness.cache);
    harness.source.addAsset(SCENE_ASSET_ID, writeLinkedScene());
    harness.source.addAsset(LINKED_ASSET_ID, writeLinkedAsset());
    harness.source.addAbsentForRole(SECOND_LINKED_ASSET_ID);
    ComponentRegistry registry;
    registerLinkComponents(registry);
    Scene scene(registry);
    ResourceHandle<SceneBytes> handle;

    REQUIRE(SceneAsset{SCENE_ASSET_ID}.load(harness.cache, scene, handle) == std::error_code{});

    const SmallHierarchy hierarchy = getLoadedSmallHierarchy(scene);
    const ResourceHandle<SceneAssetLinkedAsset> absent = scene.getComponent<SceneAssetLink>(hierarchy.second).asset.handle;
    REQUIRE(absent.valid());
    CHECK(linkedState(harness.cache, absent) == ResourceState::AbsentForRole);
    CHECK(linkedAcquireCount(harness.cache, absent) == 1);
    CHECK(harness.cache.resolve(absent) == nullptr);
}

TEST_CASE("collectReferences lists each distinct referenced id once, in walk order, and skips empty fields", "[core][scene]") {
    ComponentRegistry registry;
    registerLinkComponents(registry);
    Scene scene(registry);
    readIntoRecycledScene(writeLinkedSmallHierarchy(registry), scene);

    std::vector<ResourceId> references;
    SceneAsset{SCENE_ASSET_ID}.collectReferences(scene, references);

    CHECK(references == std::vector<ResourceId>{LINKED_ASSET_ID, SECOND_LINKED_ASSET_ID});
}

TEST_CASE("names round-trip through a scene asset, including an empty name and two equal names", "[core][scene]") {
    ComponentRegistry writeRegistry;
    TechEngineTests::registerBuiltInSceneComponents(writeRegistry);
    Scene source(writeRegistry);
    const SmallHierarchy written = buildSmallHierarchy(source);
    source.getComponent<Name>(written.root).value = "Root";
    source.getComponent<Name>(written.first).value = "Crate";
    source.getComponent<Name>(written.second).value = "";
    source.getComponent<Name>(written.third).value = "Crate";

    std::vector<std::byte> bytes;
    SceneAsset{SCENE_ASSET_ID}.write(source, bytes);
    ComponentRegistry readRegistry;
    TechEngineTests::registerBuiltInSceneComponents(readRegistry);
    Scene loaded(readRegistry);
    SceneAsset asset;
    const std::error_code readError = asset.read(bytes, loaded);

    REQUIRE(!readError);
    const SmallHierarchy readHierarchy = getLoadedSmallHierarchy(loaded);
    CHECK(loaded.getComponent<Name>(readHierarchy.root).value == "Root");
    CHECK(loaded.getComponent<Name>(readHierarchy.first).value == "Crate");
    CHECK(loaded.getComponent<Name>(readHierarchy.second).value.empty());
    CHECK(loaded.getComponent<Name>(readHierarchy.third).value == "Crate");
    CHECK(loaded.getComponent<Name>(readHierarchy.grandchild).value == "Entity");
}

TEST_CASE("a scene asset with no Name blocks loads every entity with the default name", "[core][scene]") {
    const std::vector<std::byte> bytes = writeRows({{0, SCENE_ASSET_NO_PARENT}, {1, 0}, {2, 0}});
    ComponentRegistry registry;
    TechEngineTests::registerBuiltInSceneComponents(registry);
    Scene loaded(registry);
    SceneAsset asset;

    const std::error_code readError = asset.read(bytes, loaded);

    REQUIRE(!readError);
    const std::vector<Entity> roots = loaded.getRoots();
    REQUIRE(roots.size() == 1);
    const std::vector<Entity> children = loaded.getChildren(roots[0]);
    REQUIRE(children.size() == 2);
    CHECK(loaded.getComponent<Name>(roots[0]).value == "Entity");
    CHECK(loaded.getComponent<Name>(children[0]).value == "Entity");
    CHECK(loaded.getComponent<Name>(children[1]).value == "Entity");
}

static std::vector<std::string> getRootNames(const Scene& scene) {
    std::vector<std::string> names;
    for (const Entity root: scene.getRoots()) {
        names.push_back(scene.getComponent<Name>(root).value);
    }
    return names;
}

TEST_CASE("a save and a read keep the order of the roots", "[core][scene]") {
    ComponentRegistry writeRegistry;
    TechEngineTests::registerBuiltInSceneComponents(writeRegistry);
    writeRegistry.registerComponent<SceneAssetHealth>("Tests.SceneAssetHealth");
    Scene source(writeRegistry);
    const Entity first = source.createEntity();
    const Entity second = source.createEntity();
    const Entity third = source.createEntity();
    const Entity fourth = source.createEntity();
    const Entity removed = source.createEntity();
    const Entity child = source.createEntity();
    source.getComponent<Name>(first).value = "First";
    source.getComponent<Name>(second).value = "Second";
    source.getComponent<Name>(third).value = "Third";
    source.getComponent<Name>(fourth).value = "Fourth";
    source.getComponent<Name>(child).value = "Child";
    source.addComponent<SceneAssetHealth>(first, SceneAssetHealth{10});
    REQUIRE(source.setParent(child, second, 0));
    REQUIRE(source.destroyEntity(removed));
    REQUIRE(source.reorderChild(fourth, 1));
    const std::vector<std::string> expected{"First", "Fourth", "Second", "Third"};
    REQUIRE(getRootNames(source) == expected);

    std::vector<std::byte> bytes;
    SceneAsset{SCENE_ASSET_ID}.write(source, bytes);
    ComponentRegistry readRegistry;
    TechEngineTests::registerBuiltInSceneComponents(readRegistry);
    readRegistry.registerComponent<SceneAssetHealth>("Tests.SceneAssetHealth");
    Scene loaded(readRegistry);
    SceneAsset asset;
    const std::error_code readError = asset.read(bytes, loaded);

    REQUIRE(!readError);
    CHECK(getRootNames(loaded) == expected);
    const std::vector<Entity> roots = loaded.getRoots();
    REQUIRE(roots.size() == 4);
    CHECK(loaded.getComponent<SceneAssetHealth>(roots[0]).value == 10);
    const std::vector<Entity> children = loaded.getChildren(roots[2]);
    REQUIRE(children.size() == 1);
    CHECK(loaded.getComponent<Name>(children[0]).value == "Child");

    std::vector<std::byte> rewritten;
    SceneAsset{SCENE_ASSET_ID}.write(loaded, rewritten);
    CHECK(rewritten == bytes);
}
