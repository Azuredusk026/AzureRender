#pragma once

namespace azurerender {
// One editable resource, owned by its tab. Saving must use the same validation
// and conflict checks as the individual tool. Throw on failure and stay dirty.
class IDirtyDocument {
public:
    virtual ~IDirtyDocument() = default;
    virtual bool dirty() const = 0;
    virtual void save() = 0;
};
} // namespace azurerender
