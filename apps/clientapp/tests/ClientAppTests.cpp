#include <TechEngine/base/stringid/StringId.hpp>
#include <TechEngine/client/Client.hpp>
#include <TechEngine/client/render/FrameExtraction.hpp>
#include <TechEngine/client/render/FramePacket.hpp>
#include <TechEngine/client/render/RenderBackend.hpp>
#include <TechEngine/clientapp/ClientApp.hpp>
#include <TechEngine/core/SimulationContext.hpp>
#include <TechEngine/core/resources/ResourceCache.hpp>
#include <TechEngine/core/resources/ResourceHandle.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/resources/ResourceUploadRecord.hpp>
#include <TechEngine/core/serialization/BlobHeader.hpp>
#include <TechEngine/core/serialization/Writer.hpp>
#include <TechEngine/platform/input/InputBuffer.hpp>
#include <TechEngine/testing/AppTestAccess.hpp>
#include <TechEngine/testing/AssertCapture.hpp>
#include <TechEngine/testing/MemoryAssetSource.hpp>

#include <ClientAppTestAccess.hpp>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

static constexpr TechEngine::BlobKind UPLOAD_PROBE_KIND{0x50554143, 1};
static constexpr TechEngine::StringId UPLOAD_PROBE_TYPE_TAG{"Tests.UploadProbe"};
static constexpr TechEngine::ResourceId UPLOAD_PROBE_ID{0x5550000000000001};
static constexpr int MAX_PACKETS_TO_DRAIN = 16;

struct UploadProbe {
    int value = 0;
};

static std::error_code loadUploadProbe(const std::span<const std::byte>, void*, std::vector<TechEngine::ResourceId>&) {
    return {};
}

class ClientAppProbe final : public TechEngine::ClientApp {
private:
    TechEngineTests::MemoryAssetSource m_source;

public:
    using TechEngine::ClientApp::describeFrameExtraction;
    using TechEngine::ClientApp::startClient;
    using TechEngine::ClientApp::stopClient;

    ClientAppProbe() : ClientApp(TechEngine::Role::Client, "ClientApp test", TechEngine::RenderBackend::Null) {
        std::vector<std::byte> bytes;
        TechEngine::Writer writer{bytes};
        writer.writeHeader(UPLOAD_PROBE_KIND);
        m_source.addAsset(UPLOAD_PROBE_ID, std::move(bytes));
        m_resources.setSource(m_source);
        m_resources.registerLoader<UploadProbe>(UPLOAD_PROBE_KIND, UPLOAD_PROBE_TYPE_TAG, &loadUploadProbe);
        m_resources.markUploaded<UploadProbe>();
    }

    TechEngine::ResourceCache& resources() {
        return m_resources;
    }

    void publish() {
        const TechEngine::InputFrame input;
        const TechEngine::SimulationContext simulation{.input = input, .engine = m_engine};
        publishFrame(TechEngineTests::AppTestAccess::scene(*this), simulation);
    }

protected:
    void init() override {
    }
};

TEST_CASE("an empty packet pool holds no upload back, because publishFrame sends the uploads before it asks for a packet", "[clientapp][window]") {
    ClientAppProbe app;
    app.startClient();
    TechEngine::Client& client = TechEngineTests::ClientAppTestAccess::client(app);
    TechEngine::ResourceHandle<UploadProbe> handle;
    REQUIRE(app.resources().request(UPLOAD_PROBE_ID, handle) == std::error_code{});
    REQUIRE(app.resources().runLoadingPhase() == std::error_code{});

    std::vector<std::unique_ptr<TechEngine::FramePacket>> held;
    const TechEngineTests::AssertHandlerGuard asserts;
    for (int i = 0; i < MAX_PACKETS_TO_DRAIN; i++) {
        std::unique_ptr<TechEngine::FramePacket> packet = client.acquirePacket();
        if (packet == nullptr) {
            break;
        }
        held.push_back(std::move(packet));
    }
    const std::size_t checksAfterDrain = TechEngineTests::g_fired.size();

    app.publish();
    const std::size_t checksAfterPublish = TechEngineTests::g_fired.size();
    std::vector<TechEngine::ResourceUploadRecord> leftInCache;
    app.resources().takeUploads(leftInCache);

    std::vector<TechEngine::FinishedUpload> finished;
    std::vector<TechEngine::FinishedUpload> batch;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
    while (finished.empty() && std::chrono::steady_clock::now() < deadline) {
        client.takeFinishedUploads(batch);
        finished.insert(finished.end(), batch.begin(), batch.end());
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    app.resources().finishUploads(finished);
    app.resources().release(handle);
    app.resources().drainFrees();
    app.stopClient();

    CHECK_FALSE(held.empty());
    CHECK(checksAfterDrain == 1);
    CHECK(checksAfterPublish == 2);
    CHECK(leftInCache.empty());
    REQUIRE(finished.size() == 1);
    CHECK(finished.front().slot == handle.slot());
}

TEST_CASE("a client app asks for no camera path and previews none, as the runtime needs", "[clientapp][path]") {
    const ClientAppProbe app;
    TechEngine::FrameExtractionOptions options;
    app.describeFrameExtraction(options);
    CHECK_FALSE(options.extractsCameraPaths);
    CHECK_FALSE(options.preview.active);
}
