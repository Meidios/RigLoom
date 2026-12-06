#include "PatchModules.h"
#include "Chain.h"

namespace vstools {
namespace {
const PatchModuleType types[] {
    {PatchModuleKind::band, "harmonicBand", "Band", {"Mix","Band A","Band B","Band C","Band D"}, {}, {},
        {"Enable A","Enable B","Enable C","Enable D"}},
    {PatchModuleKind::crystal, "crystal", "Crystal", {"Mix","Quad A","Quad B","Quad C","Quad D"}, {}, {}, {"Ping"},
        false, {"Emitter A","Emitter B"}},
    {PatchModuleKind::loom, "loom", "Loom", {"Mix","String 1","String 2","String 3","String 4","String 5","String 6","String 7","String 8"},
        {}, {}, {"Strum","Clock","Reset","String 1","String 2","String 3","String 4","String 5","String 6","String 7","String 8"}, true},
    {PatchModuleKind::cistern, "cistern", "Cistern", {"Stereo"}, {}, {}, {"Freeze"},
        false, {"Source L","Source R"}},
    {PatchModuleKind::slide, "slide", "Slide", {"Mix","Even","Odd"}, {}, {},
        {"Pick","Clock","Reset","String 1","String 2","String 3","String 4","String 5","String 6","String 7","String 8"}, true},
    {PatchModuleKind::trace, "paperTrace", "Trace", {},
        {"Value 1","Value 2","Value 3","Value 4","Offset 1","Offset 2","Offset 3","Offset 4","Ink 1","Ink 2","Ink 3","Ink 4"},
        {"Loop","Turn 1","Turn 2","Turn 3","Turn 4"}, {"Clock","Reset","Run","Reverse","Record","Bar"}},
    {PatchModuleKind::wake, "wake", "Wake", {},
        {"Pitch 1","Pitch 2","Pitch 3","Pitch 4","Score 1","Score 2","Score 3","Score 4"},
        {"Gate 1","Gate 2","Gate 3","Gate 4","Crash 1","Crash 2","Crash 3","Crash 4"},
        {"Clock","Reset","Turn 1","Turn 2","Turn 3","Turn 4"}, false, {},
        {"MIDI All","MIDI 1","MIDI 2","MIDI 3","MIDI 4"}},
    {PatchModuleKind::strata, "strata", "Strata", {"Stereo","Out"}, {"X","Y","Z"}, {"Step"}, {"Clock","Reset","Hard Sync"}, true},
    {PatchModuleKind::arpeggiator, "arpeggiator", "Arpeggiator", {}, {}, {}, {}, false, {}, {"MIDI"}, true}
};

Array<var> labels(const std::initializer_list<const char*>& values) {
    Array<var> result;
    for(const auto* name:values) result.add(name);
    return result;
}
}

std::unique_ptr<PatchModule> makeHarmonicBand(double, const var&);
std::unique_ptr<PatchModule> makeSpatialEcho(PatchModuleKind, double, const var&);
std::unique_ptr<PatchModule> makeStringVoice(PatchModuleKind, double, const var&);
std::unique_ptr<PatchModule> makeControlSequencer(PatchModuleKind, double, const var&);
std::unique_ptr<PatchModule> makeStrata(double, const var&, const PatchModule*);
std::unique_ptr<PatchModule> makeArpeggiator(double, const var&);

const PatchModuleType* patchModuleType(const String& id) {
    for(const auto& type:types) if(id==type.id) return &type;
    return nullptr;
}

var patchModuleCatalog() {
    auto result=object({});
    for(const auto& type:types){
        Array<var> inputs;
        if(type.audio.size() && !type.instrument){
            inputs.add("Stereo");
            inputs.addArray(labels(type.monoInputs));
        }
        result.getDynamicObject()->setProperty(type.id,object({{"audio",labels(type.audio)},{"values",labels(type.values)},
            {"audioInputs",inputs},{"midiOutputs",labels(type.midiOutputs)},{"midiEffect",type.midiEffect},
            {"gates",labels(type.gates)},{"triggers",labels(type.triggers)},{"instrument",type.instrument}}));
    }
    return result;
}

PatchModule::PatchModule(PatchModuleKind kind, double rate, const var& node)
    : type(types[(int)kind]), sampleRate(rate) {
    for(const auto& spec:builtinControls) if(spec.supports(type.id))
        parameters.emplace(spec.key,(double)node.getProperty(spec.key,spec.initial));
}

void PatchModule::set(std::string_view key, double value) {
    if(auto it=parameters.find(key);it!=parameters.end())it->second=value;
}

const double& PatchModule::parameter(std::string_view key) const {
    return parameters.at(key);
}

std::unique_ptr<PatchModule> makePatchModule(const PatchModuleType& type,double rate,const var& node,const PatchModule* previous) {
    switch(type.kind) {
        case PatchModuleKind::band: return makeHarmonicBand(rate,node);
        case PatchModuleKind::crystal: case PatchModuleKind::cistern: return makeSpatialEcho(type.kind,rate,node);
        case PatchModuleKind::loom: case PatchModuleKind::slide: return makeStringVoice(type.kind,rate,node);
        case PatchModuleKind::trace: case PatchModuleKind::wake: return makeControlSequencer(type.kind,rate,node);
        case PatchModuleKind::strata: return makeStrata(rate,node,previous);
        case PatchModuleKind::arpeggiator: return makeArpeggiator(rate,node);
    }
    return {};
}

var ModuleReading::asVar() const {
    Array<var> points;
    points.ensureStorageAllocated(count);
    for(int i=0;i<count;++i)points.add(data[(size_t)i]);
    return object({{"data",points},{"mode",mode},{"position",position},{"level",level}});
}
}
