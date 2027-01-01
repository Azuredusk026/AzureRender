#include "Graph.hpp"
#include <algorithm>
#include <functional>
#include <map>
#include <set>

namespace azurerender::material_graph {
namespace {
Id number(const Json& value) {
    if (!value.is_number_integer() || value<1 || value>1000000)
        throw Failure("Identity",0,"节点编号须为 1 到 1000000 的整数。");
    return value.get<Id>();
}
Node make(Id id,const std::string& kind) {
    const auto& type = lookup(kind);
    return {id,kind,type.defaults};
}
}

Graph Graph::initial() {
    return {3,{make(1,"Constant"),make(2,"PBR")},{{1,2,"baseColor"}}};
}

Json Graph::encode() const {
    Json data{{"schemaVersion",1},{"next",next},{"nodes",Json::array()},{"links",Json::array()}};
    for (const auto& n:nodes) data["nodes"].push_back({{"id",n.id},{"kind",n.kind},{"fields",n.fields}});
    for (const auto& w:wires) data["links"].push_back({{"from",w.source},{"to",w.target},{"pin",w.pin}});
    return data;
}

Graph Graph::parse(const Json& data) {
    if (!data.is_object() || data.size()!=4 || data.at("schemaVersion")!=1 ||
        !data.at("nodes").is_array() || !data.at("links").is_array() ||
        data.at("nodes").size()>64 || data.at("links").size()>128)
        throw Failure("Format",0,"无效的材质图格式或超出预算。");
    Graph graph;
    graph.next = number(data.at("next"));
    for (const auto& row:data.at("nodes"))
        graph.nodes.push_back({number(row.at("id")),row.at("kind").get<std::string>(),row.at("fields")});
    for (const auto& row:data.at("links"))
        graph.wires.push_back({number(row.at("from")),number(row.at("to")),row.at("pin").get<std::string>()});
    graph.sequence();
    if (graph.encode()!=data) throw Failure("Format",0,"材质图包含未知字段。");
    return graph;
}

const Node& Graph::node(Id id) const {
    const auto p = std::find_if(nodes.begin(),nodes.end(),[&](const auto& n){return n.id==id;});
    if (p==nodes.end()) throw Failure("MissingNode",id,"找不到节点 "+std::to_string(id));
    return *p;
}

Id Graph::output() const {
    Id result = 0;
    for (const auto& n:nodes) if (n.type().output==Type::Surface) {
        if (result) throw Failure("Output",n.id,"材质图只需一个输出节点。");
        result = n.id;
    }
    if (!result) throw Failure("Output",0,"材质图缺少输出节点。");
    return result;
}

Id Graph::input(Id target,const std::string& pin) const {
    for (const auto& w:wires) if (w.target==target && w.pin==pin) return w.source;
    return 0;
}

std::vector<Id> Graph::sequence() const {
    if (nodes.size()>64 || wires.size()>128 || next>1000000)
        throw Failure("Budget",0,"材质图最多支持 64 个节点和 128 条连线。");
    std::map<Id,int> state;
    for (const auto& n:nodes) {
        if (!n.id || n.id>=next || !state.emplace(n.id,0).second)
            throw Failure("Identity",n.id,"节点编号重复或无效。");
        validateFields(n);
    }
    output();
    std::set<std::pair<Id,std::string>> connected;
    for (const auto& w:wires) {
        const auto& src = node(w.source);
        const auto& pins = node(w.target).type().inputs;
        const auto p = std::find_if(pins.begin(),pins.end(),[&](const auto& pin){return pin.name==w.pin;});
        if (p==pins.end() || !connected.emplace(w.target,w.pin).second)
            throw Failure("Port",w.target,"无效或重复的输入端口  "+w.pin);
        if (src.type().output!=p->type)
            throw Failure("TypeMismatch",w.target,w.pin+" 需要 "+label(p->type)+"，收到 "+label(src.type().output));
    }
    std::vector<Id> order;
    std::function<void(Id)> visit = [&](Id id) {
        auto& mark = state.at(id);
        if (mark==2) return;
        if (mark==1) throw Failure("Cycle",id,"连线在节点 "+std::to_string(id)+" 形成环路。");
        mark = 1;
        for (const auto& w:wires) if (w.target==id) visit(w.source);
        mark = 2;
        order.push_back(id);
    };
    // Also reject malformed, disconnected subgraphs before the user plugs them in.
    for (const auto& n:nodes) visit(n.id);
    return order;
}

Graph Graph::changed(const std::string& action,const Json& args) const {
    Graph copy = *this;
    auto& edges = copy.wires;
    const auto erase = [&](auto predicate) {
        edges.erase(std::remove_if(edges.begin(),edges.end(),predicate),edges.end());
    };
    if (action=="add") {
        auto n = make(copy.next++,args.at("kind").get<std::string>());
        if (args.contains("fields")) n.fields.update(args.at("fields"));
        copy.nodes.push_back(std::move(n));
    } else if (action=="remove" || action=="remove-many") {
        const auto ids=action=="remove" ? Json::array({args.at("node")}) : args.at("nodes");
        std::set<Id> removed;
        for (const auto& value:ids) {
            const auto id=number(value);
            if (node(id).type().output==Type::Surface) throw Failure("Output",id,"材质图须保留主输出节点。");
            if (!removed.insert(id).second) throw Failure("Identity",id,"节点编号重复。");
        }
        copy.nodes.erase(std::remove_if(copy.nodes.begin(),copy.nodes.end(),
            [&](const auto& n){return removed.count(n.id);}),copy.nodes.end());
        erase([&](const Wire& w){return removed.count(w.target) || removed.count(w.source);});
    } else if (action=="disconnect-many") {
        std::set<std::size_t> indices;
        for (const auto& id:args.at("edges")) {
            const auto index=id.get<std::size_t>();
            if (index>=edges.size() || !indices.insert(index).second)
                throw Failure("Port",0,"连线已变化，请重新选择。");
        }
        for (auto it=indices.rbegin();it!=indices.rend();++it)
            edges.erase(edges.begin()+static_cast<std::ptrdiff_t>(*it));
    } else if (action=="connect" || action=="disconnect") {
        const auto target = number(args.at("to"));
        const auto pin = args.at("pin").get<std::string>();
        if (action=="connect" && input(target,pin)==number(args.at("from")))
            throw Failure("Unchanged",target,"端口已经连接。");
        erase([&](const Wire& w){return w.target==target && w.pin==pin;});
        if (action=="connect") edges.push_back({number(args.at("from")),target,pin});
    } else if (action=="output") {
        const auto id = output();
        auto n = make(id,args.at("kind").get<std::string>());
        if (n.type().output!=Type::Surface) throw Failure("TypeMismatch",id,"请选择 PBR 或 StylizedToon 输出。");
        if (n.kind==node(id).kind) throw Failure("Unchanged",id,"输出类型未发生变化。");
        n.fields.at("baseColor") = node(id).fields.at("baseColor");
        for (auto& item:copy.nodes) if (item.id==id) item = n;
        erase([&](const Wire& w){return w.target==id && w.pin!="baseColor";});
    } else {
        const auto id = number(args.at("node"));
        const auto& before = node(id);
        auto it = copy.nodes.begin()+(&before-nodes.data());
        if (action=="patch") it->fields.update(args.at("fields"));
        else throw Failure("Operation",id,"未知材质图操作。");
    }
    copy.sequence();
    if (copy.encode()==encode()) throw Failure("Unchanged",0,"材质图未发生变化。");
    return copy;
}
}
