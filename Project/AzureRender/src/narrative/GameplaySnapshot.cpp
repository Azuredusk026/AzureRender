#include "CheckpointFormat.hpp"
#include "GameplayBridge.hpp"

#include <stdexcept>

namespace azurerender::narrative {
namespace {
using Json = nlohmann::json;

void require(bool ok, const char* reason) {
    if (!ok) throw std::invalid_argument(std::string("Invalid gameplay snapshot: ") + reason);
}
} // namespace

GameplayBridge::Json GameplayBridge::save() const {
    Json work = Json::array();
    for (std::size_t i=0; i<player_.depth(); ++i) {
        const auto it = pending_.find(player_.cursor(i).activation);
        if (it == pending_.end()) continue;
        const auto& message = it->second;
        const auto request = *player_.request(i);
        Json row = {{"frame",i},{"module",message.module},{"type",request.schema.id},{"state",message.state}};
        if (message.retry) row["retry"] = true;
        if (const auto& response = message.reply)
            row["reply"] = {{"output",response->output},{"fields",response->fields},{"writes",response->writes}};
        work.push_back(std::move(row));
    }
    return {{"version",checkpoint::GameplayVersion},{"story",player_.save()},{"signals",signals_.save()},
            {"invocations",calls_.save()},{"work",std::move(work)}};
}

void GameplayBridge::restore(const Json& value) {
    require(checkpoint::gameplay(value),"version or format");
    auto candidate = player_;
    candidate.restore(value.at("story"));

    auto signals = bindings_->signals();
    auto calls = bindings_->calls();
    signals.restore(value.at("signals"));
    calls.restore(value.at("invocations"));
    for (const auto& item : value.at("signals"))
        bindings_->validateSource(item.at("topic"),item.at("source"));
    for (const auto& item : value.at("invocations"))
        candidate.program().catalog().at(item.at("topic")).input(item.at("source"));

    const auto& rows = value.at("work");
    require(rows.is_array() && rows.size() <= candidate.depth(),"pending work");
    Pending restored;
    for (const auto& row : rows) {
        const bool retry = row.contains("retry");
        require(row.is_object() && row.size()==(row.contains("reply") || retry ? 5 : 4),"pending fields");
        require(!retry || (row.at("retry").is_boolean() && row.at("retry")==true && !row.contains("reply")),
                "invalid pending retry");
        const auto& index = row.at("frame");
        require(index.is_number_integer() && index >= 0 && index < candidate.depth(),"frame index");
        const auto request = candidate.request(index.get<std::size_t>());
        require(request && request->schema.execution==Execution::Await && row.at("type")==request->schema.id,
                "handler mismatch");
        auto message = suspend(*request);
        require(row.at("module")==message.module,"module mismatch");
        bindings_->module(message.module).state.validate(row.at("state"));
        message.state = row.at("state");
        message.retry = retry;
        if (row.contains("reply")) {
            require(index.get<std::size_t>()+1 < candidate.depth(),"reply on active frame");
            const auto& reply = row.at("reply");
            require(reply.is_object() && reply.size()==3,"reply fields");
            message.reply = CommandResult{reply.at("output").get<std::string>(),reply.at("fields"),reply.at("writes")};
            bindings_->module(message.module).checkWrites(message.reply->writes);
            validate(candidate,*request,*message.reply);
        }
        require(restored.emplace(request->activation,std::move(message)).second,"repeated suspension");
    }
    for (std::size_t i=0; i<candidate.depth(); ++i) {
        const auto request = candidate.request(i);
        if (request && request->schema.execution==Execution::Await)
            require(restored.count(request->activation)!=0,"missing suspension");
        const auto& payload = candidate.cursor(i).payload;
        require(!i || !payload.empty(),"missing signal provenance");
        if (!payload.empty()) {
            require(payload.size()==3,"signal frame");
            bindings_->validatePayload(payload.at("topic"),payload.at("source"),payload.at("fields"));
        }
    }
    // The old cursor, typed values, mailboxes, replies and tickets remain
    // intact until every part of the candidate has passed validation.
    player_ = std::move(candidate);
    signals_ = std::move(signals);
    calls_ = std::move(calls);
    pending_.swap(restored);
}
} // namespace azurerender::narrative
