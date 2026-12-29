#include "Stage.hpp"

#include <cmath>
#include <stdexcept>

namespace azurerender::narrative {
namespace {
StageAction action(const CommandSchema& schema, const Invocation& call,
                   const std::string& port, double time) {
    if (schema.execution != Execution::Stage) throw std::invalid_argument("Non-stage action in prelude");
    return {schema.handler,call.parameters,schema.input(port).id,time};
}

void append(const NarrativeProgram& program, const Destination& entry, StageSample& sample) {
    const auto& step = program.instruction(entry.node);
    if (!step.command) throw std::invalid_argument("Expected a stage instruction");
    const auto& schema = program.catalog().at(step.command->type);
    sample.actions.push_back(action(schema,*step.command,entry.input,0));
}
} // namespace

void validateStage(const NarrativeProgram& program, const IStageAdapter& stage) {
    for (const auto& [id,line] : program.instructions()) {
        if (line.command) {
            const auto& schema = program.catalog().at(line.command->type);
            if (schema.execution == Execution::Stage)
                for (const auto& port : schema.inputs)
                    stage.validate(action(schema,*line.command,port.id,0));
        }
        for (const auto& cue : line.cues) {
            const auto& schema = program.catalog().at(cue.action.type);
            if (schema.execution == Execution::Stage)
                stage.validate(action(schema,cue.action,schema.inputs.front().id,cue.time));
        }
    }
}

StageSample sampleStage(const NarrativeProgram& program, const Cursor& cursor) {
    const auto& line = program.instruction(cursor.position.node);
    if (!std::isfinite(cursor.seconds) || cursor.seconds < 0 || cursor.seconds > 86400)
        throw std::invalid_argument("Invalid stage sample time");
    StageSample sample{line.id,cursor.seconds,{},cursor.activation};
    sample.actions.reserve(cursor.prelude.size()+line.cues.size());
    for (const auto& entry : cursor.prelude) append(program,entry,sample);
    if (line.command && program.catalog().at(line.command->type).execution == Execution::Stage)
        append(program,cursor.position,sample);
    for (const auto& cue : line.cues) {
        if (cue.time > cursor.seconds) break;
        const auto& schema = program.catalog().at(cue.action.type);
        if (schema.execution == Execution::Stage)
            sample.actions.push_back(action(schema,cue.action,schema.inputs.front().id,cue.time));
    }
    return sample;
}

DialoguePage dialogue(const NarrativeExecutor& player) {
    const auto& line = player.current();
    return {line.id,line.speaker,line.text,player.blackboard().values(),
            player.options(),line.command.has_value(),player.finished()};
}

void present(const NarrativeExecutor& player, IStageAdapter& stage, IPresentationSkin& skin) {
    // An immediate command can remain pending at the end of a frame's
    // work budget. Publish its prelude only once, at the next pause.
    const auto& command = player.current().command;
    if (!command || player.program().catalog().at(command->type).execution != Execution::Invoke) {
        auto sample = sampleStage(player.program(),player.cursor());
        sample.depth = player.depth();
        stage.apply(sample);
    }
    skin.show(dialogue(player));
}
} // namespace azurerender::narrative
