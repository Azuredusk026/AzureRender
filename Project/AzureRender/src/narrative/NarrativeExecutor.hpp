#pragma once

#include "NarrativeProgram.hpp"

namespace azurerender::narrative {

struct Cursor {
    Destination position;
    double seconds = 0;
    std::size_t consumed = 0;
    std::uint64_t activation = 0;
    std::vector<Destination> prelude;
    nlohmann::json payload = nlohmann::json::object();
};

// Borrowed until the next mutation. Nothing in the interpreter calls into
// scripts or a stage. The owner drains requests at a controlled boundary.
class NarrativeExecutor;

struct Request {
    const NarrativeExecutor* owner;
    const CommandSchema& schema;
    const nlohmann::json& parameters;
    std::string input, cue;
    std::uint64_t activation;
};

class NarrativeExecutor final {
public:
    using Json = nlohmann::json;
    explicit NarrativeExecutor(std::shared_ptr<const NarrativeProgram> program,
                               const std::string& start = {});
    const NarrativeProgram& program() const { return *program_; }
    const Instruction& current() const { return program_->instruction(cursor().position.node); }
    const Cursor& cursor() const noexcept { return stack_.back(); }
    const Cursor& cursor(std::size_t frame) const { return stack_.at(frame); }
    bool finished() const noexcept { return finished_; }
    std::size_t depth() const noexcept { return stack_.size(); }
    gameplay::Blackboard& blackboard() noexcept { return board_; }
    const gameplay::Blackboard& blackboard() const noexcept { return board_; }
    const Json& result() const noexcept { return result_; }
    std::vector<const Choice*> options() const;
    std::optional<Request> request() const { return request(stack_.size()-1); }
    std::optional<Request> request(std::size_t frame) const;
    bool canAdvance() const;
    bool canInterrupt() const noexcept { return stack_.size()<MaxDepth; }
    void tick(double seconds);
    void advance(const std::string& choice = {});
    void complete(const Request&, const std::string& output, Json result,
                  const Json& patch = Json::object());
    void interrupt(const std::string& node, Json payload, const std::string& input = {});
    Json save() const;
    void restore(const Json& checkpoint);
private:
    static constexpr std::size_t MaxDepth = 16;
    static constexpr std::size_t MaxPrelude = 64;
    static constexpr std::uint64_t MaxActivation = 9007199254740991ull;
    std::shared_ptr<const NarrativeProgram> program_;
    gameplay::Blackboard board_;
    std::vector<Cursor> stack_;
    std::uint64_t serial_ = 0;
    bool finished_ = false;
    std::string resultType_;
    Json result_ = Json::object();
    Cursor enter(Destination target, gameplay::Blackboard& board, Json payload) const;
    std::size_t nextCue(const Cursor& at) const;
};
} // namespace azurerender::narrative
