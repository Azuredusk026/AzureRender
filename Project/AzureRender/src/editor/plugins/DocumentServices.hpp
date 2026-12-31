#pragma once

#include "editor/plugins/IDirtyDocument.hpp"
#include <functional>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <typeindex>
#include <utility>
#include <vector>

namespace azurerender {
class EditorContext;
class EditService;

// Older document services expose the same dirty()/save() pair without a
// common base. Adapt only the complete pair and keep the original instance.
namespace document_detail {
template<class T, class = void> struct HasSave : std::false_type {};
template<class T> struct HasSave<T, std::void_t<decltype(std::declval<const T&>().dirty()),
                                              decltype(std::declval<T&>().save())>>
    : std::bool_constant<std::is_same_v<decltype(std::declval<const T&>().dirty()), bool> &&
                         std::is_same_v<decltype(std::declval<T&>().save()), void>> {};

template<class T> struct Adapter final : IDirtyDocument {
    explicit Adapter(T& target) : value(target) {}
    bool dirty() const override { return value.dirty(); }
    void save() override { value.save(); }
    T& value;
};
}

// A document owns the instances, a project owns their construction rules.
// Dirty checks never instantiate tools or open files in unused tabs.
class DocumentServices {
    friend class DocumentServiceRegistry;
    struct Instance {
        std::shared_ptr<void> value;
        std::string package;
        std::shared_ptr<IDirtyDocument> document;
    };
    std::map<std::type_index, Instance> instances_;
public:
    bool dirty() const;
    std::vector<std::string> dirtyPackages() const;
    void saveDirty();
};

class DocumentServiceRegistry {
public:
    template<class T>
    void add(std::function<std::shared_ptr<T>(EditorContext&, EditService&)> create) {
        if (!create || !factories_.emplace(typeid(T), Factory{package_,std::move(create)}).second)
            throw std::invalid_argument("Missing or duplicate document service factory");
    }

    template<class T>
    T& resolve(DocumentServices& owner, EditorContext& context, EditService& edits) const {
        const auto key = std::type_index(typeid(T));
        auto found = owner.instances_.find(key);
        if (found == owner.instances_.end()) {
            const auto factory = factories_.find(key);
            if (factory == factories_.end()) throw std::logic_error("Document service is not installed");
            auto value = factory->second.create(context, edits);
            if (!value) throw std::runtime_error("Document service factory returned null");
            auto& service = *static_cast<T*>(value.get());
            std::shared_ptr<IDirtyDocument> doc;
            if constexpr (std::is_base_of_v<IDirtyDocument, T>)
                doc = std::shared_ptr<IDirtyDocument>(value, &service);
            else if constexpr (document_detail::HasSave<T>::value)
                doc = std::make_shared<document_detail::Adapter<T>>(service);
            found = owner.instances_.emplace(key, DocumentServices::Instance{
                std::move(value), factory->second.package, std::move(doc)}).first;
        }
        return *static_cast<T*>(found->second.value.get());
    }

private:
    friend class EditorPlugins;
    std::string package_;
    struct Factory {
        std::string package;
        std::function<std::shared_ptr<void>(EditorContext&, EditService&)> create;
    };
    std::map<std::type_index, Factory> factories_;
};
} // namespace azurerender
