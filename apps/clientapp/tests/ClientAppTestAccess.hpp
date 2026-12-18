#pragma once

#include <TechEngine/client/Client.hpp>
#include <TechEngine/clientapp/ClientApp.hpp>

namespace TechEngineTests {
    class ClientAppTestAccess {
    public:
        static TechEngine::Client& client(TechEngine::ClientApp& app) {
            return app.m_client;
        }
    };
}
