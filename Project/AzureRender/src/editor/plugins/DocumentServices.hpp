#pragma once

#include <functional>
#include <map>
#include <memory>
#include <stdexcept>
#include <typeindex>
#include <utility>

namespace azurerender {
class EditorContext;
class EditService;

// A document owns the instances, a project owns their construction rules.
// A failed factory publishes no object and may be retried after a file repair.
class DocumentServices {
    friend class DocumentServiceRegistry;
    std::map<std::type_index, std::shared_ptr<void>> instances_;
};

class DocumentServiceRegistry {
public:
    template<class T>
    void add(std::function<std::shared_ptr<T>(EditorContext&, EditService&)> create) {
        if (!create || !factories_.emplace(typeid(T), std::move(create)).second)
            throw std::invalid_argument("Missing or duplicate document service factory");
    }

    template<class T>
    T& resolve(DocumentServices& owner, EditorContext& context, EditService& edits) const {
        const auto key = std::type_index(typeid(T));
        auto found = owner.instances_.find(key);
        if (found == owner.instances_.end()) {
            const auto factory = factories_.find(key);
            if (factory == factories_.end()) throw std::logic_error("Document service is not installed");
            auto value = factory->second(context, edits);
            if (!value) throw std::runtime_error("Document service factory returned null");
            found = owner.instances_.emplace(key, std::move(value)).first;
        }
        return *static_cast<T*>(found->second.get());
    }

private:
    using Factory = std::function<std::shared_ptr<void>(EditorContext&, EditService&)>;
    std::map<std::type_index, Factory> factories_;
};
} // namespace azurerender
