#include <TechEngine/app/App.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/resources/Side.hpp>
#include <TechEngine/core/scene/Scene.hpp>
#include <TechEngine/core/texture/Texture.hpp>
#include <TechEngine/platform/files/FileAccess.hpp>
#include <TechEngine/testing/AppTestAccess.hpp>
#include <TechEngine/testing/LogCapture.hpp>
#include <TechEngine/testing/ScratchDirectory.hpp>

#include <assets/import/ImageTestFiles.hpp>
#include <assets/import/TextureImporter.hpp>
#include <assets/index/AssetIndex.hpp>
#include <edit/assets/ImportSkyCommand.hpp>
#include <edit/tasks/BackgroundTasks.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

using TechEngine::AssetRecord;
using TechEngine::ImportSkyCommand;
using TechEngine::ListedEntry;
using TechEngine::ListedKind;
using TechEngineTests::AppTestAccess;
using TechEngineTests::ScratchDirectory;

static constexpr std::string_view IMPORT_ASSETS_ROOT = "project://assets";
static constexpr std::string_view SKY_SOURCE = "project://assets/client/Sky.hdr";
static constexpr std::string_view SKY_TEXTURE = "project://assets/client/Sky.tetexture";

class ImportSkyAppProbe final : public TechEngine::App {
public:
    ScratchDirectory scratch;
    TechEngine::AssetIndex index;
    TechEngine::BackgroundTasks tasks{m_jobs, [] {
                                      }};
    bool importAtStartup = false;
    std::atomic<bool> registered = false;

    explicit ImportSkyAppProbe(const std::string_view name) : App(TechEngine::Role::DedicatedServer), scratch(name) {
        m_mounts.mount("project", scratch.root());
        scratch.makeDirectory("assets/common");
        scratch.makeDirectory("assets/client");
        scratch.makeDirectory("assets/server");
    }

    const TechEngine::FileAccess& files() const {
        return m_files;
    }

    ImportSkyCommand makeImport(const std::string_view sourcePath, const std::string_view name = {}) {
        TechEngine::SkyImportRequest request;
        request.sourcePath = std::string(sourcePath);
        request.name = std::string(name);
        return ImportSkyCommand{*this, m_files, index, tasks, std::move(request)};
    }

    void waitForImports() {
        tasks.waitForAll();
    }

    std::vector<TechEngine::BackgroundTask> taskList() {
        std::vector<TechEngine::BackgroundTask> out;
        tasks.copy(out);
        return out;
    }

protected:
    void init() override {
        REQUIRE(index.build(m_files, IMPORT_ASSETS_ROOT) == std::error_code{});
    }

    std::error_code simulationStartupLoad(TechEngine::Scene& scene) override {
        if (importAtStartup) {
            makeImport(SKY_SOURCE).apply(scene);
        }
        return {};
    }

    void publishEdits(const TechEngine::Scene&) override {
        if (!index.getRecords().empty()) {
            registered.store(true);
        }
    }
};

TEST_CASE("the image import command returns before the job is done and writes the texture on a worker", "[editor][edit][import][image][os]") {
    ImportSkyAppProbe app{"importImageWritesFile"};
    app.scratch.writeFile("assets/client/Sky.hdr", TechEngineTests::gradientRadianceFile(8, 4));
    ImportSkyCommand command = app.makeImport(SKY_SOURCE);

    command.apply(AppTestAccess::scene(app));

    const std::vector<TechEngine::BackgroundTask> started = app.taskList();
    REQUIRE(started.size() == 1);
    CHECK(started[0].title == "Creating Sky");
    CHECK(started[0].batch.valid());
    app.waitForImports();
    const std::vector<TechEngine::BackgroundTask> ended = app.taskList();
    REQUIRE(ended.size() == 1);
    CHECK(ended[0].state == TechEngine::TaskState::Succeeded);
    CHECK(ended[0].fraction == 1.0f);
    CHECK_FALSE(ended[0].error);

    std::vector<std::byte> bytes;
    REQUIRE(app.files().read(SKY_TEXTURE, bytes) == std::error_code{});
    TechEngine::Texture texture;
    REQUIRE(texture.read(bytes) == std::error_code{});
    CHECK(texture.id.valid());
    CHECK(texture.format == TechEngine::TextureFormat::Rgb9E5);
    CHECK(texture.mips.size() == 4);

    SECTION("with no simulation running, the index entry is refused and the index stays as it was") {
        CHECK(app.index.getRecords().empty());
    }

    SECTION("a second create of the same source writes the next file and changes no byte of the first") {
        app.makeImport(SKY_SOURCE).apply(AppTestAccess::scene(app));
        app.waitForImports();

        std::vector<std::byte> after;
        REQUIRE(app.files().read(SKY_TEXTURE, after) == std::error_code{});
        CHECK(after == bytes);
        std::vector<std::byte> secondBytes;
        REQUIRE(app.files().read("project://assets/client/Sky_1.tetexture", secondBytes) == std::error_code{});
        TechEngine::Texture second;
        REQUIRE(second.read(secondBytes) == std::error_code{});
        CHECK(second.id != texture.id);
    }
}

TEST_CASE("a sky import with an invalid name starts no job and writes nothing", "[editor][edit][import][image][os]") {
    const TechEngineTests::LogCaptureGuard logs;
    ImportSkyAppProbe app{"importImageRefusesName"};
    app.scratch.writeFile("assets/client/Sky.hdr", TechEngineTests::gradientRadianceFile(8, 4));

    app.makeImport(SKY_SOURCE, "Skies/Dusk").apply(AppTestAccess::scene(app));

    CHECK(app.taskList().empty());
    CHECK_FALSE(std::filesystem::exists(app.scratch.root() / "assets" / "client" / "Sky.tetexture"));
    CHECK(logs.contains("cannot be named"));
}

TEST_CASE("an image import whose job fails writes nothing and registers nothing", "[editor][edit][import][image][os]") {
    ImportSkyAppProbe app{"importImageFails"};
    app.scratch.writeFile("assets/client/Sky.png", "not read");

    app.makeImport("project://assets/client/Sky.png").apply(AppTestAccess::scene(app));
    app.makeImport("project://assets/client/Missing.hdr").apply(AppTestAccess::scene(app));
    app.waitForImports();

    CHECK_FALSE(std::filesystem::exists(app.scratch.root() / "assets" / "client" / "Sky.tetexture"));
    CHECK_FALSE(std::filesystem::exists(app.scratch.root() / "assets" / "client" / "Missing.tetexture"));
    CHECK(app.index.getRecords().empty());
    const std::vector<TechEngine::BackgroundTask> ended = app.taskList();
    REQUIRE(ended.size() == 2);
    for (const TechEngine::BackgroundTask& task: ended) {
        CHECK(task.state == TechEngine::TaskState::Failed);
        CHECK(task.error);
    }
}

TEST_CASE("a finished sky create lists and indexes the texture", "[editor][edit][import][image][integration][os]") {
    ImportSkyAppProbe app{"importImageRegisters"};
    app.scratch.writeFile("assets/client/Sky.hdr", TechEngineTests::gradientRadianceFile(8, 4));
    app.importAtStartup = true;

    std::atomic<bool> timedOut = false;
    std::jthread controller{[&app, &timedOut] {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{30};
        while (!app.registered.load() && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds{1});
        }
        timedOut = !app.registered.load();
        app.requestStop();
    }};
    const int result = app.run();
    controller.join();
    app.waitForImports();

    CHECK(result == 0);
    REQUIRE_FALSE(timedOut.load());
    const std::vector<AssetRecord>& records = app.index.getRecords();
    REQUIRE(records.size() == 1);

    std::vector<std::byte> bytes;
    REQUIRE(app.files().read(SKY_TEXTURE, bytes) == std::error_code{});
    TechEngine::Texture texture;
    REQUIRE(texture.read(bytes) == std::error_code{});
    AssetRecord found;
    REQUIRE(app.index.find(texture.id, found));
    CHECK(found.typeTag == TechEngine::TEXTURE_TYPE_TAG);
    CHECK(found.side == TechEngine::Side::Client);
    CHECK(found.path == SKY_TEXTURE);

    const std::vector<ListedEntry>& listing = app.index.getListing();
    REQUIRE(listing.size() == 2);
    const auto listedTexture = std::ranges::find(listing, SKY_TEXTURE, &ListedEntry::path);
    REQUIRE(listedTexture != listing.end());
    CHECK(listedTexture->kind == ListedKind::Asset);
    CHECK(listedTexture->id == texture.id);
    const auto listedSource = std::ranges::find(listing, SKY_SOURCE, &ListedEntry::path);
    REQUIRE(listedSource != listing.end());
    CHECK(listedSource->kind == ListedKind::SkySource);
}
