#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/core/assets/ImportBlock.hpp>
#include <TechEngine/core/jobs/JobSystem.hpp>
#include <TechEngine/core/mesh/Bounds.hpp>
#include <TechEngine/core/mesh/Mesh.hpp>
#include <TechEngine/core/resources/ResourceCache.hpp>
#include <TechEngine/core/resources/ResourceHandle.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/scene/SceneAsset.hpp>
#include <TechEngine/core/serialization/BlobHeader.hpp>
#include <TechEngine/core/serialization/ReadError.hpp>
#include <TechEngine/core/serialization/Writer.hpp>
#include <TechEngine/testing/MemoryAssetSource.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <system_error>
#include <utility>
#include <vector>

using TechEngine::Bounds;
using TechEngine::ImportBlock;
using TechEngine::ImportSettings;
using TechEngine::Mesh;
using TechEngine::MeshSlot;
using TechEngine::ReadError;
using TechEngine::ResourceCache;
using TechEngine::ResourceHandle;
using TechEngine::ResourceId;
using TechEngine::ResourceState;
using TechEngine::UpAxis;
using TechEngine::Vec2;
using TechEngine::Vec3;
using TechEngine::Vec4;
using TechEngine::Writer;

static constexpr ResourceId MESH_ASSET_ID{0x6D65736800000001};
static constexpr ResourceId STONE_MATERIAL_ID{0x6D61740000000001};
static constexpr ResourceId GLASS_MATERIAL_ID{0x6D61740000000002};

static Mesh makeTriangle(const ResourceId id = MESH_ASSET_ID) {
    Mesh mesh;
    mesh.id = id;
    mesh.positions = {Vec3(-0.5F, -0.5F, 0.0F), Vec3(0.5F, -0.5F, 0.0F), Vec3(0.0F, 0.5F, 0.0F)};
    mesh.indices = {0, 1, 2};
    mesh.slots = {MeshSlot{"Slot 0", 0, 3, ResourceId{}}};
    mesh.updateSlotBounds();
    return mesh;
}

// A quad in one slot and a triangle in a second, with every stream.
static Mesh makeFullMesh() {
    Mesh mesh;
    mesh.id = MESH_ASSET_ID;
    mesh.importBlock = ImportBlock{"assets/client/Ship.gltf", 4, "Hull", ImportSettings{0.01F, UpAxis::Z}};
    mesh.positions = {Vec3(0.0F, 0.0F, 0.0F), Vec3(1.0F, 0.0F, 0.0F), Vec3(1.0F, 1.0F, 0.0F), Vec3(0.0F, 1.0F, 0.0F), Vec3(0.5F, 2.0F, 0.0F)};
    mesh.normals = {Vec3(0.0F, 0.0F, 1.0F), Vec3(0.0F, 0.0F, 1.0F), Vec3(0.0F, 0.0F, 1.0F), Vec3(0.0F, 0.0F, 1.0F), Vec3(0.0F, 0.0F, -1.0F)};
    mesh.tangents = {Vec4(1.0F, 0.0F, 0.0F, 1.0F), Vec4(1.0F, 0.0F, 0.0F, 1.0F), Vec4(1.0F, 0.0F, 0.0F, 1.0F), Vec4(1.0F, 0.0F, 0.0F, 1.0F), Vec4(-1.0F, 0.0F, 0.0F, -1.0F)};
    mesh.uv0 = {Vec2(0.0F, 0.0F), Vec2(1.0F, 0.0F), Vec2(1.0F, 1.0F), Vec2(0.0F, 1.0F), Vec2(0.5F, 0.25F)};
    mesh.indices = {0, 1, 2, 2, 3, 0, 3, 2, 4};
    mesh.slots = {MeshSlot{"Stone", 0, 6, STONE_MATERIAL_ID}, MeshSlot{"Glass", 6, 3, GLASS_MATERIAL_ID}};
    mesh.updateSlotBounds();
    return mesh;
}

static std::vector<std::byte> writeMesh(const Mesh& mesh) {
    std::vector<std::byte> bytes;
    mesh.write(bytes);
    return bytes;
}

static std::vector<std::byte> writeVersion1Mesh() {
    const Mesh triangle = makeTriangle();
    std::vector<std::byte> bytes;
    Writer writer{bytes};
    writer.writeHeader(TechEngine::BlobKind{TechEngine::MESH_KIND.magic, 1});
    writer.write(MESH_ASSET_ID.value());
    writer.writeSpan(std::span<const Vec3>{triangle.positions});
    writer.writeSpan(std::span<const std::uint32_t>{triangle.indices});
    return bytes;
}

// Version 2 is version 3 without the slots' boxes, which are the last bytes of a mesh with one slot.
static std::vector<std::byte> writeVersion2Mesh() {
    std::vector<std::byte> bytes = writeMesh(makeTriangle());
    bytes.resize(bytes.size() - 2 * sizeof(Vec3));
    bytes[sizeof(std::uint32_t)] = std::byte{2};
    return bytes;
}

static std::vector<std::byte> writeMeshWithStreamFlags(const std::uint32_t streams) {
    const Mesh triangle = makeTriangle();
    std::vector<std::byte> bytes;
    Writer writer{bytes};
    writer.writeHeader(TechEngine::MESH_KIND);
    writer.write(MESH_ASSET_ID.value());
    ImportBlock{}.write(writer);
    writer.write(streams);
    writer.writeSpan(std::span<const Vec3>{triangle.positions});
    writer.writeSpan(std::span<const std::uint32_t>{triangle.indices});
    writer.write(static_cast<std::uint32_t>(1));
    writer.write("Slot 0");
    writer.write(static_cast<std::uint32_t>(0));
    writer.write(static_cast<std::uint32_t>(3));
    writer.write(static_cast<std::uint64_t>(0));
    writer.write(triangle.slots[0].bounds.min);
    writer.write(triangle.slots[0].bounds.max);
    return bytes;
}

class MeshLoadHarness {
public:
    TechEngine::JobSystem jobs;
    TechEngineTests::MemoryAssetSource source;
    ResourceCache cache{jobs};

    MeshLoadHarness() {
        cache.setSource(source);
        cache.registerLoader<Mesh>(TechEngine::MESH_KIND, TechEngine::MESH_TYPE_TAG, &Mesh::loadPayload);
    }
};

TEST_CASE("a mesh with two slots and every stream writes and reads back equal", "[core][mesh]") {
    const Mesh written = makeFullMesh();
    Mesh loaded;

    REQUIRE(loaded.read(writeMesh(written)) == std::error_code{});

    CHECK(loaded.id == written.id);
    CHECK(loaded.importBlock == written.importBlock);
    CHECK(loaded.positions == written.positions);
    CHECK(loaded.normals == written.normals);
    CHECK(loaded.tangents == written.tangents);
    CHECK(loaded.uv0 == written.uv0);
    CHECK(loaded.indices == written.indices);
    CHECK(loaded.slots == written.slots);
    CHECK(loaded == written);
}

TEST_CASE("a mesh with positions only reads back with empty optional streams", "[core][mesh]") {
    const Mesh written = makeTriangle();
    Mesh loaded = makeFullMesh();

    REQUIRE(loaded.read(writeMesh(written)) == std::error_code{});

    CHECK(loaded.normals.empty());
    CHECK(loaded.tangents.empty());
    CHECK(loaded.uv0.empty());
    CHECK(loaded.importBlock == ImportBlock{});
    CHECK(loaded == written);
}

TEST_CASE("each optional stream round-trips without the others", "[core][mesh]") {
    const Mesh full = makeFullMesh();
    Mesh written = full;
    written.normals.clear();
    written.tangents.clear();
    written.uv0.clear();

    SECTION("normals alone") {
        written.normals = full.normals;
    }

    SECTION("tangents alone") {
        written.tangents = full.tangents;
    }

    SECTION("UV0 alone") {
        written.uv0 = full.uv0;
    }

    SECTION("tangents and UV0 without normals") {
        written.tangents = full.tangents;
        written.uv0 = full.uv0;
    }

    Mesh loaded;
    REQUIRE(loaded.read(writeMesh(written)) == std::error_code{});
    CHECK(loaded == written);
}

TEST_CASE("an empty mesh with one empty slot round-trips", "[core][mesh]") {
    Mesh empty;
    empty.id = MESH_ASSET_ID;
    empty.slots = {MeshSlot{"Slot 0", 0, 0, ResourceId{}}};
    Mesh loaded = makeFullMesh();

    REQUIRE(loaded.read(writeMesh(empty)) == std::error_code{});

    CHECK(loaded == empty);
}

TEST_CASE("read refuses slots that do not cover the indices in whole triangles", "[core][mesh]") {
    Mesh written = makeFullMesh();

    SECTION("a slot range past the indices") {
        written.slots[1].indexCount = 6;
    }

    SECTION("a gap between slots") {
        written.slots[0].indexCount = 3;
    }

    SECTION("an overlap between slots") {
        written.slots[1].firstIndex = 3;
        written.slots[1].indexCount = 6;
    }

    SECTION("a first slot that does not start at index 0") {
        written.slots[0].firstIndex = 3;
        written.slots[0].indexCount = 3;
    }

    SECTION("slots that end before the last index") {
        written.slots.pop_back();
    }

    SECTION("a range that is not whole triangles") {
        written.slots[0].indexCount = 5;
        written.slots[1].firstIndex = 5;
        written.slots[1].indexCount = 4;
    }

    SECTION("no slots at all") {
        written.slots.clear();
    }

    Mesh loaded;
    REQUIRE(loaded.read(writeMesh(written)) == ReadError::Malformed);
    CHECK(loaded == Mesh{});
}

TEST_CASE("read refuses a version 1 mesh with BadVersion", "[core][mesh]") {
    Mesh loaded;

    REQUIRE(loaded.read(writeVersion1Mesh()) == ReadError::BadVersion);

    CHECK(loaded == Mesh{});
}

TEST_CASE("read refuses a version 2 mesh with BadVersion", "[core][mesh]") {
    Mesh loaded;

    REQUIRE(loaded.read(writeVersion2Mesh()) == ReadError::BadVersion);

    CHECK(loaded == Mesh{});
}

TEST_CASE("each slot's box holds the vertices its own indices name, and the mesh's box is their union", "[core][mesh][bounds]") {
    Mesh written = makeFullMesh();
    // No index names this vertex, so no box may hold it.
    written.positions.push_back(Vec3(100.0F, 100.0F, 100.0F));
    written.normals.push_back(Vec3(0.0F, 0.0F, 1.0F));
    written.tangents.push_back(Vec4(1.0F, 0.0F, 0.0F, 1.0F));
    written.uv0.push_back(Vec2(0.0F, 0.0F));
    written.updateSlotBounds();

    Mesh loaded;
    REQUIRE(loaded.read(writeMesh(written)) == std::error_code{});

    REQUIRE(loaded.slots.size() == 2);
    CHECK(loaded.slots[0].bounds == Bounds{Vec3(0.0F, 0.0F, 0.0F), Vec3(1.0F, 1.0F, 0.0F)});
    CHECK(loaded.slots[1].bounds == Bounds{Vec3(0.0F, 1.0F, 0.0F), Vec3(1.0F, 2.0F, 0.0F)});
    CHECK(loaded.getBounds() == Bounds{Vec3(0.0F, 0.0F, 0.0F), Vec3(1.0F, 2.0F, 0.0F)});
}

TEST_CASE("a slot with no indices keeps an empty box, which adds nothing to the mesh's", "[core][mesh][bounds]") {
    Mesh written = makeTriangle();
    for (Vec3& position: written.positions) {
        position += Vec3(10.0F, 20.0F, 30.0F);
    }
    written.slots = {MeshSlot{"Before", 0, 0, ResourceId{}}, MeshSlot{"Body", 0, 3, ResourceId{}}, MeshSlot{"After", 3, 0, ResourceId{}}};
    written.updateSlotBounds();

    Mesh loaded;
    REQUIRE(loaded.read(writeMesh(written)) == std::error_code{});

    CHECK(loaded == written);
    CHECK(loaded.slots[0].bounds == Bounds{});
    CHECK(loaded.slots[2].bounds == Bounds{});
    CHECK(loaded.getBounds() == Bounds{Vec3(9.5F, 19.5F, 30.0F), Vec3(10.5F, 20.5F, 30.0F)});
}

TEST_CASE("a second update replaces a slot's box instead of growing it", "[core][mesh][bounds]") {
    Mesh mesh = makeTriangle();
    for (Vec3& position: mesh.positions) {
        position *= 0.5F;
    }

    mesh.updateSlotBounds();

    CHECK(mesh.getBounds() == Bounds{Vec3(-0.25F, -0.25F, 0.0F), Vec3(0.25F, 0.25F, 0.0F)});
}

TEST_CASE("read refuses a slot's box that its indices cannot have", "[core][mesh][bounds]") {
    Mesh written = makeFullMesh();

    SECTION("an empty box on a slot with indices, as when nobody updated the boxes") {
        written.slots[1].bounds = {};
    }

    SECTION("a box inside out on one axis") {
        written.slots[0].bounds.min.y = 2.0F;
    }

    SECTION("a NaN corner") {
        written.slots[0].bounds.max.z = std::numeric_limits<float>::quiet_NaN();
    }

    SECTION("an infinite corner") {
        written.slots[1].bounds.max.x = std::numeric_limits<float>::infinity();
    }

    SECTION("a box on a slot with no indices") {
        written.slots.push_back(MeshSlot{"Unused", 9, 0, ResourceId{}, Bounds{Vec3(0.0F), Vec3(1.0F)}});
    }

    Mesh loaded;
    REQUIRE(loaded.read(writeMesh(written)) == ReadError::Malformed);
    CHECK(loaded == Mesh{});
}

TEST_CASE("read rejects a mesh whose bytes break the format and leaves the mesh untouched", "[core][mesh]") {
    std::vector<std::byte> bytes;
    std::error_code expected;

    SECTION("an index past the last position") {
        Mesh mesh = makeTriangle();
        mesh.indices = {0, 1, 3};
        bytes = writeMesh(mesh);
        expected = ReadError::Malformed;
    }

    SECTION("an index count that is not whole triangles") {
        Mesh mesh = makeTriangle();
        mesh.indices = {0, 1};
        mesh.slots[0].indexCount = 2;
        bytes = writeMesh(mesh);
        expected = ReadError::Malformed;
    }

    SECTION("a normal stream shorter than the positions") {
        Mesh mesh = makeFullMesh();
        mesh.normals.pop_back();
        bytes = writeMesh(mesh);
        expected = ReadError::Malformed;
    }

    SECTION("a tangent stream longer than the positions") {
        Mesh mesh = makeFullMesh();
        mesh.tangents.push_back(Vec4(1.0F, 0.0F, 0.0F, 1.0F));
        bytes = writeMesh(mesh);
        expected = ReadError::Malformed;
    }

    SECTION("a UV0 stream shorter than the positions") {
        Mesh mesh = makeFullMesh();
        mesh.uv0.resize(1);
        bytes = writeMesh(mesh);
        expected = ReadError::Malformed;
    }

    SECTION("a stream flag no reader knows") {
        bytes = writeMeshWithStreamFlags(1u << 3);
        expected = ReadError::Malformed;
    }

    SECTION("a normal flag whose stream holds no values") {
        const Mesh mesh = makeTriangle();
        std::vector<std::byte> flagged;
        Writer writer{flagged};
        writer.writeHeader(TechEngine::MESH_KIND);
        writer.write(MESH_ASSET_ID.value());
        ImportBlock{}.write(writer);
        writer.write(static_cast<std::uint32_t>(1));
        writer.writeSpan(std::span<const Vec3>{mesh.positions});
        writer.writeSpan(std::span<const Vec3>{});
        writer.writeSpan(std::span<const std::uint32_t>{mesh.indices});
        writer.write(static_cast<std::uint32_t>(1));
        writer.write("Slot 0");
        writer.write(static_cast<std::uint32_t>(0));
        writer.write(static_cast<std::uint32_t>(3));
        writer.write(static_cast<std::uint64_t>(0));
        writer.write(mesh.slots[0].bounds.min);
        writer.write(mesh.slots[0].bounds.max);
        bytes = std::move(flagged);
        expected = ReadError::Malformed;
    }

    SECTION("bytes after the slots") {
        bytes = writeMesh(makeFullMesh());
        bytes.push_back(std::byte{0});
        expected = ReadError::Malformed;
    }

    SECTION("bytes cut inside the slots") {
        bytes = writeMesh(makeFullMesh());
        bytes.resize(bytes.size() - 1);
        expected = ReadError::Truncated;
    }

    SECTION("a slot count larger than the bytes left") {
        bytes = writeMesh(makeTriangle());
        const std::size_t slotSize = sizeof(std::uint32_t) + 6 + 2 * sizeof(std::uint32_t) + sizeof(std::uint64_t) + 2 * sizeof(Vec3);
        const std::size_t slotCountOffset = bytes.size() - slotSize - sizeof(std::uint32_t);
        bytes[slotCountOffset] = std::byte{0xFF};
        bytes[slotCountOffset + 1] = std::byte{0xFF};
        expected = ReadError::Truncated;
    }

    SECTION("another asset kind's magic") {
        std::vector<std::byte> scene;
        Writer writer{scene};
        writer.writeHeader(TechEngine::SCENE_KIND);
        writer.write(MESH_ASSET_ID.value());
        bytes = std::move(scene);
        expected = ReadError::BadMagic;
    }

    SECTION("a newer mesh version") {
        std::vector<std::byte> newer;
        Writer writer{newer};
        writer.writeHeader(TechEngine::BlobKind{TechEngine::MESH_KIND.magic, static_cast<std::uint16_t>(TechEngine::MESH_KIND.version + 1)});
        writer.write(MESH_ASSET_ID.value());
        bytes = std::move(newer);
        expected = ReadError::BadVersion;
    }

    Mesh loaded;
    REQUIRE(loaded.read(bytes) == expected);
    CHECK(loaded == Mesh{});
}

TEST_CASE("the mesh loader lists every non-null default material and no null one", "[core][mesh][resources]") {
    Mesh written = makeFullMesh();
    written.slots = {MeshSlot{"Stone", 0, 3, STONE_MATERIAL_ID}, MeshSlot{"Bare", 3, 3, ResourceId{}}, MeshSlot{"Glass", 6, 3, GLASS_MATERIAL_ID}};
    written.updateSlotBounds();
    Mesh payload;
    std::vector<ResourceId> dependencies{ResourceId{0x6D65736800000003}};

    REQUIRE(Mesh::loadPayload(writeMesh(written), &payload, dependencies) == std::error_code{});

    CHECK(payload == written);
    CHECK(dependencies == std::vector<ResourceId>{STONE_MATERIAL_ID, GLASS_MATERIAL_ID});
}

TEST_CASE("the mesh loader names no dependencies when every default is null", "[core][mesh][resources]") {
    Mesh payload;
    std::vector<ResourceId> dependencies{ResourceId{0x6D65736800000003}};

    REQUIRE(Mesh::loadPayload(writeMesh(makeTriangle()), &payload, dependencies) == std::error_code{});

    CHECK(payload == makeTriangle());
    CHECK(dependencies.empty());
}

TEST_CASE("the mesh loader names no dependencies when its bytes are refused", "[core][mesh][resources]") {
    Mesh written = makeFullMesh();
    written.slots.pop_back();
    Mesh payload;
    std::vector<ResourceId> dependencies{ResourceId{0x6D65736800000003}};

    REQUIRE(Mesh::loadPayload(writeMesh(written), &payload, dependencies) == ReadError::Malformed);

    CHECK(dependencies.empty());
}

TEST_CASE("a cache with the mesh loader registered loads a written mesh back", "[core][mesh][resources]") {
    MeshLoadHarness harness;
    harness.source.addAsset(MESH_ASSET_ID, writeMesh(makeTriangle()));
    ResourceHandle<Mesh> handle;

    REQUIRE(harness.cache.request(MESH_ASSET_ID, handle) == std::error_code{});
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});

    ResourceState state = ResourceState::Pending;
    REQUIRE(harness.cache.getState(handle, state));
    REQUIRE(state == ResourceState::Ready);
    const Mesh* mesh = harness.cache.resolve(handle);
    REQUIRE(mesh != nullptr);
    CHECK(*mesh == makeTriangle());

    harness.cache.release(handle);
}

TEST_CASE("a cache fails the entry of a mesh whose bytes are malformed", "[core][mesh][resources]") {
    MeshLoadHarness harness;
    Mesh malformed = makeTriangle();
    malformed.indices = {0, 0, 3};
    harness.source.addAsset(MESH_ASSET_ID, writeMesh(malformed));
    ResourceHandle<Mesh> handle;

    REQUIRE(harness.cache.request(MESH_ASSET_ID, handle) == std::error_code{});
    REQUIRE(harness.cache.runLoadingPhase() == ReadError::Malformed);

    ResourceState state = ResourceState::Pending;
    REQUIRE(harness.cache.getState(handle, state));
    CHECK(state == ResourceState::Failed);
    CHECK(harness.cache.resolve(handle) == nullptr);

    harness.cache.release(handle);
}

TEST_CASE("a cache fails the entry of a version 1 mesh", "[core][mesh][resources]") {
    MeshLoadHarness harness;
    harness.source.addAsset(MESH_ASSET_ID, writeVersion1Mesh());
    ResourceHandle<Mesh> handle;

    REQUIRE(harness.cache.request(MESH_ASSET_ID, handle) == std::error_code{});
    REQUIRE(harness.cache.runLoadingPhase() == ReadError::BadVersion);

    ResourceState state = ResourceState::Pending;
    REQUIRE(harness.cache.getState(handle, state));
    CHECK(state == ResourceState::Failed);

    harness.cache.release(handle);
}
