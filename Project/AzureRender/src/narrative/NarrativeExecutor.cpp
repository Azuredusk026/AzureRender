#include "NarrativeExecutor.hpp"
#include "NarrativeFlow.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace azurerender::narrative {
namespace {
const auto& fieldsOf(const std::shared_ptr<const NarrativeProgram>& program) {
    if (!program || !program->playable()) throw std::invalid_argument("Playback requires a complete narrative program");
    return program->fields();
}
} // namespace

NarrativeExecutor::NarrativeExecutor(std::shared_ptr<const NarrativeProgram> program, const std::string& start)
    : program_(std::move(program)), board_(fieldsOf(program_)) {
    stack_.push_back(enter(start.empty() ? program_->start() : program_->entry(start),board_,Json::object()));
    serial_ = cursor().activation;
}

Cursor NarrativeExecutor::enter(Destination target, gameplay::Blackboard& board, Json payload) const {
    if (serial_ >= MaxActivation) throw std::overflow_error("Narrative activation limit exceeded");
    Cursor frame;
    frame.activation = serial_+1;
    frame.payload = std::move(payload);
    for (;;) {
        const auto& line = program_->instruction(target.node);
        if (!line.command) {
            applyChanges(line.changes,board);
            break;
        }
        const auto& schema = program_->catalog().at(line.command->type);
        if (schema.execution != Execution::Stage) break;
        if (frame.prelude.size() == MaxStagePrelude) throw std::invalid_argument("Stage command cycle or excessive chain");
        frame.prelude.push_back(target);
        target = line.routes.at(schema.outputs.front().id);
    }
    frame.position = std::move(target);
    return frame;
}

std::size_t NarrativeExecutor::nextCue(const Cursor& at) const {
    const auto& cues = program_->instruction(at.position.node).cues;
    auto i = at.consumed;
    while (i < cues.size() && program_->catalog().at(cues[i].action.type).execution == Execution::Stage) ++i;
    return i;
}

bool NarrativeExecutor::canAdvance() const {
    if (finished_ || current().command || nextCue(cursor()) != current().cues.size()) return false;
    return current().ending || current().next.has_value() || !options().empty();
}

std::optional<Request> NarrativeExecutor::request(std::size_t frame) const {
    if (finished_) return {};
    const auto& at = cursor(frame);
    const auto& step = program_->instruction(at.position.node);
    if (step.command)
        return Request{this,program_->catalog().at(step.command->type),step.command->parameters,
                       at.position.input,{},at.activation};
    const auto i = nextCue(at);
    if (i == step.cues.size() || step.cues[i].time > at.seconds) return {};
    const auto& cue = step.cues[i];
    const auto& schema = program_->catalog().at(cue.action.type);
    return Request{this,schema,cue.action.parameters,schema.inputs.front().id,cue.id,at.activation};
}

std::vector<const Choice*> NarrativeExecutor::options() const {
    std::vector<const Choice*> result;
    if (!finished_ && !current().command)
        for (const auto& option : current().choices)
            if (matches(option.when,board_)) result.push_back(&option);
    return result;
}

void NarrativeExecutor::tick(double seconds) {
    if (!std::isfinite(seconds) || seconds < 0 || seconds > 86400)
        throw std::invalid_argument("Invalid narrative time step");
    if (!finished_ && !request()) {
        auto& time = stack_.back().seconds;
        time = std::min(time+seconds,86400.);
    }
}

void NarrativeExecutor::advance(const std::string& choice) {
    if (finished_ || request()) throw std::logic_error("The narrative is not accepting input");
    const auto& line = current();
    if (nextCue(cursor()) != line.cues.size()) throw std::logic_error("Pending gameplay cues must be drained first");
    const auto visible = options();
    const auto found = std::find_if(visible.begin(),visible.end(),[&](const Choice* c){return c->id == choice;});
    if (found == visible.end() && (!choice.empty() || !visible.empty()))
        throw std::invalid_argument("Missing or disabled narrative choice");
    if (line.ending) {
        if (stack_.size() == 1) finished_ = true;
        else stack_.pop_back();
        return;
    }
    if (!line.next && found == visible.end()) throw std::logic_error("No available narrative exit");
    auto candidate = board_;
    if (found != visible.end()) applyChanges((*found)->changes,candidate);
    auto next = enter(found != visible.end() ? (*found)->target : *line.next,candidate,cursor().payload);
    board_ = std::move(candidate);
    stack_.back() = std::move(next);
    serial_ = cursor().activation;
}

void NarrativeExecutor::complete(const Request& call, const std::string& output, Json result, const Json& patch) {
    const auto pending = request();
    if (call.owner != this || !pending || call.activation != pending->activation || call.cue != pending->cue ||
        call.input != pending->input || &call.schema != &pending->schema)
        throw std::invalid_argument("Stale narrative request");
    pending->schema.output(output);
    pending->schema.results.validate(result);
    auto candidate = board_;
    candidate.write(patch);
    if (!call.cue.empty()) stack_.back().consumed = nextCue(cursor())+1;
    else {
        auto next = enter(current().routes.at(output),candidate,cursor().payload);
        // A fire-and-forget call consumes no presentation time. Keep stage
        // actions until the next dialogue or interactive suspension.
        const auto& previous = cursor().prelude;
        if (pending->schema.execution == Execution::Invoke && !previous.empty()) {
            if (previous.size()+next.prelude.size() > MaxStagePrelude)
                throw std::logic_error("Stage prefix exceeds its compiled limit");
            next.prelude.insert(next.prelude.begin(),previous.begin(),previous.end());
        }
        stack_.back() = std::move(next);
        serial_ = cursor().activation;
        // A fire-and-forget notification after a branching command must
        // not erase the last structured result before the next line sees it.
        if (!pending->schema.results.entries().empty()) {
            resultType_ = pending->schema.id;
            result_ = std::move(result);
        }
    }
    board_ = std::move(candidate);
}

void NarrativeExecutor::interrupt(const std::string& node, Json payload, const std::string& input) {
    if (stack_.size() >= MaxDepth || !payload.is_object())
        throw std::invalid_argument("Invalid or nested narrative signal");
    auto candidate = board_;
    auto next = enter(program_->entry(node,input),candidate,std::move(payload));
    if (finished_) stack_.back() = std::move(next);
    else stack_.push_back(std::move(next));
    board_ = std::move(candidate);
    serial_ = cursor().activation;
    finished_ = false;
}
} // namespace azurerender::narrative
