#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/base/stringid/StringId.hpp>
#include <TechEngine/core/jobs/JobSystem.hpp>
#include <TechEngine/core/resources/AssetRef.hpp>
#include <TechEngine/core/resources/ResourceCache.hpp>
#include <TechEngine/core/resources/ResourceHandle.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/core/serialization/BlobHeader.hpp>
#include <TechEngine/core/serialization/FieldLabels.hpp>
#include <TechEngine/core/serialization/FieldVisitor.hpp>
#include <TechEngine/core/serialization/Visit.hpp>

#include <serialization/FieldRecorder.hpp>

#include <catch2/catch_test_macros.hpp>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

using TechEngine::AssetRef;
using TechEngine::Entity;
using TechEngine::FieldLabels;
using TechEngine::FieldVisitor;
using TechEngine::ResourceHandle;
using TechEngine::ResourceId;
using TechEngine::ResourceSlotId;
using TechEngine::StringId;
using TechEngine::Vec3;
using TechEngineTests::FieldRecorder;
using TechEngineTests::RecordedField;

struct FieldVisitorAsset {};

struct FieldVisitorSample {
    bool enabled = true;
    std::int8_t int8 = -8;
    std::uint8_t uint8 = 8;
    std::int16_t int16 = -16;
    std::uint16_t uint16 = 16;
    std::int32_t int32 = -32;
    std::uint32_t uint32 = 32;
    std::int64_t int64 = -64;
    std::uint64_t uint64 = 64;
    float single = 1.5f;
    double precise = 2.5;
    std::string label = "Sample";
    StringId group = StringId("Group");
    Entity target = Entity{4, 2};
    AssetRef<FieldVisitorAsset> asset;
    std::vector<std::uint32_t> indices = {1, 2, 3};

    template<typename Archive>
    friend void visit(Archive& archive, FieldVisitorSample& value) {
        archive.field("enabled", value.enabled);
        archive.field("int8", value.int8);
        archive.field("uint8", value.uint8);
        archive.field("int16", value.int16);
        archive.field("uint16", value.uint16);
        archive.field("int32", value.int32);
        archive.field("uint32", value.uint32);
        archive.field("int64", value.int64);
        archive.field("uint64", value.uint64);
        archive.field("single", value.single);
        archive.field("precise", value.precise);
        archive.field("label", value.label);
        archive.field("group", value.group);
        archive.field("target", value.target);
        archive.field("asset", value.asset);
        archive.field("indices", value.indices);
    }
};

struct FieldVisitorInner {
    std::uint16_t count = 0;
    float scale = 1.0f;

    template<typename Archive>
    friend void visit(Archive& archive, FieldVisitorInner& value) {
        archive.field("count", value.count);
        archive.field("scale", value.scale);
    }
};

struct FieldVisitorOuter {
    bool before = false;
    FieldVisitorInner inner;
    std::string after;

    template<typename Archive>
    friend void visit(Archive& archive, FieldVisitorOuter& value) {
        archive.field("before", value.before);
        archive.field("inner", value.inner);
        archive.field("after", value.after);
    }
};

struct FieldVisitorElement {
    std::string label;
    AssetRef<FieldVisitorAsset> asset;

    template<typename Archive>
    friend void visit(Archive& archive, FieldVisitorElement& value) {
        archive.field("label", value.label);
        archive.field("asset", value.asset);
    }
};

struct FieldVisitorList {
    bool before = false;
    std::vector<FieldVisitorElement> elements;
    float after = 0.0f;

    template<typename Archive>
    friend void visit(Archive& archive, FieldVisitorList& value) {
        archive.field("before", value.before);
        archive.field("elements", value.elements);
        archive.field("after", value.after);
    }
};

template<typename T>
concept NamelessField = requires(FieldVisitor& visitor, T& value) { visitor.field(value); };

static constexpr ResourceId FIELD_VISITOR_ASSET_ID{0xF1E1D0000000A55E};
static constexpr StringId FIELD_VISITOR_ASSET_TAG{"TechEngineTests.FieldVisitorAsset"};
static constexpr TechEngine::BlobKind FIELD_VISITOR_ASSET_KIND{0x41564654, 1};

struct FieldVisitorUnregisteredAsset {};

struct FieldVisitorUnregisteredHolder {
    AssetRef<FieldVisitorUnregisteredAsset> asset;

    template<typename Archive>
    friend void visit(Archive& archive, FieldVisitorUnregisteredHolder& value) {
        archive.field("asset", value.asset);
    }
};

static std::error_code loadFieldVisitorAsset(std::span<const std::byte>, void*, std::vector<ResourceId>&) {
    return {};
}

// The type tag lives in a process-wide global, so it outlives this cache and every later case sees it too.
class FieldVisitorAssetCache {
public:
    TechEngine::JobSystem jobs;
    TechEngine::ResourceCache cache{jobs};

    FieldVisitorAssetCache() {
        cache.registerLoader<FieldVisitorAsset>(FIELD_VISITOR_ASSET_KIND, FIELD_VISITOR_ASSET_TAG, &loadFieldVisitorAsset);
    }
};

static std::vector<std::string> kindsOf(const std::vector<RecordedField>& fields) {
    std::vector<std::string> kinds;
    for (const RecordedField& field: fields) {
        kinds.push_back(field.kind);
    }
    return kinds;
}

TEST_CASE("a type with a templated visit can be walked by the field visitor", "[core][serialization]") {
    STATIC_REQUIRE(TechEngine::Visitable<FieldVisitorSample, FieldVisitor>);
    STATIC_REQUIRE(TechEngine::Visitable<FieldVisitorOuter, FieldVisitor>);
}

TEST_CASE("the field visitor has no nameless field, so a visit must name every field", "[core][serialization]") {
    STATIC_REQUIRE_FALSE(NamelessField<std::uint32_t>);
    STATIC_REQUIRE_FALSE(NamelessField<std::string>);
    STATIC_REQUIRE_FALSE(NamelessField<Entity>);
    STATIC_REQUIRE_FALSE(NamelessField<FieldVisitorSample>);
}

TEST_CASE("the field visitor sees every field once, in visit order, with its name and its kind", "[core][serialization]") {
    FieldVisitorSample sample;
    FieldRecorder recorder;

    visit(recorder, sample);

    const std::vector<RecordedField> expected{
        {"enabled", "bool"},
        {"int8", "int8"},
        {"uint8", "uint8"},
        {"int16", "int16"},
        {"uint16", "uint16"},
        {"int32", "int32"},
        {"uint32", "uint32"},
        {"int64", "int64"},
        {"uint64", "uint64"},
        {"single", "float"},
        {"precise", "double"},
        {"label", "string"},
        {"group", "stringId"},
        {"target", "entity"},
        {"asset", "asset"},
        {"indices", "bulk"},
    };
    CHECK(recorder.fields == expected);
}

TEST_CASE("an empty Entity and an empty AssetRef are still visited, so the fields after them keep their positions", "[core][serialization]") {
    FieldVisitorSample sample;
    sample.target = Entity{};
    sample.asset = AssetRef<FieldVisitorAsset>{};
    FieldRecorder recorder;

    visit(recorder, sample);

    REQUIRE(recorder.fields.size() == 16);
    CHECK(recorder.fields[13] == RecordedField{"target", "entity"});
    CHECK(recorder.fields[14] == RecordedField{"asset", "asset"});
    CHECK(recorder.fields[15] == RecordedField{"indices", "bulk"});
    CHECK(recorder.entities == std::vector<Entity>{Entity{}});
    CHECK(recorder.assets == std::vector<ResourceId>{ResourceId{}});
}

TEST_CASE("an empty vector is still visited, with a count of zero", "[core][serialization]") {
    FieldVisitorSample sample;
    sample.indices.clear();
    FieldRecorder recorder;

    visit(recorder, sample);

    CHECK(recorder.bulkCounts == std::vector<std::size_t>{0});
}

TEST_CASE("a nested visited type's fields are walked in place, between their neighbours", "[core][serialization]") {
    FieldVisitorOuter outer;
    FieldRecorder recorder;

    visit(recorder, outer);

    const std::vector<std::string> expected{"bool", "uint16", "float", "string"};
    CHECK(kindsOf(recorder.fields) == expected);
}

TEST_CASE("the read-only kinds hand over the value they hold", "[core][serialization]") {
    FieldVisitorSample sample;
    FieldRecorder recorder;

    visit(recorder, sample);

    CHECK(recorder.stringIds == std::vector<StringId>{StringId("Group")});
    CHECK(recorder.entities == std::vector<Entity>{Entity{4, 2}});
    CHECK(recorder.bulkCounts == std::vector<std::size_t>{3});
}

TEST_CASE("the read-only kinds are passed by value, so no field visitor can change them", "[core][serialization]") {
    STATIC_REQUIRE(std::same_as<decltype(&FieldVisitor::visitStringId), void (FieldVisitor::*)(std::string_view, StringId, const FieldLabels&)>);
    STATIC_REQUIRE(std::same_as<decltype(&FieldVisitor::visitBulk), void (FieldVisitor::*)(std::string_view, std::size_t, const FieldLabels&)>);
}

TEST_CASE("an entity field is passed by reference, so a field visitor can set it", "[core][serialization]") {
    STATIC_REQUIRE(std::same_as<decltype(&FieldVisitor::visitEntity), void (FieldVisitor::*)(std::string_view, Entity&, const FieldLabels&)>);
}

TEST_CASE("an asset field is passed by reference with its type tag, so a field visitor can set it", "[core][serialization]") {
    STATIC_REQUIRE(std::same_as<decltype(&FieldVisitor::visitAsset), void (FieldVisitor::*)(std::string_view, StringId, ResourceId&, ResourceSlotId&, const FieldLabels&)>);
}

TEST_CASE("an asset field hands over its id and the tag its type was registered under", "[core][serialization]") {
    FieldVisitorAssetCache registered;
    FieldVisitorSample sample;
    sample.asset.id = FIELD_VISITOR_ASSET_ID;
    FieldRecorder recorder;

    visit(recorder, sample);

    CHECK(recorder.assets == std::vector<ResourceId>{FIELD_VISITOR_ASSET_ID});
    CHECK(recorder.assetTypes == std::vector<StringId>{FIELD_VISITOR_ASSET_TAG});
}

TEST_CASE("an asset type that no cache has registered hands over an empty type tag", "[core][serialization]") {
    FieldVisitorUnregisteredHolder holder;
    holder.asset.id = FIELD_VISITOR_ASSET_ID;
    FieldRecorder recorder;

    visit(recorder, holder);

    CHECK(recorder.assets == std::vector<ResourceId>{FIELD_VISITOR_ASSET_ID});
    CHECK(recorder.assetTypes == std::vector<StringId>{StringId{}});
}

TEST_CASE("a write through an asset field sets its id and its handle, and no other field changes", "[core][serialization]") {
    FieldVisitorSample sample;
    const FieldVisitorSample before = sample;
    FieldRecorder recorder;
    recorder.writeName = "asset";
    recorder.writeAsset = FIELD_VISITOR_ASSET_ID;
    recorder.writeAssetHandle = ResourceSlotId{7, 3};

    visit(recorder, sample);

    CHECK(sample.asset.id == FIELD_VISITOR_ASSET_ID);
    CHECK(sample.asset.handle == ResourceHandle<FieldVisitorAsset>{7, 3});
    CHECK(sample.int32 == before.int32);
    CHECK(sample.label == before.label);
    CHECK(sample.target == before.target);
    CHECK(sample.indices == before.indices);
}

TEST_CASE("a walk that does not write an asset field keeps its handle", "[core][serialization]") {
    FieldVisitorSample sample;
    sample.asset = AssetRef<FieldVisitorAsset>{FIELD_VISITOR_ASSET_ID, ResourceHandle<FieldVisitorAsset>{5, 1}};
    FieldRecorder recorder;

    visit(recorder, sample);

    CHECK(sample.asset.id == FIELD_VISITOR_ASSET_ID);
    CHECK(sample.asset.handle == ResourceHandle<FieldVisitorAsset>{5, 1});
}

TEST_CASE("a write through an editable field changes that field and no other", "[core][serialization]") {
    FieldVisitorSample sample;
    FieldRecorder recorder;
    recorder.writeName = "int32";
    recorder.writeValue = 42.0;

    visit(recorder, sample);

    const FieldVisitorSample untouched;
    CHECK(sample.int32 == 42);
    CHECK(sample.int8 == untouched.int8);
    CHECK(sample.uint32 == untouched.uint32);
    CHECK(sample.int64 == untouched.int64);
    CHECK(sample.single == untouched.single);
    CHECK(sample.precise == untouched.precise);
    CHECK(sample.label == untouched.label);
    CHECK(sample.indices == untouched.indices);
}

static FieldVisitorList makeTwoElementList() {
    FieldVisitorList list;
    list.elements = {
        FieldVisitorElement{"Body", AssetRef<FieldVisitorAsset>{FIELD_VISITOR_ASSET_ID, ResourceHandle<FieldVisitorAsset>{}}},
        FieldVisitorElement{"Glass", AssetRef<FieldVisitorAsset>{}},
    };
    return list;
}

TEST_CASE("a walked vector's element fields come out as rows in element order, between its neighbours", "[core][serialization]") {
    FieldVisitorList list = makeTwoElementList();
    FieldRecorder recorder;

    visit(recorder, list);

    const std::vector<RecordedField> expected{
        {"before", "bool"},
        {"label", "string"},
        {"asset", "asset"},
        {"label", "string"},
        {"asset", "asset"},
        {"after", "float"},
    };
    CHECK(recorder.fields == expected);
    CHECK(recorder.assets == std::vector<ResourceId>{FIELD_VISITOR_ASSET_ID, ResourceId{}});
    CHECK(recorder.bulkCounts.empty());
}

TEST_CASE("an empty walked vector adds no row, not even a bulk one", "[core][serialization]") {
    FieldVisitorList list;
    FieldRecorder recorder;

    visit(recorder, list);

    const std::vector<RecordedField> expected{{"before", "bool"}, {"after", "float"}};
    CHECK(recorder.fields == expected);
    CHECK(recorder.bulkCounts.empty());
}

TEST_CASE("a write through a walked vector's field reaches the elements themselves, not copies", "[core][serialization]") {
    FieldVisitorList list = makeTwoElementList();
    FieldRecorder recorder;
    recorder.writeName = "asset";
    recorder.writeAsset = FIELD_VISITOR_ASSET_ID;
    recorder.writeAssetHandle = ResourceSlotId{7, 3};

    visit(recorder, list);

    REQUIRE(list.elements.size() == 2);
    for (const FieldVisitorElement& element: list.elements) {
        CHECK(element.asset.id == FIELD_VISITOR_ASSET_ID);
        CHECK(element.asset.handle == ResourceHandle<FieldVisitorAsset>{7, 3});
    }
    CHECK(list.elements[0].label == "Body");
    CHECK(list.elements[1].label == "Glass");
}

struct FieldVisitorLabelled {
    float power = 800.0f;
    std::uint32_t count = 3;
    Vec3 tint = Vec3(1.0f, 0.5f, 0.25f);
    Vec3 offset = Vec3(0.0f);
    bool plain = false;

    template<typename Archive>
    friend void visit(Archive& archive, FieldVisitorLabelled& value) {
        archive.field("power", value.power, {.displayName = "Power (lm)", .tooltip = "Lumens.", .min = 0.0f, .max = 1000.0f, .speed = 5.0f});
        archive.field("count", value.count, {.min = 1.0f, .max = 8.0f});
        archive.field("tint", value.tint, {.color = true});
        archive.field("offset", value.offset);
        archive.field("plain", value.plain);
    }
};

static void checkNoLabels(const FieldLabels& labels) {
    CHECK(labels.displayName.empty());
    CHECK(labels.tooltip.empty());
    CHECK(labels.min == 0.0f);
    CHECK(labels.max == 0.0f);
    CHECK(labels.speed == 0.0f);
    CHECK_FALSE(labels.color);
}

TEST_CASE("a field's labels reach the field visitor with that field and no other", "[core][serialization][labels]") {
    FieldVisitorLabelled labelled;
    FieldRecorder recorder;

    visit(recorder, labelled);

    REQUIRE(recorder.recordedLabels.size() == 5);
    const FieldLabels& power = recorder.recordedLabels[0];
    CHECK(power.displayName == "Power (lm)");
    CHECK(power.tooltip == "Lumens.");
    CHECK(power.min == 0.0f);
    CHECK(power.max == 1000.0f);
    CHECK(power.speed == 5.0f);
    CHECK_FALSE(power.color);

    const FieldLabels& count = recorder.recordedLabels[1];
    CHECK(count.displayName.empty());
    CHECK(count.tooltip.empty());
    CHECK(count.min == 1.0f);
    CHECK(count.max == 8.0f);
    CHECK(count.speed == 0.0f);

    CHECK(recorder.recordedLabels[2].color);
    checkNoLabels(recorder.recordedLabels[3]);
    checkNoLabels(recorder.recordedLabels[4]);
}

TEST_CASE("a visit written before labels hands every field the empty labels", "[core][serialization][labels]") {
    FieldVisitorSample sample;
    FieldRecorder recorder;

    visit(recorder, sample);

    REQUIRE(recorder.recordedLabels.size() == recorder.fields.size());
    for (const FieldLabels& labels: recorder.recordedLabels) {
        checkNoLabels(labels);
    }
}

TEST_CASE("a Vec3 is one field of its own kind, with or without the colour label", "[core][serialization][labels]") {
    FieldVisitorLabelled labelled;
    FieldRecorder recorder;

    visit(recorder, labelled);

    const std::vector<RecordedField> expected{
        {"power", "float"},
        {"count", "uint32"},
        {"tint", "vec3"},
        {"offset", "vec3"},
        {"plain", "bool"},
    };
    CHECK(recorder.fields == expected);
    REQUIRE(recorder.vec3s.size() == 2);
    CHECK(recorder.vec3s[0] == Vec3(1.0f, 0.5f, 0.25f));
    CHECK(recorder.vec3s[1] == Vec3(0.0f));
}
