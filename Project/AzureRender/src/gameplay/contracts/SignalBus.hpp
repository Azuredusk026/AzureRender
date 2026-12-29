#pragma once

#include "TypedFields.hpp"
#include <list>
#include <map>
#include <memory>
#include <set>

namespace azurerender::gameplay {

struct Signal {
    std::string topic;
    std::string source;
    nlohmann::json fields;
};

// Single-threaded, typed mailboxes. Publishing never invokes a listener on
// the caller's stack. A subscriber acknowledges only after consuming a row.
class SignalBus final {
public:
    using Json = nlohmann::json;
    void declare(const std::string& topic, TypedFields fields);
    void subscribe(const std::string& topic,const std::string& subscriber);
    void unsubscribe(const std::string& topic,const std::string& subscriber);
    // False means this entire delivery can be retried after the inboxes
    // drain. Invalid messages and permanently oversized fan-out still throw.
    [[nodiscard]] bool tryPublish(Signal);
    void publish(Signal);
    const Signal* front(const std::string& subscriber) const;
    void acknowledge(const std::string& subscriber);
    std::size_t pending() const noexcept { return deliveries_.size(); }
    Json save() const;
    void restore(const Json&);
private:
    struct Topic {
        TypedFields fields;
        std::set<std::string> subscribers;
    };
    struct Delivery {
        std::string recipient;
        std::shared_ptr<const Signal> signal;
        std::size_t bytes;
    };
    using Queue = std::list<Delivery>;
    std::map<std::string,Topic> topics_;
    Queue deliveries_;
    std::size_t bytes_ = 0;
    const Topic& validate(const Signal&) const;
    void append(Queue&,std::size_t&,const std::string&,std::shared_ptr<const Signal>) const;
};
} // namespace azurerender::gameplay
