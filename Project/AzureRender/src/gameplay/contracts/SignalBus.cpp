#include "SignalBus.hpp"

#include <algorithm>
#include <stdexcept>

namespace azurerender::gameplay {
namespace {
constexpr std::size_t maxTopics = 1024;
constexpr std::size_t maxSubscribers = 128;
constexpr std::size_t maxDeliveries = 512;
constexpr std::size_t maxBytes = 512 * 1024;
constexpr std::size_t maxMessage = 32 * 1024;

void check(bool valid, const std::string& error) {
    if (!valid) throw std::invalid_argument(error);
}

nlohmann::json encode(const std::string& recipient, const Signal& signal) {
    return {{"to",recipient},{"topic",signal.topic},{"source",signal.source},{"fields",signal.fields}};
}
} // namespace

void SignalBus::declare(const std::string& topic, TypedFields fields) {
    check(topics_.size() < maxTopics && identifier(topic),"Invalid signal topic " + topic);
    check(topics_.emplace(topic,Topic{std::move(fields),{}}).second,"Duplicate signal topic " + topic);
}

void SignalBus::subscribe(const std::string& topic, const std::string& subscriber) {
    auto& listeners = topics_.at(topic).subscribers;
    check(identifier(subscriber) && listeners.size() < maxSubscribers &&
          listeners.insert(subscriber).second,"Invalid or duplicate listener " + subscriber);
}

void SignalBus::unsubscribe(const std::string& topic,const std::string& subscriber) {
    auto& listeners = topics_.at(topic).subscribers;
    if (!listeners.erase(subscriber)) return;
    for (auto it = deliveries_.begin(); it != deliveries_.end();) {
        if (it->recipient == subscriber && it->signal->topic == topic) {
            bytes_ -= it->bytes;
            it = deliveries_.erase(it);
        } else ++it;
    }
}

const SignalBus::Topic& SignalBus::validate(const Signal& signal) const {
    check(identifier(signal.source),"Invalid signal source");
    const auto topic = topics_.find(signal.topic);
    check(topic != topics_.end(),"Unknown signal topic " + signal.topic);
    topic->second.fields.validate(signal.fields);
    return topic->second;
}

void SignalBus::append(Queue& rows,std::size_t& bytes,const std::string& recipient,
                       std::shared_ptr<const Signal> signal) const {
    const auto size = encode(recipient,*signal).dump().size()+1;
    if (size > maxMessage || size > maxBytes - bytes || rows.size() >= maxDeliveries)
        throw std::length_error("Signal delivery budget exceeded");
    rows.push_back({recipient,std::move(signal),size});
    bytes += size;
}

void SignalBus::publish(Signal signal) {
    if (!tryPublish(std::move(signal))) throw std::length_error("Signal bus is full");
}

bool SignalBus::tryPublish(Signal signal) {
    const auto& subscribers = validate(signal).subscribers;
    auto data = std::make_shared<const Signal>(std::move(signal));
    Queue rows;
    std::size_t bytes = 0;
    for (const auto& recipient : subscribers) append(rows,bytes,recipient,data);
    if (deliveries_.size()+rows.size() > maxDeliveries || bytes > maxBytes-bytes_) return false;
    deliveries_.splice(deliveries_.end(),rows);
    bytes_ += bytes;
    return true;
}

const Signal* SignalBus::front(const std::string& subscriber) const {
    const auto it = std::find_if(deliveries_.begin(),deliveries_.end(),
                                 [&](const Delivery& row) { return row.recipient == subscriber; });
    return it == deliveries_.end() ? nullptr : it->signal.get();
}

void SignalBus::acknowledge(const std::string& subscriber) {
    const auto it = std::find_if(deliveries_.begin(),deliveries_.end(),
                                 [&](const Delivery& row) { return row.recipient == subscriber; });
    if (it == deliveries_.end()) throw std::logic_error("No pending signal for " + subscriber);
    bytes_ -= it->bytes;
    deliveries_.erase(it);
}

SignalBus::Json SignalBus::save() const {
    auto result = Json::array();
    for (const auto& item : deliveries_) result.push_back(encode(item.recipient,*item.signal));
    return result;
}

void SignalBus::restore(const Json& value) {
    check(value.is_array() && value.size() <= maxDeliveries,"Invalid signal queue");
    Queue rows;
    std::size_t bytes = 0;
    for (const auto& item : value) {
        check(item.is_object() && item.size()==4,"Invalid signal delivery");
        const auto to = item.at("to").get<std::string>();
        auto data = std::make_shared<const Signal>(Signal{item.at("topic").get<std::string>(),
                                                         item.at("source").get<std::string>(),item.at("fields")});
        check(validate(*data).subscribers.count(to)!=0,"Missing subscription for " + to);
        append(rows,bytes,to,std::move(data));
    }
    deliveries_.swap(rows);
    bytes_ = bytes;
}
} // namespace azurerender::gameplay
