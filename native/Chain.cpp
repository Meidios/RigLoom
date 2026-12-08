#include "Chain.h"
#include <set>
namespace vstools {
Chain::Chain(bool compensate,bool instrument) : instrumentHost(instrument), compensateBypass(compensate) { formats.addDefaultFormats(); layout = serialLayout(slots); rebuild(); }

FileSearchPath Chain::roots() {
    FileSearchPath paths;
    paths.add(File::getSpecialLocation(File::globalApplicationsDirectory).getChildFile("Common Files/VST3"));
    paths.add(File(SystemStats::getEnvironmentVariable("LOCALAPPDATA", "")).getChildFile("Programs/Common/VST3"));
    auto programFiles = File::getSpecialLocation(File::globalApplicationsDirectory);
    paths.add(programFiles.getChildFile("VstPlugins"));
    paths.add(programFiles.getChildFile("Steinberg/VstPlugins"));
    StringArray extra;
    File::getSpecialLocation(File::userApplicationDataDirectory).getChildFile("Snapshot Tool/roots.txt").readLines(extra);
    for (const auto& path : extra)
        if (File::isAbsolutePath(path.trim())) paths.addIfNotAlreadyThere(File(path.trim()));
    return paths;
}

static bool isBridge(int uid, const String& format, const String& vendor) {
    // The effect and instrument keep their original class IDs across the vendor rename.
    return format == "VST3" && (uid == 483787257 || uid == 415889668)
        && (vendor == "Meidios" || vendor == "Snapshot Tools");
}

File Chain::bridgeModule() {
    const auto binary = File::getSpecialLocation(File::currentExecutableFile);
    if (binary.hasFileExtension("vst3")) {
        // A DAW can install the bundle anywhere. Resolve nested instances to the loaded copy.
        const auto contents = binary.getParentDirectory().getParentDirectory();
        const auto bundle = contents.getParentDirectory();
        const auto module=contents.getFileName().equalsIgnoreCase("Contents") && bundle.hasFileExtension("vst3") ? bundle : binary;
        return module;
    }
    for (auto folder=binary.getParentDirectory();folder!=folder.getParentDirectory();folder=folder.getParentDirectory()) {
        if (folder.hasFileExtension("vst3")) return folder;
        if (folder==binary.getParentDirectory() || folder==binary.getParentDirectory().getParentDirectory()) {
            const auto bundle=folder.getChildFile("RigLoom.vst3");
            if (bundle.exists()) return bundle;
        }
    }
    return {};
}

bool Chain::isModule(const File& file) {
    return file.hasFileExtension("vst3")
#if JUCE_PLUGINHOST_VST
        || file.hasFileExtension("dll")
#endif
        ;
}

Array<PluginDescription> Chain::inspect(const File& file) {
    bool trusted = false;
    auto paths = roots();
    for (int i = 0; i < paths.getNumPaths(); ++i) trusted |= file.isAChildOf(paths[i]);
    require(isModule(file) && (trusted || file == bridgeModule()), "Select an effect from a configured plug-in folder.");
    Array<PluginDescription> result;
    for (auto* format : formats.getFormats()) {
        if (!format->fileMightContainThisPluginType(file.getFullPathName())) continue;
        OwnedArray<PluginDescription> types;
        format->findAllTypesForFile(types, file.getFullPathName());
        for (auto* type : types) {
            // VST3 moduleinfo omits bus counts. Bridge has a fixed stereo input and output.
            if (isBridge(type->uniqueId, type->pluginFormatName, type->manufacturerName))
                { type->numInputChannels = type->isInstrument ? 0 : 2; type->numOutputChannels = 2; }
            if (type->isInstrument || type->pluginFormatName == "VST3" || type->numOutputChannels > 0)
                result.add(*type);
        }
    }
    return result;
}

void Chain::configure(AudioPluginInstance& fx, bool instrument) {
    auto layout = fx.getBusesLayout();
    for (auto& bus : layout.inputBuses) bus = AudioChannelSet::disabled();
    for (auto& bus : layout.outputBuses) bus = AudioChannelSet::disabled();
    require(!layout.outputBuses.isEmpty(), "Plug-in needs an audio output.");
    if (!instrument && !layout.inputBuses.isEmpty()) layout.inputBuses.set(0, AudioChannelSet::stereo());
    layout.outputBuses.set(0, AudioChannelSet::stereo());
    if (!fx.setBusesLayout(layout)) {
        if (instrument) {
            if (!layout.inputBuses.isEmpty()) layout.inputBuses.set(0, AudioChannelSet::stereo());
            if (!fx.setBusesLayout(layout)) {
                layout.outputBuses.set(0, AudioChannelSet::mono());
                if (!layout.inputBuses.isEmpty()) layout.inputBuses.set(0, AudioChannelSet::disabled());
                require(fx.setBusesLayout(layout), "Instrument needs a stereo or mono main output.");
            }
        } else {
            // Some inserts have fixed auxiliary buses that cannot be disabled independently.
            auto withAux = fx.getBusesLayout();
            if (!withAux.inputBuses.isEmpty()) withAux.inputBuses.set(0, AudioChannelSet::stereo());
            withAux.outputBuses.set(0, AudioChannelSet::stereo());
            require(fx.setBusesLayout(withAux), "Effect does not support a stereo insert.");
        }
    }
    fx.setRateAndBufferSizeDetails(sampleRate, blockSize);
    if (active) fx.prepareToPlay(sampleRate, blockSize);
}
std::unique_ptr<Slot> Chain::instantiate(const PluginDescription& type) {
    String error;
    auto fx = formats.createPluginInstance(type, sampleRate, blockSize, error);
    require(fx != nullptr, type.name + ": " + error);
    auto resolved = type;
    resolved.isInstrument |= fx->getTotalNumInputChannels() == 0 && fx->acceptsMidi();
    configure(*fx, resolved.isInstrument);
    return std::make_unique<Slot>(Slot{resolved, std::move(fx), false});
}
// A legacy or newly created patch can still be showing OUT at its automatic layout position.
static void preserveOutputPosition(var& model, const var& point) {
    auto* positions = model["positions"].getDynamicObject();
    if (point.isObject() && !positions->hasProperty("OUT")) positions->setProperty("OUT", point);
}
void Chain::connectInstrument(var& model,const String& target,const var& midiPosition) const {
    auto* graph=model.getDynamicObject();
    require(graph && model["positions"].isObject(),"Invalid patch layout.");
    String source="IN";
    if(instrumentHost){
        if(!model.hasProperty("mods"))graph->setProperty("mods",Array<var>{});
        auto* mods=model["mods"].getArray();
        require(mods,"Invalid component list.");
        for(const auto& mod:*mods)if(mod["kind"]==var("midi")){
            source=mod["id"].toString();
            break;
        }
        if(source=="IN"){
            source=Uuid().toString();
            mods->add(object({{"id",source},{"kind","midi"},{"name","MIDI"},{"gates",Array<var>{}},{"ccs",Array<var>{}}}));
            if(midiPosition.isObject())model["positions"].getDynamicObject()->setProperty(source,midiPosition);
        }
    }
    if(!model.hasProperty("midiLinks"))graph->setProperty("midiLinks",Array<var>{});
    require(model["midiLinks"].isArray(),"Invalid MIDI connections.");
    model["midiLinks"].getArray()->add(object({{"from",source},{"to",target}}));
}
void Chain::add(const File& file, int uid, const var& position, const var& outputPosition, const var& insertEdge, const var& midiPosition) {
    const ScopedLock edit(editLock);
    require(slots.size() < maxSlots, "Chain limit: 64 effects.");
    for (const auto& type : inspect(file)) {
        if (type.uniqueId != uid) continue;
        Slots next = slots;
        auto model = layout.clone();
        // Insert into the final cable of a simple chain. In a branched patch a new module starts unconnected.
        bool serial = JSON::toString(layout["links"]) == JSON::toString(serialLayout(slots)["links"]);
        next.push_back(instantiate(type));
        if (next.back()->type.isInstrument) {
            auto& links = *model["links"].getArray();
            if (slots.empty()) links.removeIf([](const var& e){return e["from"].toString()=="IN" && e["to"].toString()=="OUT";});
            const String downstream = insertEdge.isVoid() ? "OUT" : insertEdge["to"].toString();
            links.add(object({{"from",next.back()->id},{"to",downstream}}));
            connectInstrument(model,next.back()->id,midiPosition);
        } else if (!insertEdge.isVoid()) {
            auto& links=*model["links"].getArray();
            const auto from=insertEdge["from"].toString(),to=insertEdge["to"].toString();
            auto it=std::find_if(links.begin(),links.end(),[&](const var& edge){return edge["from"]==var(from) && edge["to"]==var(to)
                && (int)edge["fromPort"]==(int)insertEdge["fromPort"] && (int)edge["toPort"]==(int)insertEdge["toPort"];});
            require(it!=links.end(),String::fromUTF8("The audio connection has changed. Drag again."));
            auto downstream=it->clone();downstream.getDynamicObject()->setProperty("from",next.back()->id);
            auto upstream=object({{"from",from},{"to",next.back()->id}});
            if(it->hasProperty("fromPort"))upstream.getDynamicObject()->setProperty("fromPort",(*it)["fromPort"]);
            downstream.getDynamicObject()->removeProperty("fromPort");
            *it=upstream;
            links.add(downstream);
        }
        if (!position.isVoid()) {
            if(insertEdge.isVoid())preserveOutputPosition(model, outputPosition);
            model["positions"].getDynamicObject()->setProperty(next.back()->id, position);
            prepareLayout(next, model);
        } else if (!next.back()->type.isInstrument && serial && insertEdge.isVoid()) model.getDynamicObject()->setProperty("links",serialLayout(next)["links"]);
        replaceNodes(std::move(next),std::move(model));
        return;
    }
    require(false, "Effect class is unavailable.");
}
Slot& Chain::at(int index) {
    require(isPositiveAndBelow(index, (int) slots.size()), "Select a valid effect.");
    return *slots[(size_t) index];
}
std::shared_ptr<Slot> Chain::findSlot(const String& id) {
    const ScopedLock guard(editLock);
    for(const auto& slot:slots)if(slot->id==id)return slot;
    return nullptr;
}
var Chain::patch(bool captureModuleContent) const {
    const ScopedLock edit(editLock);
    auto model=layout.clone();
    if(captureModuleContent){
        const ScopedLock audio(lock);
        if(auto* mods=model["mods"].getArray())for(auto& node:*mods)plan->modulation.saveModule(node);
    }
    return model;
}
NodeClipboard Chain::copyNodes(const var& positions) {
    const ScopedLock edit(editLock);
    NodeClipboard result;
    auto* points = positions.getDynamicObject();
    require(points != nullptr, "Select effects to copy.");
    size_t bytes = 0;
    for (const auto& slot : slots) {
        if (!points->hasProperty(slot->id)) continue;
        const auto& point = points->getProperty(slot->id);
        CopiedNode node{slot->type, slot->id, {}, slot->bypass, {(int)point["x"], (int)point["y"]}};
        node.editorScale=layout["editorScales"].getProperty(slot->id,1.);
        slot->fx->getStateInformation(node.state);
        bytes += node.state.getSize();
        require(bytes <= maxState, "Copied plug-in state exceeds 64 MiB.");
        result.nodes.push_back(std::move(node));
    }
    if(auto* mods=layout["mods"].getArray())for(const auto& mod:*mods){
        auto id=mod["id"].toString();
        if(points->hasProperty(id)){
            auto definition=mod.clone();
            {const ScopedLock audio(lock);plan->modulation.saveModule(definition);}
            result.mods.add(object({{"definition",definition},{"position",points->getProperty(id).clone()}}));
        }
    }
    require(!result.nodes.empty() || !result.mods.isEmpty(), "Select nodes to copy.");
    for (const auto& link : *layout["links"].getArray())
        if (points->hasProperty(link["from"].toString()) && points->hasProperty(link["to"].toString()))
            result.links.add(link.clone());
    if(auto* links=layout["midiLinks"].getArray())for(const auto& link:*links){
        if(!points->hasProperty(link["to"].toString()))continue;
        const auto from=link["from"].toString();
        const int source=plan->modulation.find(from);
        if(from=="IN" || points->hasProperty(from) || (instrumentHost && source>=0 && plan->modulation.isMidiSource(source)))
            result.midiLinks.add(link.clone());
    }
    if(auto* routes=layout["modRoutes"].getArray())for(const auto& r:*routes)
        if(points->hasProperty(r["from"].toString()) && points->hasProperty(r["to"].toString()))result.routes.add(r.clone());
    auto bases=object({});
    {const ScopedLock guard(lock);plan->modulation.writeBases(bases);}
    if(auto* values=bases["modBases"].getArray())for(const auto& b:*values)
        if(points->hasProperty(b["node"].toString()))result.bases.add(b.clone());
    return result;
}
var Chain::pasteNodes(const NodeClipboard& clipboard, Point<int> position, const var& outputPosition) {
    const ScopedLock edit(editLock);
    require(!clipboard.nodes.empty() || !clipboard.mods.isEmpty(), "Copy nodes first.");
    require(slots.size() + clipboard.nodes.size() <= maxSlots, "Chain limit: 64 effects.");
    Point<int> origin{65536,65536};
    for (const auto& node : clipboard.nodes)
        origin = {jmin(origin.x, node.position.x), jmin(origin.y, node.position.y)};
    for(const auto& entry:clipboard.mods){
        const auto& p=entry["position"];origin={jmin(origin.x,(int)p["x"]),jmin(origin.y,(int)p["y"])};
    }
    Slots next = slots;
    auto model = layout.clone();
    StringPairArray ids;
    preserveOutputPosition(model, outputPosition);
    Array<var> added;
    for (const auto& node : clipboard.nodes) {
        auto slot = instantiate(node.type);
        if (!node.state.isEmpty()) slot->fx->setStateInformation(node.state.getData(), (int)node.state.getSize());
        slot->bypass = node.bypass;
        ids.set(node.sourceId, slot->id);
        for(const auto& b:clipboard.bases)if(b["node"].toString()==node.sourceId){
            auto& params=slot->fx->getParameters();
            for(int j=0;j<params.size();++j)if(parameterKey(*slot,j)==b["key"].toString())params[j]->setValueNotifyingHost((float)b["value"]);
        }
        added.add(slot->id);
        if(node.editorScale!=1.){
            if(!model["editorScales"].isObject())model.getDynamicObject()->setProperty("editorScales",object({}));
            model["editorScales"].getDynamicObject()->setProperty(slot->id,node.editorScale);
        }
        const auto p = position + (node.position - origin);
        model["positions"].getDynamicObject()->setProperty(slot->id, object({{"x",p.x},{"y",p.y}}));
        next.push_back(std::move(slot));
    }
    for(const auto& entry:clipboard.mods)ids.set(entry["definition"]["id"].toString(),Uuid().toString());
    if(!clipboard.mods.isEmpty() && !model["mods"].isArray())model.getDynamicObject()->setProperty("mods",Array<var>{});
    for(const auto& entry:clipboard.mods){
        auto def=entry["definition"].clone();auto id=ids[def["id"].toString()];auto* obj=def.getDynamicObject();
        obj->setProperty("id",id);
        if(def.hasProperty("listen")){
            auto source=def["listen"].toString();
            if(!ids.containsKey(source))obj->removeProperty("listenPort");
            obj->setProperty("listen",ids.getValue(source,source.isEmpty()?"":"IN"));
        }
        Array<var> gates;
        if(auto* sources=def["gates"].getArray())for(const auto& g:*sources){
            auto gate=gateSourceId(g);if(gate.startsWithChar('@'))gates.add(gate);
            else if(ids.containsKey(gate)){
                if(g.isObject()){
                    auto edge=g.clone();edge.getDynamicObject()->setProperty("from",ids[gate]);gates.add(edge);
                }else gates.add(ids[gate]);
            }
        }
        obj->setProperty("gates",gates);model["mods"].getArray()->add(def);
        const auto& p=entry["position"];
        model["positions"].getDynamicObject()->setProperty(id,object({{"x",position.x+(int)p["x"]-origin.x},{"y",position.y+(int)p["y"]-origin.y}}));
        added.add(id);
    }
    if(!clipboard.routes.isEmpty() && !model["modRoutes"].isArray())model.getDynamicObject()->setProperty("modRoutes",Array<var>{});
    for(const auto& r:clipboard.routes){
        auto link=r.clone();link.getDynamicObject()->setProperty("from",ids[r["from"].toString()]);
        link.getDynamicObject()->setProperty("to",ids[r["to"].toString()]);model["modRoutes"].getArray()->add(link);
    }
    for (const auto& original : clipboard.links){
        auto link=original.clone();link.getDynamicObject()->setProperty("from",ids[original["from"].toString()]);
        link.getDynamicObject()->setProperty("to",ids[original["to"].toString()]);model["links"].getArray()->add(link);
    }
    if (!clipboard.midiLinks.isEmpty() && !model["midiLinks"].isArray()) model.getDynamicObject()->setProperty("midiLinks",Array<var>{});
    for (const auto& original:clipboard.midiLinks){
        const auto from=original["from"].toString();
        // A separately duplicated instrument still listens to its original host MIDI source.
        if(from!="IN" && !ids.containsKey(from) && plan->modulation.find(from)<0){
            connectInstrument(model,ids[original["to"].toString()],{});
            continue;
        }
        auto link=original.clone();
        link.getDynamicObject()->setProperty("from",ids.getValue(from,from));
        link.getDynamicObject()->setProperty("to",ids[original["to"].toString()]);
        model["midiLinks"].getArray()->add(link);
    }
    prepareLayout(next, model);
    replaceNodes(std::move(next), std::move(model));
    return object({{"chain", summary()}, {"patch", patch()}, {"ids", added}});
}
void Chain::replaceNodes(Slots next, var model) {
    auto nextPlan = std::make_unique<RoutePlan>(next,model,blockSize,sampleRate,&samples,nullptr,&images);
    const ScopedLock guard(lock);
    installPlan(std::move(nextPlan),model);slots.swap(next);layout=std::move(model);
}
var Chain::captureHistoryGraph(const var& edit) {
    const ScopedLock guard(editLock);
    Array<var> order;auto removed=object({});
    const auto cmd=edit["cmd"].toString();
    const auto* ids=edit["ids"].getArray();
    const auto* retained=edit["graph"]["order"].getArray();
    for(int i=0;i<(int)slots.size();++i){
        const auto& slot=slots[i];order.add(slot->id);
        const bool removing=cmd=="remove" && (ids?ids->contains(slot->id):i==(int)edit["index"]);
        if(!removing && !(retained && !retained->contains(slot->id)))continue;
        MemoryBlock state;slot->fx->getStateInformation(state);
        removed.getDynamicObject()->setProperty(slot->id,object({{"description",slot->type.createXml()->toString()},
            {"bypass",slot->bypass},{"state",var(state)}}));
    }
    return object({{"order",order},{"removed",removed},{"patch",patch(true)}});
}
void Chain::restoreHistoryGraph(const var& graph) {
    const ScopedLock guard(editLock);
    Slots next;
    const auto* order=graph["order"].getArray();
    require(order && order->size()<=maxSlots && graph["patch"].isObject(),"Invalid history graph.");
    for(const auto& id:*order){
        auto slot=findSlot(id.toString());
        if(!slot){
            const auto& record=graph["removed"][Identifier(id.toString())];PluginDescription type;
            auto xml=parseXML(record["description"].toString());auto* data=record["state"].getBinaryData();
            require(xml && type.loadFromXml(*xml) && data,"Missing plug-in history.");
            slot=instantiate(type);slot->id=id.toString();slot->bypass=(bool)record["bypass"];
            if(data->getSize())slot->fx->setStateInformation(data->getData(),(int)data->getSize());
        }
        next.push_back(std::move(slot));
    }
    auto model=graph["patch"].clone();prepareLayout(next,model);
    Slots retired;
    for(const auto& slot:slots)if(std::find(next.begin(),next.end(),slot)==next.end())retired.push_back(slot);
    replaceNodes(std::move(next),std::move(model));
    for(const auto& slot:retired)slot->fx->releaseResources();
}

static Array<var> reconnectAudio(const Array<var>& links, const std::set<String>& removed) {
    std::map<String,std::vector<const var*>> outputs;
    std::vector<const var*> entrances;
    std::set<std::tuple<String,int,String,int>> connected;
    Array<var> next;
    for(const auto& link:links){
        const auto from=link["from"].toString(),to=link["to"].toString();
        if(removed.count(from))outputs[from].push_back(&link);
        else if(removed.count(to))entrances.push_back(&link);
        else{
            connected.emplace(from,(int)link["fromPort"],to,(int)link["toPort"]);
            next.add(link);
        }
    }
    // Walk only through removed nodes. The surviving endpoints retain their port numbers.
    for(const auto* entrance:entrances){
        const auto from=(*entrance)["from"].toString(),first=(*entrance)["to"].toString();
        const int fromPort=(*entrance)["fromPort"];
        std::vector<String> pending{first};
        std::set<String> visited{first};
        for(size_t i=0;i<pending.size();++i){
            const auto found=outputs.find(pending[i]);
            if(found==outputs.end())continue;
            for(const auto* exit:found->second){
                const auto to=(*exit)["to"].toString();
                if(removed.count(to)){
                    if(visited.insert(to).second)pending.push_back(to);
                    continue;
                }
                if(!connected.emplace(from,fromPort,to,(int)(*exit)["toPort"]).second)continue;
                auto replacement=exit->clone();
                auto* properties=replacement.getDynamicObject();
                properties->setProperty("from",from);
                if(fromPort)properties->setProperty("fromPort",fromPort);
                else properties->removeProperty("fromPort");
                next.add(std::move(replacement));
            }
        }
    }
    return next;
}

void Chain::removeNodes(const Array<var>& ids) {
    const ScopedLock edit(editLock);
    std::set<String> requested,removed,removedPlugins;
    for(const auto& id:ids)if(id.isString())requested.insert(id.toString());
    Slots next,retired;
    for(const auto& slot:slots){
        if(requested.count(slot->id)){retired.push_back(slot);removedPlugins.insert(slot->id);}
        else next.push_back(slot);
    }
    removed=removedPlugins;
    if(auto* mods=layout["mods"].getArray())for(const auto& m:*mods){
        const auto id=m["id"].toString();
        if(requested.count(id))removed.insert(id);
    }
    if(removed.empty())return;
    const auto deleted=[&](const var& id){return removed.count(id.toString())!=0;};
    auto model=layout.clone();
    model.getDynamicObject()->setProperty("links",reconnectAudio(*model["links"].getArray(),removed));
    for(auto key:{"midiLinks","modRoutes"})if(auto* edges=model[key].getArray())
        edges->removeIf([&](const var& e){return deleted(e["from"]) || deleted(e["to"]);});
    const auto deletedTarget=[&](const var& map){return deleted(map["node"]);};
    for(auto& c:*model["controls"].getArray())c["maps"].getArray()->removeIf(deletedTarget);
    if(auto* bases=model["modBases"].getArray())bases->removeIf(deletedTarget);
    for(const auto& id:removed){
        model["positions"].getDynamicObject()->removeProperty(id);
        if(auto* scales=model["editorScales"].getDynamicObject())scales->removeProperty(id);
    }
    if(auto* mirrors=model["mirrors"].getArray())for(auto& m:*mirrors)
        if(deleted(m["source"]))m.getDynamicObject()->setProperty("source","");
    if(auto* widgets=model["panelWidgets"].getArray())for(auto& item:*widgets){
        auto* properties=item.getDynamicObject();
        if(deleted(item["source"])){properties->setProperty("source","");properties->removeProperty("sourcePort");}
        if(deleted(item["node"])){properties->setProperty("node","");properties->setProperty("key","");}
    }
    if(auto* meters=model["analyzers"].getArray())for(auto& m:*meters)if(deleted(m["source"])){
        m.getDynamicObject()->setProperty("source","");
        m.getDynamicObject()->removeProperty("sourcePort");
    }
    if(auto* mods=model["mods"].getArray()){
        mods->removeIf([&](const var& m){return deleted(m["id"]);});
        for(auto& m:*mods){
            if(auto* gates=m["gates"].getArray())gates->removeIf([&](const var& edge){return deleted(gateSourceId(edge));});
            if(deleted(m["listen"])){
                const bool plugin=removedPlugins.count(m["listen"].toString())!=0;
                m.getDynamicObject()->setProperty("listen",plugin?"IN":"");
                m.getDynamicObject()->removeProperty("listenPort");
            }
        }
    }
    prepareLayout(next,model);
    replaceNodes(std::move(next),std::move(model));
    for(const auto& slot:retired)slot->fx->releaseResources();
}
void Chain::move(int from, int to) {
    const ScopedLock edit(editLock);
    at(from); at(to);
    bool serial = JSON::toString(layout["links"]) == JSON::toString(serialLayout(slots)["links"]);
    Slots next=slots;
    next.erase(next.begin()+from); next.insert(next.begin()+to,slots[from]);
    auto model=layout.clone();
    if (serial) model.getDynamicObject()->setProperty("links",serialLayout(next)["links"]);
    replaceNodes(std::move(next),std::move(model));
}
void Chain::bypass(int i, bool enabled) {
    const ScopedLock edit(editLock);
    bypassNodes({object({{"id", at(i).id}, {"value", enabled}})});
}
Array<var> Chain::bypassNodes(const Array<var>& changes) {
    const ScopedLock edit(editLock);
    std::set<String> ids;
    std::vector<std::pair<Slot*, bool>> hosted;
    Array<var> previous;
    var next;
    for (const auto& change : changes) {
        const auto id=change["id"].toString();
        require(change["id"].isString() && change["value"].isBool() && ids.insert(id).second,
                "Invalid node bypass change.");
        const auto slot=findSlot(id);
        const int module=slot ? -1 : plan->modulation.find(id);
        require(slot || module>=0, "A selected routing node is no longer available.");
        const bool bypassed=slot ? slot->bypass : (bool)layout["mods"][module]["bypass"];
        const bool enabled=(bool)change["value"];
        if (bypassed==enabled) continue;
        previous.add(object({{"id", id}, {"value", bypassed}}));
        if (slot) hosted.emplace_back(slot.get(),enabled);
        else {
            if (next.isVoid()) next=layout.clone();
            next["mods"][module].getDynamicObject()->setProperty("bypass",enabled);
        }
    }
    if (hosted.empty()) {
        if (!next.isVoid()) editPatch(std::move(next));
        return previous;
    }

    const ScopedLock guard(lock);
    for (const auto& [slot, enabled] : hosted) slot->bypass=enabled;
    try {
        if (next.isVoid()) rebuild();
        else editPatch(std::move(next));
    } catch (...) {
        for (const auto& [slot, enabled] : hosted) slot->bypass=!enabled;
        throw;
    }
    for (const auto& change : hosted) {
        auto& slot=*change.first;
        slot.resetMidi=slot.type.isInstrument || slot.fx->acceptsMidi() || slot.fx->producesMidi();
    }
    return previous;
}
var Chain::summary() {
    const ScopedLock guard(editLock);
    Array<var> result;
    for (const auto& s : slots)
        result.add(object({{"id", s->id}, {"name", s->type.name}, {"vendor", s->type.manufacturerName}, {"format", s->type.pluginFormatName}, {"bypass", s->bypass},
                           {"instrument",s->type.isInstrument},{"midiIn",s->type.isInstrument || s->fx->acceptsMidi()},{"midiOut",s->fx->producesMidi()}}));
    return result;
}
std::unique_ptr<XmlElement> Chain::snapshot(const String& title) {
    const ScopedLock guard(editLock);
    auto doc = std::make_unique<XmlElement>("VSPST");
    samples.write(*doc,layout["mods"]);
    images.write(*doc,layout["mods"]);
    const ScopedLock processing(lock);
    auto model=layout.clone();plan->modulation.writeBases(model);
    if(auto* modules=model["mods"].getArray())for(auto& module:*modules)plan->modulation.saveModule(module);
    const bool musical=layout["midiLinks"].size()>0 || std::any_of(slots.begin(),slots.end(),[](const auto& s){return s->type.isInstrument;});
    const auto* mods=layout["mods"].getArray();
    const bool hasText=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){return m["kind"].toString()=="textModulator";});
    bool usesTextSeed=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){return m["kind"].toString()=="textModulator" && (int)m.getProperty("seed",1)!=1;});
    bool usesTextChaos=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){return m["kind"].toString()=="textModulator" && (double)m["chaos"]>0.;});
    const bool hasSpectrumFollower=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){return m["kind"].toString()=="spectrumFollower";});
    const bool hasRandom=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){return m["kind"].toString()=="random";});
    const bool hasInvert=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){return m["kind"].toString()=="invert";});
    const bool mixed=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){
        const auto kind=m["kind"].toString();return kind=="audioMixer" || kind=="modMixer";
    });
    const bool utility=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){return isAudioUtility(m["kind"].toString());});
    const bool stereoUtility=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){return m["kind"].toString()=="utility";});
    const bool shaper=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){return Modulation::isShaperKind(m["kind"].toString());});
    const bool outputTrim=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){
        if(m["kind"].toString()=="modMixer")return (double)m.getProperty("outputDepth",1.)!=1.;
        for(auto key:{"outputGainDb","leftGainDb","rightGainDb","midGainDb","sideGainDb"})
            if((double)m.getProperty(key,0.)!=0.)return true;
        return false;
    });
    bool builtinMapping=false;
    bool repeatPitch=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){
        return m["kind"]==var("crystal") && (int)m["crystalRepeatPitch"]!=0;
    });
    bool usesOscPwm=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){
        return m["kind"]==var("osc") && (double)m.getProperty("pulseWidth",AnalogOscillator::defaultPulseWidth)!=AnalogOscillator::defaultPulseWidth;
    });
    bool usesOscFineTune=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){
        return m["kind"]==var("osc") && (double)m["fineTune"]!=0.;
    });
    bool usesSplitPitch=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){
        const auto kind=m["kind"].toString();
        if(!hasOscillatorPitch(kind))return false;
        const OscillatorPitch pitch(oscillatorPitchReference(m,kind));
        return (double)m.getProperty("pitchOctave",pitch.octave)!=pitch.octave
            || (double)m.getProperty("pitchCents",pitch.cents)!=pitch.cents;
    });
    bool usesTyphoonUpdate=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){
        return m["kind"]==var("typhoonUnified") || (double)m["textureWetGain"]!=0.;
    });
    if(mods)for(const auto& c:*layout["controls"].getArray())for(const auto& m:*c["maps"].getArray()){
        if(m["key"].toString()=="index")continue; // Wavetable Position is supported by older readers.
        const auto target=std::find_if(mods->begin(),mods->end(),[&](const var& mod){return mod["id"]==m["node"];});
        if(target!=mods->end()){
            builtinMapping=true;
            if(m["key"].toString()=="chaos")usesTextChaos=true;
            if(m["key"].toString()=="seed" && (*target)["kind"].toString()=="textModulator")usesTextSeed=true;
            if(m["key"]==var("fineTune"))usesOscFineTune=true;
            if(m["key"]==var("pitchOctave") || m["key"]==var("pitchCents"))usesSplitPitch=true;
            if(m["key"]==var("textureWetGain"))usesTyphoonUpdate=true;
            if(m["key"]==var("pulseWidth"))usesOscPwm=true;
            if(m["key"]==var("crystalRepeatPitch"))repeatPitch=true;
        }
    }
    const bool builtinBypass=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){return (bool)m["bypass"];});
    bool parameterModulation=false,routePolarity=false;
    if(const auto* routes=model["modRoutes"].getArray())for(const auto& r:*routes){
        routePolarity|=r.hasProperty("polarity");
        const auto key=r["key"].toString();
        if(key=="fineTune")usesOscFineTune=true;
        if(key=="pitchOctave" || key=="pitchCents")usesSplitPitch=true;
        if(key=="textureWetGain")usesTyphoonUpdate=true;
        if(key=="pulseWidth")usesOscPwm=true;
        if(key=="crystalRepeatPitch")repeatPitch=true;
        if(parameterModulation || key=="index" || key=="input" || key=="mix")continue;
        if(mods && std::any_of(mods->begin(),mods->end(),[&](const var& m){return m["id"]==r["to"];}))parameterModulation=true;
    }
    const bool namedGain=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){return m["kind"].toString()=="gain" && m["name"].toString()=="Gain";});
    const bool hasSampler=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){return isSamplerKind(m["kind"].toString());});
    const bool hasFilter=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){return m["kind"].toString()=="filter";});
    const bool hasPhaseDispersion=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){return m["kind"]==var("phaseDispersion");});
    const bool hasScanner=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){return m["kind"].toString()=="scanner";});
    const bool hasScanner8=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){return m["kind"].toString()=="scanner8";});
    const bool hasAltWarper=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){return m["kind"].toString()=="altWarper";});
    const bool hasOsc=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){return m["kind"].toString()=="osc";});
    const bool hasMacroOsc=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){return m["kind"]==var("macroOscillator");});
    const bool hasOperator=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){return m["kind"]==var("operatorFm");});
    const bool hasImageScanner=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){return m["kind"]==var("imageScanner");});
    const bool extendedTiming=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){
        return (double)m["beats"]<0 || (double)m["clockBeats"]<0 || (double)m["division"]<0 ||
            (double)m["division"]>1 || (int)m["arpRate"]>20 || (int)m["arpInterval"]>12;
    });
    const bool hasArpeggiator=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){return m["kind"]==var("arpeggiator");});
    const bool hasMidiSource=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){return m["kind"]==var("midi");});
    const bool hasTriggerPulse=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){
        return m["kind"]==var("trigger") && m["outputMode"]==var("trigger");
    });
    const bool hasLimiter=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){return m["kind"]==var("limiter");});
    const bool hasClassicEffects=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){
        const auto* type=patchModuleType(m["kind"].toString());
        return type && type->kind>=PatchModuleKind::ott;
    });
    const bool hasNewAudioEffects=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){
        const auto* type=patchModuleType(m["kind"].toString());
        return type && type->kind>=PatchModuleKind::clouds;
    });
    const bool hasPatchModule=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){return patchModuleType(m["kind"].toString())!=nullptr;});
    const bool expandedModuleRouting=mods && std::any_of(mods->begin(),mods->end(),[&](const var& m){
        const auto* type=patchModuleType(m["kind"].toString());
        if(!type)return false;
        if(type->kind==PatchModuleKind::band && m["gates"].size()>0)return true;
        if(type->monoInputs.size())
            for(const auto& link:*model["links"].getArray())
                if(link["to"]==m["id"] && (int)link["toPort"]>0)return true;
        const auto* midi=model["midiLinks"].getArray();
        return type->midiOutputs.size() && midi && std::any_of(midi->begin(),midi->end(),
            [&](const var& link){return link["from"]==m["id"];});
    });
    const bool hasSaturator=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){return m["kind"].toString()=="saturator";});
    const bool hasEQ=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){return m["kind"].toString()=="eq";});
    const bool hasReverb=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){return m["kind"].toString()=="reverb";});
    const bool hasDelay=mods && std::any_of(mods->begin(),mods->end(),[](const var& m){return m["kind"].toString()=="delay";});
    bool extendedSampler=hasSampler && std::any_of(mods->begin(),mods->end(),[](const var& m){
        return isSamplerKind(m["kind"].toString()) && (m["loopStyle"].toString()=="pingpong" || (bool)m["invertPolarity"]
            || (double)m["loopCrossfade"]>0 || (double)m.getProperty("keyTrack",1.)!=1. || (double)m.getProperty("velocityAmount",1.)!=1.);
    });
    if(hasSampler){
        const auto mapped=[](const var& list){
            const auto* items=list.getArray();
            return items && std::any_of(items->begin(),items->end(),[](const var& item){
                const auto key=item["key"].toString();return key=="keyTrack" || key=="velocityAmount" || key=="loopCrossfade";
            });
        };
        extendedSampler|=mapped(model["modRoutes"]);
        for(const auto& control:*model["controls"].getArray())extendedSampler|=mapped(control["maps"]);
    }
    bool newPanel=model["panelWidgets"].size()>0;
    if(auto* widgets=model["panelWidgets"].getArray())for(const auto& widget:*widgets){
        if(widget["kind"]==var("parameterReadout") && widget["key"]==var("pulseWidth"))usesOscPwm=true;
        if(widget["key"]==var("crystalRepeatPitch"))repeatPitch=true;
    }
    if(auto* analyzers=model["analyzers"].getArray())for(const auto& item:*analyzers)newPanel|=item["kind"].toString()=="correlation";
    const bool newMix=(bool)model["dryCompensation"] || (mods && std::any_of(mods->begin(),mods->end(),[](const var& m){
        const auto kind=m["kind"].toString();
        return (kind=="delay" || kind=="reverb") && m["mixCurve"].toString()=="equalPower";
    }));
    const auto switchedInputs=[](const var& routes){
        if(auto* items=routes.getArray())for(const auto& route:*items)
            if((bool)route["solo"] || (bool)route["mute"])return true;
        return false;
    };
    const bool mixerSwitches=switchedInputs(model["links"]) || switchedInputs(model["modRoutes"]);
    bool powerMapping=false;
    for(int i=0;i<(int)slots.size()+1+plan->modulation.size();++i)powerMapping|=plan->modulation.hasPower(i);
    doc->setAttribute("version",routePolarity?55:hasScanner8?54:usesTyphoonUpdate?53:usesSplitPitch?52:hasLimiter?51:hasClassicEffects?50:hasNewAudioEffects?49:powerMapping?48:mixerSwitches?47:extendedTiming?46:hasArpeggiator?45:hasMidiSource?44:hasTriggerPulse?43:expandedModuleRouting?42:repeatPitch?41:hasImageScanner?40:hasPatchModule?39:hasOperator?38:hasMacroOsc?37:hasPhaseDispersion?36:newMix?35:usesOscPwm?34:newPanel?33:usesOscFineTune?32:hasOsc?31:hasAltWarper?30:hasScanner?29:hasSaturator?28:hasEQ?27:hasReverb?26:hasDelay?25:hasFilter?24:extendedSampler?22:hasSampler?21:parameterModulation || namedGain?20:usesTextSeed?19:usesTextChaos?18:layout["mirrors"].size()>0?17:hasText?16:hasSpectrumFollower?15:hasRandom?14:hasInvert?13:builtinBypass?12:builtinMapping?11:outputTrim?10:plan->usesShaperAudio?9:stereoUtility?8:shaper?7:utility?6:mixed?5:musical?4:plan->modulation.size()>0 || plan->modulation.tempo!=120?3:2);
    doc->createNewChildElement("Patch")->addTextElement(JSON::toString(model,true));
    doc->setAttribute("name", title);
    for (const auto& slot : slots) {
        const auto& type = slot->type;
        auto* item = doc->createNewChildElement("Effect");
        item->setAttribute("id", slot->id);
        item->setAttribute("module", File(type.fileOrIdentifier).getFileName());
        item->setAttribute("uid", type.uniqueId);
        item->setAttribute("name", type.name);
        item->setAttribute("vendor", type.manufacturerName);
        item->setAttribute("format", type.pluginFormatName);
        item->setAttribute("bypass", slot->bypass);
        MemoryBlock state;
        slot->fx->getStateInformation(state);
        item->addTextElement(Base64::toBase64(state.getData(), state.getSize()));
    }
    return doc;
}
bool Chain::restore(const XmlElement& doc) {
    const ScopedLock edit(editLock);
    int version = doc.getIntAttribute("version");
    require(doc.hasTagName("VSPST") && version>=1 && version<=55, "Unsupported snapshot version.");
    const XmlElement* bank=version>=21?doc.getChildByName("Samples"):nullptr;
    const XmlElement* pictureBank=version>=40?doc.getChildByName("Images"):nullptr;
    require(doc.getNumChildElements() <= maxSlots + (version >= 2 ? 1 : 0) + (bank?1:0) + (pictureBank?1:0), "Too many effects.");
    auto paths = roots();
    Slots replacement;
    const XmlElement* patchElement = nullptr;
    StringArray ids;
    for (auto* item : doc.getChildIterator()) {
        if(item==bank || item==pictureBank)continue;
        if (item->hasTagName("Patch") && version >= 2 && !patchElement) { patchElement=item; continue; }
        require(item->hasTagName("Effect") && item->hasAttribute("uid"), "Invalid effect entry.");
        const auto module = item->getStringAttribute("module");
        require(module.isNotEmpty() && !module.containsAnyOf("\\/:*?\"<>|") && isModule(File("C:/").getChildFile(module)), "Invalid module name.");
        std::unique_ptr<Slot> slot;
        const auto uid = item->getIntAttribute("uid");
        const auto format = item->getStringAttribute("format"), vendor = item->getStringAttribute("vendor");
        const bool rigLoom = isBridge(uid, format, vendor);
        auto loadMatching = [&](const File& file) {
            for (const auto& type : inspect(file)) {
                if (type.uniqueId != uid || type.pluginFormatName != format) continue;
                if (type.manufacturerName == vendor || (rigLoom && isBridge(uid, format, type.manufacturerName))) {
                    slot = instantiate(type);
                    return;
                }
            }
        };
        const auto local = rigLoom ? bridgeModule() : File();
        if (local != File()) {
            loadMatching(local);
        } else {
            for (int i = 0; i < paths.getNumPaths() && !slot; ++i) {
                for (const auto& file : paths[i].findChildFiles(File::findFilesAndDirectories, true, module, File::FollowSymlinks::no)) {
                    loadMatching(file);
                    if (slot) break;
                }
            }
        }
        require(slot != nullptr, "Missing effect: " + item->getStringAttribute("name") + " (" + module + ")");
        MemoryOutputStream bytes;
        require(Base64::convertFromBase64(bytes, item->getAllSubText()), "Invalid effect state.");
        if (bytes.getDataSize()) slot->fx->setStateInformation(bytes.getData(), (int) bytes.getDataSize());
        if (version >= 2) {
            slot->id = item->getStringAttribute("id");
            require(slot->id.isNotEmpty() && slot->id!="IN" && slot->id!="OUT" && !ids.contains(slot->id), "Invalid node identifier.");
            ids.add(slot->id);
        }
        slot->bypass = item->getBoolAttribute("bypass");
        replacement.push_back(std::move(slot));
    }
    require(version == 1 || patchElement != nullptr, "Missing patch graph.");
    auto candidate = version == 1 ? serialLayout(replacement) : JSON::parse(patchElement->getAllSubText());
    bool renamedGain=false;
    if(version<20)if(auto* mods=candidate["mods"].getArray())for(auto& m:*mods)
        if(m["kind"].toString()=="gain" && m["name"].toString()=="Gain"){
            m.getDynamicObject()->setProperty("name","VCA");renamedGain=true;
        }
    const bool migratedRange=prepareLayout(replacement,candidate,true);
    bool released=releaseSavedTriggers(replacement,candidate);
    SampleBank imported;
    imported.read(bank,candidate["mods"]);
    ImageBank importedImages;
    importedImages.read(pictureBank,candidate["mods"]);
    auto nextPlan = std::make_unique<RoutePlan>(replacement,candidate,blockSize,sampleRate,&imported,nullptr,&importedImages);
    samples.merge(imported);
    images.merge(importedImages);
    { const ScopedLock guard(lock);installPlan(std::move(nextPlan),candidate,PlanInstall::restore);slots.swap(replacement);layout=std::move(candidate); }
    for (auto& old : replacement) old->fx->releaseResources();
    return released || migratedRange || renamedGain;
}
void Chain::prepare(double rate, int block) {
    const ScopedLock edit(editLock);
    const ScopedLock guard(lock);
    sampleRate = rate; blockSize = jmax(1, block); active = true;
    for (auto& s : slots) { s->fx->releaseResources(); configure(*s->fx,s->type.isInstrument); }
    rebuild(PlanInstall::prepare);
    resetTimeEffects();
}
void Chain::resetTimeEffects(){
    const ScopedLock guard(lock);
    dryDelay.reset();
    for(auto& stage:plan->stages)stage.powerDelay.reset();
    plan->modulation.resetSamplers();
    plan->modulation.resetMidiSources();
    for(auto& stage:plan->stages)for(auto& edge:stage.inputs){edge.delay.clear();edge.dryDelay.clear();edge.cursor=0;}
    for(int i=0;i<plan->modulation.size();++i){
        if(auto* osc=plan->modulation.audioOsc(i))osc->reset();
        if(auto* macro=plan->modulation.macroOsc(i))macro->reset();
        if(auto* op=plan->modulation.operatorSynth(i))op->reset();
        if(auto* module=plan->modulation.patchModule(i))module->reset();
        if(auto* delay=plan->modulation.delayProcessor(i))delay->reset();
        if(auto* reverb=plan->modulation.reverbProcessor(i))reverb->reset();
        if(auto* sat=plan->modulation.saturatorProcessor(i))sat->reset();
        if(auto* warper=plan->modulation.altWarperProcessor(i))warper->reset();
        if(auto* disperser=plan->modulation.phaseDispersionProcessor(i))disperser->reset();
    }
}
void Chain::release() {
    const ScopedLock edit(editLock);
    const ScopedLock guard(lock);
    for (auto& s : slots) s->fx->releaseResources();
    active = false;
}
void BypassDelay::prepare(int samples) {
    if (samples == history.getNumSamples()) return;
    require(samples <= 32 * 1024 * 1024, "Bypass latency exceeds available delay storage.");
    history.setSize(2, samples);
    reset();
}
void BypassDelay::process(AudioBuffer<float>& audio, bool bypassed) {
    // Keep dry history while wet so the first bypassed block stays aligned with DAW compensation.
    const int delay = history.getNumSamples();
    for (int offset = 0; delay > 0 && offset < audio.getNumSamples();) {
        const int count = jmin(delay - cursor, audio.getNumSamples() - offset);
        for (int ch = 0; ch < audio.getNumChannels(); ++ch) {
            auto* input = audio.getWritePointer(ch, offset);
            auto* past = history.getWritePointer(ch, cursor);
            if (bypassed) std::swap_ranges(input, input + count, past);
            else FloatVectorOperations::copy(past, input, count);
        }
        cursor = (cursor + count) % delay;
        offset += count;
    }
}
void Chain::process(AudioBuffer<float>& audio, AudioPlayHead* head, bool bypassed, MidiBuffer* events,const std::function<void(int)>& advance,int remaining) {
    ScopedNoDenormals noDenormals;
    std::optional<ScopedLock> edit;
    if(advance)edit.emplace(editLock);
    const ScopedLock guard(lock);
    if (!active) return;
    if(bypassed && advance)advance(audio.getNumSamples());
    if (compensateBypass) dryDelay.process(audio, bypassed);
    if (!events) midi.clear();
    if (!bypassed) {
        if(wasBypassed){
            plan->releaseMidi=true;
            plan->modulation.resetMidiSources();
            for(int i=0;i<plan->modulation.size();++i){
                if(auto* osc=plan->modulation.audioOsc(i))osc->reset();
                if(auto* macro=plan->modulation.macroOsc(i))macro->reset();
                if(auto* op=plan->modulation.operatorSynth(i))op->reset();
                if(auto* module=plan->modulation.patchModule(i);module && (module->type.instrument || module->type.midiEffect))module->reset();
            }
        }
        plan->render(audio,slots,events?*events:midi,head,blockSize,advance,remaining);
    } else if(events && !wasBypassed && !plan->stages.back().midiSources.empty()) {
        midi.clear();
        for(int ch=1;ch<=16;++ch){
            midi.addEvent(MidiMessage::controllerEvent(ch,64,0),0);
            midi.addEvent(MidiMessage::allNotesOff(ch),0);
        }
        midi.addEvents(*events,0,-1,0);
        events->swapWith(midi);
    }
    wasBypassed=bypassed;
}
int Chain::latency() { const ScopedLock guard(lock); return plan->latency; }
double Chain::tail(bool host) { const ScopedLock guard(lock); return plan->tailLength(slots,host); }
}
