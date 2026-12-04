#include "Chain.h"
#include "BinaryData.h"
#include "EmbeddedEditor.h"
#include "HostedStudio.h"
#include "PanelArtwork.h"
#include "RigLoomAppearance.h"
#include "ResizeBackdrop.h"
#include "PresetBrowser.h"
#include "PanelAutomation.h"
#include "PanelWindowBounds.h"
#include "PanelSnapshots.h"
#include "TextPattern.h"
#include "VectorPad.h"
using namespace vstools;

thread_local bool rigLoomInstrument=false;

class Recall final : public AudioProcessor, private Timer {
public:
    Recall() : AudioProcessor((rigLoomInstrument ? BusesProperties() : BusesProperties().withInput("Input", AudioChannelSet::stereo(), true))
                              .withOutput("Output", AudioChannelSet::stereo(), true)) {
        addParameter(bypass = new AudioParameterBool(ParameterID{"byps", 1}, "Bypass", false));
        for(size_t i=0;i<parameters.size();++i)
            addParameter(parameters[i]=new PanelParameter(static_cast<int>(i),automationPending));
        auto range=NormalisableRange<float>(0.f,10000.f,.1f);range.setSkewForCentre(500.f);
        addParameter(transition=new AudioParameterFloat(ParameterID{"snapshotTransition",1},"Snapshot Transition",range,0.f,
            AudioParameterFloatAttributes().withLabel("ms")));
    }
    ~Recall() override { stopTimer(); }
    // UI-thread state belongs to this DAW instance and outlives individual editor views.
    struct {
        std::optional<Point<int>> application, workspace, panelExtent;
        std::optional<bool> presetBrowserOpen;
        bool editing=false;
    } editorView;
    AudioProcessorParameter* getBypassParameter() const override { return bypass; }
    const String getName() const override { return instrument ? "RigLoom Instrument" : "RigLoom"; }
    bool isBusesLayoutSupported(const BusesLayout& b) const override {
        return (instrument || b.getMainInputChannelSet() == AudioChannelSet::stereo()) && b.getMainOutputChannelSet() == AudioChannelSet::stereo();
    }
    void prepareToPlay(double rate, int block) override {
        const ScopedLock g(control); renderRate=rate;blockMs=1000.*block/rate;studio->prepare(block,rate); chain.prepare(rate, block); setLatencySamples(chain.latency());
    }
    void releaseResources() override { const ScopedLock g(control); studio->release(); chain.release(); }
    void processBlock(AudioBuffer<float>& audio, MidiBuffer& midi) override {
        ScopedNoDenormals noDenormals;
        if (instrument) audio.clear();
        const bool dry=bypass->get();
        renderPerformance(audio,midi,dry);
    }
    void processBlockBypassed(AudioBuffer<float>& audio, MidiBuffer& midi) override {
        if (instrument) audio.clear();
        renderPerformance(audio,midi,true);
    }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    double getTailLengthSeconds() const override { return const_cast<Chain&>(chain).tail(); }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const String getProgramName(int) override { return {}; }
    void changeProgramName(int, const String&) override {}
    bool hasEditor() const override { return true; }
    AudioProcessorEditor* createEditor() override;

    bool apply(String source, bool fromProject, File origin = {}) {
        const ScopedLock g(control);
        try {
            require(source.getNumBytesAsUTF8() <= Chain::maxState, "Chain state exceeds 64 MiB.");
            auto doc = parseXML(source);
            require(doc != nullptr, "Invalid chain XML.");
            if (doc->hasAttribute("bridgeSource")) {
                const auto path = doc->getStringAttribute("bridgeSource");
                if (fromProject && File::isAbsolutePath(path) && path.endsWithIgnoreCase(".vspst")) origin = File(path);
                doc->removeAttribute("bridgeSource");
                source = doc->toString();
            }
            const auto slotOrder = doc->getStringAttribute("bridgeAutomationSlots");
            double ms=0.;auto bank=PanelSnapshots::read(*doc,ms);
            const bool stateChanged = chain.restore(*doc);installSnapshots(std::move(bank),ms);
            if(fromProject)snapshotsOpen=doc->getBoolAttribute("snapshotSidebarOpen");
            name = doc->getStringAttribute("name");
            bindAutomation(chain.panelControls(), slotOrder, fromProject);
            sourceFile = origin;
            presetEdited=fromProject && doc->getBoolAttribute("rigLoomPresetEdited");
            clearEditHistory();
            preview=fromProject ? JSON::parse(doc->getStringAttribute("rigLoomPreview")) : var();
            saved = stateChanged ? String() : source; controlsEdited=false;unresolvedProject=false;
            error.clear(); setLatencySamples(chain.latency()); ++generation; ++revision;
            updateHostDisplay(ChangeDetails().withParameterInfoChanged(true));return true;
        } catch (const std::exception& ex) {
            if (fromProject) { saved = source; sourceFile = origin; unresolvedProject=true;controlsEdited=false;++generation; }
            error = String::fromUTF8(ex.what()); ++revision; return false;
        }
    }
    bool loadFile(const File& file) {
        try {
            require(file.existsAsFile(), String::fromUTF8("找不到快照文件：") + file.getFullPathName());
            ZipFile zip(file);
            auto* entry = zip.getEntry("chain.xml");
            require(entry && entry->uncompressedSize > 0 && entry->uncompressedSize <= Chain::maxState, "Invalid .vspst chain entry.");
            std::unique_ptr<InputStream> input(zip.createStreamForEntry(*entry));
            require(input != nullptr, "Cannot open snapshot.");
            MemoryBlock data;
            auto size = input->readIntoMemoryBlock(data, (ssize_t) entry->uncompressedSize);
            require(size == (size_t) entry->uncompressedSize, "Incomplete chain state.");
            if (apply(String::fromUTF8((const char*) data.getData(), (int) size), false, file)) {
                updateHostDisplay(ChangeDetails().withNonParameterStateChanged(true));
                return true;
            }
        } catch (const std::exception& ex) { const ScopedLock g(control); error = String::fromUTF8(ex.what()); ++revision; }
        return false;
    }
    Result createPreset(const File& file,String& reviewedRouting){
        try{
            String xml;File origin;uint64 snapshotGeneration;
            {
                const ScopedLock guard(control);
                if(unresolvedProject)return Result::fail(error);
                const auto check=chain.exportConnections();
                if((bool)check["blocked"])return Result::fail("Connect an audio source to OUT in Edit Mode before saving.");
                if(check["issues"].size()>0){
                    const auto issues=JSON::toString(check["issues"],true);
                    if(reviewedRouting!=issues){
                        reviewedRouting=issues;
                        const auto& first=check["issues"][0];
                        return Result::fail("Unconnected "+first["port"].toString()+" on "+first["label"].toString()+". Press Save again to continue.");
                    }
                }
                snapshotGeneration=generation;origin=sourceFile;
                xml=editCommand(object({{"cmd","snapshot"},{"name",file.getFileNameWithoutExtension()}})).toString();
            }
            auto result=PresetLibrary::writeNew(file,xml,origin);
            if(result.wasOk()){
                const ScopedLock guard(control);
                if(generation==snapshotGeneration)
                    editCommand(object({{"cmd","savedFile"},{"source",file.getFullPathName()}}));
            }
            return result;
        }catch(const std::exception& ex){return Result::fail(String::fromUTF8(ex.what()));}
    }
    std::atomic<bool> automationPending{false};
    std::array<PanelParameter*,256> parameters{};
    bool controlsEdited=false,unresolvedProject=false,presetEdited=false;
    String customSlotOrder;
    void bindAutomation(const var& models,const String& savedOrder,bool project) {
        Array<var> controls;
        std::vector<int> axes;
        for(int i=0;i<models.size();++i){
            const auto& c=models[i];const bool vector=c["type"].toString()=="vector";
            controls.add(c);axes.push_back(vector?1:0);
            if(vector){controls.add(c);axes.push_back(2);}
        }
        std::map<std::pair<String,int>,int> prior;
        if(project && savedOrder.isNotEmpty()){
            const auto order = StringArray::fromTokens(savedOrder, ",", "");
            for(int slot=0;slot<jmin(order.size(),static_cast<int>(parameters.size()));++slot){
                const auto& entry=order[slot];
                if(entry.isEmpty() || !entry.containsOnly("0123456789"))continue;
                const int index=entry.getIntValue();
                if(isPositiveAndBelow(index,controls.size()))prior[{controls[index]["id"].toString(),axes[index]}]=slot;
            }
        }else if(!project){
            for(size_t i=0;i<parameters.size();++i)prior[{parameters[i]->id,parameters[i]->axis}]=static_cast<int>(i);
        }
        std::array<int,256> bindings;
        bindings.fill(-1);
        std::vector<int> remaining;
        for(int index=0;index<controls.size();++index){
            const auto& c=controls[index];
            auto it=prior.find({c["id"].toString(),axes[index]});
            if(it!=prior.end() && isPositiveAndBelow(it->second,static_cast<int>(bindings.size())) && bindings[it->second]<0)
                bindings[it->second]=index;
            else remaining.push_back(index);
        }
        auto next=remaining.begin();
        StringArray order;
        bool custom=false;
        for(size_t i=0;i<bindings.size();++i){
            if(bindings[i]<0 && next!=remaining.end())bindings[i]=*next++;
            const int index=bindings[i];
            parameters[i]->bind(index<0?var():controls[index],index<0?0:axes[index]);
            order.add(String(index));
            if(index!=(static_cast<int>(i)<controls.size()?static_cast<int>(i):-1))custom=true;
        }
        while(!order.isEmpty() && order[order.size()-1]=="-1")order.remove(order.size()-1);
        customSlotOrder=custom?order.joinIntoString(","):String();
    }
    PanelParameter* parameterFor(const String& id,int axis=0) const {
        for(auto* p:parameters)if(p->id==id && p->axis==axis)return p;
        return nullptr;
    }
    std::atomic<bool> snapshotsOpen{false};
    PanelSnapshots snapshots;
    AudioParameterFloat* transition=nullptr;
    uint64 bankVersion=0,positionVersion=0;
    struct Motion {
        Chain::RecallBinding binding;
        SnapshotValue from,to;
        PanelParameter *px,*py;
        bool enabled=true,publish=false;
        double x=0,y=0;
    };
    std::vector<Motion> motions;
    std::atomic<bool> morphing{false};
    double durationMs=0,elapsedMs=0,renderRate=44100.,lastAdvance=0,blockMs=12.;
    std::atomic<int64> renderedSamples{0};
    int64 nextMotionSample=0;
    std::atomic<double> lastRender{-1.e9};
    float savedTransition=0;
    void cancelMotion(const String& id){
        if(morphing.load())for(auto& m:motions)if(m.binding.id==id)m.enabled=false;
    }
    void advanceSnapshot(double ms){
        if(!morphing.load())return;
        elapsedMs+=ms;
        const double t=durationMs<=0.||elapsedMs+1.e-8>=durationMs?1.:elapsedMs/durationMs;
        for(auto& m:motions){
            if(!m.enabled || (t<1. && (m.binding.toggle || (m.from.x==m.to.x && m.from.y==m.to.y))))continue;
            if((m.px&&m.px->hostValue()!=m.px->applied)||(m.py&&m.py->hostValue()!=m.py->applied)){m.enabled=false;continue;}
            const auto mix=[t](double a,double b){return t==1.?b:a+(b-a)*t;};
            const double x=mix(m.from.x,m.to.x),y=mix(m.from.y,m.to.y);
            chain.applyRecallControl(m.binding,x,y);
            m.x=x;m.y=y;m.publish=true;
        }
        ++positionVersion;
        if(t>=1.)morphing=false;
    }
    void publishSnapshotPosition(){
        const bool finished=!morphing.load();
        for(auto& m:motions)if(m.publish){
            if(m.enabled && m.px)m.px->reflectSnapshot((float)m.x,finished);
            if(m.enabled && m.py)m.py->reflectSnapshot((float)m.y,finished);
            m.publish=false;
        }
    }
    void renderPerformance(AudioBuffer<float>& audio,MidiBuffer& midi,bool dry){
        // Empty parameter-flush blocks carry no audio time. Let the stopped-host timer run.
        if(audio.getNumSamples()==0){flushAutomation();return;}
        const int64 blockStart=renderedSamples.fetch_add(audio.getNumSamples());
        lastRender=Time::getMillisecondCounterHiRes();
        flushAutomation();
        if(morphing.load()){
            const ScopedTryLock g(control);
            if(g.isLocked() && morphing.load()){
                // Account for elapsed blocks where the editor held the non-blocking control lock.
                if(blockStart>nextMotionSample)advanceSnapshot(1000.*(blockStart-nextMotionSample)/renderRate);
                nextMotionSample=blockStart+audio.getNumSamples();
                blockMs=1000.*audio.getNumSamples()/renderRate;lastAdvance=lastRender.load()+blockMs;
                const int remaining=jmax(1,(int)std::ceil((durationMs-elapsedMs)*renderRate/1000.-1.e-8));
                chain.process(audio,getPlayHead(),dry,&midi,[this](int n){advanceSnapshot(1000.*n/renderRate);},remaining);
                publishSnapshotPosition();chain.refreshTiming();setLatencySamples(chain.latency());return;
            }
        }
        chain.process(audio,getPlayHead(),dry,&midi);
    }
    void timerCallback() override {
        const ScopedTryLock g(control);if(!g.isLocked())return;
        if(!morphing.load()){stopTimer();return;}
        const double now=Time::getMillisecondCounterHiRes(),dt=now-lastAdvance;
        // Some hosts suspend processing while stopped. Continue from the last rendered position.
        if(dt>0. && now-lastRender.load()>=jmax(35.,2.*blockMs)){
            flushAutomation();advanceSnapshot(dt);publishSnapshotPosition();lastAdvance=now;
            nextMotionSample=renderedSamples.load();
            chain.refreshTiming();setLatencySamples(chain.latency());
        }
    }
    enum class SnapshotAction { create,update,recall,duplicate,rename,remove };
    String snapshotAction(SnapshotAction action,const String& id={},String label={}){
        const ScopedLock g(control);
        flushAutomation();
        auto& rows=snapshots.rows;const int index=snapshots.find(id);
        if(action!=SnapshotAction::create && index<0)return {};
        String selected=id;
        if(action==SnapshotAction::create || action==SnapshotAction::update){
            auto values=captureSnapshotValues(chain.panelControls());
            if(action==SnapshotAction::create){
                selected=Uuid().toString();rows.push_back({selected,snapshots.nextName(),std::move(values)});
            }else rows[(size_t)index].values=std::move(values);
            if(!morphing.load())snapshots.active=selected;
        }else if(action==SnapshotAction::recall){
            const auto controls=chain.panelControls();
            const auto current=captureSnapshotValues(controls);
            const auto& savedValues=rows[(size_t)index].values;
            morphing=false;motions.clear();
            for(int i=0;i<controls.size();++i){
                const auto key=controls[i]["id"].toString();
                auto from=current.find(key),to=savedValues.find(key);
                if(from==current.end()||to==savedValues.end()||from->second.type!=to->second.type)continue;
                auto binding=chain.bindRecallControl(i);
                auto* x=parameterFor(key,binding.outputs?1:0);
                auto* y=binding.outputs?parameterFor(key,2):nullptr;
                motions.push_back({std::move(binding),from->second,to->second,x,y});
            }
            snapshots.active=id;elapsedMs=0.;durationMs=transition->get();lastAdvance=Time::getMillisecondCounterHiRes();
            nextMotionSample=renderedSamples.load();
            morphing=!motions.empty();
            if(durationMs==0.){advanceSnapshot(0.);publishSnapshotPosition();chain.refreshTiming();setLatencySamples(chain.latency());}
            else if(morphing.load())startTimerHz(60);
        }else if(action==SnapshotAction::duplicate){
            auto copy=rows[(size_t)index];copy.id=Uuid().toString();copy.name+=" Copy";selected=copy.id;
            rows.insert(rows.begin()+index+1,std::move(copy));
        }else if(action==SnapshotAction::rename){
            label=label.trim();if(label.isEmpty())return id;
            rows[(size_t)index].name=label;
        }else{
            if(snapshots.active==id){snapshots.active={};morphing=false;}
            rows.erase(rows.begin()+index);selected=rows.empty()?String():rows[jmin((size_t)index,rows.size()-1)].id;
        }
        ++bankVersion;controlsEdited=presetEdited=true;
        updateHostDisplay(ChangeDetails().withNonParameterStateChanged(true));return selected;
    }
    void installSnapshots(PanelSnapshots bank,double ms){
        morphing=false;motions.clear();snapshots=std::move(bank);++bankVersion;
        transition->setValueNotifyingHost(transition->convertTo0to1((float)ms));savedTransition=transition->get();
    }
    void flushAutomation(){
        if(!automationPending.load())return;
        const ScopedTryLock g(control);
        if(!g.isLocked() || !automationPending.exchange(false))return;
        for(auto* p:parameters){
            const float v=p->hostValue();
            if(v==p->applied || p->id.isEmpty())continue;
            try{
                cancelMotion(p->id);++positionVersion;
                if(p->axis){
                    auto* other=parameterFor(p->id,3-p->axis);
                    std::optional<double> x,y;
                    (p->axis==1?x:y)=p->actual(v);
                    if(other){
                        const auto next=other->hostValue();
                        if(next!=other->applied){(other->axis==1?x:y)=other->actual(next);other->applied=next;}
                    }
                    chain.setVector(p->id,x,y);
                }else chain.setControl(p->id,p->actual(v));
                controlsEdited=true;presetEdited=true;unresolvedProject=false;}
            catch(const std::exception& ex){error=String::fromUTF8(ex.what());++revision;}
            p->applied=v;
        }
        setLatencySamples(chain.latency());
    }
    void changeControl(const String& id, double value, uint64 expectedGeneration,bool inGesture=false) {
        {
            const ScopedLock g(control);
            if (expectedGeneration!=generation) return;
            cancelMotion(id);++positionVersion;
            if(auto* p=parameterFor(id)){
                p->takeOverFromPanel();
                if(!inGesture)p->beginChangeGesture();
                p->setValueNotifyingHost(p->normal(value));flushAutomation();
                if(!inGesture)p->endChangeGesture();
                return;
            }
            try { chain.setControl(id,value); controlsEdited=true; presetEdited=true; unresolvedProject=false; setLatencySamples(chain.latency()); }
            catch (const std::exception& ex) { error=String::fromUTF8(ex.what()); ++revision; return; }
        }
        updateHostDisplay(ChangeDetails().withNonParameterStateChanged(true));
    }
    void changeVector(const String& id,double x,double y,uint64 expected,bool gesturing=false){
        const ScopedLock guard(control);
        if(expected!=generation)return;
        cancelMotion(id);++positionVersion;
        chain.setVector(id,x,y);
        bool unbound=false;
        for(int axis:{1,2}){
            auto* p=parameterFor(id,axis);
            if(!p){unbound=true;continue;}
            p->takeOverFromPanel();
            const auto next=p->normal(axis==1?x:y);
            if(next==p->getValue() && next==p->applied)continue;
            if(!gesturing)p->beginChangeGesture();
            p->setValueNotifyingHost(next);p->applied=next;
            if(!gesturing)p->endChangeGesture();
        }
        controlsEdited=presetEdited=true;unresolvedProject=false;
        setLatencySamples(chain.latency());
        if(unbound)updateHostDisplay(ChangeDetails().withNonParameterStateChanged(true));
    }
    String projectXml() {
        const ScopedLock g(control);
        flushAutomation();
        if(unresolvedProject)return saved;
        auto doc = saved.isEmpty() || controlsEdited ? chain.snapshot(name) : parseXML(saved);
        if (doc == nullptr) return saved;
        snapshots.write(*doc,transition->get());
        if(snapshotsOpen.load())doc->setAttribute("snapshotSidebarOpen",true);else doc->removeAttribute("snapshotSidebarOpen");
        if (presetEdited || transition->get()!=savedTransition) doc->setAttribute("rigLoomPresetEdited",true);
        else doc->removeAttribute("rigLoomPresetEdited");
        if (!preview.isVoid()) doc->setAttribute("rigLoomPreview",JSON::toString(preview,true));
        else doc->removeAttribute("rigLoomPreview");
        if(customSlotOrder.isEmpty())doc->removeAttribute("bridgeAutomationSlots");
        else doc->setAttribute("bridgeAutomationSlots",customSlotOrder);
        if (sourceFile != File()) {
            doc->setAttribute("bridgeSource", sourceFile.getFullPathName());
            auto withSource = doc->toString();
            if (withSource.getNumBytesAsUTF8() <= Chain::maxState) return withSource;
            doc->removeAttribute("bridgeSource");
        }
        return doc->toString();
    }
    void getStateInformation(MemoryBlock& dest) override {
        const auto xml = projectXml();
        dest.replaceAll(xml.toRawUTF8(), xml.getNumBytesAsUTF8());
    }
    void setStateInformation(const void* data, int size) override {
        if (size > 0 && size <= Chain::maxState) apply(String::fromUTF8((const char*) data, size), true);
    }
    const bool instrument=rigLoomInstrument;
    Chain chain { true };
    std::unique_ptr<HostedStudio> studio=makeHostedStudio(chain);
    var preview;
    static bool sameParameterInfo(const var& oldControls,const var& newControls) {
        if (oldControls.size()!=newControls.size()) return false;
        for (int i=0;i<oldControls.size();++i)
            for (auto key:{"id","name","type","min","max","buttonMode","vectorMode"})
                if (oldControls[i][key]!=newControls[i][key]) return false;
        return true;
    }
    var editCommand(const var& request) {
        const ScopedLock guard(control);
        const auto cmd=request["cmd"].toString();
        if(cmd=="undo" || cmd=="redo"){
            auto& from=cmd=="undo"?undoSteps:redoSteps;
            auto& to=cmd=="undo"?redoSteps:undoSteps;
            if(!from.empty()){
                flushAutomation();
                const auto& step=from.back();
                const auto reverse=inverseEdit(step.request);
                executeEdit(step.request.clone());
                pushStep(to,reverse,historyRevision);
                historyRevision=step.revision;from.pop_back();historyGroup.clear();
                presetEdited=historyRevision!=cleanRevision;
            }
            return object({{"patch",chain.patch()},{"chain",chain.summary()},
                {"dirty",presetEdited || transition->get()!=savedTransition},{"floatingEditors",studio->run(object({{"cmd","floatingEditors"}}))}});
        }
        const auto token=request["historyGroup"].toString();
        const auto group=token.isNotEmpty() && (cmd=="editPatch" || cmd=="controlValue")
            ?token+":"+cmd+":"+request["id"].toString():String();
        const bool merged=group.isNotEmpty() && group==historyGroup;
        if(!merged && (cmd=="editPatch" || cmd=="controlValue"))flushAutomation();
        auto inverse=merged || (bool)request["momentary"]?var():inverseEdit(request);
        const bool previouslyEdited=presetEdited;
        auto result=executeEdit(request);
        if(cmd=="restore")clearEditHistory();
        else if(cmd=="savedFile"){cleanRevision=historyRevision;historyGroup.clear();}
        else if(!inverse.isVoid()){
            const bool unchanged=cmd=="editPatch"?JSON::toString(inverse["patch"],true)==JSON::toString(result,true)
                :(cmd=="controlValue" || cmd=="bypass" || cmd=="parameter") && inverse["value"]==request["value"] && inverse["y"]==request["y"];
            if(unchanged){presetEdited=previouslyEdited;return result;}
            pushStep(undoSteps,inverse,historyRevision);redoSteps.clear();
            historyRevision=++nextHistoryRevision;historyGroup=group;
        }
        return result;
    }
    struct HistoryStep { var request; uint64 revision; size_t bytes; };
    std::vector<HistoryStep> undoSteps,redoSteps;
    uint64 historyRevision=0,nextHistoryRevision=0,cleanRevision=0;
    String historyGroup;
    void clearEditHistory(){
        undoSteps.clear();redoSteps.clear();historyGroup.clear();
        historyRevision=++nextHistoryRevision;cleanRevision=presetEdited?0:historyRevision;
    }
    static void pushStep(std::vector<HistoryStep>& steps,const var& request,uint64 revision){
        const auto& graph=request["graph"];
        size_t bytes=JSON::toString(graph.isVoid()?request:graph["patch"],true).getNumBytesAsUTF8();
        if(const auto* removed=graph["removed"].getDynamicObject())
            for(const auto& item:removed->getProperties())
                if(auto* data=item.value["state"].getBinaryData())bytes+=data->getSize();
        steps.push_back({request,revision,bytes});
        size_t total=0,keep=steps.size();
        while(keep>0 && steps.size()-keep<100){
            const auto size=steps[keep-1].bytes;
            if(keep<steps.size() && total+size>64u*1024*1024)break;
            total+=size;--keep;
        }
        steps.erase(steps.begin(),steps.begin()+static_cast<std::ptrdiff_t>(keep));
    }
    var inverseEdit(const var& request){
        const auto cmd=request["cmd"].toString();
        if(cmd=="editPatch")return object({{"cmd","editPatch"},{"patch",chain.patch()},{"changed",request["changed"]}});
        if(cmd=="controlValue"){
            const auto id=request["id"].toString();const auto pos=chain.panelPosition(id);
            auto inverse=object({{"cmd",cmd},{"id",id},{"value",pos.x}});
            if(request.hasProperty("y"))inverse.getDynamicObject()->setProperty("y",pos.y);
            return inverse;
        }
        const int index=(int)request["index"];
        if(cmd=="bypass")return object({{"cmd",cmd},{"index",index},{"value",chain.at(index).bypass}});
        if(cmd=="parameter"){
            const int id=(int)request["id"];auto& params=chain.at(index).fx->getParameters();
            require(isPositiveAndBelow(id,params.size()),"Invalid parameter.");
            return object({{"cmd",cmd},{"index",index},{"id",id},{"value",chain.parameterBase(params[id])}});
        }
        if(cmd=="remove" && request["ids"].isArray()){
            const auto& ids=*request["ids"].getArray();
            if(std::none_of(ids.begin(),ids.end(),[&](const var& id){return chain.findSlot(id.toString())!=nullptr;}))
                return object({{"cmd","editPatch"},{"patch",chain.patch()}});
        }
        if(cmd=="add" || cmd=="remove" || cmd=="move" || cmd=="pasteNodes" || cmd=="duplicateNodes" || cmd=="historyChain")
            return object({{"cmd","historyChain"},{"graph",chain.captureHistoryGraph(request)}});
        return {};
    }
    var executeEdit(const var& request) {
        const auto cmd=request["cmd"].toString();
        if (cmd=="editContext") return object({{"source",sourceFile.getFullPathName()},{"name",name},{"preview",preview},{"dirty",presetEdited || transition->get()!=savedTransition}});
        if (cmd=="controlValue") {
            if(request.hasProperty("y"))changeVector(request["id"].toString(),(double)request["value"],(double)request["y"],generation);
            else changeControl(request["id"].toString(),(double)request["value"],generation);
            return {};
        }
        if (cmd=="savedFile") {
            presetEdited=false;savedTransition=transition->get();
            sourceFile=File(request["source"].toString()); name=sourceFile.getFileNameWithoutExtension();
        } else if (cmd=="previewState") {
            presetEdited=true; preview=request["preview"].clone();
        } else {
            flushAutomation();
            const bool structure=cmd=="editPatch" || cmd=="pasteNodes" || cmd=="duplicateNodes" || cmd=="remove" || cmd=="restore" || cmd=="historyChain";
            const auto before=structure ? chain.panelControls() : var();
            const auto changedControl=request["changed"].toString();
            if (cmd=="editPatch") {
                // A canvas edit can arrive after the DAW automated a knob shown in the WebView.
                // Keep that live value unless the user explicitly edited this control or its range.
                std::map<String,var> prior;
                for(int i=0;i<before.size();++i) prior[before[i]["id"].toString()]=before[i];
                const auto& controls=request["patch"]["controls"];
                for(int i=0;i<controls.size();++i) {
                    const auto& c=controls[i];
                    const auto id=c["id"].toString(); auto it=prior.find(id);
                    if (it!=prior.end() && id!=changedControl && c["min"]==it->second["min"] &&
                        c["max"]==it->second["max"] && c["type"]==it->second["type"] && c.getDynamicObject()){
                        c.getDynamicObject()->setProperty("value",it->second["value"]);
                        if(c["type"].toString()=="vector")c.getDynamicObject()->setProperty("y",it->second["y"]);
                    }
                }
            }
            if(cmd=="snapshot"){
                auto doc=chain.snapshot(request["name"].toString());snapshots.write(*doc,transition->get());
                auto xml=doc->toString();require(xml.getNumBytesAsUTF8()<=Chain::maxState,"Chain state exceeds 64 MiB.");return xml;
            }
            double ms=0.;std::optional<PanelSnapshots> incoming;
            if(cmd=="restore"){
                const auto doc=parseXML(request["xml"].toString());require(doc!=nullptr,"Invalid chain XML.");
                incoming=PanelSnapshots::read(*doc,ms);
            }
            if(structure||cmd=="add"||cmd=="move"||cmd=="bypass"){morphing=false;motions.clear();}
            var result=studio->run(request);
            if(incoming)installSnapshots(std::move(*incoming),ms);
            if (cmd=="restore") {
                const auto doc=parseXML(request["xml"].toString());
                const String path=request["source"].toString();
                sourceFile=File::isAbsolutePath(path)?File(path):File();
                name=doc->getStringAttribute("name"); saved.clear(); preview=var(); error.clear();
                ++generation;
            }
            const bool changed=structure || cmd=="move" || cmd=="add" || cmd=="bypass" || cmd=="parameter";
            const bool nativeChanged=(cmd=="canvasEditors" || cmd=="canvasEditorStatus") && result["changed"].size()>0;
            if (cmd=="canvasEditorStatus") setLatencySamples(chain.latency());
            if (!changed && !nativeChanged) return result;
            const auto after=structure ? (cmd=="editPatch"?result["controls"]:chain.panelControls()) : var();
            const bool newParameters=structure && (cmd=="restore" || !sameParameterInfo(before,after));
            if (newParameters) bindAutomation(after,{},false);
            else if (changedControl.isNotEmpty())
                for(int i=0;i<after.size();++i)
                    if(after[i]["id"].toString()==changedControl){
                        if(after[i]["type"].toString()=="vector")
                            changeVector(changedControl,(double)after[i]["value"],(double)after[i]["y"],generation);
                        else changeControl(changedControl,(double)after[i]["value"],generation);
                    }
            presetEdited=cmd!="restore"; controlsEdited=true; unresolvedProject=false;
            setLatencySamples(chain.latency());
            updateHostDisplay(ChangeDetails().withNonParameterStateChanged(true).withParameterInfoChanged(newParameters));
            return result;
        }
        controlsEdited=true;
        updateHostDisplay(ChangeDetails().withNonParameterStateChanged(true));
        return {};
    }
    AudioParameterBool* bypass = nullptr;
    File sourceFile;
    void audition(const String& id,bool high,uint64 ownerGeneration) {
        const ScopedLock g(control);
        if(generation==ownerGeneration)chain.audition(id,high);
    }
    CriticalSection control;
    String name, error, saved;
    uint64 generation = 0;
    std::atomic<int> revision{0};
};

#include "SnapshotPanel.h"

class SurfaceButton : public TextButton {
public:
    bool momentary = false;
    std::function<void(Graphics&)> paintFace;
    void paintButton(Graphics& g,bool over,bool down) override {
        if (paintFace) { paintFace(g); return; }
        if(!momentary || !down || !isColourSpecified(buttonColourId)){TextButton::paintButton(g,over,down);return;}
        getLookAndFeel().drawButtonBackground(g,*this,findColour(buttonOnColourId),over,true);
        g.setColour(findColour(textColourOnId));g.setFont(getLookAndFeel().getTextButtonFont(*this,getHeight()));
        g.drawFittedText(getButtonText(),getLocalBounds().reduced(4),Justification::centred,1);
    }
private:
    int heldKey = 0;
    bool keyPressed(const KeyPress& key) override {
        int code=key.getKeyCode();
        if (!momentary || (code!=KeyPress::spaceKey && code!=KeyPress::returnKey)) return TextButton::keyPressed(key);
        heldKey=code; setState(buttonDown); return true;
    }
    bool keyStateChanged(bool down) override {
        if (!heldKey) return TextButton::keyStateChanged(down);
        if (!KeyPress::isKeyCurrentlyDown(heldKey)) { heldKey=0; setState(buttonNormal); }
        return true;
    }
protected:
    void focusLost(FocusChangeType cause) override {
        TextButton::focusLost(cause);
        if (momentary) { heldKey=0; setState(buttonNormal); }
    }
    void visibilityChanged() override {
        TextButton::visibilityChanged();
        if (momentary && !isShowing()) { heldKey=0; setState(buttonNormal); }
    }
};

class SurfaceRegion final : public Component {
public:
    SurfaceRegion(PanelArtwork& skin, const var& model) : art(skin),
        marker(model.hasProperty("color") ? Colour::fromString("ff"+model["color"].toString().substring(1)) : art.colour("link")),
        accent(model.hasProperty("color") ? marker : Colours::transparentBlack) {
        setName(model["name"].toString()); setInterceptsMouseClicks(false,false);
        art.styleLabel(title,14,art.colour("ink"),true);
        title.setText(getName(),dontSendNotification); addAndMakeVisible(title);
    }
    void resized() override { title.setBounds(21,1,getWidth()-34,31); }
    void paint(Graphics& g) override {
        art.surfaceCard(g,getLocalBounds().toFloat(),true,accent);
        g.setColour(art.colour("border")); g.drawHorizontalLine(32,11.f,(float)getWidth()-11.f);
        g.setColour(marker); g.fillRoundedRectangle(11.f,10.5f,3.f,12.f,1.5f);
    }
private:
    PanelArtwork& art; Colour marker,accent; Label title;
};

class SurfaceText final : public Component {
public:
    SurfaceText(PanelArtwork& skin,const var& item,Colour colour)
        : art(skin),content(item["text"].toString()),ink(colour),comment(item["kind"].toString()=="comment") {
        setName(content);setTitle(content);setInterceptsMouseClicks(false,false);
    }
    void paint(Graphics& g) override {
        if(comment)art.surfaceCard(g,getLocalBounds().toFloat());
        const auto area=getLocalBounds().reduced(comment?12:6,comment?9:2);
        if(area.isEmpty() || content.isEmpty())return;
        if(comment){
            AttributedString body;
            body.append(content,art.fonts->font(13),ink);
            body.setJustification(Justification::topLeft);
            body.setWordWrap(AttributedString::byWord);
            g.reduceClipRegion(area);
            body.draw(g,area.toFloat());
        }else{
            g.setColour(ink);g.setFont(art.fonts->font(16,true));
            g.drawText(content,area,Justification::centredLeft,true);
        }
    }
private:
    PanelArtwork& art;String content;Colour ink;bool comment;
};

class SurfaceAnalyzer final : public Component {
public:
    SurfaceAnalyzer(PanelArtwork& skin, const var& model, Colour accent)
        : art(skin), id(model["id"].toString()), kind(model["kind"].toString()), peak(kind=="peak" || kind=="monoPeak"),
          connected(model["source"].toString().isNotEmpty()), vertical(model["orientation"].toString()=="vertical"), bar(accent) {
        setName(model["name"].toString()); setInterceptsMouseClicks(false,false);
        if(kind=="spectrum")for(int hz:{100,1000,10000})
            frequencyTicks.emplace_back(hz,art.call("frequencyText",{hz}).toString());
        if(kind=="peak")rows=StringArray{"l","r"};
        else if(kind=="monoPeak")rows.add("mono");
        else if(kind=="loudness"){
            for(const String key:{"m","s","i"})
                if((bool)model.getProperty("show"+key.toUpperCase(),true))rows.add(key);
        }
        if(!isPlot())setDescription(rows.joinIntoString(", ").toUpperCase());
        art.styleLabel(title,13,art.colour("ink"),true); title.setText(getName(),dontSendNotification); addAndMakeVisible(title);
    }
    void resized() override { title.setBounds(12,6,getWidth()-24,22); }
    void update(const var& readings) {
        const auto& frame=readings[Identifier(id)];
        if(isPlot()){
            if(frame.getDynamicObject()!=plotFrame.getDynamicObject()){plotFrame=frame;repaint();}
            return;
        }
        std::array<var,3> next{};
        for(int i=0;i<rows.size();++i)next[i]=frame[Identifier(rows[i])];
        if (next!=values) { values=next; repaint(); }
    }
    void paint(Graphics& g) override {
        const bool sculpted=art.theme.hasProperty("surfaceBase");
        const auto ink=art.colour("ink"),muted=art.colour(sculpted?"surfaceLabel":"muted"),edge=art.colour("edge");
        art.surfaceCard(g,getLocalBounds().toFloat());
        auto area=getLocalBounds().reduced(9,6); area.removeFromTop(23);
        auto unit=area.removeFromBottom(16); unit.removeFromRight(5);
        g.setColour(muted); g.setFont(art.fonts->font(11));
        const auto scale=kind=="oscilloscope"?"L / R · 20 ms":kind=="spectrum"?"Hz · dBFS":peak?"dBFS":"LUFS";
        g.drawText((connected?String():String::fromUTF8("Disconnected · "))+String::fromUTF8(scale),unit,Justification::centredRight);
        if(isPlot()){drawPlot(g,area.toFloat(),muted);return;}
        if(rows.isEmpty())return;
        area.removeFromBottom(1); auto meter=area.toFloat().reduced(5.f,2.f);
        const float gap=vertical?2.f:3.f;
        const float lane=((vertical?meter.getWidth():meter.getHeight())-gap*(rows.size()-1))/rows.size();
        for (int i=0; i<rows.size() && lane>=3; ++i) {
            Rectangle<float> channel,readout,rail;
            float fontSize=14.f;
            if(vertical){
                auto column=meter.removeFromLeft(lane); meter.removeFromLeft(gap);
                const float textHeight=jmin(16.f,column.getHeight()*.27f);
                readout=column.removeFromTop(textHeight);channel=column.removeFromBottom(textHeight);
                column=column.reduced(0.f,jmin(3.f,column.getHeight()*.1f));
                rail=column.withSizeKeepingCentre(jlimit(7.f,16.f,lane*.35f),column.getHeight());
            }else{
                auto row=meter.removeFromTop(lane); meter.removeFromTop(gap);
                channel=row.removeFromLeft(rows[i]=="mono"?35.f:14.f);
                row.removeFromLeft(4.f);
                readout=row.removeFromTop(lane*.5f);
                rail=row.withSizeKeepingCentre(row.getWidth(),jmax(3.f,lane*.24f));
                channel=channel.withCentre({channel.getCentreX(),rail.getCentreY()});
                fontSize=jlimit(9.f,14.f,lane*.6f);
            }
            const bool valid=!values[i].isVoid(); const double db=valid?(double)values[i]:-INFINITY;
            g.setColour(muted); g.setFont(art.fonts->font(fontSize));
            g.drawText(rows[i]=="mono"?"Mono":rows[i].toUpperCase(),channel,vertical?Justification::centred:Justification::centredLeft);
            g.setColour(ink);
            g.drawText(art.fonts->tabular(valid?String(db,1):String::fromUTF8(connected?"−∞":"—")),readout,vertical?Justification::centred:Justification::centredRight);
            if (sculpted) {
                g.setColour(art.colour("surfaceHighlight").withAlpha(.48f)); g.fillRoundedRectangle(rail.translated(0,1),3.f);
                g.setGradientFill(ColourGradient(art.colour("surfaceShadow"),rail.getTopLeft(),
                                                 art.colour("surfaceWell"),rail.getBottomLeft(),false));
            } else g.setColour(edge);
            g.fillRoundedRectangle(rail,sculpted?3.f:2.f);
            const float floor=peak?-60.f:-48.f;
            const float fill=jlimit(0.f,1.f,((float)db-floor)/-floor);
            if (fill>0) {
                Graphics::ScopedSaveState clipped(g); Path track; track.addRoundedRectangle(rail,sculpted?3.f:2.f); g.reduceClipRegion(track);
                const auto fillInk=peak&&db>=0?art.colour("danger"):bar;
                if (sculpted) {
                    ColourGradient finish(fillInk.brighter(.15f),rail.getTopLeft(),fillInk.darker(.12f),rail.getBottomLeft(),false);
                    finish.addColour(.47,fillInk); g.setGradientFill(finish);
                } else g.setColour(fillInk);
                g.fillRect(vertical?rail.withTop(rail.getBottom()-rail.getHeight()*fill):rail.withWidth(rail.getWidth()*fill));
            }
        }
    }
private:
    bool isPlot() const {return kind=="oscilloscope" || kind=="spectrum";}
    void drawPlot(Graphics& g,Rectangle<float> bounds,Colour muted) const {
        if(art.theme.hasProperty("surfaceBase"))art.well(g,bounds,4.f);
        else{g.setColour(art.colour("canvas"));g.fillRoundedRectangle(bounds,4.f);}
        const auto b=bounds.reduced(2.f);
        if(b.isEmpty())return;
        Graphics::ScopedSaveState clipped(g);
        g.reduceClipRegion(b.toNearestInt());
        const bool scope=kind=="oscilloscope";
        const auto grid=art.colour("border").withAlpha(.48f);
        auto horizontal=[&](float y){g.setColour(grid);g.drawLine(b.getX(),b.getY()+y*b.getHeight(),b.getRight(),b.getY()+y*b.getHeight(),.7f);};
        auto vertical=[&](float x){g.setColour(grid);g.drawLine(b.getX()+x*b.getWidth(),b.getY(),b.getX()+x*b.getWidth(),b.getBottom(),.7f);};
        if(scope){for(float f:{.25f,.5f,.75f}){horizontal(f);vertical(f);}}
        else{
            const double top=plotFrame.hasProperty("maxHz")?double(plotFrame["maxHz"]):20000.;
            g.setFont(art.fonts->font(9));
            for(int db:{-30,-60}){
                const float y=-db/90.f;horizontal(y);
                if(b.getHeight()>48){g.setColour(muted);g.drawText(String(db),(int)b.getX()+2,(int)(b.getY()+b.getHeight()*y)-12,24,12,Justification::centredLeft);}
            }
            for(const auto& [hz,label]:frequencyTicks)if(hz<top){
                const float x=(float)(std::log(hz/20.)/std::log(top/20.));vertical(x);
                if(b.getWidth()>140){
                    constexpr int width=44;
                    const int left=roundToInt(b.getX()+jlimit(0.f,b.getWidth()-width,b.getWidth()*x-width*.5f));
                    g.setColour(muted);g.drawText(label,left,(int)b.getBottom()-12,width,12,Justification::centred);
                }
            }
        }
        auto trace=[&](const var& values,Colour ink,bool fill){
            const auto* data=values.getArray();if(!data || data->size()<2)return;
            Path line;
            for(int i=0;i<data->size();++i){
                const float value=(*data)[i];
                const float y=b.getY()+b.getHeight()*jlimit(0.f,1.f,scope ? .5f-.5f*value : -value/90.f);
                const float x=b.getX()+b.getWidth()*i/(data->size()-1);
                if(i==0)line.startNewSubPath(x,y);else line.lineTo(x,y);
            }
            g.setColour(ink);g.strokePath(line,PathStrokeType(1.3f));
            if(fill){line.lineTo(b.getBottomRight());line.lineTo(b.getBottomLeft());line.closeSubPath();g.setColour(ink.withAlpha(.16f));g.fillPath(line);}
        };
        if(scope)trace(plotFrame["right"],art.colour("link").withAlpha(.8f),false);
        trace(plotFrame[scope?"left":"bands"],bar,!scope);
    }
    PanelArtwork& art; String id,kind; bool peak,connected,vertical; Colour bar; Label title; StringArray rows; std::array<var,3> values;
    var plotFrame;
    std::vector<std::pair<int,String>> frequencyTicks;
};

static bool isParameterReset(const MouseEvent& e) {
    return e.mods==ModifierKeys(ModifierKeys::ctrlModifier | ModifierKeys::leftButtonModifier);
}

// Consume the whole press, even if Ctrl is released before the mouse button.
template<class Base>
class ResettableFace : public Base {
public:
    explicit ResettableFace(PanelArtwork& skin) : art(skin) { this->setWantsKeyboardFocus(true); }
    std::function<void()> resetParameter;
    void hideKeyboardCue() {
        if(keyboardCue){keyboardCue=false;this->repaint();}
    }
    void focusGained(Component::FocusChangeType cause) override {
        Base::focusGained(cause);
        keyboardCue=cause==Component::focusChangedByTabKey;
        this->repaint();
    }
    void focusLost(Component::FocusChangeType cause) override {
        hideKeyboardCue();
        Base::focusLost(cause);
    }
    void paintOverChildren(Graphics& g) override {
        Base::paintOverChildren(g);
        if(keyboardCue){
            g.setColour(art.colour("link"));
            g.drawRoundedRectangle(this->getLocalBounds().toFloat().reduced(1.f),5.f,1.5f);
        }
    }
    void mouseDown(const MouseEvent& e) override {
        hideKeyboardCue();
        resetting=isParameterReset(e);
        if(resetting)resetParameter();else Base::mouseDown(e);
    }
    void mouseDrag(const MouseEvent& e) override {if(!resetting)Base::mouseDrag(e);}
    void mouseUp(const MouseEvent& e) override {
        if(!resetting)Base::mouseUp(e);
        resetting=false;
    }
private:
    PanelArtwork& art;
    bool resetting=false,keyboardCue=false;
};

class SurfaceVector final : public Component {
public:
    SurfaceVector(Recall& owner,PanelArtwork& skin,const var& c)
        : processor(owner),art(skin),id(c["id"].toString()),generation(owner.generation),
          outputs(vectorOutputs(c["vectorMode"].toString())),x(c["value"]),y(c["y"]) {
        const auto name=c["name"].toString();setName(name);setTitle(name);
        accent=c.hasProperty("color")?Colour::fromString("ff"+c["color"].toString().substring(1)):art.colour("wireAudio");
        art.styleLabel(title,13,art.colour("ink"),true);title.setText(name,dontSendNotification);addAndMakeVisible(title);
        setWantsKeyboardFocus(true);
        for(int i=0;i<2;++i){
            auto& field=fields[i];field.setFont(art.fonts->font(12));field.setJustificationType(Justification::centred);
            field.setColour(Label::textColourId,art.colour("ink"));field.setColour(Label::backgroundColourId,art.colour("canvas"));
            field.setEditable(false,true);field.setTitle(name+(i?" Y":" X"));
            field.onTextChange=[this,i]{
                const auto text=fields[i].getText().trim();auto v=panelTenth(text.getDoubleValue());
                const auto digits=text.startsWithChar('-')||text.startsWithChar('+')?text.substring(1):text;
                if(digits.containsAnyOf("0123456789") && digits.containsOnly(".0123456789") &&
                   digits.indexOfChar('.')==digits.lastIndexOfChar('.') && std::abs(v)<=100.)
                    change(i?x:v,i?v:y);
                else refresh();
            };
            field.addMouseListener(this,false);addAndMakeVisible(field);
        }
        refresh();
    }
    ~SurfaceVector() override {endGesture();}
    void syncAutomation(){
        if(gesturing)return;
        auto* a=processor.parameterFor(id,1);auto* b=processor.parameterFor(id,2);
        const auto fallback=a&&b?Point<double>():processor.chain.panelPosition(id);
        auto nx=a?a->actual(a->getValue()):fallback.x,ny=b?b->actual(b->getValue()):fallback.y;
        if(x!=nx||y!=ny){x=nx;y=ny;refresh();}
    }
    void resized() override {
        auto area=getLocalBounds().reduced(9,6);title.setBounds(area.removeFromTop(21));
        auto foot=area.removeFromBottom(18);const auto half=foot.getWidth()/2;
        fields[0].setBounds(foot.removeFromLeft(half).withTrimmedLeft(13).reduced(1,0));
        fields[1].setBounds(foot.withTrimmedLeft(13).reduced(1,0));
        area.reduce(2,3);const auto side=jmax(1,jmin(area.getWidth(),area.getHeight()));
        grid=area.withSizeKeepingCentre(side,side).toFloat();
    }
    void paint(Graphics& g) override {
        art.surfaceCard(g,getLocalBounds().toFloat());
        if(art.theme.hasProperty("surfaceBase"))art.well(g,grid,4.f);
        else {g.setColour(art.colour("canvas"));g.fillRoundedRectangle(grid,4.f);}
        const auto inner=plot();
        for(int i=0;i<=8;++i){
            g.setColour(art.colour(i==4?"muted":"border").withAlpha(i==4?.55f:.6f));
            const auto px=inner.getX()+inner.getWidth()*i/8,py=inner.getY()+inner.getHeight()*i/8;
            g.drawLine(px,inner.getY(),px,inner.getBottom());g.drawLine(inner.getX(),py,inner.getRight(),py);
        }
        if(outputs>2)for(int i=0;i<outputs;++i){
            const auto& a=vectorRing[i*(outputs==4?2:1)];
            g.setColour(art.colour("wireMod").withAlpha((float)(.32+.68*vectorWeight(outputs,i,x,y))));
            dot(g,a.x*100.,a.y*100.,2.6f);
        }
        g.setColour(accent);dot(g,x,y,4.5f);
        if(hasKeyboardFocus(false)){g.setColour(art.colour("link"));g.drawRoundedRectangle(grid,4.f,1.5f);}
        g.setColour(art.colour("muted"));g.setFont(art.fonts->font(11));
        for(int i=0;i<2;++i)g.drawText(i?"Y":"X",fields[i].getBounds().translated(-13,0).withWidth(13),Justification::centred);
    }
    void mouseDown(const MouseEvent& e) override {
        if(!e.mods.isLeftButtonDown())return;
        const int field=e.eventComponent==&fields[0]?0:e.eventComponent==&fields[1]?1:-1;
        if(field<0 && !grid.contains(e.position))return;
        if(isParameterReset(e)){change(field==1?x:0,field==0?y:0);return;}
        if(e.getNumberOfClicks()>1 && field>=0)return;
        dragAxis=field;dragInitial=field==1?y:x;gesturing=true;
        if(field<0)grabKeyboardFocus();
        for(int axis:{1,2})if(auto* p=processor.parameterFor(id,axis))p->beginChangeGesture();
        if(field<0)move(e.position);
    }
    void mouseDrag(const MouseEvent& e) override {
        if(!gesturing)return;
        if(dragAxis<0){move(e.position);return;}
        const double v=jlimit(-100.,100.,dragInitial+2.*std::round(-e.getDistanceFromDragStartY()/1.5));
        if(v!=(dragAxis?y:x))change(dragAxis?x:v,dragAxis?v:y);
    }
    void mouseUp(const MouseEvent&) override {endGesture();}
    bool keyPressed(const KeyPress& k) override {
        const auto key=k.getKeyCode();
        if(key==KeyPress::homeKey)change(0,0);
        else if(key==KeyPress::leftKey||key==KeyPress::rightKey)change(jlimit(-100.,100.,x+(key==KeyPress::leftKey?-2.:2.)),y);
        else if(key==KeyPress::upKey||key==KeyPress::downKey)change(x,jlimit(-100.,100.,y+(key==KeyPress::upKey?2.:-2.)));
        else return false;
        return true;
    }
private:
    Rectangle<float> plot() const {return grid.reduced(jmin(7.f,grid.getWidth()*.1f));}
    void dot(Graphics& g,double vx,double vy,float r) const {
        const auto a=plot();const auto px=a.getX()+(float)((vx+100.)/200.)*a.getWidth();
        const auto py=a.getY()+(float)((100.-vy)/200.)*a.getHeight();
        g.fillEllipse(px-r,py-r,r*2,r*2);
    }
    void move(Point<float> pos){
        const auto a=plot();
        auto snap=[](float t){return 2.*std::round(jlimit(0.f,1.f,t)*100.f)-100.;};
        change(snap((pos.x-a.getX())/a.getWidth()),snap((a.getBottom()-pos.y)/a.getHeight()));
    }
    void change(double nx,double ny){processor.changeVector(id,nx,ny,generation,gesturing);x=nx;y=ny;refresh();}
    void refresh(){
        for(int i=0;i<2;++i)if(!fields[i].isBeingEdited())fields[i].setText(panelValueText(i?y:x),dontSendNotification);
        repaint();
    }
    void endGesture(){
        if(!gesturing)return;
        for(int axis:{1,2})if(auto* p=processor.parameterFor(id,axis))p->endChangeGesture();
        gesturing=false;
    }
    Recall& processor;PanelArtwork& art;String id;uint64 generation;int outputs;
    double x,y,dragInitial=0;int dragAxis=-1;bool gesturing=false;Colour accent;Label title,fields[2];Rectangle<float> grid;
};

class SurfaceControl final : public Component {
    class PanelSlider final : public ResettableFace<Slider> {
    public:
        PanelSlider(ControlArtwork& a,PanelArtwork& skin) : ResettableFace<Slider>(skin),face(a) {}
        void startedDragging() override { dragStart=getValue(); }
        double snapValue(double attempted,DragMode mode) override {
            if (mode==notDragging || attempted<=getMinimum() || attempted>=getMaximum())
                return attempted;
            const double step=(getMaximum()-getMinimum())/100.;
            return jlimit(getMinimum(),getMaximum(),dragStart+std::round((attempted-dragStart)/step)*step);
        }
        double getValueFromText(const String& text) override {
            const double v=Slider::getValueFromText(text);
            return jlimit(getMinimum(),getMaximum(),panelTenth(v));
        }
        void paint(Graphics& g) override {
            auto area=getLocalBounds(); area.removeFromBottom(17);
            face.paint(g,area,valueToProportionOfLength(getValue()));
        }
    private:
        ControlArtwork& face;
        double dragStart=0.;
    };
public:
    SurfaceControl(Recall& owner, PanelArtwork& skin, const var& model,const String& groupName={})
        : processor(owner), art(skin), face(skin,model), generation(owner.generation), id(model["id"].toString()),
          low(model["min"]), high(model["max"]), resetValue(panelDefaultValue(model)), button(skin),slider(face,skin) {
        parameter=owner.parameterFor(id);
        const auto name=model["name"].toString(); const double value=model["value"];
        const auto ink=art.colour("ink"),readout=model.hasProperty("color")?ink:art.colour("link");
        grouped=groupName.isNotEmpty();
        const auto prefix=groupName+String::fromUTF8(" · ");
        art.styleLabel(label,grouped?11:13,grouped?art.colour("muted"):ink,!grouped);
        if(grouped)label.setJustificationType(Justification::centred);
        label.setText(grouped && name.startsWith(prefix)?name.substring(prefix.length()):name,dontSendNotification);
        addAndMakeVisible(label);
        if (model["type"].toString()=="button") {
            button.momentary=model["buttonMode"].toString()=="trigger";
            button.setClickingTogglesState(!button.momentary); button.setTriggeredOnMouseDown(button.momentary);
            button.setToggleState(!button.momentary && value==high,dontSendNotification);
            button.setTitle(name);
            displayedDown=value==high;
            button.paintFace=[this](Graphics& g) { face.paint(g,button.getLocalBounds(),displayedDown?1.:0.); };
            art.styleLabel(output,13,readout); output.setJustificationType(Justification::centred);
            output.setLookAndFeel(&art);
            output.setText(text(value),dontSendNotification); addAndMakeVisible(output);
            if (button.momentary) {
                button.onStateChange=[this] {
                    if (held==button.isDown()) return;
                    held=button.isDown();if(held)beginGesture();changeButton(held);if(!held)endGesture();
                };
            } else button.onClick=[this] { changeButton(button.getToggleState()); };
            button.resetParameter=[this]{resetButton();};
            output.addMouseListener(this,false);
            addAndMakeVisible(button);
        } else {
            const auto axis=model["orientation"].toString(); const bool vertical=axis=="vertical";
            if (model["type"].toString()=="knob") {
                slider.setSliderStyle(Slider::RotaryVerticalDrag);
                slider.setMouseDragSensitivity(150);
                slider.setVelocityModeParameters(1.,1,0.,false);
                slider.setRotaryParameters(degreesToRadians(225.f),degreesToRadians(495.f),true);
            } else slider.setSliderStyle(vertical?Slider::LinearVertical:Slider::LinearHorizontal);
            slider.setTitle(name);
            slider.textFromValueFunction=[this](double v){return text(v);};
            slider.setRange(low,high); slider.setValue(value,dontSendNotification);
            slider.setColour(Slider::textBoxTextColourId,readout);
            slider.setColour(Slider::textBoxBackgroundColourId,Colours::transparentBlack);
            slider.setColour(Slider::textBoxOutlineColourId,Colours::transparentBlack);
            slider.setLookAndFeel(&art); slider.setTextBoxStyle(Slider::TextBoxBelow,false,86,16);
            slider.onDragStart=[this]{beginGesture();};
            slider.onDragEnd=[this]{endGesture();};
            slider.onValueChange=[this]{processor.changeControl(id,slider.getValue(),generation,gesturing);};
            slider.resetParameter=[this]{
                processor.changeControl(id,resetValue,generation);
                slider.setValue(resetValue,dontSendNotification);
            };
            slider.addMouseListener(this,true);
            addAndMakeVisible(slider);
        }
    }
    ~SurfaceControl() override {
        slider.onValueChange=nullptr; slider.setLookAndFeel(nullptr); button.onStateChange=nullptr;
        if (held) processor.changeControl(id,low,generation,gesturing);
        endGesture();
    }
    void syncAutomation(){
        if(gesturing)return;
        const double v=parameter?parameter->actual(parameter->getValue()):processor.chain.panelPosition(id).x;
        if(slider.getParentComponent()!=nullptr)slider.setValue(v,dontSendNotification);
        else if(displayedDown!=(v==high)){
            displayedDown=v==high;
            if(!button.momentary)button.setToggleState(displayedDown,dontSendNotification);
            output.setText(text(v),dontSendNotification);button.repaint();
        }
    }
    void updateMeter(const var& readings) { if (face.setMeter(readings[Identifier(id)])) slider.repaint(); }
    void paint(Graphics& g) override { if(!grouped)art.surfaceCard(g,getLocalBounds().toFloat()); }
    void resized() override {
        auto body=grouped?getLocalBounds():getLocalBounds().reduced(9,6);
        label.setBounds(body.removeFromTop(grouped?16:22).reduced(3,0)); body.removeFromTop(1);
        slider.setBounds(body); output.setBounds(body.removeFromBottom(16)); body.removeFromBottom(1); button.setBounds(body);
    }
private:
    void resetButton(){
        button.setToggleState(false,dontSendNotification);
        changeButton(false);
    }
    void mouseDown(const MouseEvent& e) override {
        if(e.eventComponent==&output)button.hideKeyboardCue();
        if(slider.isParentOf(e.eventComponent))slider.hideKeyboardCue();
        if(!isParameterReset(e))return;
        if(e.eventComponent==&output){resetButton();return;}
        if(slider.isParentOf(e.eventComponent)){
            resettingReadout=true;
            slider.resetParameter();
        }
    }
    void mouseUp(const MouseEvent&) override {
        if(resettingReadout){resettingReadout=false;slider.hideTextBox(true);}
    }
    String text(double v) const { return (low<0 && high>0 && panelTenth(v)>0.?"+":"")+panelValueText(v)+"%"; }
    void changeButton(bool down) {
        displayedDown=down;
        const double v=down?high:low; processor.changeControl(id,v,generation,gesturing);
        output.setText(text(v),dontSendNotification); button.repaint();
    }
    Recall& processor; PanelArtwork& art; ControlArtwork face;
    PanelParameter* parameter=nullptr;
    bool gesturing=false,displayedDown=false,grouped=false;
    void beginGesture(){if(parameter && !gesturing){parameter->beginChangeGesture();gesturing=true;}}
    void endGesture(){if(gesturing){parameter->endChangeGesture();gesturing=false;}}
    uint64 generation; String id; double low,high,resetValue;
    Label label,output; ResettableFace<SurfaceButton> button; PanelSlider slider; bool held=false,resettingReadout=false;
};

class SurfaceControlGroup final : public Component {
public:
    SurfaceControlGroup(Recall& owner,PanelArtwork& skin,const var& group,const std::map<String,var>& models):art(skin){
        const auto name=group["name"].toString();
        setName(name);art.styleLabel(title,13,art.colour("ink"),true);title.setText(name,dontSendNotification);
        addAndMakeVisible(title);
        for(const auto& member:*group["members"].getArray()){
            auto channel=std::make_unique<SurfaceControl>(owner,art,models.at(member.toString()),name);
            addAndMakeVisible(*channel);channels.push_back(std::move(channel));
        }
    }
    void syncAutomation(){for(auto& channel:channels)channel->syncAutomation();}
    void updateMeter(const var& readings){for(auto& channel:channels)channel->updateMeter(readings);}
    void paint(Graphics& g) override {art.surfaceCard(g,getLocalBounds().toFloat());}
    void resized() override {
        auto body=getLocalBounds().reduced(8,5);
        title.setBounds(body.removeFromTop(22));body.removeFromTop(1);
        const int rows=(int)channels.size()/2,gap=4;
        for(int i=0;i<(int)channels.size();++i){
            const auto col=i%2,row=i/2;
            const int x=col*(body.getWidth()+gap)/2,y=row*(body.getHeight()+gap)/rows;
            const int right=(col+1)*(body.getWidth()+gap)/2-gap,bottom=(row+1)*(body.getHeight()+gap)/rows-gap;
            channels[(size_t)i]->setBounds(body.getX()+x,body.getY()+y,jmax(0,right-x),jmax(0,bottom-y));
        }
    }
private:
    PanelArtwork& art;Label title;
    std::vector<std::unique_ptr<SurfaceControl>> channels;
};

class ModReadout final : public Component {
public:
    ModReadout(Recall& p,const var& model,PanelArtwork& skin)
        : owner(p),art(skin),generation(p.generation),id(model["id"].toString()) {
        setName(model["name"].toString());title.setText(getName(),dontSendNotification);
        art.styleLabel(title,13,art.colour("ink"),true); addAndMakeVisible(title);
        const auto kind=model["kind"].toString();
        sampler=isSamplerKind(kind);
        if(sampler)sampleName=model["sample"]["name"].toString();
        if(kind=="textModulator"){
            auto preview=model.clone();
            const TextPattern pattern(model["text"].toString());
            Array<var> values,rests;
            for(auto v:pattern.values)values.add(v);
            for(bool rest:pattern.rests)rests.add(rest);
            preview.getDynamicObject()->setProperty("textRests",rests);
            preview.getDynamicObject()->setProperty("textValues",values);
            trace=art.drawing(art.call("bridgeModTrace",{preview,art.theme}));
        }else if(!isAudioUtility(kind) && kind!="audioMixer" && kind!="modMixer")trace=art.drawing(art.call("bridgeModTrace",{model,art.theme}));
        const bool envelope=kind=="adsr" || kind=="ad" || kind=="ar" || kind=="segments";
        bipolar=!sampler && !isAudioUtility(kind) && !envelope && kind!="trigger" && kind!="textModulator" && kind!="follower" && kind!="spectrumFollower" && kind!="audioMixer" && (bool)model.getProperty("bipolar",kind!="random");
        oscillator=kind=="lfo" || kind=="curves" || kind=="wavetable" || kind=="sh" || kind=="random";
        if(sampler || (kind=="trigger" && model.getProperty("mode","free").toString()!="free")){
            button.momentary=true;button.setTriggeredOnMouseDown(true);button.setWantsKeyboardFocus(true);
            button.setButtonText(sampler?String::fromUTF8("试听"):String("Trigger"));button.setTitle(model["name"].toString()+" · Note On");
            if(sampler)button.setEnabled(sampleName.isNotEmpty() && !(bool)model["bypass"]);
            button.setLookAndFeel(&art);
            button.setColour(TextButton::buttonColourId,art.colour("card")); button.setColour(TextButton::buttonOnColourId,art.colour("accent"));
            button.setColour(TextButton::textColourOffId,art.colour("ink")); button.setColour(TextButton::textColourOnId,Colours::black);
            button.onStateChange=[this]{if(held!=button.isDown()){held=button.isDown();owner.audition(id,held,generation);}};
            addAndMakeVisible(button);
        }
    }
    ~ModReadout() override {button.onStateChange=nullptr;if(held)owner.audition(id,false,generation);}
    void update(const var& levels,bool rendered){
        const auto& reading=levels[Identifier(id)];
        if(sampler){
            const double next=rendered?(double)reading.getProperty("position",-1.):-1.;
            if(playhead!=next){playhead=next;repaint();}
            return;
        }
        const double now=Time::getMillisecondCounterHiRes();
        if(rendered)lastRender=now;
        if((bool)reading["signal"] || (bool)reading["gatePulse"])lastSignal=now;
        const bool live=trace && now-lastRender<160 && (oscillator || now-lastSignal<1024);
        if(live!=showTrace){showTrace=live;filled=0;repaint();}
        if(live){
            const auto& points=reading["trace"];
            for(int i=0;i+1<points.size();i+=2){
                trail[head]={(float)(double)points[i],(float)(double)points[i+1]};
                head=(head+1)%ScopeWindow::capacity;filled=jmin(filled+1,ScopeWindow::capacity);
            }
            if(points.size())repaint();
        }
        const double next=reading["value"]; const bool high=reading["gate"];
        if (value!=next || gate!=high) { value=next;gate=high;repaint(); }
    }
    void paint(Graphics& g) override {
        art.surfaceCard(g,getLocalBounds().toFloat());
        auto scope=getLocalBounds().reduced(9,6); scope.removeFromTop(24);
        if (button.isVisible()) scope.removeFromBottom(34);
        scope=scope.withHeight(jmin(scope.getHeight(),68));
        const auto box=scope.toFloat().reduced(.5f);
        if (art.theme.hasProperty("surfaceBase")) art.well(g,box,6.5f);
        else {
            g.setColour(art.colour("canvas"));g.fillRoundedRectangle(box,6.5f);
            g.setColour(art.colour("edge"));g.drawRoundedRectangle(box,6.5f,1.f);
        }
        auto inner=scope.reduced(11,0); inner.removeFromTop(9);
        auto reading=scope.reduced(9,3).removeFromBottom(15);
        const auto wave=inner.removeFromTop(jlimit(0,38,scope.getHeight()-29));
        if(trace && !wave.isEmpty()) trace->draw(g,showTrace?.2f:1.f,RectanglePlacement(RectanglePlacement::stretchToFit)
                                      .getTransformToFit(Rectangle<float>(106,32),wave.toFloat()));
        if(sampler){
            if(playhead>=0 && !wave.isEmpty()){
                g.setColour(art.colour("ink"));g.drawVerticalLine(wave.getX()+roundToInt(playhead*wave.getWidth()),(float)wave.getY(),(float)wave.getBottom());
            }
            g.setFont(art.fonts->font(11));g.setColour(art.colour("muted"));
            g.drawText(sampleName.isEmpty()?String::fromUTF8("未加载采样"):sampleName,reading,Justification::centredLeft);
            return;
        }
        if(showTrace && filled && !wave.isEmpty()){
            const auto plot=wave.toFloat().reduced(2.f);
            auto y=[&](float v){return plot.getBottom()-plot.getHeight()*jlimit(0.f,1.f,bipolar?(1+v)*.5f:v);};
            Path centre,peaks;
            for(int i=0;i<filled;++i){
                const auto col=trail[(head-filled+i+ScopeWindow::capacity)%ScopeWindow::capacity];
                const auto x=plot.getRight()-(filled-1-i)*plot.getWidth()/(ScopeWindow::capacity-1);
                const auto mid=y((col.low+col.high)*.5f);
                if(i==0)centre.startNewSubPath(x,mid);else centre.lineTo(x,mid);
                peaks.startNewSubPath(x,y(col.low));peaks.lineTo(x,y(col.high));
            }
            g.setColour(art.colour("wireMod"));g.strokePath(peaks,PathStrokeType(1.f));g.strokePath(centre,PathStrokeType(1.5f));
            g.fillEllipse(plot.getRight()-2,y((float)value)-2,4,4);
        }
        g.setFont(art.fonts->font(11));g.setColour(art.colour("muted"));
        g.drawText((gate?String::fromUTF8("Gate · "):String())+art.fonts->tabular(panelValueText(value)),reading,Justification::centredRight);
        const auto lane=trace?reading.withWidth(reading.getWidth()/3).withSizeKeepingCentre(reading.getWidth()/3,3).toFloat():
            wave.withSizeKeepingCentre(wave.getWidth(),6).toFloat();
        const float zero=bipolar?.5f:0.f,level=(float)jlimit(0.,1.,bipolar?(value+1.)*.5:value);
        g.setColour(art.colour("edge"));g.fillRoundedRectangle(lane,1.5f);
        g.setColour(art.colour("link"));g.fillRect(lane.getX()+jmin(zero,level)*lane.getWidth(),lane.getY(),
                                                   std::abs(level-zero)*lane.getWidth(),lane.getHeight());
    }
    void resized() override {auto r=getLocalBounds().reduced(9,6);title.setBounds(r.removeFromTop(22).reduced(3,0));button.setBounds(r.removeFromBottom(30));}
private:
    Recall& owner;PanelArtwork& art;uint64 generation;String id;std::unique_ptr<Drawable> trace;
    std::array<ScopeWindow::Column,ScopeWindow::capacity> trail{};
    int head=0,filled=0;
    double lastRender=-1.e10,lastSignal=-1.e10;
    bool oscillator=false,showTrace=false;
    bool sampler=false;String sampleName;double playhead=-1.;
    Label title;SurfaceButton button;bool held=false,bipolar=false,gate=false;double value=0;
};

class RecallEditor final : public AudioProcessorEditor, private Timer {
public:
    explicit RecallEditor(Recall& p) : AudioProcessorEditor(p), processor(p) {
        setOpaque(true);
        dark=usesDarkPalette();
        theme = JSON::parse(String::fromUTF8(BinaryData::theme_json, BinaryData::theme_jsonSize));
        presets.setButtonText(String::fromUTF8("Presets")); presets.setTitle(String::fromUTF8("Preset Library"));
        presets.setTooltip(String::fromUTF8("Browse snapshots in the preset folder")); presets.setWantsKeyboardFocus(true);
        presets.setClickingTogglesState(true);
        presets.onClick = [this] { showPresetBrowser(presets.getToggleState()); };
        addAndMakeVisible(presets); addChildComponent(presetBrowser);
        load.setButtonText("Load");load.setTitle("Load");load.setTooltip("Open a .vspst file");
        load.onClick=[this]{presetBrowser.choosePresetFile();};
        addChildComponent(load);
        snapshotToggle.setTitle("Snapshot");snapshotToggle.setEdgeIndent(6);
        snapshotToggle.setTooltip("Show or hide panel Snapshots");snapshotToggle.setClickingTogglesState(true);
        snapshotToggle.onClick=[this]{
            const bool open=snapshotToggle.getToggleState();
            processor.snapshotsOpen=open;
            const auto size=getLocalBounds().getBottomRight()+Point<int>(open?drawerSpace:-drawerSpace,0);
            updatePageVisibility();updateWindowFit(size);resized();
            if(open)snapshotPanel.sync(true);
            processor.updateHostDisplay(AudioProcessor::ChangeDetails().withNonParameterStateChanged(true));
        };
        addChildComponent(snapshotToggle);addChildComponent(snapshotPanel);
        for(auto* b:{&undo,&redo}){
            const bool forward=b==&redo;
            b->setTitle(forward?"Redo":"Undo");b->setTooltip(forward?"Redo (Ctrl+Shift+Z)":"Undo (Ctrl+Z)");
            b->setEdgeIndent(6);b->setMouseClickGrabsKeyboardFocus(false);
            b->addShortcut(KeyPress('Z',ModifierKeys::ctrlModifier|(forward?ModifierKeys::shiftModifier:0),0));
            b->onClick=[this,forward]{if(workspace)workspace->requestHistory(forward);};
            addChildComponent(*b);
        }
        presetBrowser.onLoad = [this](const File& file) {
            if (browsingInEditMode()) finishPresetSelection(file);
            else loadSnapshot(file);
        };
        presetBrowser.onCreate=[this](const File& file,String& reviewed){
            auto result=processor.createPreset(file,reviewed);
            if (result.wasOk() && browsingInEditMode()) createdPreset=file;
            return result;
        };
        presetBrowser.onClose = [this] {
            if (browsingInEditMode()) finishPresetSelection({});
            else showPresetBrowser(false);
        };
        addAndMakeVisible(list);
        edit.setTitle("Edit");
        edit.setTooltip("Edit");
        edit.onClick = [this] {
            if (browsingInEditMode()) { finishPresetSelection({}); return; }
            if (exitPending) return;
            if (!processor.editorView.editing) {
                enterEditMode();
            } else if (!workspaceVisible || !workspace || !workspace->requestExit()) {
                leaveEditMode();
            } else {
                exitPending=true;
                edit.setEnabled(false);
            }
        };
        addAndMakeVisible(edit);
        bypass.setTitle("Bypass");
        bypass.setClickingTogglesState(true);
        bypass.setEdgeIndent(6);
        bypass.onStateChange = [this] {
            bypass.setTooltip(String::fromUTF8(bypass.getToggleState() ? "Bypass On · Enable Effect Chain" : "Bypass Effect Chain"));
        };
        bypass.onStateChange();
        addAndMakeVisible(bypass);
        bypassAttachment = std::make_unique<ButtonParameterAttachment>(*processor.bypass, bypass);
        addChildComponent(mode);mode.onClick=[this]{showMods=!showMods;refresh();};
        addChildComponent(panel); addChildComponent(viewport);
        viewport.setScrollBarsShown(true,false); viewport.setViewedComponent(&modGrid,false);
        list.setMultiLine(true); list.setReadOnly(true); list.setScrollbarsShown(true);
        list.setIndents(14, 10); list.setFont(FontOptions(15));
        addChildComponent(errorMessage);errorMessage.setTitle("Error");
        errorMessage.setMultiLine(true);errorMessage.setReadOnly(true);errorMessage.setFont(FontOptions(13));
        errorMessage.setColour(TextEditor::backgroundColourId,Colours::transparentBlack);
        errorMessage.setColour(TextEditor::outlineColourId,Colours::transparentBlack);
        setResizable(true,true);setResizeLimits(430,280,1920,1440);
        freeWindowBounds=getConstrainer();
        const auto& view=processor.editorView;
        if (view.application || view.editing) fittedGeneration=processor.generation;
        auto size=view.editing ? view.workspace.value_or(defaultEditSize()) : view.application.value_or(Point<int>(560,340));
        setSize(size.x,size.y);
        if (view.editing) {
            artwork.theme=theme[dark ? "dark" : "light"];
            hideApplication();
            applyChromeColours();
            edit.setTitle("Back");edit.setTooltip("Back");
            startTimerHz(30);
        } else refresh();
    }
    ~RecallEditor() override {
        stopTimer();stopSharingan();
        setConstrainer(freeWindowBounds);
        auto& view=processor.editorView;
        if (workspaceVisible || restoring) view.workspace=getLocalBounds().getBottomRight();
        else if (!view.editing) view.application=suspendedPanelSize.value_or(getLocalBounds().getBottomRight());
        if (workspace) {
            workspace->setVisible(false);
            workspace->disconnect();
            if (view.editing) processor.studio->closeViews();
            workspace.reset();
        }
    }
    void parentSizeChanged() override { resized(); }
    void parentHierarchyChanged() override {
        AudioProcessorEditor::parentHierarchyChanged();
        auto* peer=getPeer();
        if(!peer || (!isOnDesktop() && !(processor.wrapperType==AudioProcessor::wrapperType_VST3
                && getParentComponent()==&peer->getComponent()))){backdrop.attach(nullptr);return;}
        backdrop.attach(peer->getNativeHandle());
        const int renderer=peer->getAvailableRenderingEngines().indexOf(appearance->gpuEnabled()?"Direct2D":"Software Renderer");
        if(renderer>=0 && peer->getCurrentRenderingEngine()!=renderer)peer->setCurrentRenderingEngine(renderer);
    }
    void setScaleFactor(float scale) override {
        AudioProcessorEditor::setScaleFactor(scale);
        resized();
    }
    void resized() override {
        auto visible=getLocalBounds();
        // A host may grant less space than the editor requested.
        if(auto* parent=getParentComponent();parent!=nullptr && !parent->getLocalBounds().isEmpty())
            visible=visible.getIntersection(getLocalArea(parent,parent->getLocalBounds()));
        auto bounds = visible.reduced(margin);
        auto bar = bounds.removeFromTop(barHeight);
        const int loadWidth=54;
        const int snapshotWidth=32;
        const bool compact = bar.getWidth() < 230+(mode.isVisible()?102:0)+(snapshotToggle.isVisible()?snapshotWidth+6:0)+(load.isVisible()?loadWidth+6:0);
        bypass.setBounds(bar.removeFromLeft(32));
        bar.removeFromLeft(6);
        const bool editing=processor.editorView.editing;
        edit.setButtonText(browsingInEditMode() ? "Back to Edit Mode" : editing ? "Back" : "Edit");
        edit.setBounds(bar.removeFromLeft(editing ? 130 : compact ? 80 : 116));
        bar.removeFromLeft(6);
        for(auto* b:{&undo,&redo}){
            b->setVisible(workspaceVisible && editing && !browsingInEditMode());
            if(b->isVisible()){b->setBounds(bar.removeFromLeft(32));bar.removeFromLeft(4);}
        }
        if (presets.isVisible()) presets.setBounds(bar.removeFromRight(compact ? 54 : 70));
        if (load.isVisible()) {
            if (presets.isVisible()) bar.removeFromRight(6);
            load.setBounds(bar.removeFromRight(loadWidth));
        }
        if(snapshotToggle.isVisible()){bar.removeFromRight(6);snapshotToggle.setBounds(bar.removeFromRight(snapshotWidth));}
        if (mode.isVisible()) {
            bar.removeFromRight(6);
            mode.setButtonText(showMods ? "Panel" : compact ? "Mods" : "Modulators");
            mode.setBounds(bar.removeFromRight(compact ? 56 : 96));
        }
        bounds.removeFromTop(barGap);
        if (workspace) workspace->setBounds(bounds);
        if (workspaceVisible) {
            if (browsingInEditMode()) presetBrowser.setBounds(bounds);
            return;
        }
        errorMessage.setBounds(bounds.removeFromTop(errorRowHeight()));
        presetBrowser.setBounds(bounds);
        if(snapshotPanel.isVisible()){
            auto drawer=visible.reduced(panelEdge);drawer.removeFromTop(panelChrome().getTop()-panelEdge);
            snapshotPanel.setBounds(drawer.removeFromLeft(drawerSpace-panelEdge));
            bounds.removeFromLeft(drawerSpace);
        }
        list.setBounds(bounds);viewport.setBounds(bounds);
        if(panel.isVisible()){
            const auto room=panelChrome().subtractedFrom(visible);
            if(!room.isEmpty() && !panel.getLocalBounds().isEmpty())
                panel.setTransform(RectanglePlacement(RectanglePlacement::centred).getTransformToFit(
                    panel.getLocalBounds().toFloat(),room.toFloat()));
        }
        if(viewport.isVisible()) layoutModulators();
        if(!editing && isShowing()){
            repaint();
            if(auto* peer=getPeer())peer->performAnyPendingRepaintsNow();
        }
    }
    void paint(Graphics& g) override {
        g.fillAll(colour("panel"));
        if (dark) {
            const auto bar = getLocalBounds().withHeight(margin+barHeight+barGap).reduced(5,4);
            artwork.relief(g,bar.toFloat(),9.f,colour("surfaceBase"),colour("chrome"),false);
            if (!workspaceVisible && !restoring && !presetBrowser.isVisible()) artwork.well(g,performanceBackground().toFloat());
        } else if (panel.isVisible()) {
            g.setColour(colour("canvas")); g.fillRect(performanceBackground());
        }
    }
private:
    bool browsingInEditMode() const { return workspaceVisible && presetBrowser.isVisible(); }
    void beginPresetSelection() {
        require(workspaceVisible && !exitPending && !browsingInEditMode(), "The editing workspace is unavailable.");
        chosenPreset=File(); createdPreset=File();
        workspace->setVisible(false);
        presetBrowser.setCurrentFile(processor.sourceFile);
        presetBrowser.setEnabled(true); presetBrowser.setVisible(true);
        load.setEnabled(true); load.setVisible(true);
        edit.setTitle("Back to Edit Mode"); edit.setTooltip("Back to Edit Mode");
        resized(); presetBrowser.opened();
    }
    void finishPresetSelection(const File& file) {
        chosenPreset=file;
        presetBrowser.setVisible(false); presetBrowser.setEnabled(false);
        load.setVisible(false); load.setEnabled(false);
        edit.setTitle("Back"); edit.setTooltip("Back");
        resized(); workspace->setVisible(true);
        workspace->presetBrowserClosed();
    }
    void showPresetBrowser(bool show) {
        processor.editorView.presetBrowserOpen=show;
        presetBrowser.setVisible(show); presets.setToggleState(show,dontSendNotification);
        updatePageVisibility(); updateWindowFit(); resized();
        if (show) presetBrowser.opened();
        else {
            if (isShowing()) presets.grabKeyboardFocus();
        }
    }
    void loadSnapshot(const File& file) {
        editorError.clear();
        const bool wasBrowsing=presetBrowser.isVisible();
        const bool loaded = processor.loadFile(file);
        refresh();
        if (loaded && wasBrowsing) showPresetBrowser(false);
    }
    enum class ContentPage { empty, panel, modulators };
    void updatePageVisibility() {
        const bool browsing = presetBrowser.isVisible();
        load.setVisible(browsing&&!processor.editorView.editing);
        mode.setVisible(hasBothPages && !browsing);
        snapshotToggle.setVisible(!browsing && !processor.editorView.editing);
        snapshotToggle.setToggleState(processor.snapshotsOpen.load(),dontSendNotification);
        snapshotPanel.setVisible(snapshotToggle.isVisible() && snapshotToggle.getToggleState());
        if(snapshotPanel.isVisible())snapshotPanel.sync();
        panel.setVisible(!browsing && contentPage == ContentPage::panel);
        viewport.setVisible(!browsing && contentPage == ContentPage::modulators);
        list.setVisible(!browsing && contentPage == ContentPage::empty);
        startTimerHz(panel.isVisible() || viewport.isVisible() ? 25 : 4);
    }
    Point<int> defaultEditSize() const {
        const auto& displays=Desktop::getInstance().getDisplays();
        const auto* display=getPeer() ? displays.getDisplayForRect(getScreenBounds()) : displays.getPrimaryDisplay();
        const auto available=display ? getLocalArea(nullptr,display->userArea.reduced(16,32)) : Rectangle<int>(1240,820);
        return {jlimit(430,1240,available.getWidth()),jlimit(280,820,available.getHeight())};
    }
    void stopSharingan(){
        if(!sharingan)return;
        sharingan->disconnect();sharingan.reset();
        const ScopedLock lock(processor.control);
        processor.studio->run(object({{"cmd","canvasEditors"},{"enabled",false}}));
    }
    void syncSharingan(){
        if(mirrorCards.empty() || !panel.isShowing() || processor.editorView.editing || !getPeer()){
            stopSharingan();return;
        }
        if(sharingan && mirrorGeneration!=processor.generation)stopSharingan();
        if(!sharingan){
            if(mirrorFailed)return;
            mirrorGeneration=processor.generation;
            sharingan=std::make_unique<EmbeddedEditor>([this](const var& req)->var{
                const auto cmd=req["cmd"].toString();
                if(cmd=="appearance")return object({{"mode",appearance->current()},{"dark",usesDarkPalette()},{"gpu",appearance->gpuEnabled()}});
                if(cmd=="editorBoot")return object({{"active",true},{"sharingan",true},{"dark",usesDarkPalette()}});
                if(cmd=="editorPresented")return {};
                if(cmd=="editorError"){editorError=req["message"].toString();mirrorFailed=true;return {};}
                const ScopedLock guard(processor.control);
                require(!processor.editorView.editing && mirrorGeneration==processor.generation,"Sharingan source changed.");
                static const StringArray allowed{"chain","patch","parameters","editContext","floatingEditors","editPatch","bypass","modGate","importSample","snapSample","stopSample","graphStatus","canvasEditors","canvasEditorStatus"};
                require(allowed.contains(cmd),"Unavailable Sharingan command.");
                return processor.editCommand(req);
            });
            panel.addAndMakeVisible(*sharingan);
            sharingan->setBounds(mirrorBounds);
            try{sharingan->start(Chain::bridgeModule().getChildFile("Contents/Resources/Editor/RigLoom Editor.exe"),colour("canvas"));}
            catch(const std::exception& e){editorError=String::fromUTF8(e.what());mirrorFailed=true;stopSharingan();refresh();return;}
        }
        if(!sharingan->running()||mirrorFailed){mirrorFailed=true;stopSharingan();return;}
        sharingan->setBounds(mirrorBounds);sharingan->clipToCards(mirrorCards);
    }
    void ensureWorkspace() {
        if (workspace) return;
        const auto session=++sessionNumber;
        shellReady=false;
        editGeneration=processor.generation;
        workspace=std::make_unique<EmbeddedEditor>([this,session](const var& request)->var {
            const auto cmd=request["cmd"].toString();
            if (cmd=="appearance")
                return object({{"mode",appearance->current()},{"dark",usesDarkPalette()},{"gpu",appearance->gpuEnabled()}});
            if(cmd=="setGpu"){
                const auto result=appearance->saveGpu((bool)request["enabled"]);
                require(result.wasOk(),result.getErrorMessage());return {};
            }
            if (cmd=="setAppearance") {
                const auto result=appearance->save(request["mode"].toString());
                require(result.wasOk(),result.getErrorMessage());
                return usesDarkPalette();
            }
            const ScopedLock guard(processor.control);
            if (cmd=="editorBoot") {
                shellReady=true;
                return object({{"active",processor.editorView.editing},{"dark",usesDarkPalette()}});
            }
            if (cmd=="editorPresented" || cmd=="exitEdit" || cmd=="editorError") {
                const auto message=request["message"].toString();
                Component::SafePointer<RecallEditor> safe(this);
                MessageManager::callAsync([safe,session,cmd,message] {
                    if (!safe || safe->sessionNumber!=session || !safe->workspace) return;
                    if (cmd=="editorPresented") safe->presentWorkspace();
                    else {
                        if (cmd=="editorError") safe->editorError=message;
                        safe->leaveEditMode();
                    }
                });
                return {};
            }
            require(processor.editorView.editing && processor.generation==editGeneration,"The edit session has closed.");
            if (cmd=="browsePresets") { beginPresetSelection(); return {}; }
            if (cmd=="presetChoice") return object({{"selected",chosenPreset.getFullPathName()},{"created",createdPreset.getFullPathName()}});
            auto result=processor.editCommand(request);
            undo.setEnabled(!processor.undoSteps.empty());redo.setEnabled(!processor.redoSteps.empty());
            editGeneration=processor.generation;
            return result;
        });
        addChildComponent(*workspace);
        resized();
        workspace->start(Chain::bridgeModule().getChildFile("Contents/Resources/Editor/RigLoom Editor.exe"),colour("canvas"));
    }
    void enterEditMode() {
        const ScopedLock lock(processor.control);
        auto& view=processor.editorView;
        if (!view.editing) view.application=suspendedPanelSize.value_or(getLocalBounds().getBottomRight());
        suspendedPanelSize.reset();setConstrainer(freeWindowBounds);
        stopSharingan();mirrorFailed=false;
        view.editing=true;
        processor.morphing=false;
        snapshotToggle.setEnabled(false);snapshotPanel.setEnabled(false);
        editorError.clear();
        try {
            if (workspace && !workspace->running()) workspace.reset();
            if (processor.unresolvedProject) throw std::runtime_error(processor.error.toStdString());
            ensureWorkspace();
            editGeneration=processor.generation;
            openingSize=getLocalBounds().getBottomRight();
            const auto size=restoring ? openingSize : view.workspace.value_or(defaultEditSize());
            workspace->activate({size.x-2*margin,size.y-2*margin-barHeight-barGap});
            edit.setTitle("Back"); edit.setTooltip("Back");
            presets.setEnabled(false); load.setEnabled(false); mode.setEnabled(false);
            panel.setEnabled(false); viewport.setEnabled(false); presetBrowser.setEnabled(false);
            resized(); startTimerHz(25);
        } catch(const std::exception& e) {
            editorError=String::fromUTF8(e.what());
            leaveEditMode();
        }
    }
    void hideApplication() {
        for(Component* c : std::initializer_list<Component*>{&panel,&viewport,&list,&mode,&presets,&load,&presetBrowser,&errorMessage,&snapshotToggle,&snapshotPanel}) c->setVisible(false);
    }
    void presentWorkspace() {
        if (!processor.editorView.editing || workspaceVisible || exitPending) return;
        workspaceVisible=true;
        const auto current=getLocalBounds().getBottomRight();
        const auto size=restoring || current!=openingSize ? current : processor.editorView.workspace.value_or(defaultEditSize());
        restoring=false;
        // Nothing below the toolbar changes until the actual graph has finished laying out.
        hideApplication();
        setSize(size.x,size.y);
        resized();
        workspace->setVisible(true);
        { const ScopedLock lock(processor.control); processor.controlsEdited=true; }
        startTimerHz(4);
    }
    void leaveEditMode() {
        const ScopedLock lock(processor.control);
        auto& view=processor.editorView;
        if (workspaceVisible || restoring) view.workspace=getLocalBounds().getBottomRight();
        const bool restoreApp=workspaceVisible || restoring;
        // Before the boot handshake no document has loaded and no graph requests are in flight.
        // A fast cancel/re-enter can use that same invisible process.
        const bool keepStartingShell=workspace && !shellReady && workspace->running() && editorError.isEmpty();
        warmAttempted=editorError.isNotEmpty();
        view.editing=false; restoring=false; exitPending=false; workspaceVisible=false;
        view.presetBrowserOpen=false;
        if (workspace && !keepStartingShell) {
            ++sessionNumber;
            workspace->disconnect();
            workspace->setVisible(false);
            processor.studio->closeViews();
            workspace.reset();
        }
        presets.setEnabled(true); load.setEnabled(true); mode.setEnabled(true);
        snapshotToggle.setEnabled(true);snapshotPanel.setEnabled(true);
        panel.setEnabled(true); viewport.setEnabled(true); presetBrowser.setEnabled(true);
        edit.setEnabled(true);
        edit.setTitle("Edit"); edit.setTooltip("Edit");
        presets.setToggleState(false,dontSendNotification); presetBrowser.setVisible(false);
        presets.setVisible(true);
        if (view.application) fittedGeneration=processor.generation;
        refresh(restoreApp?view.application:std::nullopt);
    }
    int errorRowHeight() const { return errorMessage.isVisible()?38:0; }
    void layoutModulators() {
        int width=jmax(100,viewport.getWidth()-viewport.getScrollBarThickness()-2);
        int columns=jmax(1,width/modColumnWidth);
        int rows=((int)widgets.size()+columns-1)/columns;
        modGrid.setSize(width,jmax(1,rows*modRowHeight));
        for (int i=0;i<(int)widgets.size();++i)
            widgets[i]->setBounds((i%columns)*width/columns,(i/columns)*modRowHeight,width/columns-6,modRowHeight-6);
    }
    bool isPreferredPage() const {
        return panel.isVisible() || (viewport.isVisible() && !mode.isVisible());
    }
    BorderSize<int> panelChrome() const {
        return {margin+barHeight+barGap+errorRowHeight(),panelEdge+(snapshotPanel.isVisible()?drawerSpace:0),panelEdge,panelEdge};
    }
    Rectangle<int> performanceBackground() const {
        return panel.isVisible()?getLocalArea(&panel,panel.getLocalBounds()):list.getBounds();
    }
    Point<int> availableWindowSize() const {
        // The host owns the outer window. Measure its display in editor units, including host scaling.
        const auto* limits=freeWindowBounds;
        Rectangle<int> available(limits->getMaximumWidth(),limits->getMaximumHeight());
        const auto& displays=Desktop::getInstance().getDisplays();
        const auto* display=getPeer()?displays.getDisplayForRect(getScreenBounds()):displays.getPrimaryDisplay();
        if(display!=nullptr){
            const auto workArea=getLocalArea(nullptr,display->userArea.reduced(16,32));
            available=available.getIntersection(workArea.withZeroOrigin());
        }
        return {jmax(limits->getMinimumWidth(),available.getWidth()),jmax(limits->getMinimumHeight(),available.getHeight())};
    }
    void configurePanelBounds() {
        const int toolbarWidth=2*margin+248+(hasBothPages?62:0);
        panelBounds.configure(panel.getLocalBounds().getBottomRight(),panelChrome(),toolbarWidth,availableWindowSize(),snapshotPanel.isVisible()?128:1);
        setConstrainer(&panelBounds);
    }
    void fitWindowToContent() {
        Point<int> preferred;
        if(panel.isVisible()){
            configurePanelBounds();
            const auto chrome=panelChrome();
            preferred=panelBounds.fitInside({panel.getWidth()+chrome.getLeftAndRight(),panel.getHeight()+chrome.getTopAndBottom()});
        }else{
            constexpr int frameWidth=2*margin;
            const auto maximum=availableWindowSize();
            const int width=jmin(560,maximum.x);
            const int columns=jmax(1,(width-frameWidth-viewport.getScrollBarThickness()-2)/modColumnWidth);
            const int rows=((int)widgets.size()+columns-1)/columns;
            preferred={width,jlimit(freeWindowBounds->getMinimumHeight(),maximum.y,
                frameWidth+barHeight+barGap+errorRowHeight()+rows*modRowHeight)};
        }
        if(getPeer()==nullptr)provisionalSize=preferred;
        setSize(preferred.x,preferred.y);
    }
    bool usesDarkPalette() const {
        return RigLoomAppearance::usesDarkPalette(appearance->current(),Desktop::getInstance().isDarkModeActive());
    }
    void timerCallback() override {
        syncSharingan();
        const bool nextDark=usesDarkPalette();
        if (nextDark!=dark) {
            dark=nextDark;
            if (workspaceVisible || restoring) {
                artwork.theme=theme[dark ? "dark" : "light"];
                applyChromeColours();
            } else refresh();
            if(sharingan)sharingan->applyTheme(dark,colour("canvas"));
            if (workspace) workspace->applyTheme(dark,colour("canvas"));
        }
        if (!workspace && getPeer() && isShowing()) {
            if (processor.editorView.editing) { enterEditMode(); return; }
            // Warm the WebView on edit-button intent. Audio graph and library are loaded only on entry.
            if (!warmAttempted && (edit.isMouseOver() || edit.hasKeyboardFocus(false))) {
                warmAttempted=true;
                const ScopedLock lock(processor.control);
                try { ensureWorkspace(); }
                catch (const std::exception&) { workspace.reset(); }
            }
        }
        if (workspace && processor.editorView.editing) {
            const ScopedLock g(processor.control);
            if (!workspace->running() || editGeneration!=processor.generation) {
                if (!workspace->running()) editorError="The embedded editor stopped. Click Edit to retry.";
                leaveEditMode();
            }
            return;
        }
        if(restoring)return;
        if (seen != processor.revision.load()) refresh();
        if(provisionalSize && getPeer()!=nullptr){
            // The editor may be created before the host places it on its final display.
            const auto initial=*provisionalSize;
            provisionalSize.reset();
            if(getLocalBounds().getBottomRight()==initial && isPreferredPage())fitWindowToContent();
        }
        if(panel.isVisible()){
            const ScopedTryLock lock(processor.control);
            if(lock.isLocked() && viewGeneration==processor.generation){
                processor.flushAutomation();
                for(const auto& w:widgets){
                    if(auto* c=dynamic_cast<SurfaceControl*>(w.get()))c->syncAutomation();
                    else if(auto* group=dynamic_cast<SurfaceControlGroup*>(w.get()))group->syncAutomation();
                    else if(auto* v=dynamic_cast<SurfaceVector*>(w.get()))v->syncAutomation();
                }
            }
        }
        if(snapshotPanel.isVisible())snapshotPanel.sync();
        if(metered && panel.isVisible()){
            const auto readings=processor.chain.panelMeters();
            for(const auto& w:widgets){
                if(auto* c=dynamic_cast<SurfaceControl*>(w.get()))c->updateMeter(readings);
                else if(auto* group=dynamic_cast<SurfaceControlGroup*>(w.get()))group->updateMeter(readings);
                else if(auto* a=dynamic_cast<SurfaceAnalyzer*>(w.get()))a->update(readings);
            }
        }
        if(viewport.isVisible()){
            auto data=processor.chain.graphStatus(false);
            for(const auto& w:widgets)if(auto* m=dynamic_cast<ModReadout*>(w.get()))m->update(data["levels"],(bool)data["rendered"]);
        }
    }
    Colour colour(const char* key) const { return Colour::fromString("ff" + theme[dark ? "dark" : "light"][key].toString().substring(1)); }
    void fitCurrentGeneration() {
        fittedGeneration=viewGeneration;
        fitWindowToContent();
    }
    void refresh(std::optional<Point<int>> restoreSize=std::nullopt) {
        const bool wasBrowsing=presetBrowser.isVisible();
        {
            const ScopedLock lock(processor.control);
            rebuildContent();
            viewGeneration=processor.generation;
        }
        if(snapshotPanel.isVisible())snapshotPanel.sync(true);
        updateWindowFit(restoreSize);
        resized();
        if (!wasBrowsing && presetBrowser.isVisible()) presetBrowser.opened();
    }
    void updateWindowFit(std::optional<Point<int>> restoreSize=std::nullopt) {
        if(processor.editorView.editing)return;
        auto& lastExtent=processor.editorView.panelExtent;
        const auto size=restoreSize.value_or(getLocalBounds().getBottomRight());
        if(panel.isVisible()){
            const auto extent=panel.getLocalBounds().getBottomRight();
            if(fittedGeneration!=viewGeneration || lastExtent!=extent){
                fitCurrentGeneration();
            }else{
                configurePanelBounds();
                const auto tight=panelBounds.fitInside(suspendedPanelSize.value_or(size));
                if(getLocalBounds().getBottomRight()!=tight)setSize(tight.x,tight.y);
            }
            suspendedPanelSize.reset();lastExtent=extent;
        }else{
            if(getConstrainer()==&panelBounds)suspendedPanelSize=size;
            setConstrainer(freeWindowBounds);
            if(isPreferredPage() && fittedGeneration!=viewGeneration)fitCurrentGeneration();
            else setSize(jmax(size.x,freeWindowBounds->getMinimumWidth()),jmax(size.y,freeWindowBounds->getMinimumHeight()));
        }
    }
    void rebuildContent() {
        const bool openingProject=seen<0 || viewGeneration!=processor.generation;
        seen = processor.revision.load();
        mirrorCards.clear();mirrorBounds={};if(openingProject)mirrorFailed=false;
        widgets.clear(); artwork.theme=theme[dark ? "dark" : "light"];
        auto model=processor.chain.patch();
        const bool hasMods=model["mods"].size()>0;
        const bool hasPanel=model["controls"].size()>0 || model["regions"].size()>0 || model["analyzers"].size()>0 || model["texts"].size()>0 || model["mirrors"].size()>0;
        bool emptyProject=false;
        if(!hasMods && !hasPanel){
            const auto rows=processor.chain.summary();
            emptyProject=rows.size()==0 && processor.sourceFile==File() && processor.name.isEmpty()
                && !processor.presetEdited && !processor.unresolvedProject && processor.snapshots.rows.empty();
            StringArray lines;
            for(int i=0;i<rows.size();++i){
                const auto& s=rows[i];
                lines.add(String(i+1).paddedLeft('0',2)+"     "+s["name"].toString()+((bool)s["bypass"]?"   [Bypassed]":""));
            }
            list.setText(lines.isEmpty()?"Click Edit to build a chain, or choose a snapshot from Presets.":lines.joinIntoString("\n\n"),false);
        }
        bool displayMods=hasMods && (showMods || !hasPanel);
        hasBothPages=hasMods && hasPanel;
        contentPage=displayMods ? ContentPage::modulators : hasPanel ? ContentPage::panel : ContentPage::empty;
        mode.setButtonText(displayMods?"Panel":"Modulators");
        if(displayMods)for(const auto& m:*model["mods"].getArray()){
            auto widget=std::make_unique<ModReadout>(processor,m,artwork);
            modGrid.addAndMakeVisible(*widget);widgets.push_back(std::move(widget));
        }
        else {
            Rectangle<int> extent;
            auto addItem=[this,&extent](std::unique_ptr<Component> widget,const var& r){
                widget->setBounds((int)r["x"],(int)r["y"],(int)r["width"],(int)r["height"]);
                extent=extent.getUnion(widget->getBounds());
                panel.addAndMakeVisible(*widget);widgets.push_back(std::move(widget));
            };
            if(const auto* regions=model["regions"].getArray()) for(const auto& region:*regions)
                addItem(std::make_unique<SurfaceRegion>(artwork,region),region["bounds"]);
            const auto* groups=model["controlGroups"].getArray();
            std::map<String,var> members;
            if(groups)for(const auto& g:*groups)for(const auto& id:*g["members"].getArray())members.emplace(id.toString(),var{});
            for(const auto& c:*model["controls"].getArray()){
                if(auto it=members.find(c["id"].toString());it!=members.end()){it->second=c;continue;}
                if(c["type"].toString()=="vector")addItem(std::make_unique<SurfaceVector>(processor,artwork,c),c["bounds"]);
                else addItem(std::make_unique<SurfaceControl>(processor,artwork,c),c["bounds"]);
            }
            if(groups)for(const auto& g:*groups)addItem(std::make_unique<SurfaceControlGroup>(processor,artwork,g,members),g["bounds"]);
            if(const auto* meters=model["analyzers"].getArray())for(const auto& m:*meters)
                addItem(std::make_unique<SurfaceAnalyzer>(artwork,m,itemColour(m,"wireMod")),m["bounds"]);
            if(const auto* texts=model["texts"].getArray())for(const auto& item:*texts)
                addItem(std::make_unique<SurfaceText>(artwork,item,itemColour(item,"ink")),item["bounds"]);
            if(const auto* mirrors=model["mirrors"].getArray())for(const auto& m:*mirrors){
                const auto& r=m["bounds"];
                Rectangle<int> bounds((int)r["x"],(int)r["y"],(int)r["width"],(int)r["height"]);
                mirrorCards.push_back(bounds);mirrorBounds=mirrorBounds.getUnion(bounds);extent=extent.getUnion(bounds);
            }
            for(auto& r:mirrorCards)r-=mirrorBounds.getPosition();
            mirrorBounds-=extent.getPosition();
            if(sharingan)sharingan->toFront(false);
            if(!extent.isEmpty()){
                // Move the rendered group to its own origin. The snapshot keeps its Studio coordinates.
                for(const auto& w:widgets)w->setTopLeftPosition(w->getPosition()-extent.getPosition());
                panel.setSize(extent.getWidth(),extent.getHeight());
            }
        }
        metered=!displayMods && processor.chain.hasPanelMeters();
        if (openingProject) {
            const bool browse=processor.editorView.presetBrowserOpen.value_or(emptyProject);
            presetBrowser.setVisible(browse);
            presets.setToggleState(browse,dontSendNotification);
        }
        updatePageVisibility();
        presetBrowser.setCurrentFile(processor.sourceFile);
        const auto message = editorError.isNotEmpty() ? editorError : processor.error;
        errorMessage.setVisible(message.isNotEmpty());
        errorMessage.setText(message,false);
        applyChromeColours();
    }
    void applyChromeColours() {
        backdrop.setColour(colour("panel"));
        setColour(ResizableWindow::backgroundColourId,colour("panel"));
        errorMessage.applyColourToAllText(colour("danger"));
        list.setColour(TextEditor::backgroundColourId, dark ? Colours::transparentBlack : colour("canvas"));
        list.setColour(TextEditor::outlineColourId, dark ? Colours::transparentBlack : colour("edge"));
        list.setOpaque(!dark);
        bypass.setLookAndFeel(dark ? &artwork : nullptr);
        list.applyColourToAllText(colour("ink"));
        for (auto* button : {&edit, &mode, &load, &presets}) {
            button->setLookAndFeel(dark ? &artwork : nullptr);
            button->setColour(TextButton::buttonColourId, colour("card"));
            button->setColour(TextButton::textColourOffId, colour("ink"));
        }
        snapshotPanel.applyTheme();
        for(auto* b:{&undo,&redo}){
            b->setLookAndFeel(dark?&artwork:nullptr);b->setColour(TextButton::buttonColourId,colour("card"));
            const auto svg=b==&undo?String::fromUTF8(BinaryData::undo2_svg,BinaryData::undo2_svgSize)
                                   :String::fromUTF8(BinaryData::redo2_svg,BinaryData::redo2_svgSize);
            auto drawing=Drawable::createFromSVG(*parseXML(svg.replace("currentColor","#"+colour("ink").toDisplayString(false))));
            b->setImages(drawing.get());
        }
        snapshotToggle.setLookAndFeel(dark ? &artwork : nullptr);
        snapshotToggle.setColour(TextButton::buttonColourId,colour("card"));
        snapshotToggle.setColour(TextButton::buttonOnColourId,colour("accent"));
        const auto camera=String::fromUTF8(BinaryData::camera_svg,BinaryData::camera_svgSize);
        auto cameraOff=Drawable::createFromSVG(*parseXML(camera.replace("currentColor","#"+colour("ink").toDisplayString(false))));
        auto cameraOn=Drawable::createFromSVG(*parseXML(camera.replace("currentColor","#101114")));
        snapshotToggle.setImages(cameraOff.get(),nullptr,nullptr,nullptr,cameraOn.get());
        presets.setColour(TextButton::buttonOnColourId,colour("accent"));
        presets.setColour(TextButton::textColourOnId,Colours::black);
        presetBrowser.applyTheme();
        bypass.setColour(TextButton::buttonColourId, colour("accent"));
        bypass.setColour(TextButton::buttonOnColourId, colour("danger"));
        const auto svg = String::fromUTF8(BinaryData::power_svg, BinaryData::power_svgSize);
        auto offIcon = Drawable::createFromSVG(*parseXML(svg.replace("currentColor", "#101114")));
        auto onIcon = Drawable::createFromSVG(*parseXML(svg.replace("currentColor", "#" + colour("onDanger").toDisplayString(false))));
        bypass.setImages(offIcon.get(), nullptr, nullptr, nullptr, onIcon.get());
        repaint();
    }
    Recall& processor;
    Colour itemColour(const var& item,const char* fallback) const {
        return item.hasProperty("color")?Colour::fromString("ff"+item["color"].toString().substring(1)):colour(fallback);
    }
    PanelArtwork artwork;
    TextButton mode,edit,presets,load;
    DrawableButton snapshotToggle{"Snapshot",DrawableButton::ImageOnButtonBackground};
    DrawableButton undo{"Undo",DrawableButton::ImageOnButtonBackground},redo{"Redo",DrawableButton::ImageOnButtonBackground};
    SnapshotPanel snapshotPanel{processor,artwork};
    static constexpr int drawerSpace=196;
    DrawableButton bypass{"Bypass", DrawableButton::ImageOnButtonBackground};
    std::unique_ptr<ButtonParameterAttachment> bypassAttachment;
    TooltipWindow tooltips{this, 850};
    std::unique_ptr<EmbeddedEditor> sharingan,workspace;
    Rectangle<int> mirrorBounds;
    std::vector<Rectangle<int>> mirrorCards;
    uint64 mirrorGeneration=0;
    bool mirrorFailed=false;
    Point<int> openingSize;
    bool workspaceVisible=false,exitPending=false,warmAttempted=false,shellReady=false;
    File chosenPreset,createdPreset;
    bool restoring=processor.editorView.editing;
    uint64 sessionNumber=0;
    uint64 editGeneration=0;
    String editorError;
    TextEditor list,errorMessage;
    static constexpr int margin=12,barHeight=30,barGap=6,panelEdge=4;
    PanelWindowBounds panelBounds;
    ComponentBoundsConstrainer* freeWindowBounds=nullptr;
    std::optional<Point<int>> suspendedPanelSize;
    static constexpr int modColumnWidth=165,modRowHeight=142;
    Component panel,modGrid;
    Viewport viewport;
    SharedResourcePointer<RigLoomAppearance> appearance;
    ResizeBackdrop backdrop;
    SharedResourcePointer<PresetLibrary> presetLibrary;
    PresetBrowser presetBrowser{*presetLibrary,artwork};
    std::vector<std::unique_ptr<Component>> widgets;
    std::optional<uint64> fittedGeneration;
    uint64 viewGeneration = 0;
    std::optional<Point<int>> provisionalSize;
    var theme; int seen = -1; bool dark = true;
    ContentPage contentPage=ContentPage::empty;
    bool showMods=false,metered=false,hasBothPages=false;
};
AudioProcessorEditor* Recall::createEditor() { return new RecallEditor(*this); }
AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Recall; }

