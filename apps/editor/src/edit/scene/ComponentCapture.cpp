#include <TechEngine/core/resources/ResourceHandle.hpp>
#include <TechEngine/core/resources/ResourceId.hpp>
#include <TechEngine/core/scene/ComponentRegistry.hpp>
#include <TechEngine/core/scene/Entity.hpp>
#include <TechEngine/core/serialization/ReferenceVisitor.hpp>
#include <TechEngine/core/serialization/Writer.hpp>

#include <edit/scene/ComponentCapture.hpp>
#include <edit/session/EditRecord.hpp>

#include <vector>

namespace TechEngine {
    class EntityReferenceCollector final : public ReferenceVisitor {
    private:
        std::vector<Entity> m_references;

    public:
        const std::vector<Entity>& getReferences() const {
            return m_references;
        }

        void visitEntity(Entity& entity) override {
            m_references.push_back(entity);
        }

        void visitAsset(ResourceId&, ResourceSlotId&) override {
        }
    };

    void captureComponent(const ComponentTypeRecord& record, void* component, RemovedComponent& out) {
        out.type = record.id;
        if (record.writePayload != nullptr) {
            Writer writer{out.payload};
            record.writePayload(writer, component);
        }
        if (record.visitReferences != nullptr) {
            EntityReferenceCollector collector;
            record.visitReferences(collector, component);
            out.references = collector.getReferences();
        }
    }
}
