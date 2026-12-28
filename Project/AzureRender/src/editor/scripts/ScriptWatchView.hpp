#pragma once

#include "runtime/IScriptRuntime.hpp"
#include "runtime/IScriptWatch.hpp"
#include <nlohmann/json.hpp>

namespace azurerender::editor_watch {

enum class Change { Current, Equal, Added, Changed, Removed, Unavailable };

// The panel and command transport visit the same ordered rows. The sampled
// frame is owned by this view. Consume it before changing the reference or
// ending playback on the owner thread.
class View {
public:
    explicit View(IScriptRuntime* runtime) {
        if (auto* watch = dynamic_cast<IScriptWatch*>(runtime)) {
            current = watch->captureWatch();
            if (watch->watchReference()) reference = &*watch->watchReference();
        }
    }

    ScriptWatchFrame current;
    const ScriptWatchFrame* reference = nullptr;

    template<class Draw>
    void visit(Draw&& draw) const {
        const auto& now = current.fields;
        if (!reference) {
            for (const auto& pair : now) draw(pair.first, &pair.second, nullptr, Change::Current);
            return;
        }
        const auto& past = reference->fields;
        auto a = now.begin(), b = past.begin();
        while (a != now.end() || b != past.end()) {
            if (b == past.end() || (a != now.end() && a->first < b->first)) {
                draw(a->first, &a->second, nullptr, reference->skipped ? Change::Unavailable : Change::Added);
                ++a;
            } else if (a == now.end() || b->first < a->first) {
                const bool incomplete = current.truncated || current.skipped;
                draw(b->first, nullptr, &b->second, incomplete ? Change::Unavailable : Change::Removed);
                ++b;
            } else {
                draw(a->first, &a->second, &b->second, a->second == b->second ? Change::Equal : Change::Changed);
                ++a;
                ++b;
            }
        }
    }
};

inline const char* typeName(const ScriptWatchValue* value) {
    constexpr const char* types[] = {"boolean", "integer", "number", "string"};
    return value ? types[value->index()] : "";
}
inline nlohmann::json jsonValue(const ScriptWatchValue* value) {
    if (!value) return nullptr;
    return std::visit([](const auto& v) -> nlohmann::json { return v; }, *value);
}

} // namespace azurerender::editor_watch
