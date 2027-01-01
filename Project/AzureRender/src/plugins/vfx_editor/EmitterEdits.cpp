#include "EmitterPreview.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPlugins.hpp"
#include "editor/commands/EditorOperationGroups.hpp"
#include "scene/SceneDescription.hpp"
#include <algorithm>

namespace azurerender::vfx_editor {
namespace {
void validateCapacity(const Emitter& e, std::size_t roots) {
    const auto slots = roots/e.atlasFrames;
    if (roots%e.atlasFrames || !slots || slots%e.sourceSlots ||
        (!e.rate && slots < std::size_t(e.count)*e.cycles*e.launches))
        throw EditRejection("Check the atlas frames, child groups and burst count against the particle pool capacity.");
}

void validateFamily(const EditorContext& c, PoolCache& cache, std::size_t slots) {
    const auto& nodes = c.scene().nodes;
    const auto& node = *c.selectedNode();
    const auto& e = *emitter(&node);
    const auto pair = [&](const SceneNode& parent, const SceneNode& child, std::size_t capacity) {
        const auto& p = *emitter(&parent);
        const auto& sub = *emitter(&child);
        if (!p.birthSource.empty() || p.displacementClip>=0 || !p.rate ||
            p.clockNode!=sub.clockNode || capacity!=std::size_t(sub.sourceSlots))
            throw EditRejection("Check the parent pool capacity, emission mode and both emitter clocks.");
        const auto world = scene::resolveNodeWorldTransforms(c.scene().renderDescription());
        for (int i=0; i<16; ++i)
            if (std::abs(world[&parent-nodes.data()][i]-world[&child-nodes.data()][i])>.0001F)
                throw EditRejection("Parent and child emitters must have the same world transform.");
    };
    if (!e.birthSource.empty()) {
        const auto found = std::find_if(nodes.begin(),nodes.end(),[&](const auto& n){ return n.id == e.birthSource; });
        if (found == nodes.end() || !emitter(&*found)) throw EditRejection("The parent emitter is missing.");
        pair(*found,node,cache.inspect(c,*found).roots/emitter(&*found)->atlasFrames);
    }
    for (const auto& other : nodes)
        if (const auto* sub=emitter(&other); sub && sub->birthSource==node.id)
            pair(node,other,slots);
}

void editablePool(const EditorContext& c) {
    if (!c.isProject() || c.scenePath().extension()!=".azurelevel")
        throw EditRejection("Open a project scene to create a particle pool.");
}

const SceneNode& selected(const EditorContext& c, const Json& args) {
    const auto* node = c.selectedNode();
    if (!node || c.selectedNodes().size()!=1 || (args.contains("node") && args.at("node")!=node->id))
        throw EditRejection("The selection changed. Select one GameObject again.");
    return *node;
}

Json defaults(const Pool& pool) {
    return {{"rate",12.F},{"lifetime",2.F},{"direction",{0,1,0}},
        {"extent",{1,.25F,.5F}},{"spread",.24F},{"speedMin",.65F},{"speedMax",1.2F},
        {"acceleration",{0,-.55F,0}},{"sizeMin",.12F},{"sizeMax",.24F},{"fadeOut",.2F},
        {"scalable",false},{"billboard",pool.geometry=="quad"},{"atlasFrames",pool.frames}};
}

void patch(EditorContext& c, Preview& preview, const Json& args, bool attach) {
    const auto& node = selected(c,args);
    auto& cache = preview.cache;
    auto fields = args.value("fields",Json::object());
    if (attach) {
        if (const auto* issue = preview.attachIssue(c)) throw EditRejection(issue);
        if (node.resourceId.empty()) {
            const Pool pool;
            auto initial = defaults(pool);
            initial.update(fields);
            fields = std::move(initial);
            replacePool(c,pool);
            c.setSelectedNodeVisible(true);
        }
    }
    const auto& info = cache.inspect(c,node);
    if (attach) c.addGameplayComponent(Emitter::kTypeId);
    if (info.recipe && attach) fields["atlasFrames"] = info.recipe->frames;
    if (!attach || !fields.empty()) c.setComponentFields(Emitter::kTypeId,fields);
    const auto& e = *emitter(c.selectedNode());
    if (info.recipe && e.atlasFrames!=info.recipe->frames)
        throw EditRejection("Set the atlas frame count in the particle pool.");
    if (fields.contains("displacementClip") && e.displacementClip>=0)
        cache.validateClip(e.displacementClip);
    validateCapacity(e,info.roots);
    validateFamily(c,cache,info.roots/e.atlasFrames);
}

Json newEmitter(EditorContext& c, const Json& args) {
    editablePool(c);
    const auto pool = Pool::parse(args.value("pool",Pool{}.encode()));
    const auto id = args.value("id",std::string());
    if (id.size()>128 || std::any_of(c.scene().nodes.begin(),c.scene().nodes.end(),
        [&](const auto& n){return n.id==id;})) throw EditRejection("Choose a unique emitter ID of up to 128 characters.");
    c.placeResource(generatePool(c,pool),id);
    c.setSelectedNodeName("Particle System");
    c.addGameplayComponent(Emitter::kTypeId);
    c.setComponentFields(Emitter::kTypeId,defaults(pool));
    return {{"node",c.selectedNode()->id},{"resource",c.selectedNode()->resourceId}};
}

Json changePool(EditorContext& c, PoolCache& cache, const Json& args) {
    editablePool(c);
    const auto& node = selected(c,args);
    if (!emitter(&node) || !node.instanceOf.empty() || !cache.inspect(c,node).recipe)
        throw EditRejection("Choose an editable particle pool outside a Prefab to edit curves.");
    if (args.contains("resource") && args.at("resource")!=node.resourceId)
        throw EditRejection("The particle pool changed. Select it again.");
    const auto pool = Pool::parse(args.at("pool"));
    c.setComponentField(Emitter::kTypeId,"atlasFrames",pool.frames);
    validateCapacity(*emitter(c.selectedNode()),pool.slots*pool.frames);
    validateFamily(c,cache,pool.slots);
    replacePool(c,pool);
    return {{"resource",c.selectedNode()->resourceId}};
}
}

void registerEdits(EditRegistry& registry, EditorSession& session) {
    using editor_commands::schema;
    const editor_commands::ParameterTypes types;
    const Json object{{"type","object"},{"additionalProperties",true}};
    auto current = [&session]() -> Preview& { return session.documentService<Preview>(); };
    registry.add({"vfx.describe",1,schema()},[current](EditorContext& c,const Json&){
        return current().describe(c,true);
    });
    registry.add({"vfx.create",1,schema({{"id",types.text},{"pool",object}}),true,true,true},newEmitter);
    registry.add({"vfx.open",1,schema({{"node",types.text}},{"node"}),false,false,true},
        [&session](EditorContext& c,const Json& args) {
            const auto id = args.at("node").get<std::string>();
            if (!c.componentData(id,Emitter::kTypeId).is_object())
                throw EditRejection("Select a GameObject with a Particle System.");
            session.selection().set({id});
            return Json{{"node",id}};
        });
    for (bool attach : {false,true}) {
        registry.add({attach ? "vfx.attach" : "vfx.patch",1,
            schema({{"node",types.text},{"fields",object}},attach ? Json::array() : Json::array({"fields"})),
            true,true,true},[attach,current](EditorContext& c,const Json& args) {
                patch(c,current(),args,attach);
                return c.componentData(c.selectedNode()->id,Emitter::kTypeId);
            });
    }
    registry.add({"vfx.pool",1,schema({{"node",types.text},{"resource",types.text},{"pool",object}},{"pool"}),
        true,true,true},[current](EditorContext& c,const Json& args) { return changePool(c,current().cache,args); });
    const Json seconds{{"type","number"},{"minimum",0},{"maximum",86400}};
    registry.add({"vfx.preview",1,schema({{"action",types.text},{"seconds",seconds}},{"action"}),false,false,true},
        [current,&session](EditorContext& c,const Json& args) {
            auto& preview = current();
            const auto action = args.at("action").get<std::string>();
            if (action=="seek" && !args.contains("seconds")) throw EditRejection("Specify a preview time in seconds.");
            preview.transport(c,action,args.value("seconds",1./60.));
            if (action!="release") session.plugins().previewModes().select("vfx-editor");
            return preview.describe(c,false);
        });
}
}
