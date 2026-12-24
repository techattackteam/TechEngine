#pragma once

#include <TechEngine/app/App.hpp>
#include <TechEngine/testing/AppTestAccess.hpp>

#include <assets/index/AssetIndex.hpp>
#include <edit/EditorCommands.hpp>
#include <edit/assets/AssetEditor.hpp>
#include <edit/session/EditSession.hpp>
#include <edit/snapshot/EditorSnapshot.hpp>
#include <edit/tasks/BackgroundTasks.hpp>
#include <project/Project.hpp>

namespace TechEngineTests {
    class PanelAppProbe final : public TechEngine::App {
    public:
        // Never run, so a command a panel sends is refused and logged, unless the test calls acceptCommands.
        TechEngine::EditSession session;
        TechEngine::AssetIndex assets;
        TechEngine::AssetEditor assetEditor{session, m_resources, assets, m_files};
        TechEngine::Project project;
        TechEngine::BackgroundTasks tasks{m_jobs, [] {
                                          }};
        TechEngine::EditorCommands commands{*this, session, m_registry, m_files, m_resources, m_sceneHandle, assets, project, tasks, assetEditor};

        PanelAppProbe() : App(TechEngine::Role::DedicatedServer) {
        }

        void acceptCommands() {
            finalizeSimulation();
            AppTestAccess::openCommands(*this);
        }

        // Applies what the panels sent and builds the snapshot the next frame would get.
        TechEngine::EditorSnapshot applyCommands() {
            AppTestAccess::applyCommands(*this);
            TechEngine::EditorSnapshot snapshot;
            session.buildSnapshot(AppTestAccess::scene(*this), m_registry, snapshot);
            return snapshot;
        }

    protected:
        void init() override {
        }
    };
}
