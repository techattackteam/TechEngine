#pragma once

#include <TechEngine/app/App.hpp>

#include <assets/index/AssetIndex.hpp>
#include <edit/EditorCommands.hpp>
#include <edit/session/EditSession.hpp>
#include <edit/tasks/BackgroundTasks.hpp>
#include <project/Project.hpp>

namespace TechEngineTests {
    class PanelAppProbe final : public TechEngine::App {
    public:
        // Never run, so a command a panel sends is refused and logged.
        TechEngine::EditSession session;
        TechEngine::AssetIndex assets;
        TechEngine::Project project;
        TechEngine::BackgroundTasks tasks{m_jobs, [] {
                                          }};
        TechEngine::EditorCommands commands{*this, session, m_registry, m_files, m_resources, m_sceneHandle, assets, project, tasks};

        PanelAppProbe() : App(TechEngine::Role::DedicatedServer) {
        }

    protected:
        void init() override {
        }
    };
}
