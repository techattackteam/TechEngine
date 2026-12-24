#include <TechEngine/base/diagnostics/Log.hpp>
#include <TechEngine/core/scene/Scene.hpp>

#include <edit/scene/SceneEdit.hpp>
#include <edit/session/EditSession.hpp>

#include <utility>

namespace TechEngine {
    SceneEdit::SceneEdit(EditSession& session, const Scene& scene, const std::string_view command, const std::uint64_t gesture) : m_session(&session), m_scene(&scene), m_command(command) {
        m_session->beginTransaction(gesture);
    }

    SceneEdit::~SceneEdit() {
        if (!m_isCommitted) {
            m_session->rollbackTransaction();
        }
    }

    bool SceneEdit::isLive(const Entity entity) const {
        if (!entity.valid()) {
            TE_LOGGER_WARN("{0} applied with an invalid entity", m_command);
            return false;
        }
        if (!m_scene->contains(entity)) {
            TE_LOGGER_WARN("{0} applied with a dead entity", m_command);
            return false;
        }
        return true;
    }

    void SceneEdit::record(EditRecord record) {
        m_session->record(std::move(record));
        m_isChanged = true;
    }

    void SceneEdit::markChanged() {
        m_isChanged = true;
    }

    bool SceneEdit::hasChanged() const {
        return m_isChanged;
    }

    void SceneEdit::commit() {
        m_session->commitTransaction();
        m_isCommitted = true;
        if (m_isChanged) {
            m_session->recordSceneChange();
        }
    }
}
