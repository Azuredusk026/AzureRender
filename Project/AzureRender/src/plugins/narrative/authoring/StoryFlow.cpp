#include "plugins/narrative/authoring/StoryDiagnostics.hpp"

#include <algorithm>
#include <cmath>
#include <deque>
#include <stdexcept>
#include <string_view>
#include <variant>
#include <vector>

namespace azurerender::story::diagnostics {
namespace {
// Join paths at a statement. A name can go from a constant to unknown only
// once there. This keeps the work list finite for arithmetic and jump loops.
using Value=std::variant<std::monostate,bool,double,std::string_view>;
using Facts=std::vector<Value>;
using Slots=std::map<std::string,std::size_t>;
enum class Truth { no, maybe, yes };
enum class Route { choice, advance, hotspot, command };
struct Edge {
    const Json* data;
    std::size_t target;
    Route route;
    std::string field;
};
struct Line {
    std::string id;
    std::vector<Edge> edges;
    Facts input;
    bool reached=false, queued=false;
};
const Json& optional(const Json& object, const char* field) {
    static const Json empty;
    return object.contains(field) ? object.at(field) : empty;
}

Value scalar(const Json& value) {
    if (value.is_number()) return value.get<double>();
    if (value.is_boolean()) return value.get<bool>();
    if (value.is_string()) return std::string_view(value.get_ref<const std::string&>());
    return {};
}

void assign(Facts& facts, const Slots& slots, const Json& row) {
    for (const auto& [key,expr] : optional(row,"set").items()) {
        const auto found=slots.find(key);
        if (found==slots.end()) continue;
        auto& value=facts[found->second];
        if (!expr.is_object()) { value=scalar(expr); continue; }
        const auto* before=std::get_if<double>(&value);
        if (!before || !optional(expr,"value").is_number()) { value={}; continue; }
        const auto amount=expr.at("value").get<double>();
        const auto op=expr.value("op","");
        const auto result=*before+((op=="-=" || op=="-") ? -amount : amount);
        value=std::abs(result)<=9007199254740991. ? Value(result) : Value{};
    }
}

Truth matches(const Facts& facts, const Slots& slots, const Json& row) {
    Truth result=Truth::yes;
    for (const auto& [name,expr] : optional(row,"when").items()) {
        const auto found=slots.find(name);
        if (found==slots.end() || facts[found->second].index()==0) { result=Truth::maybe; continue; }
        const auto& left=facts[found->second];
        const auto right=scalar(expr.is_object() ? optional(expr,"value") : expr);
        if (left.index()!=right.index()) { result=Truth::maybe; continue; }
        const auto op=expr.is_object() ? expr.value("op","") : "==";
        if ((op=="==" && left!=right) || (op=="!=" && left==right) ||
            (op=="<" && left>=right) || (op=="<=" && left>right) ||
            (op==">" && left<=right) || (op==">=" && left<right)) return Truth::no;
    }
    return result;
}

class Graph {
    Report& report_;
    const Json& story_;
    const Json& rows_;
    Slots nodes_, slots_;
    std::vector<Line> lines_;
    std::vector<Edge> global_;
    std::deque<std::size_t> pending_;

    void connect(std::vector<Edge>& edges, const Json& row, const std::string& id,
                 const std::string& field, Route route) {
        const char* key=route==Route::hotspot ? "node" : row.contains("link") ? "link" : "next";
        auto name=row.value(key,"");
        if (row.contains("link")) {
            const auto& links=optional(story_,"links");
            if (!links.contains(name)) {
                report_.add("error","missing-target",id,field+key,"Unknown activity '"+name+"'.");
                return;
            }
            name=links.at(name).value("resume","");
        }
        const auto found=nodes_.find(name);
        if (found==nodes_.end()) report_.add("error","missing-target",id,field+key,
            name.empty() ? "Connect this output to a node." : "Unknown node '"+name+"'.");
        else edges.push_back({&row,found->second,route,field+key});
    }

    void wire() {
        // Publish every id before looking up a single forward reference.
        for (const auto& row : rows_) {
            auto id=row.at("id").get<std::string>();
            if (!nodes_.emplace(id,lines_.size()).second)
                report_.add("error","duplicate-node",id,"id","Repeated node id.");
            lines_.push_back({std::move(id),{},{}});
        }
        for (std::size_t i=0; i<lines_.size(); ++i) {
            auto& line=lines_[i];
            const auto& row=rows_[i];
            std::size_t n=0;
            for (const auto& choice : optional(row,"choices")) {
                const auto prefix="choices["+std::to_string(n++)+"].";
                connect(line.edges,choice,line.id,prefix,Route::choice);
            }
            for (const auto& [port,target] : optional(optional(row,"command"),"routes").items())
                connect(line.edges,target,line.id,"command.routes."+port+".",Route::command);
            if (row.contains("next") || row.contains("link")) connect(line.edges,row,line.id,"",Route::advance);
        }
        for (const auto& area : optional(story_,"hotspots")) {
            const auto source=area.value("source","");
            const auto field="hotspots."+area.value("id","")+".";
            const auto index=nodes_.find(source);
            if (!source.empty() && index==nodes_.end())
                report_.add("error","missing-target","",field+"source","Unknown hotspot source '"+source+"'.");
            else connect(source.empty() ? global_ : lines_[index->second].edges,area,source,field,Route::hotspot);
        }
    }

    void join(std::size_t index, Facts facts) {
        auto& line=lines_[index];
        bool changed=!line.reached;
        if (line.reached) {
            for (std::size_t i=0; i<facts.size(); ++i) {
                if (line.input[i].index() && line.input[i]!=facts[i]) {
                    line.input[i]={};
                    changed=true;
                }
            }
        } else {
            line.reached=true;
            line.input=std::move(facts);
            ++report_.reachable;
        }
        if (changed && !line.queued) { line.queued=true; pending_.push_back(index); }
    }

    void visit(std::size_t index, bool emit) {
        const auto& line=lines_[index];
        const auto& row=rows_[index];
        Facts values=line.input;
        assign(values,slots_,row);
        // An embedded module may run between display and choice submission.
        for (const auto& name : report_.externalWrites) {
            const auto key=slots_.find(name);
            if (key!=slots_.end()) values[key->second]={};
        }
        bool forcedChoice=false, canExit=false, sureExit=false;
        const auto traverse=[&](const Edge& edge) {
            if (edge.route==Route::advance && forcedChoice) {
                if (emit) report_.add("warning","hidden-fallback",line.id,edge.field,"A choice is always available.");
                return;
            }
            const auto test=matches(values,slots_,*edge.data);
            if (test==Truth::no) {
                if (emit && edge.route==Route::choice)
                    report_.add("warning","blocked-choice",line.id,edge.field,"The condition cannot be true here.");
                return;
            }
            if (test==Truth::yes) {
                sureExit=true;
                if (edge.route==Route::choice) forcedChoice=true;
            }
            canExit=true;
            if (emit) return;
            Facts next=values;
            if (edge.route!=Route::advance) assign(next,slots_,*edge.data);
            // An external activity can return any valid value of the declared type.
            if (edge.route==Route::command || edge.data->contains("link")) std::fill(next.begin(),next.end(),Value{});
            join(edge.target,std::move(next));
        };
        for (const auto& edge : line.edges) traverse(edge);
        for (const auto& edge : global_) traverse(edge);
        if (!emit || row.value("ending",false)) return;
        if (!canExit) report_.add("warning","dead-end",line.id,"next","No exit. Connect a node or mark as ending.");
        else if (!sureExit) report_.add("note","conditional-exit",line.id,"when","All exits depend on conditions.");
    }

public:
    Graph(Report& report, const Json& story) : report_(report),story_(story),rows_(story.at("nodes")) {}

    void run() {
        if (!rows_.is_array() || rows_.empty() || rows_.size()>4096 || optional(story_,"hotspots").size()>256)
            throw std::invalid_argument("Invalid node or hotspot count.");
        report_.nodes=rows_.size();
        wire();
        const auto start=nodes_.find(story_.value("start",lines_.front().id));
        if (start==nodes_.end()) {
            report_.add("error","missing-target","","start","Unknown starting node.");
            return;
        }
        Facts initial;
        for (const auto& [name,value] : optional(story_,"variables").items()) {
            if (initial.size()>=256) break; // Other names conservatively evaluate to unknown.
            slots_.emplace(name,initial.size());
            initial.push_back(scalar(value));
        }
        join(start->second,std::move(initial));
        for (const auto& name : report_.entries) {
            const auto node=nodes_.find(name);
            if (node!=nodes_.end()) join(node->second,Facts(slots_.size()));
        }
        std::size_t budget=4*1024*1024;
        while (!pending_.empty()) {
            const auto i=pending_.front();
            pending_.pop_front();
            const auto cost=1+lines_[i].edges.size()+global_.size();
            if (cost>budget) {
                report_.add("warning","analysis-limit","","","Flow limit reached. Reachability is incomplete.");
                return; // Never turn an incomplete traversal into an unreachable diagnosis.
            }
            budget-=cost;
            lines_[i].queued=false;
            visit(i,false);
        }
        for (std::size_t i=0; i<lines_.size(); ++i) {
            if (lines_[i].reached) visit(i,true);
            else report_.add("warning","unreachable",lines_[i].id,"id","No route from any story or signal entry.");
        }
    }
};
} // namespace

void flow(Report& report, const Json& story) {
    Graph(report,story).run();
}
} // namespace azurerender::story::diagnostics
