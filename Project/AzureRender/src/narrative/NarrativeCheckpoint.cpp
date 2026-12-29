#include "NarrativeExecutor.hpp"

#include <cmath>
#include <stdexcept>

namespace azurerender::narrative {
namespace {
using Json = nlohmann::json;
void require(bool ok, const std::string& message) {
    if (!ok) throw std::invalid_argument("Invalid narrative snapshot: " + message);
}

Json target(const Destination& position) {
    return {{"node",position.node},{"input",position.input}};
}

Destination position(const Json& item, const NarrativeProgram& program) {
    require(item.is_object() && item.size() == 2 && item.at("input").is_string() &&
            !item.at("input").get_ref<const std::string&>().empty(),"entry");
    return program.entry(item.at("node").get<std::string>(),item.at("input").get<std::string>());
}

Cursor decode(const Json& row, const NarrativeProgram& program, std::size_t limit) {
    Cursor frame;
    require(row.is_object() && row.size() == 5 && row.at("payload").is_object(),"frame");
    frame.position = position(row.at("position"),program);
    const auto& line = program.instruction(frame.position.node);
    const auto& time = row.at("time");
    const auto& count = row.at("consumed");
    require(time.is_number() && std::isfinite(time.get<double>()) && time >= 0 && time <= 86400,"clock");
    require(count.is_number_integer() && count >= 0 && count <= line.cues.size(),"cue cursor");
    frame.seconds = time.get<double>();
    frame.consumed = count.get<std::size_t>();
    if (frame.consumed) {
        const auto& last = line.cues[frame.consumed-1];
        require(last.time <= frame.seconds &&
                program.catalog().at(last.action.type).execution == Execution::Invoke,"future or stage cue");
    }
    if (line.command)
        require(program.catalog().at(line.command->type).execution != Execution::Stage &&
                frame.seconds == 0,"command clock");
    const auto& prelude = row.at("prelude");
    require(prelude.is_array() && prelude.size() <= limit,"prelude");
    Destination previous;
    for (const auto& item : prelude) {
        auto key = position(item,program);
        const auto& step = program.instruction(key.node);
        require(step.command && program.catalog().at(step.command->type).execution == Execution::Stage,
                "non-stage prelude");
        require(previous.node.empty() || (previous.node == key.node && previous.input == key.input),"stage chain");
        previous = step.routes.begin()->second;
        frame.prelude.push_back(std::move(key));
    }
    require(previous.node.empty() || (frame.position.node == previous.node && frame.position.input == previous.input),
            "prelude target");
    frame.payload = row.at("payload");
    return frame;
}
} // namespace

NarrativeExecutor::Json NarrativeExecutor::save() const {
    auto stack = Json::array();
    for (const auto& frame : stack_) {
        auto prelude = Json::array();
        for (const auto& key : frame.prelude) prelude.push_back(target(key));
        stack.push_back({{"position",target(frame.position)},{"time",frame.seconds},{"consumed",frame.consumed},
                         {"payload",frame.payload},{"prelude",std::move(prelude)}});
    }
    return {{"version",1},{"program",program_->id()},{"revision",program_->revision()},
            {"board",board_.values()},{"frames",std::move(stack)},{"finished",finished_},
            {"resultType",resultType_},{"result",result_}};
}

void NarrativeExecutor::restore(const Json& checkpoint) {
    require(checkpoint.is_object() && checkpoint.size() == 8 && checkpoint.at("version").is_number_integer() &&
            checkpoint.at("version") == 1 && checkpoint.at("program") == program_->id() &&
            checkpoint.at("revision").is_number_integer() && checkpoint.at("revision") == program_->revision(),
            "incompatible program or version");
    auto candidate = board_;
    candidate.restore(checkpoint.at("board"));
    const auto& frames = checkpoint.at("frames");
    require(frames.is_array() && !frames.empty() && frames.size() <= MaxDepth,"stack");
    const auto done = checkpoint.at("finished").get<bool>();
    auto resultType = checkpoint.at("resultType").get<std::string>();
    auto result = checkpoint.at("result");
    if (resultType.empty()) require(result.is_object() && result.empty(),"missing result type");
    else program_->catalog().at(resultType).results.validate(result);
    // A callback from the pre-load timeline must never match a restored request.
    // Re-entering nodes would apply their side effects twice.
    auto serial = serial_;
    std::vector<Cursor> stack;
    for (const auto& row : frames) {
        require(serial < MaxActivation,"activation limit");
        auto frame = decode(row,*program_,MaxPrelude);
        frame.activation = ++serial;
        stack.push_back(std::move(frame));
    }
    require(!done || (stack.size() == 1 && program_->instruction(stack.back().position.node).ending),"termination");
    board_ = std::move(candidate);
    stack_.swap(stack);
    resultType_.swap(resultType);
    result_.swap(result);
    serial_ = serial;
    finished_ = done;
}
} // namespace azurerender::narrative
