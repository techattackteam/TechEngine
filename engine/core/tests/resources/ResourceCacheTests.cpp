#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/base/stringid/StringId.hpp>
#include <TechEngine/core/assets/AssetSource.hpp>
#include <TechEngine/core/jobs/JobSystem.hpp>
#include <TechEngine/core/resources/ResourceCache.hpp>
#include <TechEngine/core/resources/ResourceHandle.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/resources/ResourceUploadRecord.hpp>
#include <TechEngine/core/serialization/BlobHeader.hpp>
#include <TechEngine/core/serialization/ReadError.hpp>
#include <TechEngine/core/serialization/Reader.hpp>
#include <TechEngine/core/serialization/Writer.hpp>
#include <TechEngine/platform/files/FileError.hpp>
#include <TechEngine/testing/AssertCapture.hpp>
#include <TechEngine/testing/LogCapture.hpp>

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <format>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

using TechEngine::AssetAvailability;
using TechEngine::AssetSource;
using TechEngine::BlobHeader;
using TechEngine::BlobKind;
using TechEngine::FileError;
using TechEngine::FinishedUpload;
using TechEngine::Reader;
using TechEngine::ReadError;
using TechEngine::ResourceCache;
using TechEngine::ResourceHandle;
using TechEngine::ResourceId;
using TechEngine::ResourceSlotId;
using TechEngine::ResourceState;
using TechEngine::ResourceUploadKind;
using TechEngine::ResourceUploadRecord;
using TechEngine::StringId;
using TechEngine::Writer;

static constexpr BlobKind CACHE_RESOURCE_KIND{0x43525443, 1};
static constexpr BlobKind GATED_RESOURCE_KIND{0x47525443, 1};
static constexpr BlobKind WATCHED_RESOURCE_KIND{0x57525443, 1};

static constexpr StringId CACHE_RESOURCE_TYPE_TAG{"Tests.CacheResource"};
static constexpr StringId CACHE_LATE_TYPE_TAG{"Tests.CacheLateResource"};
static constexpr StringId GATED_RESOURCE_TYPE_TAG{"Tests.GatedResource"};
static constexpr StringId WATCHED_RESOURCE_TYPE_TAG{"Tests.WatchedResource"};

static constexpr std::chrono::seconds GATE_TIMEOUT{5};

struct CacheResource {
    std::string label;
};

struct CacheLateResource {
    std::string label;
};

struct GatedResource {
    std::string label;
};

struct UnregisteredResource {
    std::string label;
};

// A test holds a weak_ptr to `alive` to see whether the cache has destroyed this payload yet.
struct WatchedResource {
    std::string label;
    std::shared_ptr<int> alive = std::make_shared<int>(0);
};

static std::error_code readTestResource(const BlobKind& kind, const std::span<const std::byte> bytes, std::string& label, std::vector<ResourceId>& dependencies) {
    Reader reader{bytes};
    BlobHeader header;
    reader.readHeader(kind, header);
    std::uint64_t id = 0;
    reader.read(id);
    reader.read(label);
    std::uint32_t dependencyCount = 0;
    reader.read(dependencyCount);
    for (std::uint32_t i = 0; i < dependencyCount; i++) {
        std::uint64_t dependency = 0;
        reader.read(dependency);
        dependencies.push_back(ResourceId(dependency));
    }
    if (!reader.ok()) {
        return reader.error();
    }
    return {};
}

static std::error_code loadCacheResource(const std::span<const std::byte> bytes, void* payload, std::vector<ResourceId>& dependencies) {
    std::string label;
    const std::error_code readError = readTestResource(CACHE_RESOURCE_KIND, bytes, label, dependencies);
    if (readError) {
        return readError;
    }
    static_cast<CacheResource*>(payload)->label = std::move(label);
    return {};
}

static std::error_code loadWatchedResource(const std::span<const std::byte> bytes, void* payload, std::vector<ResourceId>& dependencies) {
    std::string label;
    const std::error_code readError = readTestResource(WATCHED_RESOURCE_KIND, bytes, label, dependencies);
    if (readError) {
        return readError;
    }
    static_cast<WatchedResource*>(payload)->label = std::move(label);
    return {};
}

static std::mutex g_gateMutex;
static std::condition_variable g_gateChanged;
static std::uint32_t g_gateArrivals = 0;
static std::uint32_t g_gatePassAt = 0;
static bool g_gateOpen = false;
static std::atomic<std::uint32_t> g_gateTimeouts = 0;
static std::atomic<std::uint32_t> g_gateFinished = 0;

static std::error_code loadGatedResource(const std::span<const std::byte> bytes, void* payload, std::vector<ResourceId>& dependencies) {
    {
        std::unique_lock lock{g_gateMutex};
        g_gateArrivals++;
        g_gateChanged.notify_all();
        const bool passed = g_gateChanged.wait_for(lock, GATE_TIMEOUT, [] {
            return g_gateOpen || (g_gatePassAt != 0 && g_gateArrivals >= g_gatePassAt);
        });
        if (!passed) {
            g_gateTimeouts++;
        }
    }

    std::string label;
    const std::error_code readError = readTestResource(GATED_RESOURCE_KIND, bytes, label, dependencies);
    if (!readError) {
        static_cast<GatedResource*>(payload)->label = std::move(label);
    }
    g_gateFinished++;
    return readError;
}

// Declare it after the CacheHarness: it opens the gate when destroyed, and the cache's
// destructor waits for every gated task, so the other order never returns.
class LoadGateGuard {
public:
    explicit LoadGateGuard(const std::uint32_t passAt = 0) {
        const std::lock_guard lock{g_gateMutex};
        g_gateArrivals = 0;
        g_gatePassAt = passAt;
        g_gateOpen = false;
        g_gateTimeouts = 0;
        g_gateFinished = 0;
    }

    ~LoadGateGuard() {
        open();
    }

    LoadGateGuard(const LoadGateGuard&) = delete;

    LoadGateGuard& operator=(const LoadGateGuard&) = delete;

    void open() const {
        {
            const std::lock_guard lock{g_gateMutex};
            g_gateOpen = true;
        }
        g_gateChanged.notify_all();
    }

    bool waitForArrivals(const std::uint32_t count) const {
        std::unique_lock lock{g_gateMutex};
        return g_gateChanged.wait_for(lock, GATE_TIMEOUT, [count] {
            return g_gateArrivals >= count;
        });
    }
};

static bool logNames(const TechEngineTests::LogCaptureGuard& logs, const ResourceId id) {
    return logs.contains(std::format("{:#018x}", id.value()));
}

static std::vector<std::byte> makeResourceBytes(const BlobKind& kind, const ResourceId id, const std::string_view label, const std::initializer_list<ResourceId> dependencies) {
    std::vector<std::byte> bytes;
    Writer writer{bytes};
    writer.writeHeader(kind);
    writer.write(id.value());
    writer.write(label);
    writer.write(static_cast<std::uint32_t>(dependencies.size()));
    for (const ResourceId dependency: dependencies) {
        writer.write(dependency.value());
    }
    return bytes;
}

class CacheSource final : public AssetSource {
private:
    std::unordered_map<ResourceId, std::vector<std::byte>> m_assets;
    std::unordered_set<ResourceId> m_absentForRole;

public:
    void addAsset(const ResourceId id, const std::string_view label, const std::initializer_list<ResourceId> dependencies) {
        m_assets[id] = makeResourceBytes(CACHE_RESOURCE_KIND, id, label, dependencies);
    }

    void addGatedAsset(const ResourceId id, const std::string_view label) {
        m_assets[id] = makeResourceBytes(GATED_RESOURCE_KIND, id, label, {});
    }

    void addWatchedAsset(const ResourceId id, const std::string_view label) {
        m_assets[id] = makeResourceBytes(WATCHED_RESOURCE_KIND, id, label, {});
    }

    void addTruncatedAsset(const ResourceId id) {
        std::vector<std::byte> bytes = makeResourceBytes(CACHE_RESOURCE_KIND, id, "truncated", {});
        bytes.resize(bytes.size() - 4);
        m_assets[id] = std::move(bytes);
    }

    void addAbsentForRole(const ResourceId id) {
        m_absentForRole.insert(id);
    }

    void removeAsset(const ResourceId id) {
        m_assets.erase(id);
    }

    AssetAvailability find(const ResourceId id) const override {
        if (m_assets.contains(id)) {
            return AssetAvailability::Present;
        }
        if (m_absentForRole.contains(id)) {
            return AssetAvailability::AbsentForRole;
        }
        return AssetAvailability::Unknown;
    }

    std::error_code read(const ResourceId id, std::vector<std::byte>& out) const override {
        const auto asset = m_assets.find(id);
        if (asset == m_assets.end()) {
            return FileError::NotFound;
        }
        out = asset->second;
        return {};
    }
};

class CacheHarness {
public:
    TechEngine::JobSystem jobs;
    CacheSource source;
    ResourceCache cache{jobs};

    explicit CacheHarness(const std::size_t workerCount = TechEngine::JobSystem::DEFAULT_WORKER_COUNT) : jobs(workerCount) {
        cache.setSource(source);
        cache.registerLoader<CacheResource>(CACHE_RESOURCE_KIND, CACHE_RESOURCE_TYPE_TAG, &loadCacheResource);
        cache.registerLoader<GatedResource>(GATED_RESOURCE_KIND, GATED_RESOURCE_TYPE_TAG, &loadGatedResource);
        cache.registerLoader<WatchedResource>(WATCHED_RESOURCE_KIND, WATCHED_RESOURCE_TYPE_TAG, &loadWatchedResource);
    }

    template<typename T = CacheResource>
    ResourceHandle<T> request(const ResourceId id) {
        ResourceHandle<T> handle;
        const std::error_code requestError = cache.request(id, handle);
        REQUIRE(requestError == std::error_code{});
        return handle;
    }

    template<typename T>
    ResourceState state(const ResourceHandle<T> handle) {
        ResourceState out = ResourceState::Pending;
        REQUIRE(cache.getState(handle, out));
        return out;
    }

    template<typename T>
    std::uint32_t acquireCount(const ResourceHandle<T> handle) {
        std::uint32_t out = 0;
        REQUIRE(cache.getAcquireCount(handle, out));
        return out;
    }

    template<typename T>
    std::error_code error(const ResourceHandle<T> handle) {
        std::error_code out;
        REQUIRE(cache.getError(handle, out));
        return out;
    }

    template<typename T>
    bool exists(const ResourceHandle<T> handle) {
        ResourceState out = ResourceState::Pending;
        return cache.getState(handle, out);
    }

    template<typename T = CacheResource>
    ResourceHandle<T> peek(const ResourceId id) {
        const ResourceHandle<T> handle = request<T>(id);
        cache.release(handle);
        return handle;
    }

    std::error_code reload(const std::initializer_list<ResourceId> ids) {
        const std::vector<ResourceId> list(ids);
        return cache.reload(list);
    }

    template<typename T>
    std::error_code replace(const ResourceId id, T payload, const std::initializer_list<ResourceId> dependencies) {
        const std::vector<ResourceId> list(dependencies);
        return cache.replace(id, std::move(payload), list);
    }

    std::vector<ResourceUploadRecord> takeUploads() {
        std::vector<ResourceUploadRecord> out;
        cache.takeUploads(out);
        return out;
    }

    void finishUploads(const std::initializer_list<ResourceUploadRecord> uploads) {
        std::vector<FinishedUpload> finished;
        for (const ResourceUploadRecord& upload: uploads) {
            finished.push_back(FinishedUpload{upload.slot, upload.token});
        }
        cache.finishUploads(finished);
    }
};

static std::weak_ptr<int> watch(const ResourceUploadRecord& upload) {
    REQUIRE(upload.payload != nullptr);
    return static_cast<const WatchedResource*>(upload.payload)->alive;
}

static constexpr ResourceId ROOT_ID{0x1001};
static constexpr ResourceId DEPENDENCY_ID{0x1002};
static constexpr ResourceId LEAF_ID{0x1003};
static constexpr ResourceId SECOND_ROOT_ID{0x1004};
static constexpr ResourceId UNKNOWN_ID{0x2001};
static constexpr ResourceId SECOND_UNKNOWN_ID{0x2003};
static constexpr ResourceId SERVER_ID{0x2002};
static constexpr ResourceId GATED_ID{0x3001};
static constexpr ResourceId SECOND_GATED_ID{0x3002};

TEST_CASE("an unknown id fails at once and creates no entry", "[core][resources][cache]") {
    CacheHarness harness;

    ResourceHandle<CacheResource> handle;
    const std::error_code requestError = harness.cache.request(UNKNOWN_ID, handle);

    REQUIRE(requestError == ReadError::UnknownResource);
    REQUIRE_FALSE(handle.valid());
    ResourceState state = ResourceState::Pending;
    REQUIRE_FALSE(harness.cache.getState(handle, state));
}

TEST_CASE("an id absent for this role gets an entry that never loads", "[core][resources][cache]") {
    CacheHarness harness;
    harness.source.addAbsentForRole(SERVER_ID);

    const ResourceHandle<CacheResource> handle = harness.request(SERVER_ID);

    REQUIRE(handle.valid());
    REQUIRE(harness.state(handle) == ResourceState::AbsentForRole);
    REQUIRE(harness.cache.resolve(handle) == nullptr);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    REQUIRE(harness.state(handle) == ResourceState::AbsentForRole);
    REQUIRE(harness.cache.resolve(handle) == nullptr);
}

TEST_CASE("a request creates a pending entry that the loading phase publishes", "[core][resources][cache]") {
    CacheHarness harness;
    harness.source.addAsset(ROOT_ID, "root", {});

    const ResourceHandle<CacheResource> handle = harness.request(ROOT_ID);
    REQUIRE(harness.state(handle) == ResourceState::Pending);
    REQUIRE(harness.cache.resolve(handle) == nullptr);

    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});

    REQUIRE(harness.state(handle) == ResourceState::Ready);
    const CacheResource* resource = harness.cache.resolve(handle);
    REQUIRE(resource != nullptr);
    REQUIRE(resource->label == "root");
}

TEST_CASE("a second request for the same id shares one entry and counts both acquires", "[core][resources][cache]") {
    CacheHarness harness;
    harness.source.addAsset(ROOT_ID, "root", {});

    const ResourceHandle<CacheResource> first = harness.request(ROOT_ID);
    const ResourceHandle<CacheResource> second = harness.request(ROOT_ID);

    REQUIRE(second == first);
    REQUIRE(harness.acquireCount(first) == 2);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    REQUIRE(harness.cache.resolve(second) == harness.cache.resolve(first));
}

TEST_CASE("a typed request for an asset of another type fails its load with BadMagic", "[core][resources][cache]") {
    CacheHarness harness;
    harness.source.addWatchedAsset(ROOT_ID, "watched");
    const ResourceHandle<CacheResource> handle = harness.request(ROOT_ID);

    REQUIRE(harness.cache.runLoadingPhase() == ReadError::BadMagic);

    REQUIRE(harness.state(handle) == ResourceState::Failed);
    REQUIRE(harness.error(handle) == ReadError::BadMagic);
    REQUIRE(harness.acquireCount(handle) == 1);
    REQUIRE(harness.cache.resolve(handle) == nullptr);
    REQUIRE(harness.takeUploads().empty());
}

TEST_CASE("a typed request for an entry known as another type returns BadMagic and acquires nothing", "[core][resources][cache]") {
    CacheHarness harness;
    harness.source.addWatchedAsset(ROOT_ID, "watched");
    const ResourceHandle<WatchedResource> watched = harness.request<WatchedResource>(ROOT_ID);

    SECTION("loaded") {
        REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    }

    SECTION("still pending") {
    }

    ResourceHandle<CacheResource> wrong;
    REQUIRE(harness.cache.request(ROOT_ID, wrong) == ReadError::BadMagic);
    REQUIRE_FALSE(wrong.valid());
    REQUIRE(harness.acquireCount(watched) == 1);

    const ResourceHandle<WatchedResource> second = harness.request<WatchedResource>(ROOT_ID);
    REQUIRE(second == watched);
    REQUIRE(harness.acquireCount(watched) == 2);

    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    REQUIRE(harness.state(watched) == ResourceState::Ready);
    REQUIRE(harness.cache.resolve(watched)->label == "watched");
}

TEST_CASE("a loading phase with nothing pending reports no error", "[core][resources][cache]") {
    CacheHarness harness;

    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
}

TEST_CASE("release frees an entry at zero only in the next drain", "[core][resources][cache]") {
    CacheHarness harness;
    harness.source.addAsset(ROOT_ID, "root", {});
    const ResourceHandle<CacheResource> handle = harness.request(ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});

    harness.cache.release(handle);

    REQUIRE(harness.acquireCount(handle) == 0);
    REQUIRE(harness.state(handle) == ResourceState::Ready);
    REQUIRE(harness.cache.resolve(handle) != nullptr);

    harness.cache.drainFrees();

    ResourceState state = ResourceState::Pending;
    REQUIRE_FALSE(harness.cache.getState(handle, state));
    REQUIRE(harness.cache.resolve(handle) == nullptr);
}

TEST_CASE("an entry still acquired survives a drain", "[core][resources][cache]") {
    CacheHarness harness;
    harness.source.addAsset(ROOT_ID, "root", {});
    const ResourceHandle<CacheResource> first = harness.request(ROOT_ID);
    const ResourceHandle<CacheResource> second = harness.request(ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});

    harness.cache.release(second);
    harness.cache.drainFrees();

    REQUIRE(harness.acquireCount(first) == 1);
    REQUIRE(harness.state(first) == ResourceState::Ready);
    REQUIRE(harness.cache.resolve(first) != nullptr);
}

TEST_CASE("a freed slot is reused with an advanced generation", "[core][resources][cache]") {
    CacheHarness harness;
    harness.source.addAsset(ROOT_ID, "root", {});
    harness.source.addAsset(SECOND_ROOT_ID, "second", {});
    const ResourceHandle<CacheResource> freed = harness.request(ROOT_ID);
    harness.cache.release(freed);
    harness.cache.drainFrees();

    const ResourceHandle<CacheResource> reused = harness.request(SECOND_ROOT_ID);

    REQUIRE(reused.index == freed.index);
    REQUIRE(reused.generation == freed.generation + 1);
    REQUIRE(harness.cache.resolve(freed) == nullptr);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    REQUIRE(harness.cache.resolve(freed) == nullptr);
    REQUIRE(harness.cache.resolve(reused) != nullptr);
}

TEST_CASE("releasing a stale handle leaves the entry that reused its slot alone", "[core][resources][cache]") {
    CacheHarness harness;
    harness.source.addAsset(ROOT_ID, "root", {});
    harness.source.addAsset(SECOND_ROOT_ID, "second", {});
    const ResourceHandle<CacheResource> stale = harness.request(ROOT_ID);
    harness.cache.release(stale);
    harness.cache.drainFrees();
    const ResourceHandle<CacheResource> reused = harness.request(SECOND_ROOT_ID);

    harness.cache.release(stale);
    harness.cache.drainFrees();

    REQUIRE(harness.acquireCount(reused) == 1);
    REQUIRE(harness.state(reused) == ResourceState::Pending);
}

TEST_CASE("the loading phase acquires every dependency its loader names", "[core][resources][cache]") {
    CacheHarness harness;
    harness.source.addAsset(ROOT_ID, "root", {DEPENDENCY_ID});
    harness.source.addAsset(DEPENDENCY_ID, "dependency", {});

    const ResourceHandle<CacheResource> root = harness.request(ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});

    const ResourceHandle<CacheResource> dependency = harness.request(DEPENDENCY_ID);
    REQUIRE(harness.state(root) == ResourceState::Ready);
    REQUIRE(harness.state(dependency) == ResourceState::Ready);
    REQUIRE(harness.acquireCount(root) == 1);
    REQUIRE(harness.acquireCount(dependency) == 2);
}

TEST_CASE("listDependencies returns the ids the bytes' loader names, and requests none of them", "[core][resources][cache]") {
    CacheHarness harness;
    harness.source.addAsset(DEPENDENCY_ID, "dependency", {});
    const std::vector<std::byte> bytes = makeResourceBytes(CACHE_RESOURCE_KIND, ROOT_ID, "root", {DEPENDENCY_ID, LEAF_ID});
    std::vector<ResourceId> dependencies{UNKNOWN_ID};

    REQUIRE(harness.cache.listDependencies(bytes, dependencies) == std::error_code{});

    CHECK(dependencies == std::vector<ResourceId>{DEPENDENCY_ID, LEAF_ID});
    const ResourceHandle<CacheResource> dependency = harness.request(DEPENDENCY_ID);
    CHECK(harness.acquireCount(dependency) == 1);
}

TEST_CASE("listDependencies refuses bytes of a kind with no loader as BadMagic, and passes a loader's error through", "[core][resources][cache]") {
    CacheHarness harness;
    const std::vector<std::byte> unknownKind(16, std::byte{0});
    std::vector<std::byte> truncated = makeResourceBytes(CACHE_RESOURCE_KIND, ROOT_ID, "root", {DEPENDENCY_ID});
    truncated.resize(truncated.size() - 4);
    std::vector<ResourceId> dependencies{UNKNOWN_ID};

    CHECK(harness.cache.listDependencies(unknownKind, dependencies) == ReadError::BadMagic);
    CHECK(dependencies.empty());
    CHECK(harness.cache.listDependencies(truncated, dependencies) == ReadError::Truncated);
}

TEST_CASE("one loading phase resolves a dependency chain in rounds", "[core][resources][cache]") {
    CacheHarness harness;
    harness.source.addAsset(ROOT_ID, "root", {DEPENDENCY_ID});
    harness.source.addAsset(DEPENDENCY_ID, "dependency", {LEAF_ID});
    harness.source.addAsset(LEAF_ID, "leaf", {});

    const ResourceHandle<CacheResource> root = harness.request(ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});

    const ResourceHandle<CacheResource> dependency = harness.request(DEPENDENCY_ID);
    const ResourceHandle<CacheResource> leaf = harness.request(LEAF_ID);
    REQUIRE(harness.state(root) == ResourceState::Ready);
    REQUIRE(harness.state(dependency) == ResourceState::Ready);
    REQUIRE(harness.state(leaf) == ResourceState::Ready);
    REQUIRE(harness.cache.resolve(leaf) != nullptr);
    REQUIRE(harness.cache.resolve(leaf)->label == "leaf");
}

TEST_CASE("a dependency two holders share is counted once per holder", "[core][resources][cache]") {
    CacheHarness harness;
    harness.source.addAsset(ROOT_ID, "root", {DEPENDENCY_ID});
    harness.source.addAsset(SECOND_ROOT_ID, "second", {DEPENDENCY_ID});
    harness.source.addAsset(DEPENDENCY_ID, "dependency", {});

    harness.request(ROOT_ID);
    harness.request(SECOND_ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});

    const ResourceHandle<CacheResource> dependency = harness.request(DEPENDENCY_ID);
    REQUIRE(harness.acquireCount(dependency) == 3);
    REQUIRE(harness.cache.resolve(dependency) != nullptr);
}

TEST_CASE("releasing a holder releases its dependencies in the next drain", "[core][resources][cache]") {
    CacheHarness harness;
    harness.source.addAsset(ROOT_ID, "root", {DEPENDENCY_ID});
    harness.source.addAsset(DEPENDENCY_ID, "dependency", {});
    const ResourceHandle<CacheResource> root = harness.request(ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    const ResourceHandle<CacheResource> dependency = harness.request(DEPENDENCY_ID);

    harness.cache.release(root);
    harness.cache.drainFrees();

    REQUIRE(harness.acquireCount(dependency) == 1);
    REQUIRE(harness.state(dependency) == ResourceState::Ready);

    harness.cache.release(dependency);
    harness.cache.drainFrees();

    ResourceState state = ResourceState::Pending;
    REQUIRE_FALSE(harness.cache.getState(dependency, state));
}

TEST_CASE("a failed loader ends the phase with its error and marks the entry failed", "[core][resources][cache]") {
    CacheHarness harness;
    harness.source.addTruncatedAsset(ROOT_ID);

    const ResourceHandle<CacheResource> handle = harness.request(ROOT_ID);

    REQUIRE(harness.cache.runLoadingPhase() == ReadError::Truncated);
    REQUIRE(harness.state(handle) == ResourceState::Failed);
    REQUIRE(harness.cache.resolve(handle) == nullptr);
}

TEST_CASE("a resource that references itself fails the phase as a cycle", "[core][resources][cache]") {
    CacheHarness harness;
    harness.source.addAsset(ROOT_ID, "root", {ROOT_ID});

    const ResourceHandle<CacheResource> handle = harness.request(ROOT_ID);

    REQUIRE(harness.cache.runLoadingPhase() == ReadError::CyclicReference);
    REQUIRE(harness.state(handle) == ResourceState::Failed);
    REQUIRE(harness.cache.resolve(handle) == nullptr);
    REQUIRE(harness.acquireCount(handle) == 1);
}

TEST_CASE("a cycle between two resources fails the phase and leaves the counts balanced", "[core][resources][cache]") {
    CacheHarness harness;
    harness.source.addAsset(ROOT_ID, "root", {DEPENDENCY_ID});
    harness.source.addAsset(DEPENDENCY_ID, "dependency", {ROOT_ID});

    const ResourceHandle<CacheResource> root = harness.request(ROOT_ID);

    REQUIRE(harness.cache.runLoadingPhase() == ReadError::CyclicReference);

    const ResourceHandle<CacheResource> dependency = harness.request(DEPENDENCY_ID);
    REQUIRE(harness.state(dependency) == ResourceState::Failed);
    REQUIRE(harness.state(root) == ResourceState::Ready);
    REQUIRE(harness.acquireCount(root) == 1);
    REQUIRE(harness.acquireCount(dependency) == 2);
}

TEST_CASE("the loads of one round run at the same time on the job system", "[core][resources][cache]") {
    CacheHarness harness;
    harness.source.addGatedAsset(GATED_ID, "first");
    harness.source.addGatedAsset(SECOND_GATED_ID, "second");
    const LoadGateGuard gate{2};

    const ResourceHandle<GatedResource> first = harness.request<GatedResource>(GATED_ID);
    const ResourceHandle<GatedResource> second = harness.request<GatedResource>(SECOND_GATED_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});

    REQUIRE(g_gateTimeouts.load() == 0);
    REQUIRE(g_gateFinished.load() == 2);
    REQUIRE(harness.state(first) == ResourceState::Ready);
    REQUIRE(harness.state(second) == ResourceState::Ready);
    REQUIRE(harness.cache.resolve(first) != nullptr);
    REQUIRE(harness.cache.resolve(first)->label == "first");
    REQUIRE(harness.cache.resolve(second) != nullptr);
    REQUIRE(harness.cache.resolve(second)->label == "second");
}

TEST_CASE("a submitted load stays pending until a drain publishes it", "[core][resources][cache]") {
    CacheHarness harness;
    harness.source.addGatedAsset(GATED_ID, "gated");
    const LoadGateGuard gate;
    const ResourceHandle<GatedResource> handle = harness.request<GatedResource>(GATED_ID);

    harness.cache.submitLoads();
    REQUIRE(gate.waitForArrivals(1));

    REQUIRE(harness.cache.removeCompletions() == std::error_code{});
    REQUIRE(harness.state(handle) == ResourceState::Pending);
    REQUIRE(harness.cache.resolve(handle) == nullptr);

    gate.open();
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});

    REQUIRE(g_gateArrivals == 1);
    REQUIRE(harness.state(handle) == ResourceState::Ready);
    REQUIRE(harness.cache.resolve(handle) != nullptr);
    REQUIRE(harness.cache.resolve(handle)->label == "gated");
}

TEST_CASE("a failed load keeps its error on its entry while the phase finishes every round", "[core][resources][cache]") {
    CacheHarness harness;
    harness.source.addAsset(ROOT_ID, "root", {DEPENDENCY_ID});
    harness.source.addAsset(DEPENDENCY_ID, "dependency", {});
    harness.source.addTruncatedAsset(SECOND_ROOT_ID);

    const ResourceHandle<CacheResource> root = harness.request(ROOT_ID);
    const ResourceHandle<CacheResource> broken = harness.request(SECOND_ROOT_ID);

    REQUIRE(harness.cache.runLoadingPhase() == ReadError::Truncated);

    REQUIRE(harness.state(broken) == ResourceState::Failed);
    REQUIRE(harness.error(broken) == ReadError::Truncated);
    REQUIRE(harness.cache.resolve(broken) == nullptr);
    REQUIRE(harness.state(root) == ResourceState::Ready);
    REQUIRE(harness.error(root) == std::error_code{});
    const ResourceHandle<CacheResource> dependency = harness.request(DEPENDENCY_ID);
    REQUIRE(harness.state(dependency) == ResourceState::Ready);

    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    REQUIRE(harness.state(broken) == ResourceState::Failed);
    REQUIRE(harness.error(broken) == ReadError::Truncated);
}

TEST_CASE("a stale handle reports no error", "[core][resources][cache]") {
    CacheHarness harness;
    harness.source.addTruncatedAsset(ROOT_ID);
    const ResourceHandle<CacheResource> handle = harness.request(ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == ReadError::Truncated);

    harness.cache.release(handle);
    harness.cache.drainFrees();

    std::error_code out;
    REQUIRE_FALSE(harness.cache.getError(handle, out));
}

TEST_CASE("an entry still loading defers its free, and the drain does not wait for its task", "[core][resources][cache]") {
    CacheHarness harness;
    harness.source.addAsset(ROOT_ID, "root", {});
    harness.source.addGatedAsset(GATED_ID, "gated");
    const ResourceHandle<CacheResource> ready = harness.request(ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});

    const LoadGateGuard gate;
    const ResourceHandle<GatedResource> loading = harness.request<GatedResource>(GATED_ID);
    harness.cache.submitLoads();
    REQUIRE(gate.waitForArrivals(1));

    harness.cache.release(ready);
    harness.cache.release(loading);
    harness.cache.drainFrees();

    REQUIRE(g_gateFinished.load() == 0);
    REQUIRE_FALSE(harness.exists(ready));
    REQUIRE(harness.exists(loading));
    REQUIRE(harness.acquireCount(loading) == 0);

    gate.open();
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});

    REQUIRE_FALSE(harness.exists(loading));
    REQUIRE(harness.cache.resolve(loading) == nullptr);
}

TEST_CASE("an entry requested again before its deferred free is kept", "[core][resources][cache]") {
    CacheHarness harness;
    harness.source.addGatedAsset(GATED_ID, "gated");
    const LoadGateGuard gate;
    const ResourceHandle<GatedResource> first = harness.request<GatedResource>(GATED_ID);
    harness.cache.submitLoads();
    REQUIRE(gate.waitForArrivals(1));

    harness.cache.release(first);
    harness.cache.drainFrees();
    const ResourceHandle<GatedResource> second = harness.request<GatedResource>(GATED_ID);

    gate.open();
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});

    REQUIRE(second == first);
    REQUIRE(harness.acquireCount(second) == 1);
    REQUIRE(harness.state(second) == ResourceState::Ready);
    REQUIRE(harness.cache.resolve(second) != nullptr);
    REQUIRE(g_gateArrivals == 1);
}

TEST_CASE("shutdown waits for loads in flight and logs every entry still acquired", "[core][resources][cache]") {
    const TechEngineTests::LogCaptureGuard logs;
    CacheHarness harness;
    harness.source.addAsset(ROOT_ID, "held", {});
    harness.source.addAsset(SECOND_ROOT_ID, "released", {});
    harness.source.addGatedAsset(GATED_ID, "gated");
    harness.request(ROOT_ID);
    const ResourceHandle<CacheResource> released = harness.request(SECOND_ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    harness.cache.release(released);

    const LoadGateGuard gate;
    harness.request<GatedResource>(GATED_ID);
    harness.cache.submitLoads();
    REQUIRE(gate.waitForArrivals(1));

    {
        const std::jthread opener{[&gate] {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            gate.open();
        }};
        harness.cache.shutdown();
        REQUIRE(g_gateFinished.load() == 1);
    }

    REQUIRE(g_gateTimeouts.load() == 0);
    REQUIRE(logNames(logs, ROOT_ID));
    REQUIRE(logNames(logs, GATED_ID));
    REQUIRE_FALSE(logNames(logs, SECOND_ROOT_ID));
}

TEST_CASE("loader registration is rejected once the cache has closed it", "[core][resources][cache]") {
    const TechEngineTests::FatalAssertGuard guard;
    CacheHarness harness;

    harness.cache.closeLoaders();

    REQUIRE(harness.cache.loadersClosed());
    REQUIRE_THROWS_AS(harness.cache.registerLoader<CacheLateResource>(CACHE_RESOURCE_KIND, CACHE_LATE_TYPE_TAG, &loadCacheResource), TechEngineTests::AssertFired);
    REQUIRE_FALSE(TechEngine::resourceTypeTag<CacheLateResource>() == CACHE_LATE_TYPE_TAG);
}

TEST_CASE("a dependency added to a Ready entry loads in the next loading phase", "[core][resources][cache]") {
    CacheHarness harness;
    harness.source.addAsset(ROOT_ID, "root", {});
    harness.source.addAsset(DEPENDENCY_ID, "dependency", {});
    const ResourceHandle<CacheResource> root = harness.request(ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    ResourceSlotId added;

    REQUIRE(harness.cache.addDependency(root, DEPENDENCY_ID, added) == std::error_code{});

    const ResourceHandle<CacheResource> dependency = harness.request(DEPENDENCY_ID);
    REQUIRE(harness.state(root) == ResourceState::Ready);
    REQUIRE(harness.state(dependency) == ResourceState::Pending);
    REQUIRE(harness.acquireCount(dependency) == 2);

    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});

    REQUIRE(harness.state(dependency) == ResourceState::Ready);
    REQUIRE(harness.cache.resolve(dependency) != nullptr);
    REQUIRE(harness.cache.resolve(dependency)->label == "dependency");
}

TEST_CASE("an added dependency is released with its holder, beside the ones its loader named", "[core][resources][cache]") {
    CacheHarness harness;
    harness.source.addAsset(ROOT_ID, "root", {DEPENDENCY_ID});
    harness.source.addAsset(DEPENDENCY_ID, "dependency", {});
    harness.source.addAsset(LEAF_ID, "leaf", {});
    const ResourceHandle<CacheResource> root = harness.request(ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    ResourceSlotId added;
    REQUIRE(harness.cache.addDependency(root, LEAF_ID, added) == std::error_code{});
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    const ResourceHandle<CacheResource> dependency = harness.request(DEPENDENCY_ID);
    const ResourceHandle<CacheResource> leaf = harness.request(LEAF_ID);
    REQUIRE(harness.acquireCount(dependency) == 2);
    REQUIRE(harness.acquireCount(leaf) == 2);

    harness.cache.release(root);
    harness.cache.drainFrees();

    REQUIRE_FALSE(harness.exists(root));
    REQUIRE(harness.acquireCount(dependency) == 1);
    REQUIRE(harness.acquireCount(leaf) == 1);

    harness.cache.release(dependency);
    harness.cache.release(leaf);
    harness.cache.drainFrees();

    REQUIRE_FALSE(harness.exists(dependency));
    REQUIRE_FALSE(harness.exists(leaf));
}

TEST_CASE("adding an id no file holds gives a Missing entry, warns and leaves the holder Ready", "[core][resources][cache]") {
    const TechEngineTests::LogCaptureGuard logs;
    CacheHarness harness;
    harness.source.addAsset(ROOT_ID, "root", {});
    const ResourceHandle<CacheResource> root = harness.request(ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    ResourceSlotId added;

    REQUIRE(harness.cache.addDependency(root, UNKNOWN_ID, added) == std::error_code{});
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});

    REQUIRE(added.valid());
    ResourceState state = ResourceState::Pending;
    REQUIRE(harness.cache.getState(added, state));
    CHECK(state == ResourceState::Missing);
    REQUIRE(harness.state(root) == ResourceState::Ready);
    REQUIRE(harness.error(root) == std::error_code{});
    REQUIRE(harness.cache.resolve(root) != nullptr);
    CHECK(logNames(logs, ROOT_ID));
    CHECK(logNames(logs, UNKNOWN_ID));
    ResourceHandle<CacheResource> unknown;
    REQUIRE(harness.cache.request(SECOND_UNKNOWN_ID, unknown) == ReadError::UnknownResource);

    harness.cache.release(root);
    harness.cache.drainFrees();

    REQUIRE_FALSE(harness.exists(root));
    REQUIRE_FALSE(harness.cache.getState(added, state));
}

TEST_CASE("a loader's dependency that no file holds loads as Missing, keeps its place and fails nothing", "[core][resources][cache]") {
    const TechEngineTests::LogCaptureGuard logs;
    CacheHarness harness;
    harness.source.addAsset(ROOT_ID, "root", {UNKNOWN_ID, DEPENDENCY_ID});
    harness.source.addAsset(DEPENDENCY_ID, "dependency", {});
    const ResourceHandle<CacheResource> root = harness.request(ROOT_ID);

    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});

    REQUIRE(harness.state(root) == ResourceState::Ready);
    REQUIRE(harness.error(root) == std::error_code{});
    const ResourceHandle<CacheResource> missing = harness.peek(UNKNOWN_ID);
    const ResourceHandle<CacheResource> dependency = harness.peek(DEPENDENCY_ID);
    CHECK(harness.state(missing) == ResourceState::Missing);
    CHECK(harness.acquireCount(missing) == 1);
    CHECK(harness.cache.resolve(missing) == nullptr);
    CHECK(harness.state(dependency) == ResourceState::Ready);
    CHECK(logNames(logs, UNKNOWN_ID));

    harness.cache.release(root);
    harness.cache.drainFrees();

    REQUIRE_FALSE(harness.exists(root));
    REQUIRE_FALSE(harness.exists(missing));
    REQUIRE_FALSE(harness.exists(dependency));
}

TEST_CASE("adding a dependency that closes a cycle returns CyclicReference and releases its acquire", "[core][resources][cache]") {
    CacheHarness harness;
    harness.source.addAsset(ROOT_ID, "root", {DEPENDENCY_ID});
    harness.source.addAsset(DEPENDENCY_ID, "dependency", {});
    const ResourceHandle<CacheResource> root = harness.request(ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    const ResourceHandle<CacheResource> dependency = harness.request(DEPENDENCY_ID);
    ResourceSlotId added;

    REQUIRE(harness.cache.addDependency(dependency, ROOT_ID, added) == ReadError::CyclicReference);

    REQUIRE(harness.acquireCount(root) == 1);
    REQUIRE(harness.acquireCount(dependency) == 2);
    REQUIRE(harness.state(root) == ResourceState::Ready);
    REQUIRE(harness.state(dependency) == ResourceState::Ready);
    REQUIRE(harness.error(dependency) == std::error_code{});

    harness.cache.release(root);
    harness.cache.drainFrees();

    REQUIRE_FALSE(harness.exists(root));
    REQUIRE(harness.acquireCount(dependency) == 1);
}

TEST_CASE("an entry added as its own dependency returns CyclicReference and keeps its count", "[core][resources][cache]") {
    CacheHarness harness;
    harness.source.addAsset(ROOT_ID, "root", {});
    const ResourceHandle<CacheResource> root = harness.request(ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    ResourceSlotId added;

    REQUIRE(harness.cache.addDependency(root, ROOT_ID, added) == ReadError::CyclicReference);

    REQUIRE(harness.acquireCount(root) == 1);
    REQUIRE(harness.state(root) == ResourceState::Ready);

    harness.cache.release(root);
    harness.cache.drainFrees();

    REQUIRE_FALSE(harness.exists(root));
}

TEST_CASE("adding a dependency to an entry that is not Ready is a programmer error", "[core][resources][cache]") {
    const TechEngineTests::FatalAssertGuard guard;
    CacheHarness harness;
    harness.source.addAsset(ROOT_ID, "root", {});
    harness.source.addAsset(DEPENDENCY_ID, "dependency", {});
    const ResourceHandle<CacheResource> pending = harness.request(ROOT_ID);
    ResourceSlotId added;

    REQUIRE_THROWS_AS(harness.cache.addDependency(pending, DEPENDENCY_ID, added), TechEngineTests::AssertFired);
}

TEST_CASE("an added dependency hands back the slot of the entry it acquired", "[core][resources][cache]") {
    CacheHarness harness;
    harness.source.addAsset(ROOT_ID, "root", {});
    harness.source.addAsset(DEPENDENCY_ID, "dependency", {});
    const ResourceHandle<CacheResource> root = harness.request(ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});

    SECTION("a dependency the cache did not hold yet") {
        ResourceSlotId added;
        REQUIRE(harness.cache.addDependency(root, DEPENDENCY_ID, added) == std::error_code{});

        const ResourceHandle<CacheResource> dependency = harness.request(DEPENDENCY_ID);
        REQUIRE(added.valid());
        REQUIRE(added == dependency.slot());
    }

    SECTION("a dependency the cache already holds") {
        const ResourceHandle<CacheResource> held = harness.request(DEPENDENCY_ID);
        REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
        ResourceSlotId added;

        REQUIRE(harness.cache.addDependency(root, DEPENDENCY_ID, added) == std::error_code{});

        REQUIRE(added == held.slot());
        REQUIRE(harness.acquireCount(held) == 2);
    }
}

TEST_CASE("taking a Ready payload moves it out and leaves the entry Ready with a default payload", "[core][resources][cache]") {
    CacheHarness harness;
    harness.source.addAsset(ROOT_ID, "root", {});
    const ResourceHandle<CacheResource> root = harness.request(ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});

    CacheResource taken;
    REQUIRE(harness.cache.takePayload(root, taken));

    REQUIRE(taken.label == "root");
    REQUIRE(harness.state(root) == ResourceState::Ready);
    REQUIRE(harness.acquireCount(root) == 1);
    const CacheResource* left = harness.cache.resolve(root);
    REQUIRE(left != nullptr);
    REQUIRE(left->label.empty());
}

TEST_CASE("taking from an entry that is not Ready returns false and leaves out alone", "[core][resources][cache]") {
    CacheHarness harness;
    ResourceHandle<CacheResource> handle;

    SECTION("pending") {
        harness.source.addAsset(ROOT_ID, "root", {});
        handle = harness.request(ROOT_ID);
    }

    SECTION("failed") {
        harness.source.addTruncatedAsset(ROOT_ID);
        handle = harness.request(ROOT_ID);
        REQUIRE(harness.cache.runLoadingPhase() == ReadError::Truncated);
    }

    SECTION("absent for this role") {
        harness.source.addAbsentForRole(SERVER_ID);
        handle = harness.request(SERVER_ID);
    }

    SECTION("stale") {
        harness.source.addAsset(ROOT_ID, "root", {});
        handle = harness.request(ROOT_ID);
        REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
        harness.cache.release(handle);
        harness.cache.drainFrees();
    }

    CacheResource out;
    out.label = "untouched";
    REQUIRE_FALSE(harness.cache.takePayload(handle, out));
    REQUIRE(out.label == "untouched");
}

TEST_CASE("a reload replaces the payload behind a live handle and keeps its slot, generation and count", "[core][resources][cache][reload]") {
    CacheHarness harness;
    harness.source.addAsset(ROOT_ID, "root", {});
    const ResourceHandle<CacheResource> first = harness.request(ROOT_ID);
    const ResourceHandle<CacheResource> second = harness.request(ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    harness.source.addAsset(ROOT_ID, "rewritten", {});

    REQUIRE(harness.reload({ROOT_ID}) == std::error_code{});

    REQUIRE(harness.state(first) == ResourceState::Ready);
    REQUIRE(harness.error(first) == std::error_code{});
    REQUIRE(harness.acquireCount(first) == 2);
    REQUIRE(harness.cache.resolve(first) != nullptr);
    REQUIRE(harness.cache.resolve(first)->label == "rewritten");
    REQUIRE(harness.cache.resolve(second) == harness.cache.resolve(first));
    const ResourceHandle<CacheResource> again = harness.request(ROOT_ID);
    REQUIRE(again.index == first.index);
    REQUIRE(again.generation == first.generation);
}

TEST_CASE("an id named twice in one reload is read once", "[core][resources][cache][reload]") {
    CacheHarness harness;
    harness.source.addGatedAsset(GATED_ID, "gated");
    const LoadGateGuard gate;
    gate.open();
    const ResourceHandle<GatedResource> handle = harness.request<GatedResource>(GATED_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    harness.source.addGatedAsset(GATED_ID, "rewritten");

    REQUIRE(harness.reload({GATED_ID, GATED_ID}) == std::error_code{});

    REQUIRE(g_gateArrivals == 2);
    REQUIRE(harness.acquireCount(handle) == 1);
    REQUIRE(harness.cache.resolve(handle) != nullptr);
    REQUIRE(harness.cache.resolve(handle)->label == "rewritten");
}

TEST_CASE("a reload that adds a dependency acquires it and loads its own dependencies in the same call", "[core][resources][cache][reload]") {
    CacheHarness harness;
    harness.source.addAsset(ROOT_ID, "root", {});
    harness.source.addAsset(DEPENDENCY_ID, "dependency", {LEAF_ID});
    harness.source.addAsset(LEAF_ID, "leaf", {});
    const ResourceHandle<CacheResource> root = harness.request(ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    harness.source.addAsset(ROOT_ID, "rewritten", {DEPENDENCY_ID});

    REQUIRE(harness.reload({ROOT_ID}) == std::error_code{});

    const ResourceHandle<CacheResource> dependency = harness.peek(DEPENDENCY_ID);
    const ResourceHandle<CacheResource> leaf = harness.peek(LEAF_ID);
    REQUIRE(harness.state(dependency) == ResourceState::Ready);
    REQUIRE(harness.state(leaf) == ResourceState::Ready);
    REQUIRE(harness.acquireCount(dependency) == 1);
    REQUIRE(harness.acquireCount(leaf) == 1);
    REQUIRE(harness.cache.resolve(leaf) != nullptr);
    REQUIRE(harness.cache.resolve(leaf)->label == "leaf");

    harness.cache.release(root);
    harness.cache.drainFrees();

    REQUIRE_FALSE(harness.exists(root));
    REQUIRE_FALSE(harness.exists(dependency));
    REQUIRE_FALSE(harness.exists(leaf));
}

TEST_CASE("a reload that drops a dependency releases it, and one kept by both is never reloaded or recounted", "[core][resources][cache][reload]") {
    CacheHarness harness;
    harness.source.addAsset(ROOT_ID, "root", {DEPENDENCY_ID, LEAF_ID});
    harness.source.addAsset(DEPENDENCY_ID, "dependency", {});
    harness.source.addAsset(LEAF_ID, "leaf", {});
    const ResourceHandle<CacheResource> root = harness.request(ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    const ResourceHandle<CacheResource> kept = harness.peek(DEPENDENCY_ID);
    const ResourceHandle<CacheResource> dropped = harness.peek(LEAF_ID);
    REQUIRE(harness.acquireCount(kept) == 1);
    harness.source.addAsset(ROOT_ID, "rewritten", {DEPENDENCY_ID});
    harness.source.addAsset(DEPENDENCY_ID, "dependency rewritten on disk", {});

    REQUIRE(harness.reload({ROOT_ID}) == std::error_code{});

    REQUIRE(harness.cache.resolve(root) != nullptr);
    REQUIRE(harness.cache.resolve(root)->label == "rewritten");
    REQUIRE_FALSE(harness.exists(dropped));
    REQUIRE(harness.state(kept) == ResourceState::Ready);
    REQUIRE(harness.acquireCount(kept) == 1);
    REQUIRE(harness.cache.resolve(kept) != nullptr);
    REQUIRE(harness.cache.resolve(kept)->label == "dependency");

    harness.cache.release(root);
    harness.cache.drainFrees();

    REQUIRE_FALSE(harness.exists(root));
    REQUIRE_FALSE(harness.exists(kept));
}

TEST_CASE("a reload releases a dependency added with addDependency", "[core][resources][cache][reload]") {
    CacheHarness harness;
    harness.source.addAsset(ROOT_ID, "root", {});
    harness.source.addAsset(DEPENDENCY_ID, "dependency", {});
    const ResourceHandle<CacheResource> root = harness.request(ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    ResourceSlotId added;
    REQUIRE(harness.cache.addDependency(root, DEPENDENCY_ID, added) == std::error_code{});
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});

    REQUIRE(harness.reload({ROOT_ID}) == std::error_code{});

    ResourceState state = ResourceState::Pending;
    REQUIRE_FALSE(harness.cache.getState(added, state));
    REQUIRE(harness.acquireCount(root) == 1);
}

TEST_CASE("a reload skips every id that is not loaded", "[core][resources][cache][reload]") {
    CacheHarness harness;
    harness.source.addAsset(ROOT_ID, "root", {});
    harness.source.addAsset(SECOND_ROOT_ID, "never requested", {});
    harness.source.addAbsentForRole(SERVER_ID);
    const ResourceHandle<CacheResource> root = harness.request(ROOT_ID);
    const ResourceHandle<CacheResource> absent = harness.request(SERVER_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});

    REQUIRE(harness.reload({UNKNOWN_ID, SECOND_ROOT_ID, SERVER_ID}) == std::error_code{});

    REQUIRE(harness.state(absent) == ResourceState::AbsentForRole);
    REQUIRE(harness.acquireCount(absent) == 1);
    REQUIRE(harness.cache.resolve(root) != nullptr);
    REQUIRE(harness.cache.resolve(root)->label == "root");
    const ResourceHandle<CacheResource> never = harness.request(SECOND_ROOT_ID);
    REQUIRE(harness.state(never) == ResourceState::Pending);
    REQUIRE(harness.acquireCount(never) == 1);
    ResourceHandle<CacheResource> unknown;
    REQUIRE(harness.cache.request(UNKNOWN_ID, unknown) == ReadError::UnknownResource);
}

TEST_CASE("a reload with no ids is an empty loading phase", "[core][resources][cache][reload]") {
    CacheHarness harness;
    harness.source.addAsset(ROOT_ID, "root", {});
    const ResourceHandle<CacheResource> pending = harness.request(ROOT_ID);

    REQUIRE(harness.reload({}) == std::error_code{});

    REQUIRE(harness.state(pending) == ResourceState::Ready);
}

TEST_CASE("a pending entry named by a reload loads its new bytes in the reload's phase", "[core][resources][cache][reload]") {
    CacheHarness harness;
    harness.source.addAsset(ROOT_ID, "root", {});
    const ResourceHandle<CacheResource> pending = harness.request(ROOT_ID);
    harness.source.addAsset(ROOT_ID, "rewritten", {});

    REQUIRE(harness.reload({ROOT_ID}) == std::error_code{});

    REQUIRE(harness.state(pending) == ResourceState::Ready);
    REQUIRE(harness.cache.resolve(pending) != nullptr);
    REQUIRE(harness.cache.resolve(pending)->label == "rewritten");
}

TEST_CASE("a reload whose new dependency no file holds publishes, with that dependency Missing", "[core][resources][cache][reload]") {
    CacheHarness harness;
    harness.source.addAsset(ROOT_ID, "root", {DEPENDENCY_ID});
    harness.source.addAsset(DEPENDENCY_ID, "dependency", {});
    const ResourceHandle<CacheResource> root = harness.request(ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    harness.source.addAsset(ROOT_ID, "rewritten", {UNKNOWN_ID});

    REQUIRE(harness.reload({ROOT_ID}) == std::error_code{});

    REQUIRE(harness.state(root) == ResourceState::Ready);
    REQUIRE(harness.cache.resolve(root) != nullptr);
    CHECK(harness.cache.resolve(root)->label == "rewritten");
    const ResourceHandle<CacheResource> missing = harness.peek(UNKNOWN_ID);
    CHECK(harness.state(missing) == ResourceState::Missing);
    CHECK(harness.acquireCount(missing) == 1);
    ResourceHandle<CacheResource> dependency;
    REQUIRE(harness.cache.request(DEPENDENCY_ID, dependency) == std::error_code{});
    CHECK(harness.acquireCount(dependency) == 1);
    CHECK(harness.state(dependency) == ResourceState::Pending);
}

TEST_CASE("a failed reload keeps the old payload and dependencies, reports its error and logs the id", "[core][resources][cache][reload]") {
    const TechEngineTests::LogCaptureGuard logs;
    CacheHarness harness;
    harness.source.addAsset(ROOT_ID, "root", {DEPENDENCY_ID});
    harness.source.addAsset(DEPENDENCY_ID, "dependency", {});
    harness.source.addAsset(LEAF_ID, "leaf", {});
    const ResourceHandle<CacheResource> root = harness.request(ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    const ResourceHandle<CacheResource> dependency = harness.peek(DEPENDENCY_ID);
    std::error_code expected;

    SECTION("truncated bytes") {
        harness.source.addTruncatedAsset(ROOT_ID);
        expected = ReadError::Truncated;
    }

    SECTION("missing bytes") {
        harness.source.removeAsset(ROOT_ID);
        expected = FileError::NotFound;
    }

    SECTION("bytes of another kind") {
        harness.source.addGatedAsset(ROOT_ID, "gated");
        expected = ReadError::BadMagic;
    }

    SECTION("a new dependency on itself") {
        harness.source.addAsset(ROOT_ID, "rewritten", {LEAF_ID, ROOT_ID});
        expected = ReadError::CyclicReference;
    }

    REQUIRE(harness.reload({ROOT_ID}) == expected);

    REQUIRE(logNames(logs, ROOT_ID));
    REQUIRE(harness.state(root) == ResourceState::Ready);
    REQUIRE(harness.error(root) == std::error_code{});
    REQUIRE(harness.acquireCount(root) == 1);
    REQUIRE(harness.cache.resolve(root) != nullptr);
    REQUIRE(harness.cache.resolve(root)->label == "root");
    REQUIRE(harness.state(dependency) == ResourceState::Ready);
    REQUIRE(harness.acquireCount(dependency) == 1);
    const ResourceHandle<CacheResource> leaf = harness.request(LEAF_ID);
    REQUIRE(harness.acquireCount(leaf) == 1);
}

TEST_CASE("a failed entry whose bytes were fixed is Ready after a reload", "[core][resources][cache][reload]") {
    CacheHarness harness;
    harness.source.addTruncatedAsset(ROOT_ID);
    const ResourceHandle<CacheResource> handle = harness.request(ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == ReadError::Truncated);
    harness.source.addAsset(ROOT_ID, "fixed", {DEPENDENCY_ID});
    harness.source.addAsset(DEPENDENCY_ID, "dependency", {});

    REQUIRE(harness.reload({ROOT_ID}) == std::error_code{});

    REQUIRE(harness.state(handle) == ResourceState::Ready);
    REQUIRE(harness.error(handle) == std::error_code{});
    REQUIRE(harness.acquireCount(handle) == 1);
    REQUIRE(harness.cache.resolve(handle) != nullptr);
    REQUIRE(harness.cache.resolve(handle)->label == "fixed");
    const ResourceHandle<CacheResource> dependency = harness.peek(DEPENDENCY_ID);
    REQUIRE(harness.state(dependency) == ResourceState::Ready);
    REQUIRE(harness.acquireCount(dependency) == 1);
}

TEST_CASE("a failed entry whose bytes are still broken stays Failed with its first error", "[core][resources][cache][reload]") {
    CacheHarness harness;
    harness.source.addTruncatedAsset(ROOT_ID);
    const ResourceHandle<CacheResource> handle = harness.request(ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == ReadError::Truncated);
    harness.source.removeAsset(ROOT_ID);

    REQUIRE(harness.reload({ROOT_ID}) == FileError::NotFound);

    REQUIRE(harness.state(handle) == ResourceState::Failed);
    REQUIRE(harness.error(handle) == ReadError::Truncated);
    REQUIRE(harness.cache.resolve(handle) == nullptr);
}

TEST_CASE("one failed id does not stop the others in the same reload", "[core][resources][cache][reload]") {
    CacheHarness harness;
    harness.source.addAsset(ROOT_ID, "root", {});
    harness.source.addAsset(SECOND_ROOT_ID, "second", {});
    const ResourceHandle<CacheResource> broken = harness.request(ROOT_ID);
    const ResourceHandle<CacheResource> fine = harness.request(SECOND_ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    harness.source.addTruncatedAsset(ROOT_ID);
    harness.source.addAsset(SECOND_ROOT_ID, "second rewritten", {});

    REQUIRE(harness.reload({ROOT_ID, SECOND_ROOT_ID}) == ReadError::Truncated);

    REQUIRE(harness.cache.resolve(broken) != nullptr);
    REQUIRE(harness.cache.resolve(broken)->label == "root");
    REQUIRE(harness.cache.resolve(fine) != nullptr);
    REQUIRE(harness.cache.resolve(fine)->label == "second rewritten");
}

// One worker runs a reload's loads in the order of its ids, so each section publishes them in that order.
TEST_CASE("a reload that reverses a dependency succeeds whichever entry publishes first", "[core][resources][cache][reload]") {
    CacheHarness harness{1};
    harness.source.addAsset(ROOT_ID, "root", {DEPENDENCY_ID});
    harness.source.addAsset(DEPENDENCY_ID, "dependency", {});
    const ResourceHandle<CacheResource> root = harness.request(ROOT_ID);
    const ResourceHandle<CacheResource> dependency = harness.request(DEPENDENCY_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    REQUIRE(harness.acquireCount(dependency) == 2);
    harness.source.addAsset(ROOT_ID, "root rewritten", {});
    harness.source.addAsset(DEPENDENCY_ID, "dependency rewritten", {ROOT_ID});

    SECTION("the old holder publishes first") {
        REQUIRE(harness.reload({ROOT_ID, DEPENDENCY_ID}) == std::error_code{});
    }

    SECTION("the new holder publishes first") {
        REQUIRE(harness.reload({DEPENDENCY_ID, ROOT_ID}) == std::error_code{});
    }

    REQUIRE(harness.cache.resolve(root) != nullptr);
    REQUIRE(harness.cache.resolve(root)->label == "root rewritten");
    REQUIRE(harness.cache.resolve(dependency) != nullptr);
    REQUIRE(harness.cache.resolve(dependency)->label == "dependency rewritten");
    REQUIRE(harness.acquireCount(root) == 2);
    REQUIRE(harness.acquireCount(dependency) == 1);

    harness.cache.release(root);
    harness.cache.release(dependency);
    harness.cache.drainFrees();

    REQUIRE_FALSE(harness.exists(root));
    REQUIRE_FALSE(harness.exists(dependency));
}

TEST_CASE("a reload that closes a cycle fails one side in either order and keeps the counts balanced", "[core][resources][cache][reload]") {
    const TechEngineTests::LogCaptureGuard logs;
    CacheHarness harness{1};
    harness.source.addAsset(ROOT_ID, "root", {});
    harness.source.addAsset(DEPENDENCY_ID, "dependency", {});
    const ResourceHandle<CacheResource> root = harness.request(ROOT_ID);
    const ResourceHandle<CacheResource> dependency = harness.request(DEPENDENCY_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    harness.source.addAsset(ROOT_ID, "root rewritten", {DEPENDENCY_ID});
    harness.source.addAsset(DEPENDENCY_ID, "dependency rewritten", {ROOT_ID});
    ResourceHandle<CacheResource> published;
    ResourceHandle<CacheResource> refused;
    ResourceId refusedId;

    SECTION("root first") {
        REQUIRE(harness.reload({ROOT_ID, DEPENDENCY_ID}) == ReadError::CyclicReference);
        published = root;
        refused = dependency;
        refusedId = DEPENDENCY_ID;
    }

    SECTION("dependency first") {
        REQUIRE(harness.reload({DEPENDENCY_ID, ROOT_ID}) == ReadError::CyclicReference);
        published = dependency;
        refused = root;
        refusedId = ROOT_ID;
    }

    REQUIRE(logNames(logs, refusedId));
    REQUIRE(harness.cache.resolve(published) != nullptr);
    REQUIRE(harness.cache.resolve(published)->label.ends_with("rewritten"));
    REQUIRE(harness.cache.resolve(refused) != nullptr);
    REQUIRE_FALSE(harness.cache.resolve(refused)->label.ends_with("rewritten"));
    REQUIRE(harness.state(refused) == ResourceState::Ready);
    REQUIRE(harness.acquireCount(published) == 1);
    REQUIRE(harness.acquireCount(refused) == 2);

    harness.cache.release(root);
    harness.cache.release(dependency);
    harness.cache.drainFrees();

    REQUIRE_FALSE(harness.exists(root));
    REQUIRE_FALSE(harness.exists(dependency));
}

static constexpr ResourceId WATCHED_ID{0x4001};

TEST_CASE("an entry of a marked type sends one upload when it turns Ready, with its slot, id, payload and dependency slots in the loader's order", "[core][resources][cache][upload]") {
    CacheHarness harness;
    harness.cache.markUploaded<CacheResource>();
    harness.source.addAsset(ROOT_ID, "root", {DEPENDENCY_ID, LEAF_ID});
    harness.source.addAsset(DEPENDENCY_ID, "dependency", {});
    harness.source.addAsset(LEAF_ID, "leaf", {});
    const ResourceHandle<CacheResource> root = harness.request(ROOT_ID);

    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});

    const ResourceHandle<CacheResource> dependency = harness.peek(DEPENDENCY_ID);
    const ResourceHandle<CacheResource> leaf = harness.peek(LEAF_ID);
    const std::vector<ResourceUploadRecord> uploads = harness.takeUploads();
    REQUIRE(uploads.size() == 3);
    const ResourceUploadRecord& rootUpload = uploads[0];
    REQUIRE(rootUpload.kind == ResourceUploadKind::Upload);
    REQUIRE(rootUpload.slot == root.slot());
    REQUIRE(rootUpload.typeTag == CACHE_RESOURCE_TYPE_TAG);
    REQUIRE(rootUpload.id == ROOT_ID);
    REQUIRE(rootUpload.payload == harness.cache.resolve(root));
    REQUIRE(rootUpload.dependencies == std::vector<ResourceSlotId>{dependency.slot(), leaf.slot()});
    REQUIRE(rootUpload.token != 0);

    const bool dependenciesFollow = (uploads[1].slot == dependency.slot() && uploads[2].slot == leaf.slot()) || (uploads[1].slot == leaf.slot() && uploads[2].slot == dependency.slot());
    REQUIRE(dependenciesFollow);
    REQUIRE(uploads[1].dependencies.empty());
    REQUIRE(uploads[2].dependencies.empty());
    REQUIRE(uploads[1].token != uploads[2].token);
    REQUIRE(uploads[1].token != rootUpload.token);
    REQUIRE(uploads[2].token != rootUpload.token);

    REQUIRE(harness.takeUploads().empty());
}

TEST_CASE("an unmarked type sends nothing, and its free never waits", "[core][resources][cache][upload]") {
    CacheHarness harness;
    harness.source.addAsset(ROOT_ID, "root", {});
    const ResourceHandle<CacheResource> root = harness.request(ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});

    REQUIRE(harness.takeUploads().empty());

    harness.cache.release(root);
    harness.cache.drainFrees();

    REQUIRE_FALSE(harness.exists(root));
    REQUIRE(harness.takeUploads().empty());
}

TEST_CASE("a failed or absent entry of a marked type sends no upload and no release", "[core][resources][cache][upload]") {
    CacheHarness harness;
    harness.cache.markUploaded<CacheResource>();
    harness.source.addTruncatedAsset(ROOT_ID);
    harness.source.addAbsentForRole(SERVER_ID);
    const ResourceHandle<CacheResource> failed = harness.request(ROOT_ID);
    const ResourceHandle<CacheResource> absent = harness.request(SERVER_ID);
    REQUIRE(harness.cache.runLoadingPhase() != std::error_code{});
    REQUIRE(harness.state(failed) == ResourceState::Failed);
    REQUIRE(harness.state(absent) == ResourceState::AbsentForRole);

    REQUIRE(harness.takeUploads().empty());

    harness.cache.release(failed);
    harness.cache.release(absent);
    harness.cache.drainFrees();

    REQUIRE_FALSE(harness.exists(failed));
    REQUIRE_FALSE(harness.exists(absent));
    REQUIRE(harness.takeUploads().empty());
}

TEST_CASE("an entry of a marked type that fails on its dependencies sends no upload and no release", "[core][resources][cache][upload]") {
    CacheHarness harness;
    harness.cache.markUploaded<CacheResource>();
    harness.source.addAsset(ROOT_ID, "root", {ROOT_ID});
    const ResourceHandle<CacheResource> handle = harness.request(ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == ReadError::CyclicReference);
    REQUIRE(harness.state(handle) == ResourceState::Failed);

    REQUIRE(harness.takeUploads().empty());

    harness.cache.release(handle);
    harness.cache.drainFrees();

    REQUIRE_FALSE(harness.exists(handle));
    REQUIRE(harness.takeUploads().empty());
}

TEST_CASE("a free waits for its upload's done report, and its release follows the upload", "[core][resources][cache][upload]") {
    CacheHarness harness;
    harness.cache.markUploaded<CacheResource>();
    harness.source.addAsset(ROOT_ID, "root", {});
    const ResourceHandle<CacheResource> root = harness.request(ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    const std::vector<ResourceUploadRecord> uploads = harness.takeUploads();
    REQUIRE(uploads.size() == 1);

    harness.cache.release(root);
    harness.cache.drainFrees();

    REQUIRE(harness.exists(root));
    REQUIRE(harness.cache.resolve(root) == uploads[0].payload);
    REQUIRE(harness.takeUploads().empty());

    harness.finishUploads({uploads[0]});

    REQUIRE(harness.exists(root));
    REQUIRE(harness.takeUploads().empty());

    harness.cache.drainFrees();

    REQUIRE_FALSE(harness.exists(root));
    const std::vector<ResourceUploadRecord> releases = harness.takeUploads();
    REQUIRE(releases.size() == 1);
    REQUIRE(releases[0].kind == ResourceUploadKind::Release);
    REQUIRE(releases[0].slot == root.slot());
    REQUIRE(releases[0].id == ROOT_ID);
    REQUIRE(releases[0].payload == nullptr);
}

TEST_CASE("a free whose upload is already done runs in the next drain and sends its release", "[core][resources][cache][upload]") {
    CacheHarness harness;
    harness.cache.markUploaded<CacheResource>();
    harness.source.addAsset(ROOT_ID, "root", {});
    const ResourceHandle<CacheResource> root = harness.request(ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    const std::vector<ResourceUploadRecord> uploads = harness.takeUploads();
    REQUIRE(uploads.size() == 1);
    harness.finishUploads({uploads[0]});

    harness.cache.release(root);
    harness.cache.drainFrees();

    REQUIRE_FALSE(harness.exists(root));
    const std::vector<ResourceUploadRecord> releases = harness.takeUploads();
    REQUIRE(releases.size() == 1);
    REQUIRE(releases[0].kind == ResourceUploadKind::Release);
    REQUIRE(releases[0].slot == root.slot());
}

TEST_CASE("a holder and its dependency are freed only once each one's own token comes back", "[core][resources][cache][upload]") {
    CacheHarness harness;
    harness.cache.markUploaded<CacheResource>();
    harness.source.addAsset(ROOT_ID, "root", {DEPENDENCY_ID});
    harness.source.addAsset(DEPENDENCY_ID, "dependency", {});
    const ResourceHandle<CacheResource> root = harness.request(ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    const ResourceHandle<CacheResource> dependency = harness.peek(DEPENDENCY_ID);
    const std::vector<ResourceUploadRecord> uploads = harness.takeUploads();
    REQUIRE(uploads.size() == 2);
    REQUIRE(uploads[0].slot == root.slot());
    REQUIRE(uploads[1].slot == dependency.slot());

    harness.finishUploads({uploads[0]});
    harness.cache.release(root);
    harness.cache.drainFrees();

    REQUIRE_FALSE(harness.exists(root));
    REQUIRE(harness.exists(dependency));
    REQUIRE(harness.acquireCount(dependency) == 0);

    harness.finishUploads({uploads[1]});
    harness.cache.drainFrees();

    REQUIRE_FALSE(harness.exists(dependency));
    const std::vector<ResourceUploadRecord> releases = harness.takeUploads();
    REQUIRE(releases.size() == 2);
    REQUIRE(releases[0].slot == root.slot());
    REQUIRE(releases[1].slot == dependency.slot());
}

TEST_CASE("uploads and releases come out in the order they were made", "[core][resources][cache][upload]") {
    CacheHarness harness;
    harness.cache.markUploaded<CacheResource>();
    harness.source.addAsset(ROOT_ID, "root", {});
    harness.source.addAsset(SECOND_ROOT_ID, "second", {});
    const ResourceHandle<CacheResource> first = harness.request(ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    const std::vector<ResourceUploadRecord> firstUploads = harness.takeUploads();
    REQUIRE(firstUploads.size() == 1);
    harness.finishUploads({firstUploads[0]});

    harness.cache.release(first);
    const ResourceHandle<CacheResource> second = harness.request(SECOND_ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});

    const std::vector<ResourceUploadRecord> records = harness.takeUploads();
    REQUIRE(records.size() == 2);
    REQUIRE(records[0].kind == ResourceUploadKind::Upload);
    REQUIRE(records[0].slot == second.slot());
    REQUIRE(records[0].token > firstUploads[0].token);
    REQUIRE(records[1].kind == ResourceUploadKind::Release);
    REQUIRE(records[1].slot == first.slot());
}

TEST_CASE("a reload sends a new upload under the same slot with a new token", "[core][resources][cache][upload][reload]") {
    CacheHarness harness;
    harness.cache.markUploaded<CacheResource>();
    harness.source.addAsset(ROOT_ID, "root", {});
    const ResourceHandle<CacheResource> root = harness.request(ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    const std::vector<ResourceUploadRecord> firstUploads = harness.takeUploads();
    REQUIRE(firstUploads.size() == 1);
    harness.finishUploads({firstUploads[0]});
    harness.source.addAsset(ROOT_ID, "rewritten", {});

    REQUIRE(harness.reload({ROOT_ID}) == std::error_code{});

    const std::vector<ResourceUploadRecord> reloads = harness.takeUploads();
    REQUIRE(reloads.size() == 1);
    REQUIRE(reloads[0].kind == ResourceUploadKind::Upload);
    REQUIRE(reloads[0].slot == root.slot());
    REQUIRE(reloads[0].id == ROOT_ID);
    REQUIRE(reloads[0].token != firstUploads[0].token);
    REQUIRE(reloads[0].payload == harness.cache.resolve(root));
    REQUIRE(static_cast<const CacheResource*>(reloads[0].payload)->label == "rewritten");
}

TEST_CASE("a failed reload sends no upload and keeps the old upload's pin", "[core][resources][cache][upload][reload]") {
    CacheHarness harness;
    harness.cache.markUploaded<WatchedResource>();
    harness.source.addWatchedAsset(WATCHED_ID, "watched");
    const ResourceHandle<WatchedResource> handle = harness.request<WatchedResource>(WATCHED_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    const std::vector<ResourceUploadRecord> uploads = harness.takeUploads();
    REQUIRE(uploads.size() == 1);
    const std::weak_ptr<int> original = watch(uploads[0]);
    harness.source.removeAsset(WATCHED_ID);

    REQUIRE(harness.reload({WATCHED_ID}) != std::error_code{});

    REQUIRE(harness.takeUploads().empty());
    REQUIRE_FALSE(original.expired());
    harness.cache.release(handle);
    harness.cache.drainFrees();
    REQUIRE(harness.exists(handle));

    harness.finishUploads({uploads[0]});
    harness.cache.drainFrees();

    REQUIRE_FALSE(harness.exists(handle));
    REQUIRE(original.expired());
}

TEST_CASE("a reload keeps a pinned old payload alive until its own token comes back", "[core][resources][cache][upload][reload]") {
    CacheHarness harness;
    harness.cache.markUploaded<WatchedResource>();
    harness.source.addWatchedAsset(WATCHED_ID, "watched");
    const ResourceHandle<WatchedResource> handle = harness.request<WatchedResource>(WATCHED_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    const std::vector<ResourceUploadRecord> firstUploads = harness.takeUploads();
    REQUIRE(firstUploads.size() == 1);
    const std::weak_ptr<int> old = watch(firstUploads[0]);
    harness.source.addWatchedAsset(WATCHED_ID, "rewritten");

    REQUIRE(harness.reload({WATCHED_ID}) == std::error_code{});

    REQUIRE_FALSE(old.expired());
    REQUIRE(static_cast<const WatchedResource*>(firstUploads[0].payload)->label == "watched");
    REQUIRE(harness.cache.resolve(handle) != nullptr);
    REQUIRE(harness.cache.resolve(handle)->label == "rewritten");
    const std::vector<ResourceUploadRecord> reloads = harness.takeUploads();
    REQUIRE(reloads.size() == 1);
    const std::weak_ptr<int> current = watch(reloads[0]);

    harness.finishUploads({firstUploads[0]});

    REQUIRE(old.expired());
    REQUIRE_FALSE(current.expired());
    REQUIRE(harness.cache.resolve(handle) == reloads[0].payload);

    harness.cache.release(handle);
    harness.cache.drainFrees();

    REQUIRE(harness.exists(handle));

    harness.finishUploads({reloads[0]});
    harness.cache.drainFrees();

    REQUIRE_FALSE(harness.exists(handle));
    REQUIRE(current.expired());
}

TEST_CASE("a reload of an entry whose upload is done destroys the old payload at once", "[core][resources][cache][upload][reload]") {
    CacheHarness harness;
    harness.cache.markUploaded<WatchedResource>();
    harness.source.addWatchedAsset(WATCHED_ID, "watched");
    harness.request<WatchedResource>(WATCHED_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    const std::vector<ResourceUploadRecord> uploads = harness.takeUploads();
    REQUIRE(uploads.size() == 1);
    const std::weak_ptr<int> old = watch(uploads[0]);
    harness.finishUploads({uploads[0]});
    harness.source.addWatchedAsset(WATCHED_ID, "rewritten");

    REQUIRE(harness.reload({WATCHED_ID}) == std::error_code{});

    REQUIRE(old.expired());
}

TEST_CASE("two reloads before render reports keep each old payload until its own token comes back", "[core][resources][cache][upload][reload]") {
    CacheHarness harness;
    harness.cache.markUploaded<WatchedResource>();
    harness.source.addWatchedAsset(WATCHED_ID, "first");
    harness.request<WatchedResource>(WATCHED_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    const std::vector<ResourceUploadRecord> firstUploads = harness.takeUploads();
    REQUIRE(firstUploads.size() == 1);
    const std::weak_ptr<int> first = watch(firstUploads[0]);
    harness.source.addWatchedAsset(WATCHED_ID, "second");
    REQUIRE(harness.reload({WATCHED_ID}) == std::error_code{});
    const std::vector<ResourceUploadRecord> secondUploads = harness.takeUploads();
    REQUIRE(secondUploads.size() == 1);
    const std::weak_ptr<int> second = watch(secondUploads[0]);
    harness.source.addWatchedAsset(WATCHED_ID, "third");
    REQUIRE(harness.reload({WATCHED_ID}) == std::error_code{});
    const std::vector<ResourceUploadRecord> thirdUploads = harness.takeUploads();
    REQUIRE(thirdUploads.size() == 1);
    const std::weak_ptr<int> third = watch(thirdUploads[0]);

    harness.finishUploads({secondUploads[0]});

    REQUIRE_FALSE(first.expired());
    REQUIRE(second.expired());
    REQUIRE_FALSE(third.expired());

    harness.finishUploads({firstUploads[0]});

    REQUIRE(first.expired());
    REQUIRE_FALSE(third.expired());
}

TEST_CASE("a free still waiting on render is destroyed with the cache and is not logged as a leak", "[core][resources][cache][upload]") {
    const TechEngineTests::LogCaptureGuard logs;
    std::weak_ptr<int> payload;
    {
        CacheHarness harness;
        harness.cache.markUploaded<WatchedResource>();
        harness.source.addWatchedAsset(WATCHED_ID, "watched");
        const ResourceHandle<WatchedResource> handle = harness.request<WatchedResource>(WATCHED_ID);
        REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
        const std::vector<ResourceUploadRecord> uploads = harness.takeUploads();
        REQUIRE(uploads.size() == 1);
        payload = watch(uploads[0]);
        harness.cache.release(handle);
        harness.cache.drainFrees();
        REQUIRE(harness.exists(handle));

        harness.cache.shutdown();

        REQUIRE_FALSE(payload.expired());
    }

    REQUIRE(payload.expired());
    REQUIRE_FALSE(logNames(logs, WATCHED_ID));
}

TEST_CASE("marking a type for upload is rejected before the type registers and once the loaders close", "[core][resources][cache][upload]") {
    const TechEngineTests::FatalAssertGuard guard;
    CacheHarness harness;

    REQUIRE_THROWS_AS(harness.cache.markUploaded<UnregisteredResource>(), TechEngineTests::AssertFired);

    harness.cache.closeLoaders();

    REQUIRE_THROWS_AS(harness.cache.markUploaded<CacheResource>(), TechEngineTests::AssertFired);
}

TEST_CASE("a replaced payload shows behind the live handle, which keeps its slot, generation and count", "[core][resources][cache][replace]") {
    CacheHarness harness;
    harness.source.addAsset(ROOT_ID, "root", {});
    const ResourceHandle<CacheResource> root = harness.request(ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});

    REQUIRE(harness.replace(ROOT_ID, CacheResource{"edited"}, {}) == std::error_code{});

    REQUIRE(harness.cache.resolve(root) != nullptr);
    REQUIRE(harness.cache.resolve(root)->label == "edited");
    REQUIRE(harness.state(root) == ResourceState::Ready);
    REQUIRE(harness.acquireCount(root) == 1);
    REQUIRE(harness.peek(ROOT_ID).slot() == root.slot());
    REQUIRE(harness.takeUploads().empty());
}

TEST_CASE("a replacement sends its new dependencies in the order given, loads the new one, keeps the shared one and frees the dropped one", "[core][resources][cache][upload][replace]") {
    CacheHarness harness;
    harness.cache.markUploaded<CacheResource>();
    harness.source.addAsset(ROOT_ID, "root", {DEPENDENCY_ID, LEAF_ID});
    harness.source.addAsset(DEPENDENCY_ID, "dropped", {});
    harness.source.addAsset(LEAF_ID, "shared", {});
    harness.source.addAsset(SECOND_ROOT_ID, "added", {});
    const ResourceHandle<CacheResource> root = harness.request(ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    const ResourceHandle<CacheResource> dropped = harness.peek(DEPENDENCY_ID);
    const ResourceHandle<CacheResource> shared = harness.peek(LEAF_ID);
    const std::vector<ResourceUploadRecord> loads = harness.takeUploads();
    REQUIRE(loads.size() == 3);
    harness.finishUploads({loads[0], loads[1], loads[2]});

    REQUIRE(harness.replace(ROOT_ID, CacheResource{"edited"}, {LEAF_ID, SECOND_ROOT_ID}) == std::error_code{});

    const std::vector<ResourceUploadRecord> replacements = harness.takeUploads();
    REQUIRE(replacements.size() == 1);
    REQUIRE(replacements[0].kind == ResourceUploadKind::Upload);
    REQUIRE(replacements[0].slot == root.slot());
    REQUIRE(replacements[0].id == ROOT_ID);
    REQUIRE(replacements[0].payload == harness.cache.resolve(root));
    REQUIRE(replacements[0].token > loads[2].token);

    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});

    const ResourceHandle<CacheResource> added = harness.peek(SECOND_ROOT_ID);
    REQUIRE(replacements[0].dependencies == std::vector<ResourceSlotId>{shared.slot(), added.slot()});
    REQUIRE(harness.cache.resolve(added) != nullptr);
    REQUIRE(harness.cache.resolve(added)->label == "added");
    REQUIRE(harness.acquireCount(added) == 1);
    REQUIRE(harness.acquireCount(shared) == 1);
    REQUIRE_FALSE(harness.exists(dropped));
}

TEST_CASE("a payload replaced while its upload is in flight stays alive until its own token comes back", "[core][resources][cache][upload][replace]") {
    CacheHarness harness;
    harness.cache.markUploaded<WatchedResource>();
    harness.source.addWatchedAsset(WATCHED_ID, "watched");
    const ResourceHandle<WatchedResource> handle = harness.request<WatchedResource>(WATCHED_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    const std::vector<ResourceUploadRecord> firstUploads = harness.takeUploads();
    REQUIRE(firstUploads.size() == 1);
    const std::weak_ptr<int> first = watch(firstUploads[0]);

    REQUIRE(harness.replace(WATCHED_ID, WatchedResource{"second"}, {}) == std::error_code{});
    const std::vector<ResourceUploadRecord> secondUploads = harness.takeUploads();
    REQUIRE(secondUploads.size() == 1);
    const std::weak_ptr<int> second = watch(secondUploads[0]);
    REQUIRE(harness.replace(WATCHED_ID, WatchedResource{"third"}, {}) == std::error_code{});
    const std::vector<ResourceUploadRecord> thirdUploads = harness.takeUploads();
    REQUIRE(thirdUploads.size() == 1);
    const std::weak_ptr<int> third = watch(thirdUploads[0]);

    REQUIRE_FALSE(first.expired());
    REQUIRE(static_cast<const WatchedResource*>(firstUploads[0].payload)->label == "watched");
    REQUIRE_FALSE(second.expired());
    REQUIRE(static_cast<const WatchedResource*>(secondUploads[0].payload)->label == "second");

    harness.finishUploads({secondUploads[0]});
    REQUIRE_FALSE(first.expired());
    REQUIRE(second.expired());

    harness.finishUploads({firstUploads[0]});
    REQUIRE(first.expired());

    harness.finishUploads({thirdUploads[0]});
    REQUIRE_FALSE(third.expired());
    REQUIRE(harness.cache.resolve(handle) == thirdUploads[0].payload);
    REQUIRE(harness.cache.resolve(handle)->label == "third");

    REQUIRE(harness.replace(WATCHED_ID, WatchedResource{"fourth"}, {}) == std::error_code{});
    REQUIRE(third.expired());
}

TEST_CASE("a replacement that closes a cycle is refused, and the old payload, dependencies and counts stay", "[core][resources][cache][upload][replace]") {
    CacheHarness harness;
    harness.cache.markUploaded<CacheResource>();
    harness.source.addAsset(ROOT_ID, "root", {DEPENDENCY_ID});
    harness.source.addAsset(DEPENDENCY_ID, "dependency", {LEAF_ID});
    harness.source.addAsset(LEAF_ID, "leaf", {});
    harness.source.addAsset(SECOND_ROOT_ID, "second", {});
    const ResourceHandle<CacheResource> root = harness.request(ROOT_ID);
    const ResourceHandle<CacheResource> second = harness.request(SECOND_ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    const ResourceHandle<CacheResource> dependency = harness.peek(DEPENDENCY_ID);
    const ResourceHandle<CacheResource> leaf = harness.peek(LEAF_ID);
    const CacheResource* payload = harness.cache.resolve(dependency);
    REQUIRE(harness.takeUploads().size() == 4);

    SECTION("through its holder, after another dependency was acquired") {
        REQUIRE(harness.replace(DEPENDENCY_ID, CacheResource{"edited"}, {SECOND_ROOT_ID, ROOT_ID}) == ReadError::CyclicReference);
    }

    SECTION("through itself") {
        REQUIRE(harness.replace(DEPENDENCY_ID, CacheResource{"edited"}, {DEPENDENCY_ID}) == ReadError::CyclicReference);
    }

    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    REQUIRE(harness.takeUploads().empty());
    REQUIRE(harness.state(dependency) == ResourceState::Ready);
    REQUIRE(harness.error(dependency) == std::error_code{});
    REQUIRE(harness.cache.resolve(dependency) == payload);
    REQUIRE(payload->label == "dependency");
    REQUIRE(harness.acquireCount(root) == 1);
    REQUIRE(harness.acquireCount(second) == 1);
    REQUIRE(harness.acquireCount(dependency) == 1);
    REQUIRE(harness.acquireCount(leaf) == 1);
}

TEST_CASE("a replacement of an id the cache does not hold returns UnknownResource and acquires nothing", "[core][resources][cache][upload][replace]") {
    CacheHarness harness;
    harness.cache.markUploaded<CacheResource>();
    harness.source.addAsset(ROOT_ID, "root", {});
    harness.source.addAsset(DEPENDENCY_ID, "dependency", {});
    const ResourceHandle<CacheResource> dependency = harness.request(DEPENDENCY_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    REQUIRE(harness.takeUploads().size() == 1);

    REQUIRE(harness.replace(ROOT_ID, CacheResource{"edited"}, {DEPENDENCY_ID}) == ReadError::UnknownResource);

    REQUIRE(harness.takeUploads().empty());
    REQUIRE(harness.acquireCount(dependency) == 1);
}

TEST_CASE("replacing an entry that is not Ready, or as another type, is a programmer error and changes nothing", "[core][resources][cache][upload][replace]") {
    const TechEngineTests::FatalAssertGuard guard;
    CacheHarness harness;
    harness.cache.markUploaded<CacheResource>();
    harness.source.addAsset(DEPENDENCY_ID, "dependency", {});
    const ResourceHandle<CacheResource> dependency = harness.request(DEPENDENCY_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    REQUIRE(harness.takeUploads().size() == 1);

    SECTION("a pending entry, which still loads its file") {
        harness.source.addAsset(ROOT_ID, "root", {});
        const ResourceHandle<CacheResource> pending = harness.request(ROOT_ID);

        REQUIRE_THROWS_AS(harness.replace(ROOT_ID, CacheResource{"edited"}, {DEPENDENCY_ID}), TechEngineTests::AssertFired);

        REQUIRE(harness.state(pending) == ResourceState::Pending);
        REQUIRE(harness.takeUploads().empty());
        REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
        REQUIRE(harness.cache.resolve(pending) != nullptr);
        REQUIRE(harness.cache.resolve(pending)->label == "root");
        REQUIRE(harness.takeUploads().size() == 1);
    }

    SECTION("a failed entry, which keeps its error") {
        harness.source.addTruncatedAsset(ROOT_ID);
        const ResourceHandle<CacheResource> failed = harness.request(ROOT_ID);
        const std::error_code loadError = harness.cache.runLoadingPhase();
        REQUIRE(loadError != std::error_code{});

        REQUIRE_THROWS_AS(harness.replace(ROOT_ID, CacheResource{"edited"}, {DEPENDENCY_ID}), TechEngineTests::AssertFired);

        REQUIRE(harness.state(failed) == ResourceState::Failed);
        REQUIRE(harness.error(failed) == loadError);
        REQUIRE(harness.cache.resolve(failed) == nullptr);
    }

    SECTION("a Ready entry of another type, which keeps its payload") {
        harness.source.addAsset(ROOT_ID, "root", {});
        const ResourceHandle<CacheResource> root = harness.request(ROOT_ID);
        REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
        REQUIRE(harness.takeUploads().size() == 1);

        REQUIRE_THROWS_AS(harness.replace(ROOT_ID, WatchedResource{"edited"}, {DEPENDENCY_ID}), TechEngineTests::AssertFired);

        REQUIRE(harness.cache.resolve(root) != nullptr);
        REQUIRE(harness.cache.resolve(root)->label == "root");
    }

    REQUIRE(harness.takeUploads().empty());
    REQUIRE(harness.acquireCount(dependency) == 1);
}

TEST_CASE("adding a dependency to an entry of an uploaded type is a programmer error and acquires nothing", "[core][resources][cache][upload]") {
    const TechEngineTests::FatalAssertGuard guard;
    CacheHarness harness;
    harness.cache.markUploaded<CacheResource>();
    harness.source.addAsset(ROOT_ID, "root", {});
    harness.source.addAsset(DEPENDENCY_ID, "dependency", {});
    const ResourceHandle<CacheResource> root = harness.request(ROOT_ID);
    const ResourceHandle<CacheResource> dependency = harness.request(DEPENDENCY_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    ResourceSlotId added;

    REQUIRE_THROWS_AS(harness.cache.addDependency(root, DEPENDENCY_ID, added), TechEngineTests::AssertFired);

    REQUIRE(harness.acquireCount(dependency) == 1);
    REQUIRE_FALSE(added.valid());
}

TEST_CASE("only a replacement that asks for it sends an upload marked as the same pixels", "[core][resources][cache][upload][replace]") {
    CacheHarness harness;
    harness.cache.markUploaded<CacheResource>();
    harness.source.addAsset(ROOT_ID, "root", {});
    const ResourceHandle<CacheResource> root = harness.request(ROOT_ID);
    REQUIRE(harness.cache.runLoadingPhase() == std::error_code{});
    const std::vector<ResourceId> noDependencies;

    REQUIRE(harness.cache.replace(ROOT_ID, CacheResource{"same pixels"}, noDependencies, true) == std::error_code{});
    REQUIRE(harness.cache.replace(ROOT_ID, CacheResource{"new pixels"}, noDependencies) == std::error_code{});

    const std::vector<ResourceUploadRecord> uploads = harness.takeUploads();
    REQUIRE(uploads.size() == 3);
    CHECK(uploads[0].slot == root.slot());
    CHECK_FALSE(uploads[0].isSamePixels);
    CHECK(uploads[1].isSamePixels);
    CHECK_FALSE(uploads[2].isSamePixels);
}
