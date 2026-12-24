#pragma once

namespace TechEngine {
    struct ComponentTypeRecord;
    struct RemovedComponent;

    // component is only read; it is not const because visitReferences takes a mutable one.
    void captureComponent(const ComponentTypeRecord& record, void* component, RemovedComponent& out);
}
