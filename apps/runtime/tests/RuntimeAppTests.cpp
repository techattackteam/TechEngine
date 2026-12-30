#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/base/diagnostics/StoredLogRecord.hpp>
#include <TechEngine/base/math/Math.hpp>
#include <TechEngine/core/SimulationContext.hpp>
#include <TechEngine/core/cinematics/CameraPathSystem.hpp>
#include <TechEngine/core/components/Camera.hpp>
#include <TechEngine/core/components/Hierarchy.hpp>
#include <TechEngine/core/components/MeshRenderer.hpp>
#include <TechEngine/core/components/Name.hpp>
#include <TechEngine/core/components/Transform.hpp>
#include <TechEngine/core/components/light/DirectionalLight.hpp>
#include <TechEngine/core/components/light/PointLight.hpp>
#include <TechEngine/core/components/light/SpotLight.hpp>
#include <TechEngine/core/mesh/Mesh.hpp>
#include <TechEngine/core/renderer/RendererSettings.hpp>
#include <TechEngine/core/resources/AssetRef.hpp>
#include <TechEngine/core/resources/BootRecord.hpp>
#include <TechEngine/core/resources/PackWriter.hpp>
#include <TechEngine/core/resources/ResourceCache.hpp>
#include <TechEngine/core/resources/ResourceHandle.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/resources/ResourceUploadRecord.hpp>
#include <TechEngine/core/resources/Side.hpp>
#include <TechEngine/core/scene/ComponentRegistry.hpp>
#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/core/scene/Query.hpp>
#include <TechEngine/core/scene/Scene.hpp>
#include <TechEngine/core/scene/SceneAsset.hpp>
#include <TechEngine/core/serialization/ReadError.hpp>
#include <TechEngine/core/shader/Shader.hpp>
#include <TechEngine/core/systems/ISystem.hpp>
#include <TechEngine/core/systems/ScheduleRegistration.hpp>
#include <TechEngine/platform/files/FileAccess.hpp>
#include <TechEngine/platform/files/FileError.hpp>
#include <TechEngine/platform/files/MountTable.hpp>
#include <TechEngine/platform/input/InputState.hpp>
#include <TechEngine/platform/input/Key.hpp>
#include <TechEngine/testing/AppTestAccess.hpp>
#include <TechEngine/testing/LogCapture.hpp>
#include <TechEngine/testing/ScratchDirectory.hpp>

#include <RuntimeApp.hpp>

#include <GLFW/glfw3.h>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <numeric>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <typeinfo>
#include <vector>

using TechEngineTests::AppTestAccess;
using TechEngineTests::ScratchDirectory;

namespace {
    struct FallingBody {
        static constexpr std::string_view tag = "Test.RuntimeFallingBody";

        bool grounded = false;
    };

    struct ProbeSpawned {
        static constexpr std::string_view tag = "Test.RuntimeSpawned";

        std::uint32_t ordinal;
    };

    struct ProbeLanded {
        static constexpr std::string_view tag = "Test.RuntimeLanded";

        TechEngine::Entity entity;
    };

    struct ProbeDespawned {
        static constexpr std::string_view tag = "Test.RuntimeDespawned";

        TechEngine::Entity entity;
    };

    struct ProbePulse {
        static constexpr std::string_view tag = "Test.RuntimePulse";

        std::uint32_t sequence;
    };

    class PulseSystem final : public TechEngine::ISystem {
    private:
        std::uint32_t m_nextPulse = 0;
        std::vector<TechEngine::Entity> m_despawned;

    public:
        static constexpr std::uint32_t PULSES_PER_TICK = 500;

        void init(TechEngine::ScheduleRegistration& registration) override {
            registration.onEvent<ProbeDespawned>([this](TechEngine::Scene&, const std::span<const ProbeDespawned> despawns) {
                for (const ProbeDespawned& despawn: despawns) {
                    m_despawned.push_back(despawn.entity);
                }
            });
        }

        void tick(TechEngine::Scene& scene, const TechEngine::SimulationContext&) override {
            for (std::uint32_t i = 0; i < PULSES_PER_TICK; i++) {
                scene.publish<ProbePulse>(m_nextPulse++);
            }
        }

        std::string_view name() const override {
            return "PulseSystem";
        }

        const std::vector<TechEngine::Entity>& getDespawned() const {
            return m_despawned;
        }
    };

    class LandingObserver final : public TechEngine::ISystem {
    private:
        std::vector<std::size_t> m_landedBatches;
        std::vector<TechEngine::Entity> m_despawned;

    public:
        void init(TechEngine::ScheduleRegistration& registration) override {
            registration.onEvent<ProbeLanded>([this](TechEngine::Scene&, const std::span<const ProbeLanded> landings) {
                m_landedBatches.push_back(landings.size());
            });
            registration.onEvent<ProbeDespawned>([this](TechEngine::Scene&, const std::span<const ProbeDespawned> despawns) {
                for (const ProbeDespawned& despawn: despawns) {
                    m_despawned.push_back(despawn.entity);
                }
            });
        }

        void tick(TechEngine::Scene&, const TechEngine::SimulationContext&) override {
        }

        std::string_view name() const override {
            return "LandingObserver";
        }

        const std::vector<std::size_t>& getLandedBatches() const {
            return m_landedBatches;
        }

        const std::vector<TechEngine::Entity>& getDespawned() const {
            return m_despawned;
        }
    };

    class LandingSystem final : public TechEngine::ISystem {
    private:
        std::vector<std::uint32_t> m_spawnOrdinals;

    public:
        void init(TechEngine::ScheduleRegistration& registration) override {
            registration.access(TechEngine::DeclareAccess<TechEngine::Write<FallingBody>, TechEngine::Read<>>{});
            registration.onEvent<ProbeSpawned>([this](TechEngine::Scene&, const std::span<const ProbeSpawned> spawns) {
                for (const ProbeSpawned& spawn: spawns) {
                    m_spawnOrdinals.push_back(spawn.ordinal);
                }
            });
        }

        void tick(TechEngine::Scene& scene, const TechEngine::SimulationContext&) override {
            scene.query<TechEngine::Write<FallingBody>, TechEngine::Read<>>().each([&scene](const TechEngine::Entity entity, FallingBody& body) {
                if (!body.grounded) {
                    body.grounded = true;
                    scene.publish<ProbeLanded>(entity);
                }
            });
        }

        std::string_view name() const override {
            return "LandingSystem";
        }

        const std::vector<std::uint32_t>& getSpawnOrdinals() const {
            return m_spawnOrdinals;
        }
    };

    class SpawnSystem final : public TechEngine::ISystem {
    private:
        static constexpr std::uint32_t TARGET_ENTITY_COUNT = 100;
        std::uint32_t m_entityCount = 0;
        std::vector<std::size_t> m_landedBatches;
        std::vector<std::size_t> m_pulseBatches;
        std::uint32_t m_nextPulse = 0;
        bool m_pulseSequenceIntact = true;

    public:
        void init(TechEngine::ScheduleRegistration& registration) override {
            registration.setSlot(TechEngine::Slot::Terminal);
            registration.onEvent<ProbeLanded>([this](TechEngine::Scene& scene, const std::span<const ProbeLanded> landings) {
                m_landedBatches.push_back(landings.size());
                for (const ProbeLanded& landing: landings) {
                    scene.getCommands().despawn(landing.entity);
                    scene.publish<ProbeDespawned>(landing.entity);
                }
            });
            registration.onEvent<ProbePulse>([this](TechEngine::Scene&, const std::span<const ProbePulse> pulses) {
                m_pulseBatches.push_back(pulses.size());
                for (const ProbePulse& pulse: pulses) {
                    if (pulse.sequence != m_nextPulse) {
                        m_pulseSequenceIntact = false;
                    }
                    m_nextPulse = pulse.sequence + 1;
                }
            });
        }

        void tick(TechEngine::Scene& scene, const TechEngine::SimulationContext&) override {
            if (m_entityCount >= TARGET_ENTITY_COUNT) {
                return;
            }
            const TechEngine::PendingEntity entity = scene.getCommands().spawn();
            scene.addComponent<FallingBody>(entity);
            scene.publish<ProbeSpawned>(m_entityCount);
            m_entityCount++;
        }

        std::string_view name() const override {
            return "SpawnSystem";
        }

        const std::vector<std::size_t>& getLandedBatches() const {
            return m_landedBatches;
        }

        const std::vector<std::size_t>& getPulseBatches() const {
            return m_pulseBatches;
        }

        bool isPulseSequenceIntact() const {
            return m_pulseSequenceIntact;
        }
    };

    class RuntimeProbe : public TechEngine::RuntimeApp {
    public:
        using TechEngine::RuntimeApp::mountAssets;
        using TechEngine::RuntimeApp::simulationTicks;

        RuntimeProbe() : RuntimeApp(std::filesystem::path{}, TechEngine::RenderBackend::Null) {
        }

        explicit RuntimeProbe(const std::filesystem::path& folder) : RuntimeApp(folder, TechEngine::RenderBackend::Null) {
        }

        void bootstrapSimulation() {
            finalizeSimulation();
        }

        std::error_code startupLoad() {
            return AppTestAccess::simulationStartupLoad(*this);
        }

        const TechEngine::Scene& scene() const {
            return AppTestAccess::scene(*this);
        }

        const TechEngine::MountTable& mounts() const {
            return m_mounts;
        }

        const TechEngine::FileAccess& files() const {
            return m_files;
        }

        const TechEngine::ResourceCache& resources() const {
            return m_resources;
        }

        TechEngine::ResourceHandle<TechEngine::SceneBytes> sceneHandle() const {
            return m_sceneHandle;
        }

        TechEngine::ResourceHandle<TechEngine::RendererSettings> rendererSettingsHandle() const {
            return m_rendererSettingsHandle;
        }

        void shutdownSimulation() {
            simulationShutdown();
            m_resources.shutdown();
        }

        // Stands in for render, which no probe runs: an uploaded entry is freed only once its upload is reported done.
        void finishUploads() {
            std::vector<TechEngine::ResourceUploadRecord> uploads;
            m_resources.takeUploads(uploads);
            std::vector<TechEngine::FinishedUpload> finished;
            for (const TechEngine::ResourceUploadRecord& upload: uploads) {
                if (upload.kind == TechEngine::ResourceUploadKind::Upload) {
                    finished.push_back(TechEngine::FinishedUpload{upload.slot, upload.token});
                }
            }
            m_resources.finishUploads(finished);
        }

        std::uint64_t advanceSteps(double fixedSteps) {
            const std::uint64_t before = m_simulationThread.simulationContext().tick;
            m_simulationThread.advance(fixedSteps * TechEngine::SimulationSettings::FIXED_DELTA_TIME, [this](const TechEngine::SimulationContext& simulation) {
                executeSimulationTick(simulation);
            });
            return m_simulationThread.simulationContext().tick - before;
        }

        std::size_t entityCount() const {
            return scene().getRoots().size();
        }

        std::vector<TechEngine::Entity> entities() const {
            return scene().getRoots();
        }

        bool contains(const TechEngine::Entity entity) const {
            return scene().contains(entity);
        }

        std::size_t systemCount() const {
            return m_schedule.getEntries().size();
        }

        template<std::derived_from<TechEngine::ISystem> System>
        bool schedules() const {
            return m_schedule.getEntryByType().contains(typeid(System));
        }

        std::size_t eventTypeCount() const {
            return m_eventRegistry.typeCount();
        }

        bool registers(const TechEngine::ComponentTypeId type) const {
            return m_registry.find(type) != nullptr;
        }

        TechEngine::Role loopRole() const {
            return m_simulationThread.simulationContext().role;
        }
    };

    class EventRuntimeProbe final : public RuntimeProbe {
    public:
        std::size_t groundedCount() {
            std::size_t grounded = 0;
            AppTestAccess::scene(*this).query<TechEngine::Write<>, TechEngine::Read<FallingBody>>().each([&grounded](const TechEngine::Entity, const FallingBody& body) {
                if (body.grounded) {
                    grounded++;
                }
            });
            return grounded;
        }

        template<std::derived_from<TechEngine::ISystem> System>
        const System& system() const {
            const std::size_t index = m_schedule.getEntryByType().at(typeid(System));
            return static_cast<const System&>(*m_schedule.getEntries()[index].system);
        }

    protected:
        void configureSimulation() override {
            RuntimeProbe::configureSimulation();
            m_registry.registerComponent<FallingBody>(FallingBody::tag);
            m_eventRegistry.registerEvent<ProbeSpawned>();
            m_eventRegistry.registerEvent<ProbeLanded>();
            m_eventRegistry.registerEvent<ProbeDespawned>();
            m_eventRegistry.registerEvent<ProbePulse>();
            m_schedule.add<PulseSystem>();
            m_schedule.add<LandingObserver>();
            m_schedule.add<LandingSystem>();
            m_schedule.add<SpawnSystem>();
        }
    };

    class RuntimeClientProbe final : public TechEngine::RuntimeApp {
    public:
        using TechEngine::RuntimeApp::init;
        using TechEngine::RuntimeApp::mainThreadUpdate;
        using TechEngine::RuntimeApp::nativeWindow;
        using TechEngine::RuntimeApp::requestMainFrame;
        using TechEngine::RuntimeApp::RuntimeApp;
        using TechEngine::RuntimeApp::setTitle;
        using TechEngine::RuntimeApp::shouldClose;
        using TechEngine::RuntimeApp::shutdown;
        using TechEngine::RuntimeApp::startClient;
    };
}

using Batches = std::vector<std::size_t>;

static void bootstrapOffStepBoundary(EventRuntimeProbe& runtime) {
    runtime.bootstrapSimulation();
    // Half a step keeps the accumulator off the fixed-step boundary, where float drift would decide the tick count.
    REQUIRE(runtime.advanceSteps(0.5) == 0);
}

static TechEngine::Entity spawnFirstEntity(EventRuntimeProbe& runtime) {
    bootstrapOffStepBoundary(runtime);
    REQUIRE(runtime.advanceSteps(1.0) == 1);
    REQUIRE(runtime.entities().size() == 1);
    return runtime.entities().front();
}

static void runUntilFirstLanding(EventRuntimeProbe& runtime) {
    bootstrapOffStepBoundary(runtime);
    REQUIRE(runtime.advanceSteps(1.0) == 1);
    REQUIRE(runtime.advanceSteps(1.0) == 1);
    REQUIRE(runtime.groundedCount() == 1);
}

static constexpr TechEngine::ResourceId STARTUP_SCENE_ID = TechEngine::ResourceId(0x5EC0FFEE00000009);
static constexpr std::string_view STARTUP_SCENE_NAME = "project://assets/common/Startup.tescene";
static constexpr TechEngine::ResourceId RENDERER_SETTINGS_ID = TechEngine::ResourceId(0x5E7711465000000B);
static constexpr std::string_view RENDERER_SETTINGS_NAME = "project://assets/client/Renderer.terenderer";

static std::vector<std::byte> rendererSettingsBytes(const TechEngine::ResourceId forwardShader) {
    TechEngine::RendererSettings settings;
    settings.id = RENDERER_SETTINGS_ID;
    settings.forwardShader.id = forwardShader;
    std::vector<std::byte> bytes;
    settings.write(bytes);
    return bytes;
}

static TechEngine::PackInput rendererSettingsEntry(const std::span<const std::byte> settings) {
    return {RENDERER_SETTINGS_ID, TechEngine::RENDERER_SETTINGS_TYPE_TAG, RENDERER_SETTINGS_NAME, settings};
}

static TechEngine::TransformValues secondChildLocal() {
    TechEngine::TransformValues values;
    values.position = TechEngine::Vec3(1.0f, 2.0f, 3.0f);
    return values;
}

static std::vector<std::byte> startupSceneBytes() {
    TechEngine::ComponentRegistry registry;
    registry.registerComponent<TechEngine::Hierarchy>(TechEngine::Hierarchy::tag);
    registry.registerComponent<TechEngine::Transform>(TechEngine::Transform::tag);
    registry.registerComponent<TechEngine::Name>(TechEngine::Name::tag);
    TechEngine::Scene scene(registry);
    const TechEngine::Entity parent = scene.createEntity();
    const TechEngine::Entity firstChild = scene.createEntity();
    const TechEngine::Entity secondChild = scene.createEntity();
    REQUIRE(scene.setParent(firstChild, parent, 0));
    REQUIRE(scene.setParent(secondChild, parent, 1));
    REQUIRE(scene.getComponent<TechEngine::Transform>(secondChild).setLocal(secondChildLocal()));
    scene.getComponent<TechEngine::Name>(parent).value = "Parent";
    scene.getComponent<TechEngine::Name>(firstChild).value = "First child";
    scene.getComponent<TechEngine::Name>(secondChild).value = "Second child";

    std::vector<std::byte> bytes;
    TechEngine::SceneAsset{STARTUP_SCENE_ID}.write(scene, bytes);
    return bytes;
}

static TechEngine::BootRecord clientBootRecord(const TechEngine::Side sceneSide) {
    TechEngine::BootRecord record;
    record.startupScene = STARTUP_SCENE_ID;
    record.systemSettings = {{std::string(TechEngine::RENDERER_SETTINGS_SYSTEM), RENDERER_SETTINGS_ID}};
    record.rolePacks = {{TechEngine::Role::Client, {"common.tepack", "client.tepack"}}};
    record.sides = {{STARTUP_SCENE_ID, sceneSide}, {RENDERER_SETTINGS_ID, TechEngine::Side::Client}};
    return record;
}

static std::vector<std::byte> bootRecordBytes(const TechEngine::BootRecord& record) {
    std::vector<std::byte> bytes;
    record.write(bytes);
    return bytes;
}

static void writePack(const ScratchDirectory& scratch, const std::string_view name, const std::vector<TechEngine::PackInput>& entries, const std::span<const std::byte> bootRecord) {
    TechEngine::PackWriter writer;
    for (const TechEngine::PackInput& entry: entries) {
        writer.add(entry);
    }
    if (!bootRecord.empty()) {
        writer.setBootRecord(bootRecord);
    }
    std::vector<std::byte> bytes;
    writer.write(bytes);
    scratch.writeFile(std::filesystem::path("assets") / name, std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
}

static void writeCommonPack(const ScratchDirectory& scratch, const TechEngine::BootRecord& record, const std::span<const std::byte> scene) {
    const std::vector<std::byte> bootRecord = bootRecordBytes(record);
    writePack(scratch, "common.tepack", {{STARTUP_SCENE_ID, TechEngine::SCENE_TYPE_TAG, STARTUP_SCENE_NAME, scene}}, bootRecord);
}

static void writeClientExport(const ScratchDirectory& scratch, const TechEngine::Side sceneSide, const std::span<const std::byte> scene) {
    const std::vector<std::byte> bootRecord = bootRecordBytes(clientBootRecord(sceneSide));
    const std::vector<std::byte> settings = rendererSettingsBytes({});
    const TechEngine::PackInput sceneEntry = {STARTUP_SCENE_ID, TechEngine::SCENE_TYPE_TAG, STARTUP_SCENE_NAME, scene};
    const bool sceneInCommon = sceneSide == TechEngine::Side::Common;
    writePack(scratch, "common.tepack", sceneInCommon ? std::vector{sceneEntry} : std::vector<TechEngine::PackInput>{}, bootRecord);
    writePack(scratch, "client.tepack", sceneInCommon ? std::vector{rendererSettingsEntry(settings)} : std::vector{sceneEntry, rendererSettingsEntry(settings)}, {});
}

static bool runtimeLogNames(const TechEngineTests::LogCaptureGuard& logs, const TechEngine::ResourceId id) {
    return logs.contains(std::format("{:#018x}", id.value()));
}

static bool runtimeLogPrintsEntity(const TechEngineTests::LogCaptureGuard& logs, const TechEngine::Entity entity, const std::string_view name, const TechEngine::Level level) {
    const std::string indexText = std::format("{}:{}", entity.index, entity.generation);
    return std::ranges::any_of(logs.getRecords(), [&indexText, name, level](const TechEngine::StoredLogRecord& record) {
        return record.level == level && record.message.find(indexText) != std::string::npos && record.message.find(name) != std::string::npos;
    });
}

static std::size_t runtimeInfoLinesContaining(const TechEngineTests::LogCaptureGuard& logs, const std::string_view text) {
    return static_cast<std::size_t>(std::ranges::count_if(logs.getRecords(), [text](const TechEngine::StoredLogRecord& record) {
        return record.level == TechEngine::Level::Info && record.message.find(text) != std::string::npos;
    }));
}

static void prepareStartupLoad(RuntimeProbe& runtime) {
    runtime.mountAssets();
    runtime.bootstrapSimulation();
}

static void checkStartupLoadFails(RuntimeProbe& runtime, const std::error_code expected) {
    prepareStartupLoad(runtime);

    REQUIRE(runtime.startupLoad() == expected);

    CHECK(runtime.scene().getRoots().empty());
}

static void checkStartupScene(const TechEngine::Scene& scene) {
    const std::vector<TechEngine::Entity> roots = scene.getRoots();
    REQUIRE(roots.size() == 1);
    const std::vector<TechEngine::Entity> children = scene.getChildren(roots.front());
    REQUIRE(children.size() == 2);
    CHECK(scene.getChildren(children[0]).empty());
    CHECK(scene.getChildren(children[1]).empty());
    CHECK(scene.getComponent<TechEngine::Transform>(children[1]).getLocal().position == secondChildLocal().position);
}

TEST_CASE("runtime composes as a client", "[runtime]") {
    const RuntimeProbe runtime;

    REQUIRE(runtime.loopRole() == TechEngine::Role::Client);
}

TEST_CASE("the runtime says its simulation ticks", "[runtime]") {
    const RuntimeProbe runtime;

    CHECK(runtime.simulationTicks());
}

TEST_CASE("runtime init starts the client, and a second start throws without stopping it", "[runtime][window][os]") {
    const ScratchDirectory scratch{"runtimeInitStartsClient"};
    RuntimeClientProbe runtime{scratch.root(), TechEngine::RenderBackend::Null};
    CHECK(runtime.shouldClose());

    runtime.init();
    REQUIRE_FALSE(runtime.shouldClose());

    CHECK_THROWS_AS(runtime.startClient(), std::runtime_error);
    CHECK_FALSE(runtime.shouldClose());

    runtime.shutdown();
    CHECK(runtime.shouldClose());
}

TEST_CASE("setTitle names the window with the title alone, and setting the same title again keeps it", "[runtime][window][os]") {
    const ScratchDirectory scratch{"runtimeSetsTitle"};
    RuntimeClientProbe runtime{scratch.root(), TechEngine::RenderBackend::Null};
    runtime.init();
    REQUIRE_FALSE(runtime.shouldClose());

    runtime.setTitle("Renamed");
    const std::string renamed = glfwGetWindowTitle(runtime.nativeWindow());
    runtime.mainThreadUpdate();
    runtime.setTitle("Renamed");
    const std::string afterUpdate = glfwGetWindowTitle(runtime.nativeWindow());

    CHECK(renamed == "Renamed");
    CHECK(afterUpdate == "Renamed");
    runtime.shutdown();
}

TEST_CASE("a main update with a requested time returns once it passes, with no event, and a plain request polls", "[runtime][window][os]") {
    const ScratchDirectory scratch{"runtimeTimedMainUpdate"};
    RuntimeClientProbe runtime{scratch.root(), TechEngine::RenderBackend::Null};
    runtime.init();
    REQUIRE_FALSE(runtime.shouldClose());

    runtime.requestMainFrame();
    runtime.mainThreadUpdate();
    const auto started = std::chrono::steady_clock::now();
    runtime.requestMainFrame(0.05);
    runtime.mainThreadUpdate();
    const auto waited = std::chrono::steady_clock::now() - started;
    runtime.requestMainFrame();
    runtime.mainThreadUpdate();

    CHECK(waited < std::chrono::seconds{5});
    CHECK_FALSE(runtime.shouldClose());
    runtime.shutdown();
}

TEST_CASE("runtime configures the camera path system as its only system, and no event types of its own", "[runtime]") {
    RuntimeProbe runtime;
    runtime.bootstrapSimulation();

    CHECK(runtime.systemCount() == 1);
    CHECK(runtime.schedules<TechEngine::CameraPathSystem>());
    CHECK(runtime.eventTypeCount() == 0);
    REQUIRE(runtime.advanceSteps(1.5) == 1);
    CHECK(runtime.entityCount() == 0);
}

TEST_CASE("the runtime registers MeshRenderer and Camera", "[runtime]") {
    RuntimeProbe runtime;
    runtime.bootstrapSimulation();

    CHECK(runtime.registers(TechEngine::componentTypeId<TechEngine::MeshRenderer>()));
    CHECK(runtime.registers(TechEngine::componentTypeId<TechEngine::Camera>()));
}

TEST_CASE("the runtime registers the three light components", "[runtime]") {
    RuntimeProbe runtime;
    runtime.bootstrapSimulation();

    CHECK(runtime.registers(TechEngine::componentTypeId<TechEngine::DirectionalLight>()));
    CHECK(runtime.registers(TechEngine::componentTypeId<TechEngine::PointLight>()));
    CHECK(runtime.registers(TechEngine::componentTypeId<TechEngine::SpotLight>()));
}

TEST_CASE("a landing reaches no handler in the Tick that publishes it", "[runtime][events]") {
    EventRuntimeProbe runtime;
    runUntilFirstLanding(runtime);

    CHECK(runtime.system<LandingObserver>().getLandedBatches().empty());
    CHECK(runtime.system<SpawnSystem>().getLandedBatches().empty());
}

TEST_CASE("a landing reaches every handler, regular and terminal, in the next Tick", "[runtime][events]") {
    EventRuntimeProbe runtime;
    runUntilFirstLanding(runtime);

    REQUIRE(runtime.advanceSteps(1.0) == 1);

    CHECK(runtime.system<LandingObserver>().getLandedBatches() == Batches{1});
    CHECK(runtime.system<SpawnSystem>().getLandedBatches() == Batches{1});
}

TEST_CASE("a landed entity survives the Tick it lands in and is destroyed at the next Tick's barrier", "[runtime][events]") {
    EventRuntimeProbe runtime;
    const TechEngine::Entity first = spawnFirstEntity(runtime);

    REQUIRE(runtime.advanceSteps(1.0) == 1);

    CHECK(runtime.contains(first));

    REQUIRE(runtime.advanceSteps(1.0) == 1);

    CHECK_FALSE(runtime.contains(first));
    CHECK(runtime.entityCount() == 2);
}

TEST_CASE("a zero-Tick advance neither delivers nor retires a visible landing", "[runtime][events]") {
    EventRuntimeProbe runtime;
    runUntilFirstLanding(runtime);
    const std::size_t entitiesBefore = runtime.entityCount();

    REQUIRE(runtime.advanceSteps(0.25) == 0);

    CHECK(runtime.system<LandingObserver>().getLandedBatches().empty());
    CHECK(runtime.system<SpawnSystem>().getLandedBatches().empty());
    CHECK(runtime.entityCount() == entitiesBefore);

    REQUIRE(runtime.advanceSteps(1.0) == 1);

    CHECK(runtime.system<LandingObserver>().getLandedBatches() == Batches{1});
    CHECK(runtime.system<SpawnSystem>().getLandedBatches() == Batches{1});
}

TEST_CASE("a multi-Tick catch-up delivers each Tick's landing separately in the Tick after it", "[runtime][events]") {
    EventRuntimeProbe runtime;
    runUntilFirstLanding(runtime);

    REQUIRE(runtime.advanceSteps(3.0) == 3);

    CHECK(runtime.system<LandingObserver>().getLandedBatches() == Batches{1, 1, 1});
    CHECK(runtime.system<SpawnSystem>().getLandedBatches() == Batches{1, 1, 1});
}

TEST_CASE("every landing reaches each handler exactly once and quiet Ticks call no handler", "[runtime][events]") {
    EventRuntimeProbe runtime;
    bootstrapOffStepBoundary(runtime);

    for (int i = 0; i < 110; i++) {
        REQUIRE(runtime.advanceSteps(1.0) == 1);
    }

    CHECK(runtime.entityCount() == 0);
    CHECK(runtime.system<LandingObserver>().getLandedBatches() == Batches(100, 1));
    CHECK(runtime.system<SpawnSystem>().getLandedBatches() == Batches(100, 1));

    std::vector<std::uint32_t> ordinals(100);
    std::iota(ordinals.begin(), ordinals.end(), 0U);
    CHECK(runtime.system<LandingSystem>().getSpawnOrdinals() == ordinals);
    CHECK(runtime.system<LandingObserver>().getDespawned().size() == 100);
    CHECK(runtime.system<PulseSystem>().getDespawned() == runtime.system<LandingObserver>().getDespawned());
    CHECK(runtime.system<SpawnSystem>().getPulseBatches() == Batches(109, PulseSystem::PULSES_PER_TICK));
    CHECK(runtime.system<SpawnSystem>().isPulseSequenceIntact());
}

TEST_CASE("a spawn published from the terminal slot reaches a regular-slot handler in the next Tick", "[runtime][events]") {
    EventRuntimeProbe runtime;
    bootstrapOffStepBoundary(runtime);

    REQUIRE(runtime.advanceSteps(1.0) == 1);

    CHECK(runtime.system<LandingSystem>().getSpawnOrdinals().empty());

    REQUIRE(runtime.advanceSteps(1.0) == 1);

    CHECK(runtime.system<LandingSystem>().getSpawnOrdinals() == std::vector<std::uint32_t>{0});

    REQUIRE(runtime.advanceSteps(1.0) == 1);

    CHECK(runtime.system<LandingSystem>().getSpawnOrdinals() == std::vector<std::uint32_t>{0, 1});
}

TEST_CASE("a despawn published by a handler reaches every handler of its type one Tick later", "[runtime][events]") {
    EventRuntimeProbe runtime;
    const TechEngine::Entity first = spawnFirstEntity(runtime);

    REQUIRE(runtime.advanceSteps(2.0) == 2);

    CHECK(runtime.system<LandingObserver>().getDespawned().empty());
    CHECK(runtime.system<PulseSystem>().getDespawned().empty());

    REQUIRE(runtime.advanceSteps(1.0) == 1);

    CHECK(runtime.system<LandingObserver>().getDespawned() == std::vector<TechEngine::Entity>{first});
    CHECK(runtime.system<PulseSystem>().getDespawned() == std::vector<TechEngine::Entity>{first});
}

TEST_CASE("a burst of pulses every Tick arrives whole and in order, including across a catch-up", "[runtime][events]") {
    EventRuntimeProbe runtime;
    bootstrapOffStepBoundary(runtime);

    for (int i = 0; i < 5; i++) {
        REQUIRE(runtime.advanceSteps(1.0) == 1);
    }
    REQUIRE(runtime.advanceSteps(5.0) == 5);

    CHECK(runtime.system<SpawnSystem>().getPulseBatches() == Batches(9, PulseSystem::PULSES_PER_TICK));
    CHECK(runtime.system<SpawnSystem>().isPulseSequenceIntact());
}

TEST_CASE("the runtime mounts assets in the assets folder under the folder it is given", "[runtime][load][os]") {
    const ScratchDirectory scratch{"runtimeMount"};
    scratch.writeFile("assets/probe.txt", "packs live here");
    RuntimeProbe runtime{scratch.root()};
    runtime.mountAssets();

    REQUIRE(runtime.mounts().hasAlias("assets"));
    std::vector<std::byte> bytes;
    REQUIRE(runtime.files().read("assets://probe.txt", bytes) == std::error_code{});
    CHECK(bytes.size() == std::string_view("packs live here").size());
}

TEST_CASE("the startup load reads the startup scene from the common pack", "[runtime][load][os]") {
    const ScratchDirectory scratch{"runtimeLoadCommon"};
    const std::vector<std::byte> scene = startupSceneBytes();
    writeClientExport(scratch, TechEngine::Side::Common, scene);
    RuntimeProbe runtime{scratch.root()};
    prepareStartupLoad(runtime);

    REQUIRE(runtime.startupLoad() == std::error_code{});

    checkStartupScene(runtime.scene());
}

TEST_CASE("the startup log prints each entity's name beside its index at Debug, under one Info summary", "[runtime][load][os]") {
    const TechEngineTests::LogCaptureGuard logs;
    const ScratchDirectory scratch{"runtimeLogNames"};
    const std::vector<std::byte> scene = startupSceneBytes();
    writeClientExport(scratch, TechEngine::Side::Common, scene);
    RuntimeProbe runtime{scratch.root()};
    prepareStartupLoad(runtime);

    REQUIRE(runtime.startupLoad() == std::error_code{});

    const std::vector<TechEngine::Entity> roots = runtime.scene().getRoots();
    REQUIRE(roots.size() == 1);
    const std::vector<TechEngine::Entity> children = runtime.scene().getChildren(roots.front());
    REQUIRE(children.size() == 2);
    CHECK(runtimeInfoLinesContaining(logs, "Loaded the startup scene") == 1);
    CHECK(runtimeInfoLinesContaining(logs, "Parent") == 0);
    CHECK(runtimeInfoLinesContaining(logs, "First child") == 0);
    CHECK(runtimeInfoLinesContaining(logs, "Second child") == 0);
#if TE_LOG_ACTIVE_LEVEL <= TE_LOG_LEVEL_DEBUG
    CHECK(runtimeLogPrintsEntity(logs, roots.front(), "Parent", TechEngine::Level::Debug));
    CHECK(runtimeLogPrintsEntity(logs, children[0], "First child", TechEngine::Level::Debug));
    CHECK(runtimeLogPrintsEntity(logs, children[1], "Second child", TechEngine::Level::Debug));
#else
    CHECK_FALSE(runtimeLogPrintsEntity(logs, roots.front(), "Parent", TechEngine::Level::Debug));
#endif
}

TEST_CASE("the startup load reads a startup scene that ships in the client pack", "[runtime][load][os]") {
    const ScratchDirectory scratch{"runtimeLoadClient"};
    const std::vector<std::byte> scene = startupSceneBytes();
    writeClientExport(scratch, TechEngine::Side::Client, scene);
    RuntimeProbe runtime{scratch.root()};
    prepareStartupLoad(runtime);

    REQUIRE(runtime.startupLoad() == std::error_code{});

    checkStartupScene(runtime.scene());
}

TEST_CASE("the startup load holds the startup scene as one Ready cache entry", "[runtime][load][os]") {
    const ScratchDirectory scratch{"runtimeLoadHoldsScene"};
    const std::vector<std::byte> scene = startupSceneBytes();
    writeClientExport(scratch, TechEngine::Side::Common, scene);
    RuntimeProbe runtime{scratch.root()};
    prepareStartupLoad(runtime);

    REQUIRE(runtime.startupLoad() == std::error_code{});

    const TechEngine::ResourceHandle<TechEngine::SceneBytes> handle = runtime.sceneHandle();
    REQUIRE(handle.valid());
    TechEngine::ResourceState state = TechEngine::ResourceState::Pending;
    REQUIRE(runtime.resources().getState(handle, state));
    REQUIRE(state == TechEngine::ResourceState::Ready);
    std::uint32_t acquires = 0;
    REQUIRE(runtime.resources().getAcquireCount(handle, acquires));
    REQUIRE(acquires == 1);
    checkStartupScene(runtime.scene());
}

TEST_CASE("simulation shutdown releases the startup scene, so the cache's shutdown log names nothing", "[runtime][load][os]") {
    TechEngineTests::LogCaptureGuard logs;
    const ScratchDirectory scratch{"runtimeShutdownReleasesScene"};
    const std::vector<std::byte> scene = startupSceneBytes();
    writeClientExport(scratch, TechEngine::Side::Common, scene);
    RuntimeProbe runtime{scratch.root()};
    prepareStartupLoad(runtime);
    REQUIRE(runtime.startupLoad() == std::error_code{});
    REQUIRE(runtime.sceneHandle().valid());
    logs.clear();

    runtime.shutdownSimulation();

    REQUIRE_FALSE(runtimeLogNames(logs, STARTUP_SCENE_ID));
}

TEST_CASE("a missing common pack ends the startup load with NotFound and loads nothing", "[runtime][load][os]") {
    const ScratchDirectory scratch{"runtimeMissingCommon"};
    scratch.makeDirectory("assets");
    RuntimeProbe runtime{scratch.root()};
    checkStartupLoadFails(runtime, TechEngine::FileError::NotFound);
}

TEST_CASE("a missing client pack ends the startup load with NotFound and loads nothing", "[runtime][load][os]") {
    const ScratchDirectory scratch{"runtimeMissingClient"};
    writeCommonPack(scratch, clientBootRecord(TechEngine::Side::Common), startupSceneBytes());
    RuntimeProbe runtime{scratch.root()};
    checkStartupLoadFails(runtime, TechEngine::FileError::NotFound);
}

TEST_CASE("a common pack without a boot record ends the startup load as Malformed", "[runtime][load][os]") {
    const ScratchDirectory scratch{"runtimeNoBootRecord"};
    const std::vector<std::byte> scene = startupSceneBytes();
    writePack(scratch, "common.tepack", {{STARTUP_SCENE_ID, TechEngine::SCENE_TYPE_TAG, STARTUP_SCENE_NAME, scene}}, {});
    writePack(scratch, "client.tepack", {}, {});
    RuntimeProbe runtime{scratch.root()};
    checkStartupLoadFails(runtime, TechEngine::ReadError::Malformed);
}

TEST_CASE("a boot record that does not parse ends the startup load with its read error", "[runtime][load][os]") {
    const ScratchDirectory scratch{"runtimeBadBootRecord"};
    std::vector<std::byte> bootRecord = bootRecordBytes(clientBootRecord(TechEngine::Side::Common));
    bootRecord.resize(2);
    writePack(scratch, "common.tepack", {}, bootRecord);
    writePack(scratch, "client.tepack", {}, {});
    RuntimeProbe runtime{scratch.root()};
    checkStartupLoadFails(runtime, TechEngine::ReadError::Truncated);
}

TEST_CASE("a boot record that names no startup scene ends the startup load as Malformed", "[runtime][load][os]") {
    const ScratchDirectory scratch{"runtimeNullStartupScene"};
    TechEngine::BootRecord record = clientBootRecord(TechEngine::Side::Common);
    record.startupScene = TechEngine::ResourceId();
    writeCommonPack(scratch, record, startupSceneBytes());
    writePack(scratch, "client.tepack", {}, {});
    RuntimeProbe runtime{scratch.root()};
    checkStartupLoadFails(runtime, TechEngine::ReadError::Malformed);
}

TEST_CASE("a startup scene the client's packs do not hold ends the startup load as Malformed", "[runtime][load][os]") {
    const ScratchDirectory scratch{"runtimeAbsentStartupScene"};
    TechEngine::BootRecord record = clientBootRecord(TechEngine::Side::Server);

    SECTION("listed as a server asset") {
    }

    SECTION("listed nowhere") {
        record.sides.clear();
    }

    const std::vector<std::byte> bootRecord = bootRecordBytes(record);
    writePack(scratch, "common.tepack", {}, bootRecord);
    writePack(scratch, "client.tepack", {}, {});
    RuntimeProbe runtime{scratch.root()};
    checkStartupLoadFails(runtime, TechEngine::ReadError::Malformed);
}

TEST_CASE("a startup scene that does not parse ends the startup load with its read error and loads nothing", "[runtime][load][os]") {
    const ScratchDirectory scratch{"runtimeBadStartupScene"};
    std::vector<std::byte> scene = startupSceneBytes();
    scene.resize(4);
    writeClientExport(scratch, TechEngine::Side::Common, scene);
    RuntimeProbe runtime{scratch.root()};
    checkStartupLoadFails(runtime, TechEngine::ReadError::Truncated);
    CHECK_FALSE(runtime.sceneHandle().valid());
}

static constexpr TechEngine::ResourceId FORWARD_SHADER_ID = TechEngine::ResourceId(0x5BAD000000000001);

static std::vector<std::byte> shaderBytes(const TechEngine::ResourceId id) {
    TechEngine::Shader shader;
    shader.id = id;
    shader.stages.push_back(TechEngine::ShaderStageSource{TechEngine::ShaderStage::Vertex, "assets/client/shaders/Forward.vert.glsl", {}, "void main() {}\n"});
    shader.stages.push_back(TechEngine::ShaderStageSource{TechEngine::ShaderStage::Fragment, "assets/client/shaders/Forward.frag.glsl", {}, "void main() {}\n"});
    std::vector<std::byte> bytes;
    shader.write(bytes);
    return bytes;
}

static void writeClientExportWithShader(const ScratchDirectory& scratch, const std::span<const std::byte> forwardShader) {
    TechEngine::BootRecord record = clientBootRecord(TechEngine::Side::Common);
    record.sides.push_back({FORWARD_SHADER_ID, TechEngine::Side::Client});
    const std::vector<std::byte> settings = rendererSettingsBytes(FORWARD_SHADER_ID);
    writeCommonPack(scratch, record, startupSceneBytes());
    writePack(
        scratch,
        "client.tepack",
        {
            rendererSettingsEntry(settings),
            {FORWARD_SHADER_ID, TechEngine::SHADER_TYPE_TAG, "engine://assets/client/shaders/Forward.teshader", forwardShader},
        },
        {});
}

TEST_CASE("a boot record with no renderer settings ends the startup load as Malformed", "[runtime][load][os]") {
    const ScratchDirectory scratch{"runtimeNoRendererSettings"};
    TechEngine::BootRecord record = clientBootRecord(TechEngine::Side::Common);

    SECTION("no entry") {
        record.systemSettings.clear();
    }

    SECTION("an entry for another system only") {
        record.systemSettings = {{"audio", RENDERER_SETTINGS_ID}};
    }

    SECTION("a null id") {
        record.systemSettings[0].settings = TechEngine::ResourceId();
    }

    const std::vector<std::byte> settings = rendererSettingsBytes({});
    writeCommonPack(scratch, record, startupSceneBytes());
    writePack(scratch, "client.tepack", {rendererSettingsEntry(settings)}, {});
    RuntimeProbe runtime{scratch.root()};
    checkStartupLoadFails(runtime, TechEngine::ReadError::Malformed);
    CHECK_FALSE(runtime.rendererSettingsHandle().valid());
}

TEST_CASE("renderer settings the client's packs do not hold end the startup load as Malformed", "[runtime][load][os]") {
    const ScratchDirectory scratch{"runtimeAbsentRendererSettings"};
    writeCommonPack(scratch, clientBootRecord(TechEngine::Side::Common), startupSceneBytes());
    writePack(scratch, "client.tepack", {}, {});
    RuntimeProbe runtime{scratch.root()};
    prepareStartupLoad(runtime);

    REQUIRE(runtime.startupLoad() == TechEngine::ReadError::Malformed);

    CHECK_FALSE(runtime.rendererSettingsHandle().valid());
}

TEST_CASE("the startup load holds the renderer settings and the shader they name as Ready entries", "[runtime][load][os]") {
    TechEngineTests::LogCaptureGuard logs;
    const ScratchDirectory scratch{"runtimeLoadRendererSettings"};
    writeClientExportWithShader(scratch, shaderBytes(FORWARD_SHADER_ID));
    RuntimeProbe runtime{scratch.root()};
    prepareStartupLoad(runtime);

    REQUIRE(runtime.startupLoad() == std::error_code{});

    const TechEngine::ResourceHandle<TechEngine::RendererSettings> handle = runtime.rendererSettingsHandle();
    REQUIRE(handle.valid());

    SECTION("the settings are Ready, held once, and name the forward shader") {
        TechEngine::ResourceState state = TechEngine::ResourceState::Pending;
        REQUIRE(runtime.resources().getState(handle, state));
        CHECK(state == TechEngine::ResourceState::Ready);
        std::uint32_t acquires = 0;
        REQUIRE(runtime.resources().getAcquireCount(handle, acquires));
        CHECK(acquires == 1);
        const TechEngine::RendererSettings* settings = runtime.resources().resolve(handle);
        REQUIRE(settings != nullptr);
        CHECK(settings->forwardShader.id == FORWARD_SHADER_ID);
    }

    SECTION("simulation shutdown releases the settings and their shader, so the cache's shutdown log names neither") {
        runtime.finishUploads();
        logs.clear();

        runtime.shutdownSimulation();

        CHECK_FALSE(runtime.rendererSettingsHandle().valid());
        CHECK_FALSE(runtimeLogNames(logs, RENDERER_SETTINGS_ID));
        CHECK_FALSE(runtimeLogNames(logs, FORWARD_SHADER_ID));
    }
}

TEST_CASE("a shader the renderer settings name that does not load ends the startup load with its read error", "[runtime][load][os]") {
    const ScratchDirectory scratch{"runtimeBadRendererShader"};
    std::vector<std::byte> broken = shaderBytes(FORWARD_SHADER_ID);
    broken.resize(broken.size() - 1);
    writeClientExportWithShader(scratch, broken);
    RuntimeProbe runtime{scratch.root()};
    prepareStartupLoad(runtime);

    REQUIRE(runtime.startupLoad() == TechEngine::ReadError::Truncated);

    CHECK_FALSE(runtime.rendererSettingsHandle().valid());
}

static constexpr TechEngine::ResourceId TRIANGLE_MESH_ID = TechEngine::ResourceId(0x3E5400000000000A);
static constexpr std::string_view TRIANGLE_MESH_NAME = "project://assets/client/Triangle.temesh";

static const std::vector<TechEngine::Vec3> TRIANGLE_POSITIONS = {TechEngine::Vec3(-0.5f, -0.5f, 0.0f), TechEngine::Vec3(0.5f, -0.5f, 0.0f), TechEngine::Vec3(0.0f, 0.5f, 0.0f)};

static std::vector<std::byte> meshSceneBytes() {
    TechEngine::ComponentRegistry registry;
    registry.registerComponent<TechEngine::Hierarchy>(TechEngine::Hierarchy::tag);
    registry.registerComponent<TechEngine::Transform>(TechEngine::Transform::tag);
    registry.registerComponent<TechEngine::Name>(TechEngine::Name::tag);
    registry.registerComponent<TechEngine::MeshRenderer>(TechEngine::MeshRenderer::tag);
    TechEngine::Scene scene(registry);
    const TechEngine::Entity root = scene.createEntity();
    scene.addComponent<TechEngine::MeshRenderer>(root, TechEngine::MeshRenderer{TechEngine::AssetRef<TechEngine::Mesh>{TRIANGLE_MESH_ID, {}}});

    std::vector<std::byte> bytes;
    TechEngine::SceneAsset{STARTUP_SCENE_ID}.write(scene, bytes);
    return bytes;
}

static std::vector<std::byte> triangleMeshBytes() {
    TechEngine::Mesh mesh;
    mesh.id = TRIANGLE_MESH_ID;
    mesh.positions = TRIANGLE_POSITIONS;
    mesh.indices = {0, 1, 2};
    mesh.slots = {TechEngine::MeshSlot{"Slot 0", 0, 3, TechEngine::ResourceId{}}};
    mesh.updateSlotBounds();
    std::vector<std::byte> bytes;
    mesh.write(bytes);
    return bytes;
}

static void writeClientExportWithMesh(const ScratchDirectory& scratch, const std::span<const std::byte> scene, const std::span<const std::byte> mesh) {
    TechEngine::BootRecord record = clientBootRecord(TechEngine::Side::Common);
    record.sides.push_back({TRIANGLE_MESH_ID, TechEngine::Side::Client});
    const std::vector<std::byte> settings = rendererSettingsBytes({});
    writeCommonPack(scratch, record, scene);
    writePack(scratch, "client.tepack", {{TRIANGLE_MESH_ID, TechEngine::MESH_TYPE_TAG, TRIANGLE_MESH_NAME, mesh}, rendererSettingsEntry(settings)}, {});
}

TEST_CASE("the startup load acquires the mesh the startup scene references from the client pack", "[runtime][load][os]") {
    TechEngineTests::LogCaptureGuard logs;
    const ScratchDirectory scratch{"runtimeLoadMesh"};
    const std::vector<std::byte> scene = meshSceneBytes();
    const std::vector<std::byte> mesh = triangleMeshBytes();
    writeClientExportWithMesh(scratch, scene, mesh);
    RuntimeProbe runtime{scratch.root()};
    prepareStartupLoad(runtime);

    REQUIRE(runtime.startupLoad() == std::error_code{});

    const std::vector<TechEngine::Entity> roots = runtime.scene().getRoots();
    REQUIRE(roots.size() == 1);
    REQUIRE(runtime.scene().hasComponent<TechEngine::MeshRenderer>(roots[0]));
    const TechEngine::AssetRef<TechEngine::Mesh>& reference = runtime.scene().getComponent<TechEngine::MeshRenderer>(roots[0]).mesh;
    CHECK(reference.id == TRIANGLE_MESH_ID);
    REQUIRE(reference.handle.valid());

    SECTION("the mesh is Ready, held once, and holds the triangle") {
        TechEngine::ResourceState state = TechEngine::ResourceState::Pending;
        REQUIRE(runtime.resources().getState(reference.handle, state));
        CHECK(state == TechEngine::ResourceState::Ready);
        std::uint32_t acquires = 0;
        REQUIRE(runtime.resources().getAcquireCount(reference.handle, acquires));
        CHECK(acquires == 1);
        const TechEngine::Mesh* loaded = runtime.resources().resolve(reference.handle);
        REQUIRE(loaded != nullptr);
        CHECK(loaded->id == TRIANGLE_MESH_ID);
        CHECK(loaded->positions == TRIANGLE_POSITIONS);
        CHECK(loaded->indices == std::vector<std::uint32_t>{0, 1, 2});
    }

    SECTION("the startup log names the scene and the mesh") {
        CHECK(runtimeLogNames(logs, STARTUP_SCENE_ID));
#if TE_LOG_ACTIVE_LEVEL <= TE_LOG_LEVEL_DEBUG
        CHECK(runtimeLogNames(logs, TRIANGLE_MESH_ID));
#endif
    }

    SECTION("simulation shutdown releases both, so the cache's shutdown log names neither") {
        logs.clear();

        runtime.shutdownSimulation();

        CHECK_FALSE(runtimeLogNames(logs, STARTUP_SCENE_ID));
        CHECK_FALSE(runtimeLogNames(logs, TRIANGLE_MESH_ID));
    }
}

class RuntimeStallProbe final : public TechEngine::RuntimeApp {
public:
    using RuntimeApp::RuntimeApp;
    using RuntimeApp::simulationTicks;
    std::atomic<bool> mainEntered = false;
    std::atomic<bool> releaseMain = false;
    std::atomic<bool> inputConsumed = false;
    std::atomic<bool> mainTimedOut = false;

protected:
    void mainThreadUpdate() override {
        mainEntered.store(true);
        const auto deadline = m_clock.now() + std::chrono::seconds{5};
        while (!releaseMain.load() && m_clock.now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds{1});
        }
        if (!releaseMain.load()) {
            mainTimedOut = true;
            requestStop();
            return;
        }
        m_input.publish(TechEngine::InputEvent{.kind = TechEngine::InputKind::Focus, .pressed = true});
        m_input.publish(TechEngine::InputEvent{.kind = TechEngine::InputKind::Key, .key = TechEngine::Key::W, .pressed = true});
        RuntimeApp::mainThreadUpdate();
    }

    void publishFrame(const TechEngine::Scene& scene, const TechEngine::SimulationContext& simulation) override {
        RuntimeApp::publishFrame(scene, simulation);
        if (simulation.input.held.isHeld(TechEngine::Key::W)) {
            inputConsumed = true;
            requestStop();
        }
    }
};

TEST_CASE("runtime simulation and render progress during a main stall then consume delayed input", "[runtime][window][integration][os]") {
    const ScratchDirectory scratch{"runtimeThreadedStall"};
    writeClientExport(scratch, TechEngine::Side::Common, startupSceneBytes());
    RuntimeStallProbe runtime{scratch.root(), TechEngine::RenderBackend::Null};
    REQUIRE(runtime.simulationTicks());
    std::atomic<bool> progressed = false;
    std::jthread controller{[&] {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{10};
        while (!runtime.mainEntered.load() && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds{1});
        }
        const auto before = runtime.timingMetrics();
        if (runtime.mainEntered.load() && before.renderingActive) {
            while (std::chrono::steady_clock::now() < deadline) {
                const auto after = runtime.timingMetrics();
                if (after.renderingActive && after.simulation.tick >= before.simulation.tick + 3 && after.render.frame >= before.render.frame + 3) {
                    progressed = true;
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds{1});
            }
        }
        runtime.releaseMain = true;
        if (!progressed.load()) {
            runtime.requestStop();
        }
    }};
    const int result = runtime.run();
    controller.join();
    CHECK(result == 0);
    CHECK(progressed.load());
    CHECK(runtime.inputConsumed.load());
    CHECK_FALSE(runtime.mainTimedOut.load());
    CHECK_FALSE(runtime.timingMetrics().renderingActive);
}
