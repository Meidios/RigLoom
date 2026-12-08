#include "Chain.h"
#include "BinaryData.h"
#include "EmbeddedEditor.h"
#include "HostedStudio.h"
#include "PanelArtwork.h"
#include "RigLoomAppearance.h"
#include "ResizeBackdrop.h"
#include "PresetBrowser.h"
#include "SnapshotSaveControl.h"
#include "PanelAutomation.h"
#include "PanelWindowBounds.h"
#include "PanelSnapshots.h"
#include "PanelTargets.h"
#include "TextPattern.h"
#include "VectorPad.h"
using namespace vstools;

thread_local bool rigLoomInstrument=false;

static String routingWarningSignature(const var& issues) {
    // Properties can arrive in a different order after the warnings go through the WebView.
    Array<var> warnings;
    if (const auto* entries=issues.getArray())
        for (const auto& issue:*entries)
            warnings.add(var(Array<var>{issue["node"],issue["label"],issue["port"]}));
    return JSON::toString(var(std::move(warnings)),true);
}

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
    void reset() override { chain.resetTimeEffects(); }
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
    double getTailLengthSeconds() const override { return const_cast<Chain&>(chain).tail(true); }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const String getProgramName(int) override { return {}; }
    void changeProgramName(int, const String&) override {}
    bool hasEditor() const override { return true; }
    AudioProcessorEditor* createEditor() override;

    bool apply(String source, bool fromProject, File origin = {}, String presetName = {}, String presetRevision = {}) {
        const ScopedLock g(control);
        const auto projectState = source;
        try {
            require(source.getNumBytesAsUTF8() <= Chain::maxState, "Chain state exceeds 64 MiB.");
            auto doc = parseXML(source);
            require(doc != nullptr, "Invalid chain XML.");
            if (doc->hasAttribute("bridgeSource") || doc->hasAttribute("bridgeSourceRevision")) {
                const auto path = doc->getStringAttribute("bridgeSource");
                if (fromProject && File::isAbsolutePath(path) && path.endsWithIgnoreCase(".vspst")) {
                    origin = File(path);
                    const auto storedRevision = doc->getStringAttribute("bridgeSourceRevision");
                    if (storedRevision.length() == 64 && storedRevision.containsOnly("0123456789abcdefABCDEF"))
                        presetRevision = storedRevision;
                }
                doc->removeAttribute("bridgeSource");
                doc->removeAttribute("bridgeSourceRevision");
                source = doc->toString();
            }
            const auto slotOrder = doc->getStringAttribute("bridgeAutomationSlots");
            double ms=0.;auto bank=PanelSnapshots::read(*doc,ms);
            const bool stateChanged = chain.restore(*doc);installSnapshots(std::move(bank),ms);
            if(fromProject)snapshotsOpen=doc->getBoolAttribute("snapshotSidebarOpen");
            name = presetName.isNotEmpty() ? presetName : doc->getStringAttribute("name");
            bindAutomation(chain.panelAutomationControls(), slotOrder, fromProject);
            sourceFile = origin;
            sourceRevision = presetRevision;
            presetEdited=fromProject && doc->getBoolAttribute("rigLoomPresetEdited");
            clearEditHistory();
            preview=fromProject ? JSON::parse(doc->getStringAttribute("rigLoomPreview")) : var();
            saved = stateChanged ? String() : source; controlsEdited=false;unresolvedProject=false;
            error.clear(); setLatencySamples(chain.latency()); ++generation; ++revision;
            updateHostDisplay(ChangeDetails().withParameterInfoChanged(true));return true;
        } catch (const std::exception& ex) {
            if (fromProject) {
                saved = projectState; sourceFile = origin; sourceRevision = presetRevision;
                unresolvedProject=true;controlsEdited=false;++generation;
            }
            error = String::fromUTF8(ex.what()); ++revision; return false;
        }
    }
    bool hasUnsavedChanges() const { return presetEdited || transition->get()!=savedTransition; }
    var newPresetDraft() {
        return editCommand(object({{"cmd","restore"},{"xml","<VSPST version=\"1\"/>"}}));
    }
    bool loadFile(const File& file, uint64 expectedGeneration, bool discardEdits) {
        try {
            require(file.existsAsFile(), String("Snapshot file not found: ") + file.getFullPathName());
            ZipFile zip(file);
            auto* entry = zip.getEntry("chain.xml");
            require(entry && entry->uncompressedSize > 0 && entry->uncompressedSize <= Chain::maxState, "Invalid .vspst chain entry.");
            std::unique_ptr<InputStream> input(zip.createStreamForEntry(*entry));
            require(input != nullptr, "Cannot open snapshot.");
            MemoryBlock data;
            auto size = input->readIntoMemoryBlock(data, (ssize_t) entry->uncompressedSize);
            require(size == (size_t) entry->uncompressedSize, "Incomplete chain state.");
            const auto presetName = PresetLibrary::displayName(zip, file);
            const auto presetRevision = PresetLibrary::chainRevision(data.getData(), size);
            const ScopedLock guard(control);
            flushAutomation();
            require(generation == expectedGeneration, "The current effect chain has changed. Choose the preset to load again.");
            require(discardEdits || !hasUnsavedChanges(), "The current effect chain has new edits. Choose the preset to load again.");
            if (apply(String::fromUTF8((const char*) data.getData(), (int) size), false, file, presetName, presetRevision)) {
                updateHostDisplay(ChangeDetails().withNonParameterStateChanged(true));
                return true;
            }
        } catch (const std::exception& ex) { const ScopedLock g(control); error = String::fromUTF8(ex.what()); ++revision; }
        return false;
    }
    bool renameLoadedPreset(const File& file, const String& title) {
        {
            const ScopedLock guard(control);
            if (sourceFile != file || name == title) return false;
            name = title;
        }
        updateHostDisplay(ChangeDetails().withNonParameterStateChanged(true));
        return true;
    }
    String snapshotXml(const String& title, float transitionMs) {
        auto doc=chain.snapshot(title);snapshots.write(*doc,transitionMs);
        auto xml=doc->toString();require(xml.getNumBytesAsUTF8()<=Chain::maxState,"Chain state exceeds 64 MiB.");return xml;
    }
    Result savePreset(File file, const PresetLibrary::Metadata* metadata, String& reviewedRouting,
                      std::optional<uint64> expectedGeneration = {}) {
        try{
            String xml,title,expectedRevision;
            File origin;
            const auto stamp = [this](float transitionMs) { return std::make_tuple(generation,historyRevision,bankVersion,positionVersion,transitionMs); };
            decltype(stamp(0.f)) captured;
            {
                const ScopedLock guard(control);
                if(expectedGeneration && generation!=*expectedGeneration)
                    return Result::fail("The current effect chain has changed. Cancel and choose a preset again.");
                flushAutomation();
                if(unresolvedProject)return Result::fail(error);
                const auto check=chain.exportConnections();
                if((bool)check["blocked"])return Result::fail("Connect an audio source to OUT in Edit Mode before saving.");
                if(check["issues"].size()>0){
                    const auto issues=routingWarningSignature(check["issues"]);
                    if(reviewedRouting!=issues){
                        reviewedRouting=issues;
                        const auto& first=check["issues"][0];
                        return Result::fail("Unconnected "+first["port"].toString()+" on "+first["label"].toString()+". Press Save again to continue.");
                    }
                }
                origin=sourceFile;
                if(file==File())file=origin;
                if(!metadata && file==origin)expectedRevision=sourceRevision;
                title=metadata?metadata->name : file==origin?name:file.getFileNameWithoutExtension();
                const float transitionMs=transition->get();
                captured=stamp(transitionMs);
                xml=snapshotXml(title,transitionMs);
            }
            const auto writtenRevision=PresetLibrary::chainRevision(xml.toRawUTF8(),xml.getNumBytesAsUTF8());
            auto result=metadata ? PresetLibrary::writeNew(file,xml,origin,metadata)
                : file==origin ? PresetLibrary::replaceChain(file,xml,expectedRevision)
                               : PresetLibrary::writeCopy(file,xml,origin);
            if(result.wasOk()){
                const ScopedLock guard(control);
                if(generation!=std::get<0>(captured))
                    return Result::fail("The preset was saved, and the current effect chain has changed. Cancel and choose a preset again.");
                flushAutomation();
                editCommand(object({{"cmd","savedFile"},{"source",file.getFullPathName()},{"name",title},
                                    {"sourceRevision",writtenRevision},{"keepEdits",captured!=stamp(transition->get())},
                                    {"savedTransitionMs",std::get<4>(captured)}}));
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
    std::vector<Motion> panelMotions;
    String panelMorphId;
    std::atomic<bool> morphing{false};
    double durationMs=0,elapsedMs=0,renderRate=44100.,lastAdvance=0,blockMs=12.;
    std::atomic<int64> renderedSamples{0};
    int64 nextMotionSample=0;
    std::atomic<double> lastRender{-1.e9};
    float savedTransition=0;
    void cancelMotion(const String& id){
        if(morphing.load())for(auto& m:motions)if(m.binding.id==id)m.enabled=false;
        for(auto& m:panelMotions)if(m.binding.id==id)m.enabled=false;
    }
    void stopPanelMorph(){panelMorphId.clear();panelMotions.clear();}
    std::vector<Motion> bindSnapshotMotions(const var& controls,const SnapshotValues& from,const SnapshotValues& to,bool continuousOnly){
        std::vector<Motion> result;
        for(int i=0;i<controls.size();++i){
            const auto key=controls[i]["id"].toString();
            const auto a=from.find(key),b=to.find(key);
            if(a==from.end() || b==to.end() || a->second.type!=b->second.type || a->second.type!=controls[i]["type"].toString() ||
               (continuousOnly && a->second.type=="button"))continue;
            auto binding=chain.bindRecallControl(i);
            auto* x=parameterFor(key,binding.outputs?1:0);
            auto* y=binding.outputs?parameterFor(key,2):nullptr;
            result.push_back({std::move(binding),a->second,b->second,x,y});
        }
        return result;
    }
    var panelSnapshotStatus() const {
        Array<var> rows;
        for(const auto& row:snapshots.rows)rows.add(object({{"id",row.id},{"name",row.name}}));
        return object({{"rows",rows},{"active",snapshots.active}});
    }
    void movePanelMorph(const String& id,double value,bool begin,bool end){
        const ScopedLock guard(control);
        if(end){if(panelMorphId==id)stopPanelMorph();return;}
        require(std::isfinite(value) && value>=0. && value<=1.,"Invalid Snapshot Morph position.");
        flushAutomation();
        if(begin || panelMorphId!=id){
            stopPanelMorph();
            const auto patch=chain.patch();
            if(auto* widgets=patch["panelWidgets"].getArray())for(const auto& widget:*widgets){
                if(widget["id"].toString()!=id || widget["kind"].toString()!="snapshotMorph")continue;
                const auto a=snapshots.find(widget["a"].toString()),b=snapshots.find(widget["b"].toString());
                if(a<0 || b<0 || a==b)return;
                panelMotions=bindSnapshotMotions(patch["controls"],snapshots.rows[(size_t)a].values,snapshots.rows[(size_t)b].values,true);
                break;
            }
            if(panelMotions.empty())return;
            panelMorphId=id;morphing=false;motions.clear();
        }
        const auto mix=[value](double a,double b){return value==1.?b:a+(b-a)*value;};
        std::vector<Chain::RecallPosition> positions;
        positions.reserve(panelMotions.size());
        for(auto& m:panelMotions){
            if(!m.enabled)continue;
            if((m.px && m.px->hostValue()!=m.px->applied) || (m.py && m.py->hostValue()!=m.py->applied)){m.enabled=false;continue;}
            m.x=mix(m.from.x,m.to.x);m.y=mix(m.from.y,m.to.y);
            positions.push_back({&m.binding,m.x,m.y});
        }
        chain.applyRecallPositions(positions);
        for(auto& m:panelMotions)if(m.enabled){
            if(m.px)m.px->reflectSnapshot((float)m.x,true);
            if(m.py)m.py->reflectSnapshot((float)m.y,true);
        }
        chain.setPanelMorphPosition(id,value);
        snapshots.active.clear();++bankVersion;++positionVersion;
        controlsEdited=presetEdited=true;unresolvedProject=false;
        chain.refreshTiming();setLatencySamples(chain.latency());
        updateHostDisplay(ChangeDetails().withNonParameterStateChanged(true));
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
        stopPanelMorph();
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
            morphing=false;
            motions=bindSnapshotMotions(controls,current,savedValues,false);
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
        morphing=false;motions.clear();stopPanelMorph();snapshots=std::move(bank);++bankVersion;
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
                }else if(p->isDiscrete() && !p->isBoolean())chain.setPanelMode(p->id,roundToInt(p->actual(v)));
                else chain.setControl(p->id,p->actual(v));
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
    void changePanelMode(const String& id,int selected){
        const ScopedLock guard(control);
        flushAutomation();chain.setPanelMode(id,selected);
        if(auto* p=parameterFor(id)){
            p->beginChangeGesture();p->reflectSnapshot(p->normal(selected),true);p->endChangeGesture();
        }
        controlsEdited=presetEdited=true;unresolvedProject=false;++positionVersion;
        setLatencySamples(chain.latency());updateHostDisplay(ChangeDetails().withNonParameterStateChanged(true));
    }
    var panelReadings(bool includeSnapshots){
        const ScopedLock guard(control);
        flushAutomation();auto readings=chain.panelMeters();
        for(auto* p:parameters)if(p->isDiscrete() && !p->isBoolean()){
            const auto& state=readings[Identifier(p->id)];
            if(state.hasProperty("selected"))p->reflectSnapshot(p->normal((double)state["selected"]),true);
        }
        if(includeSnapshots){
            readings.getDynamicObject()->setProperty("@snapshots",panelSnapshotStatus());
            auto positions=object({});
            const auto models=chain.panelControls();
            for(const auto& c:*models.getArray())if(c["type"].toString()!="vector")
                positions.getDynamicObject()->setProperty(c["id"].toString(),c["value"]);
            for(const auto& reading:readings.getDynamicObject()->getProperties()){
                if(!reading.value.hasProperty("a"))continue;
                const auto a=snapshots.find(reading.value["a"].toString()),b=snapshots.find(reading.value["b"].toString());
                bool available=false;
                if(a>=0 && b>=0 && a!=b){
                    const auto& from=snapshots.rows[(size_t)a].values;const auto& to=snapshots.rows[(size_t)b].values;
                    for(const auto& c:*models.getArray()){
                        const auto type=c["type"].toString();if(type=="button")continue;
                        const auto id=c["id"].toString();
                        const auto x=from.find(id),y=to.find(id);
                        if(x!=from.end() && y!=to.end() && x->second.type==type && y->second.type==type){available=true;break;}
                    }
                }
                reading.value.getDynamicObject()->setProperty("available",available);
            }
            readings.getDynamicObject()->setProperty("@positions",positions);
        }
        return readings;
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
        if (name.isNotEmpty() || doc->hasAttribute("name")) doc->setAttribute("name", name);
        snapshots.write(*doc,transition->get());
        if(snapshotsOpen.load())doc->setAttribute("snapshotSidebarOpen",true);else doc->removeAttribute("snapshotSidebarOpen");
        if (hasUnsavedChanges()) doc->setAttribute("rigLoomPresetEdited",true);
        else doc->removeAttribute("rigLoomPresetEdited");
        if (!preview.isVoid()) doc->setAttribute("rigLoomPreview",JSON::toString(preview,true));
        else doc->removeAttribute("rigLoomPreview");
        if(customSlotOrder.isEmpty())doc->removeAttribute("bridgeAutomationSlots");
        else doc->setAttribute("bridgeAutomationSlots",customSlotOrder);
        if (sourceFile != File()) {
            doc->setAttribute("bridgeSource", sourceFile.getFullPathName());
            if (sourceRevision.isNotEmpty()) doc->setAttribute("bridgeSourceRevision", sourceRevision);
            auto withSource = doc->toString();
            if (withSource.getNumBytesAsUTF8() <= Chain::maxState) return withSource;
            doc->removeAttribute("bridgeSource");
            doc->removeAttribute("bridgeSourceRevision");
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
    Chain chain { true, instrument };
    std::unique_ptr<HostedStudio> studio=makeHostedStudio(chain);
    var preview;
    static bool sameParameterInfo(const var& oldControls,const var& newControls) {
        if (oldControls.size()!=newControls.size()) return false;
        for (int i=0;i<oldControls.size();++i)
            for (auto key:{"id","name","type","min","max","buttonMode","vectorMode","choices"})
                if (key==std::string_view("choices") ? JSON::toString(oldControls[i][key])!=JSON::toString(newControls[i][key])
                                                     : oldControls[i][key]!=newControls[i][key]) return false;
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
                auto reverse=inverseEdit(step.request);
                executeEdit(step.request.clone(),reverse);
                if(!reverse.isVoid())pushStep(to,reverse,historyRevision);
                historyRevision=step.revision;from.pop_back();historyGroup.clear();
                presetEdited=historyRevision!=cleanRevision;
            }
            return object({{"patch",chain.patch()},{"chain",chain.summary()},
                {"dirty",hasUnsavedChanges()},{"floatingEditors",studio->run(object({{"cmd","floatingEditors"}}))}});
        }
        const auto token=request["historyGroup"].toString();
        const auto group=token.isNotEmpty() && (cmd=="editPatch" || cmd=="controlValue" || cmd=="editModRoute")
            ?token+":"+cmd+":"+request["id"].toString():String();
        const bool merged=group.isNotEmpty() && group==historyGroup;
        if(!merged && (cmd=="editPatch" || cmd=="controlValue" || cmd=="editModRoute"))flushAutomation();
        auto inverse=merged || (bool)request["momentary"]?var():inverseEdit(request);
        const bool previouslyEdited=presetEdited;
        auto result=executeEdit(request,inverse);
        if(cmd=="restore")clearEditHistory();
        else if(cmd=="savedFile"){
            if(!(bool)request["keepEdits"])cleanRevision=historyRevision;
            historyGroup.clear();
        }
        else if(!inverse.isVoid()){
            const bool unchanged=cmd=="editPatch"?JSON::toString(inverse["patch"],true)==JSON::toString(result,true)
                :cmd=="editModRoute"?inverse["settings"]["depth"]==result["depth"] && inverse["settings"]["polarity"]==result["polarity"]
                :(cmd=="controlValue" || cmd=="panelMode" || cmd=="bypass" || cmd=="parameter") && inverse["value"]==request["value"] && inverse["y"]==request["y"];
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
        if(cmd=="editModRoute"){
            const auto& route=request["route"];
            const auto current=chain.modRoute(route);
            return object({{"cmd",cmd},{"route",route},{"settings",object({{"depth",current["depth"]},{"polarity",current["polarity"]}})}});
        }
        if(cmd=="drawPatchModule")return object({{"cmd","editPatch"},{"patch",chain.patch(true)}});
        if(cmd=="panelMode"){
            const auto controls=chain.panelAutomationControls();
            for(const auto& c:*controls.getArray())if(c["id"]==request["id"] && c["type"].toString()=="selector")
                return object({{"cmd",cmd},{"id",c["id"]},{"value",c["value"]}});
            return {};
        }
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
    var executeEdit(const var& request,var& inverse) {
        const auto cmd=request["cmd"].toString();
        if(cmd=="panelMeters")return panelReadings(true);
        if(cmd=="panelSnapshots")return panelSnapshotStatus();
        if(cmd=="panelSnapshotAction"){
            const auto action=request["action"].toString();
            require(action=="create" || action=="recall","Invalid Panel Snapshot action.");
            return snapshotAction(action=="create"?SnapshotAction::create:SnapshotAction::recall,request["id"].toString());
        }
        if(cmd=="panelMode"){
            require(request["value"].isInt(),"Invalid Mode Selector value.");
            changePanelMode(request["id"].toString(),(int)request["value"]);return {};
        }
        if(cmd=="panelMorph"){
            movePanelMorph(request["id"].toString(),(double)request["value"],(bool)request["begin"],(bool)request["end"]);return {};
        }
        if (cmd=="editContext") return object({{"source",sourceFile.getFullPathName()},{"sourceRevision",sourceRevision},
            {"name",name},{"preview",preview},{"dirty",hasUnsavedChanges()}});
        if (cmd=="controlValue") {
            if(request.hasProperty("y"))changeVector(request["id"].toString(),(double)request["value"],(double)request["y"],generation);
            else changeControl(request["id"].toString(),(double)request["value"],generation);
            return {};
        }
        if(cmd=="editModRoute"){
            auto result=studio->run(request);
            presetEdited=controlsEdited=true;unresolvedProject=false;
            updateHostDisplay(ChangeDetails().withNonParameterStateChanged(true));
            return result;
        }
        if (cmd=="savedFile") {
            presetEdited=(bool)request["keepEdits"];
            if(!presetEdited)savedTransition=(float)request.getProperty("savedTransitionMs",transition->get());
            sourceFile=File(request["source"].toString());
            sourceRevision=request["sourceRevision"].toString();
            name=request.getProperty("name",sourceFile.getFileNameWithoutExtension()).toString();
        } else if (cmd=="previewState") {
            presetEdited=true; preview=request["preview"].clone();
        } else {
            flushAutomation();
            const bool structure=cmd=="editPatch" || cmd=="pasteNodes" || cmd=="duplicateNodes" || cmd=="remove" || cmd=="restore" || cmd=="historyChain";
            const bool bypassing=cmd=="bypass" || cmd=="bypassNodes";
            const auto before=structure ? chain.panelAutomationControls() : var();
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
                if(const auto* modes=request["modeEdits"].getArray()){
                    const auto current=chain.patch();
                    const auto& next=request["patch"];
                    if(const auto* widgets=current["panelWidgets"].getArray())for(const auto& widget:*widgets){
                        if(widget["kind"].toString()=="snapshotMorph"){
                            if(auto* pending=next["panelWidgets"].getArray())for(const auto& item:*pending)
                                if(item["id"]==widget["id"])item.getDynamicObject()->setProperty("value",widget["value"]);
                            continue;
                        }
                        if(widget["kind"].toString()!="modeSelector" || widget["key"].toString().isEmpty())continue;
                        if(std::any_of(modes->begin(),modes->end(),[&](const var& row){return row["node"]==widget["node"] && row["key"]==widget["key"];}))continue;
                        const Identifier key(widget["key"].toString());
                        if(const auto* previous=current["mods"].getArray())for(const auto& source:*previous)
                            if(source["id"]==widget["node"] && source.hasProperty(key))
                                if(const auto* pending=next["mods"].getArray())for(const auto& node:*pending)
                                    if(node["id"]==widget["node"])node.getDynamicObject()->setProperty(key,source[key]);
                    }
                }
            }
            if(cmd=="snapshot")return snapshotXml(request["name"].toString(),transition->get());
            double ms=0.;std::optional<PanelSnapshots> incoming;
            String restoredName;
            if(cmd=="restore"){
                const auto doc=parseXML(request["xml"].toString());require(doc!=nullptr,"Invalid chain XML.");
                incoming=PanelSnapshots::read(*doc,ms);
                restoredName=request.getProperty("displayName",doc->getStringAttribute("name")).toString();
            }
            if(structure||cmd=="add"||cmd=="move"||bypassing){morphing=false;motions.clear();stopPanelMorph();}
            var result=studio->run(request);
            if (cmd=="bypassNodes") {
                const auto& previous=result["previous"];
                if (previous.size()==0) return result;
                inverse=object({{"cmd",cmd},{"changes",previous}});
            }
            if(incoming)installSnapshots(std::move(*incoming),ms);
            if (cmd=="restore") {
                const String path=request["source"].toString();
                sourceFile=File::isAbsolutePath(path)?File(path):File();
                sourceRevision=sourceFile!=File()?request["sourceRevision"].toString():String{};
                name=restoredName; saved.clear(); preview=var(); error.clear();
                ++generation;
            }
            const bool changed=structure || cmd=="move" || cmd=="add" || bypassing || cmd=="parameter" || cmd=="drawPatchModule";
            const bool nativeChanged=(cmd=="canvasEditors" || cmd=="canvasEditorStatus") && result["changed"].size()>0;
            if (cmd=="canvasEditorStatus") setLatencySamples(chain.latency());
            if (!changed && !nativeChanged) return result;
            const auto after=structure ? chain.panelAutomationControls() : var();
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
    String sourceRevision;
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

static void addPanelNameLabel(Component& owner,Label& label,PanelArtwork& art,const var& model) {
    art.styleLabel(label,13,art.colour("ink"),true);
    label.setText(model["name"].toString(),dontSendNotification);
    owner.addChildComponent(label);
    label.setVisible((bool)model["showName"]);
}

#include "SurfacePanelWidget.h"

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
        if (!momentary || code!=KeyPress::returnKey) return TextButton::keyPressed(key);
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
        setName(model["name"].toString());setTitle(getName());setInterceptsMouseClicks(false,false);
        if(kind=="spectrum")for(int hz:{100,1000,10000})
            frequencyTicks.emplace_back(hz,art.call("frequencyText",{hz}).toString());
        if(kind=="peak")rows=StringArray{"l","r"};
        else if(kind=="monoPeak")rows.add("mono");
        else if(kind=="correlation")rows.add("correlation");
        else if(kind=="loudness"){
            for(const String key:{"m","s","i"})
                if((bool)model.getProperty("show"+key.toUpperCase(),true))rows.add(key);
        }
        if(!isPlot())setDescription(rows.joinIntoString(", ").toUpperCase());
        addPanelNameLabel(*this,title,art,model);
    }
    void resized() override { if(title.isVisible())title.setBounds(12,6,getWidth()-24,22); }
    void update(const var& readings) {
        const auto& frame=readings[Identifier(id)];
        if(isPlot()){
            if(frame.getDynamicObject()!=plotFrame.getDynamicObject()){plotFrame=frame;repaint();}
            return;
        }
        std::array<var,3> next{};
        for(int i=0;i<rows.size();++i)next[i]=frame[Identifier(rows[i])];
        if (next!=values) {
            values=next;
            if(kind=="correlation")setDescription(values[0].isVoid()?"Stereo Correlation unavailable":"Stereo Correlation "+panelDecimal((double)values[0]));
            repaint();
        }
    }
    void paint(Graphics& g) override {
        const bool sculpted=art.theme.hasProperty("surfaceBase");
        const auto ink=art.colour("readout","ink"),muted=art.colour(sculpted?"surfaceLabel":"muted"),edge=art.colour("edge");
        art.surfaceCard(g,getLocalBounds().toFloat());
        auto area=getLocalBounds().reduced(9,6);
        if(title.isVisible())area.removeFromTop(23);
        auto unit=area.removeFromBottom(16);
        art.readoutBackground(g,unit.toFloat(),connected?10.f:0.f,true);unit.removeFromRight(5);
        g.setColour(muted); g.setFont(art.fonts->font(11));
        const auto scale=kind=="oscilloscope"?"L / R · 20 ms":kind=="spectrum"?"Hz · dBFS":kind=="correlation"?"L/R · 300 ms":peak?"dBFS":"LUFS";
        g.drawText((connected?String():String::fromUTF8("Disconnected · "))+String::fromUTF8(scale),unit,Justification::centredRight);
        if(isPlot()){drawPlot(g,area.toFloat(),muted);return;}
        if(kind=="correlation"){
            const auto valid=!values[0].isVoid();
            auto text=area.removeFromTop(16),ticks=area.removeFromBottom(12);
            auto rail=area.toFloat().reduced(4.f,0.f);
            rail=rail.withSizeKeepingCentre(rail.getWidth(),jmin(10.f,rail.getHeight()));
            if(sculpted)art.well(g,rail,3.f);
            else{g.setColour(edge);g.fillRoundedRectangle(rail,3.f);}
            if(valid){
                const auto value=(float)values[0],middle=rail.getCentreX();
                const Rectangle<float> fill(middle+jmin(0.f,value)*rail.getWidth()*.5f,rail.getY()+1.f,
                    std::abs(value)*rail.getWidth()*.5f,jmax(0.f,rail.getHeight()-2.f));
                if(value>0.f)art.drawActivityHalo(g,fill,bar);
                g.setColour(value<0.f?art.colour("danger"):bar);
                g.fillRect(fill);
            }
            g.setColour(muted);g.drawVerticalLine(roundToInt(rail.getCentreX()),rail.getY(),rail.getBottom());
            g.setFont(art.fonts->font(10));g.drawText(String::fromUTF8("−1"),ticks,Justification::centredLeft);
            g.drawText("0",ticks,Justification::centred);g.drawText("+1",ticks,Justification::centredRight);
            art.readoutBackground(g,text.toFloat(),18.f);
            g.setFont(art.fonts->font(13));
            art.drawActivityReadout(g,valid?panelDecimal((double)values[0]):String::fromUTF8("—"),
                text.toFloat(),Justification::centred,ink,valid);
            return;
        }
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
            art.readoutBackground(g,readout.withSizeKeepingCentre(readout.getWidth(),jmin(readout.getHeight(),fontSize+3.f)),10.f,!vertical);
            if(!vertical)readout.removeFromRight(4.f);
            art.drawActivityReadout(g,art.fonts->tabular(valid?String(db,1):String::fromUTF8(connected?"−∞":"—")),
                readout,vertical?Justification::centred:Justification::centredRight,ink,valid);
            if (sculpted) {
                g.setColour(art.colour("surfaceHighlight").withAlpha(.48f)); g.fillRoundedRectangle(rail.translated(0,1),3.f);
                g.setGradientFill(ColourGradient(art.colour("surfaceShadow"),rail.getTopLeft(),
                                                 art.colour("surfaceWell"),rail.getBottomLeft(),false));
            } else g.setColour(edge);
            g.fillRoundedRectangle(rail,sculpted?3.f:2.f);
            const float floor=peak?-60.f:-48.f;
            const float fill=jlimit(0.f,1.f,((float)db-floor)/-floor);
            if (fill>0) {
                const auto lit=vertical?rail.withTop(rail.getBottom()-rail.getHeight()*fill):rail.withWidth(rail.getWidth()*fill);
                const bool overload=peak&&db>=0;
                if(!overload)art.drawActivityHalo(g,lit,bar);
                Graphics::ScopedSaveState clipped(g); Path track; track.addRoundedRectangle(rail,sculpted?3.f:2.f); g.reduceClipRegion(track);
                const auto fillInk=overload?art.colour("danger"):bar;
                if (sculpted) {
                    ColourGradient finish(fillInk.brighter(.15f),rail.getTopLeft(),fillInk.darker(.12f),rail.getBottomLeft(),false);
                    finish.addColour(.47,fillInk); g.setGradientFill(finish);
                } else g.setColour(fillInk);
                g.fillRect(lit);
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
            art.drawActivityTrace(g,line,ink,1.3f);
            if(fill){line.lineTo(b.getBottomRight());line.lineTo(b.getBottomLeft());line.closeSubPath();g.setColour(ink.withAlpha(.16f));g.fillPath(line);}
        };
        if(scope)trace(plotFrame["right"],art.colour("link").withAlpha(.8f),false);
        trace(plotFrame[scope?"left":"bands"],bar,!scope);
    }
    PanelArtwork& art; String id,kind; bool peak,connected,vertical; Colour bar; Label title; StringArray rows; std::array<var,3> values;
    var plotFrame;
    std::vector<std::pair<int,String>> frequencyTicks;
};

static bool isParameterReset(const MouseEvent& e, bool allowDoubleClick=false) {
    return e.mods==ModifierKeys(ModifierKeys::ctrlModifier | ModifierKeys::leftButtonModifier)
        || (allowDoubleClick && e.getNumberOfClicks()==2 && e.mods==ModifierKeys(ModifierKeys::leftButtonModifier));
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
            g.setColour(art.colour("muted"));
            g.drawRoundedRectangle(this->getLocalBounds().toFloat().reduced(1.f),5.f,1.5f);
        }
    }
    void mouseDown(const MouseEvent& e) override {
        hideKeyboardCue();
        resetting=isParameterReset(e,std::is_same_v<Base,Slider>);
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
        accent=c.hasProperty("color")?Colour::fromString("ff"+c["color"].toString().substring(1)):art.colour("buttonActive","wireAudio");
        addPanelNameLabel(*this,title,art,c);
        setWantsKeyboardFocus(true);
        for(int i=0;i<2;++i){
            auto& field=fields[i];field.setFont(art.fonts->font(12));field.setJustificationType(Justification::centred);
            field.setColour(Label::textColourId,art.colour("ink"));field.setColour(Label::backgroundColourId,Colours::transparentBlack);
            field.setLookAndFeel(&art);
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
    ~SurfaceVector() override {for(auto& field:fields)field.setLookAndFeel(nullptr);endGesture();}
    void updateMeter(const var& readings){
        const auto& text=readings["@readouts"][Identifier(id)];
        for(int i=0;i<2;++i)art.setReadout(fields[i],text[i?"y":"x"].toString());
    }
    void syncAutomation(){
        if(gesturing)return;
        auto* a=processor.parameterFor(id,1);auto* b=processor.parameterFor(id,2);
        const auto fallback=a&&b?Point<double>():processor.chain.panelPosition(id);
        auto nx=a?a->actual(a->getValue()):fallback.x,ny=b?b->actual(b->getValue()):fallback.y;
        if(x!=nx||y!=ny){x=nx;y=ny;refresh();}
    }
    void resized() override {
        auto area=getLocalBounds().reduced(9,6);
        if(title.isVisible())title.setBounds(area.removeFromTop(21));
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
            g.setColour(art.colour("sectionPlate","wireMod").withAlpha((float)(.32+.68*vectorWeight(outputs,i,x,y))));
            dot(g,a.x*100.,a.y*100.,2.6f);
        }
        g.setColour(accent);dot(g,x,y,4.5f);
        if(hasKeyboardFocus(false)){g.setColour(art.colour("muted"));g.drawRoundedRectangle(grid,4.f,1.5f);}
        g.setColour(art.colour("muted"));g.setFont(art.fonts->font(11));
        for(int i=0;i<2;++i)g.drawText(i?"Y":"X",fields[i].getBounds().translated(-13,0).withWidth(13),Justification::centred);
    }
    void mouseDown(const MouseEvent& e) override {
        if(!e.mods.isLeftButtonDown())return;
        const int field=e.eventComponent==&fields[0]?0:e.eventComponent==&fields[1]?1:-1;
        if(field<0 && !grid.contains(e.position))return;
        if(isParameterReset(e,field<0)){change(field==1?x:0,field==0?y:0);return;}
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
        const auto ink=art.colour("ink");
        const auto type=model["type"].toString();
        const bool customColour=model.hasProperty("color");
        auto readout=art.colour("readout",customColour?"ink":"link");
        if(art.theme.hasProperty("activity")){
            if(customColour)readout=Colour::fromString("ff"+model["color"].toString().substring(1));
            else if(type=="knob" || type=="slider")readout=art.colour("activity");
        }
        grouped=groupName.isNotEmpty();
        if(grouped){
            const auto prefix=groupName+String::fromUTF8(" · ");
            art.styleLabel(label,11,art.colour("muted"));
            label.setJustificationType(Justification::centred);
            label.setText(name.startsWith(prefix)?name.substring(prefix.length()):name,dontSendNotification);
            addAndMakeVisible(label);
        }else addPanelNameLabel(*this,label,art,model);
        if (type=="button") {
            button.momentary=model["buttonMode"].toString()=="trigger";
            button.setClickingTogglesState(!button.momentary); button.setTriggeredOnMouseDown(button.momentary);
            button.setToggleState(!button.momentary && value==high,dontSendNotification);
            button.setTitle(name);
            displayedDown=value==high;
            button.paintFace=[this](Graphics& g) { face.paint(g,button.getLocalBounds(),displayedDown?1.:0.); };
            if(!button.momentary && (bool)model.getProperty("showValue",true)){
                art.styleLabel(output,13,readout);output.setJustificationType(Justification::centred);
                output.setLookAndFeel(&art);
                output.addMouseListener(this,false);
                addAndMakeVisible(output);
                updateButtonText();
            }
            if (button.momentary) {
                button.onStateChange=[this] {
                    if (held==button.isDown()) return;
                    held=button.isDown();if(held)beginGesture();changeButton(held);if(!held)endGesture();
                };
            } else button.onClick=[this] { changeButton(button.getToggleState()); };
            button.resetParameter=[this]{resetButton();};
            addAndMakeVisible(button);
        } else {
            const auto axis=model["orientation"].toString(); const bool vertical=axis=="vertical";
            if (type=="knob") {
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
            updateButtonText();button.repaint();
        }
    }
    void updateMeter(const var& readings) {
        if(slider.getParentComponent())art.setReadout(slider,readings["@readouts"][Identifier(id)]["x"].toString());
        if(face.setMeter(readings[Identifier(id)]))slider.repaint();
    }
    void paint(Graphics& g) override { if(!grouped)art.surfaceCard(g,getLocalBounds().toFloat()); }
    void resized() override {
        auto body=grouped?getLocalBounds():getLocalBounds().reduced(9,6);
        if(label.isVisible()){
            label.setBounds(body.removeFromTop(grouped?16:22).reduced(3,0));body.removeFromTop(1);
        }
        slider.setBounds(body);
        if(output.isVisible()){output.setBounds(body.removeFromBottom(16));body.removeFromBottom(1);}
        button.setBounds(body);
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
    void updateButtonText(){
        if(output.isVisible())output.setText(displayedDown?"On":"Off",dontSendNotification);
    }
    void changeButton(bool down) {
        displayedDown=down;
        const double v=down?high:low; processor.changeControl(id,v,generation,gesturing);
        updateButtonText();button.repaint();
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
        setName(name);setTitle(name);addPanelNameLabel(*this,title,art,group);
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
        if(title.isVisible()){
            title.setBounds(body.removeFromTop(22));body.removeFromTop(1);
        }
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
        scannerChannels=Scanner::inputCountFor(kind);
        scanner=scannerChannels>0;
        if(scanner){
            setTitle(getName());
            scannerManual=scannerPosition=(double)model["scan"];
            scannerBypassed=(bool)model["bypass"];
        }
        if(kind=="altWarper")warpPlot=owner.chain.altWarperPlot(id);
        if(kind=="phaseDispersion"){
            dispersionCurve=owner.chain.phaseDispersionPlot(id);
            dispersionBypassed=(bool)model["bypass"];
        }
        if(kind=="osc")oscPlot=owner.chain.oscPlot(id);
        if(kind=="macroOscillator")macroStatus=owner.chain.macroOscStatus(id);
        if(kind=="saturator"){satCurve=owner.chain.saturatorPlot(id);satBypassed=(bool)model["bypass"];}
        if(kind=="eq"){eqCurve=owner.chain.eqPlot(id);eqBypassed=(bool)model["bypass"];}
        if(kind=="reverb"){
            reverbCurve=owner.chain.reverbPlot(id);reverbBypassed=(bool)model["bypass"];
        }
        if(kind=="delay"){
            const auto mode=model.getProperty("mode","clean").toString();
            delayName=mode=="tape"?"Tape":mode=="digital"?"Digital":"Clean";
            delayHeads=mode=="tape"?(int)model.getProperty("heads",1):1;
            const double bpm=owner.chain.previewTempo();
            delayMs=model.getProperty("timeBase","sync").toString()=="free"?(double)model.getProperty("timeMs",250.):
                jmax(1.,60000.*beatLength((double)model.getProperty("division",.5))/bpm);
        }
        if(kind=="filter"){
            const auto style=model.getProperty("style","ladder").toString();
            const auto name=style=="ms20"?"MS-20":style=="ripples"?"Ripples":"Ladder";
            filterStatus=String(name)+"  /  "+model.getProperty("mode","lp").toString().toUpperCase()+"  /  "+model["slope"].toString()+" dB/oct";
            filterBypassed=(bool)model["bypass"];
            setFilterPlot(owner.chain.filterPlot(id));
        }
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
        }else if(!scanner && !oscPlot.isObject() && !macroStatus.isObject() && !warpPlot.isObject() && !dispersionCurve.isObject() && !satCurve.isObject() && !eqCurve.isObject() && !reverbCurve.isObject() && delayName.isEmpty() && filterStatus.isEmpty() && !isAudioUtility(kind) && kind!="audioMixer" && kind!="modMixer")trace=art.drawing(art.call("bridgeModTrace",{model,art.theme}));
        const bool envelope=kind=="adsr" || kind=="ad" || kind=="ar" || kind=="segments";
        bipolar=filterStatus.isEmpty() && !sampler && !isAudioUtility(kind) && !envelope && kind!="trigger" && kind!="textModulator" && kind!="follower" && kind!="spectrumFollower" && kind!="audioMixer" && (bool)model.getProperty("bipolar",kind!="random");
        oscillator=kind=="lfo" || kind=="curves" || kind=="wavetable" || kind=="sh" || kind=="random";
        if(sampler || (kind=="trigger" && model.getProperty("mode","free").toString()!="free")){
            button.momentary=true;button.setTriggeredOnMouseDown(true);button.setWantsKeyboardFocus(true);
            button.setButtonText(sampler?"Audition":"Trigger");button.setTitle(model["name"].toString()+" · Note On");
            if(sampler)button.setEnabled(sampleName.isNotEmpty() && !(bool)model["bypass"]);
            button.setLookAndFeel(&art);
            button.setColour(TextButton::buttonColourId,art.colour("card")); button.setColour(TextButton::buttonOnColourId,art.colour("buttonActive","accent"));
            button.setColour(TextButton::textColourOffId,art.colour("ink")); button.setColour(TextButton::textColourOnId,Colours::black);
            button.onStateChange=[this]{if(held!=button.isDown()){held=button.isDown();owner.audition(id,held,generation);}};
            addAndMakeVisible(button);
        }
    }
    ~ModReadout() override {button.onStateChange=nullptr;if(held)owner.audition(id,false,generation);}
    void update(const var& levels,bool rendered){
        const auto& reading=levels[Identifier(id)];
        if(macroStatus.isObject()){
            const auto& next=reading["macroOsc"];
            if(next.isObject()){macroStatus=next;repaint();}
            return;
        }
        if(oscPlot.isObject()){
            const auto& next=reading["oscPlot"];
            if(next.isObject() && next.getDynamicObject()!=oscPlot.getDynamicObject()){oscPlot=next;repaint();}
            return;
        }
        if(scanner){
            const auto& scan=reading["scanner"];
            if(!scan.isObject())return;
            scannerManual=(double)scan["manualPosition"];
            scannerModulated=(bool)scan["modulated"];
            const double now=Time::getMillisecondCounterHiRes();
            if(rendered){
                lastRender=now;
                scannerPosition=(double)scan["position"];
            }else if(now-lastRender>160.){
                scannerPosition=scannerManual;
            }
            scannerInputs=rendered?scan["inputs"]:var{};
            const int missing=scannerSelection(scannerBypassed?0.:scannerPosition)&~(int)scan["connectedInputs"];
            if(missing!=scannerMissingInputs){
                scannerMissingInputs=missing;
                StringArray descriptions;
                for(int i=0;i<scannerChannels;++i)if(missing&(1<<i))
                    descriptions.add("Input "+String(i+1)+" "+scannerWiringHint);
                setDescription(descriptions.joinIntoString(", "));
            }
            repaint();return;
        }
        if(filterStatus.isNotEmpty())setFilterPlot(reading["filterPlot"]);
        if(warpPlot.isObject()){
            const auto& next=reading["altWarperPlot"];
            if(next.isObject()){warpPlot=next;repaint();}
            return;
        }
        if(dispersionCurve.isObject()){
            const auto& next=reading["phaseDispersionPlot"];
            if(next.isObject() && next.getDynamicObject()!=dispersionCurve.getDynamicObject()){dispersionCurve=next;repaint();}
            return;
        }
        if(satCurve.isObject()){
            const auto& next=reading["saturatorPlot"];
            if(next.isObject() && next.getDynamicObject()!=satCurve.getDynamicObject()){satCurve=next;repaint();}
            return;
        }
        if(eqCurve.isObject()){
            const auto& next=reading["eqPlot"];
            if(next.isObject() && next.getDynamicObject()!=eqCurve.getDynamicObject()){eqCurve=next;repaint();}
            return;
        }
        if(reverbCurve.isObject()){
            const auto& next=reading["reverbPlot"];
            if(next.isObject() && next.getDynamicObject()!=reverbCurve.getDynamicObject()){reverbCurve=next;repaint();}
            return;
        }
        if(delayName.isNotEmpty()){
            const double next=reading.getProperty("delayMs",delayMs);
            if(next!=delayMs){delayMs=next;repaint();}return;
        }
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
        if(scanner){drawScanner(g,box);return;}
        auto inner=scope.reduced(11,0); inner.removeFromTop(9);
        auto reading=scope.reduced(9,3).removeFromBottom(15);
        art.readoutBackground(g,reading.toFloat().expanded(3.f,0.f));
        const auto wave=inner.removeFromTop(jlimit(0,38,scope.getHeight()-29));
        if(macroStatus.isObject()){
            auto rows=wave;
            g.setFont(art.fonts->font(10));
            for(const auto* key:{"out","aux"}){
                auto row=rows.removeFromTop(wave.getHeight()/2);
                auto name=row.removeFromLeft(28);
                g.setColour(art.colour("muted"));g.drawText(String(key).toUpperCase(),name,Justification::centredLeft);
                auto track=row.withSizeKeepingCentre(row.getWidth(),5).toFloat();
                g.setColour(art.colour("edge"));g.fillRoundedRectangle(track,2.f);
                const float level=(float)macroStatus[key];
                const float strength=jlimit(0.f,1.f,1.f+Decibels::gainToDecibels(level,-72.f)/72.f);
                g.setColour(art.colour("activity","wireAudio"));g.fillRoundedRectangle(track.withWidth(track.getWidth()*strength),2.f);
            }
            auto pitch=macroStatus["note"].toString()+"  "+panelUnitText((double)macroStatus["hz"],"Hz");
            auto pitchArea=reading.removeFromRight(jmin(95,reading.getWidth()/2));
            g.setColour(art.colour("muted"));g.drawFittedText(macroStatus["modelName"].toString(),reading,Justification::centredLeft,1);
            g.drawFittedText(pitch,pitchArea,Justification::centredRight,1);
            return;
        }
        if(oscPlot.isObject()){
            const auto bounds=wave.toFloat();
            g.setColour(art.colour("edge"));g.drawHorizontalLine(roundToInt(bounds.getCentreY()),bounds.getX(),bounds.getRight());
            const auto& points=oscPlot["points"];Path path;
            for(int i=0;i<points.size();++i){
                const float x=bounds.getX()+bounds.getWidth()*i/(points.size()-1);
                const float y=bounds.getCentreY()-.48f*bounds.getHeight()*(float)points[i];
                if(i==0)path.startNewSubPath(x,y);else path.lineTo(x,y);
            }
            g.setColour(art.colour("activity","wireAudio"));g.strokePath(path,PathStrokeType(1.5f));
            g.setFont(art.fonts->font(11));g.setColour(art.colour("muted"));
            g.drawText(oscPlot["wave"].toString(),reading,Justification::centredLeft);
            const double hz=oscPlot["hz"];
            const String pitch=hz>0?oscPlot["note"].toString()+"  "+panelValueText(hz>=1000?hz/1000.:hz)+(hz>=1000?" kHz":" Hz"):"MIDI";
            g.drawText(pitch,reading,Justification::centredRight);return;
        }
        if(warpPlot.isObject()){
            const auto bounds=wave.toFloat();
            g.setColour(art.colour("edge"));g.drawHorizontalLine(roundToInt(bounds.getCentreY()),bounds.getX(),bounds.getRight());
            for(const auto* key:{"input","output"}){
                const auto& values=warpPlot[key];
                Path path;
                for(int i=0;i<values.size();++i){
                    const float x=bounds.getX()+bounds.getWidth()*i/(values.size()-1);
                    const float y=bounds.getCentreY()-.48f*bounds.getHeight()*(float)values[i];
                    if(i==0)path.startNewSubPath(x,y);else path.lineTo(x,y);
                }
                g.setColour(std::string_view(key)=="input"?art.colour("muted"):art.colour("activity","wireAudio"));
                g.strokePath(path,PathStrokeType(1.3f));
            }
            g.setFont(art.fonts->font(11));g.setColour(art.colour("muted"));
            g.drawText(warpPlot["mode"].toString(),reading,Justification::centredLeft);
            g.drawText(panelValueText((double)warpPlot["amount"]*100.)+"%",reading,Justification::centredRight);
            return;
        }
        if(dispersionCurve.isObject()){
            const auto bounds=wave.toFloat();
            const double span=std::log((double)dispersionCurve["maxHz"]/PhaseDispersion::minHz);
            const double hz=dispersionCurve["frequency"];
            const double marker=jlimit(0.,1.,std::log(hz/PhaseDispersion::minHz)/span);
            const auto& values=dispersionCurve["values"];
            const int middle=dispersionCurve["centerIndex"];
            g.setColour(art.colour("edge"));
            g.drawHorizontalLine(roundToInt(bounds.getBottom()),bounds.getX(),bounds.getRight());
            g.drawVerticalLine(roundToInt(bounds.getX()+bounds.getWidth()*marker),bounds.getY(),bounds.getBottom());
            Path path;
            for(int i=0;i<values.size();++i){
                const float x=bounds.getX()+bounds.getWidth()*(float)(i==middle?marker:double(i)/(values.size()-1));
                const float y=bounds.getBottom()-bounds.getHeight()*(dispersionBypassed?0.f:(float)PhaseDispersion::delayHeight((double)values[i]));
                if(i==0)path.startNewSubPath(x,y);else path.lineTo(x,y);
            }
            g.setColour(dispersionBypassed?art.colour("disabled"):art.colour("activity","wireAudio"));g.strokePath(path,PathStrokeType(1.5f));
            g.setColour(art.colour("muted"));g.setFont(art.fonts->font(11));
            g.drawText("Group Delay",reading,Justification::centredLeft);
            g.drawText(panelUnitText(hz,"Hz"),reading,Justification::centredRight);
            return;
        }
        if(satCurve.isObject()){
            const auto bounds=wave.toFloat();const auto& db=satCurve["db"];Path path;
            for(int i=0;i<db.size();++i){
                const float x=bounds.getX()+bounds.getWidth()*i/(db.size()-1);
                const float y=bounds.getBottom()-bounds.getHeight()*(satBypassed?0.f:jlimit(0.f,1.f,(float)db[i]/24.f));
                if(i==0)path.startNewSubPath(x,y);else path.lineTo(x,y);
            }
            g.setColour(art.colour("activity","wireAudio"));g.strokePath(path,PathStrokeType(1.5f));
            g.setFont(art.fonts->font(11));g.setColour(art.colour("muted"));g.drawText("Focus",reading,Justification::centredLeft);
            g.drawText(panelValueText((double)satCurve["driveDb"])+" dB",reading,Justification::centredRight);return;
        }
        if(eqCurve.isObject()){
            const auto bounds=wave.toFloat();const auto& hz=eqCurve["hz"];const auto& db=eqCurve["total"];
            const auto span=std::log((double)eqCurve["maxHz"]/20.);
            g.setColour(art.colour("edge"));g.drawHorizontalLine(roundToInt(bounds.getCentreY()),bounds.getX(),bounds.getRight());
            Path path;
            for(int i=0;i<hz.size();++i){
                const auto x=bounds.getX()+bounds.getWidth()*(float)(std::log((double)hz[i]/20.)/span);
                const auto y=bounds.getCentreY()-bounds.getHeight()*(float)(eqBypassed?0.:jlimit(-18.,18.,(double)db[i]))/36.f;
                if(i==0)path.startNewSubPath(x,y);else path.lineTo(x,y);
            }
            g.setColour(art.colour("activity","wireAudio"));g.strokePath(path,PathStrokeType(1.5f));
            g.setFont(art.fonts->font(11));g.setColour(art.colour("muted"));g.drawText("20 Hz",reading,Justification::centredLeft);
            g.drawText(panelValueText((double)eqCurve["maxHz"]/1000)+" kHz",reading,Justification::centredRight);return;
        }
        if(reverbCurve.isObject()){
            const auto bounds=wave.toFloat();const auto& curve=reverbCurve["curve"];
            g.setColour(art.colour("edge"));g.drawLine(bounds.getX(),bounds.getBottom(),bounds.getRight(),bounds.getBottom());
            Path path;
            for(int i=0;i<curve.size();++i){
                const float x=bounds.getX()+bounds.getWidth()*i/(curve.size()-1);
                const float y=bounds.getBottom()-bounds.getHeight()*(reverbBypassed?0.f:std::sqrt((float)curve[i]));
                if(i==0)path.startNewSubPath(x,y);else path.lineTo(x,y);
            }
            g.setColour(art.colour("activity","wireAudio"));g.strokePath(path,PathStrokeType(1.5f));
            g.setColour(art.colour("link"));const auto& taps=reverbCurve["taps"];
            for(int i=0;!reverbBypassed && i<taps.size();++i){
                const float x=bounds.getX()+bounds.getWidth()*(float)taps[i];
                g.drawLine(x,bounds.getBottom(),x,bounds.getY()+bounds.getHeight()*.19f*i,1.5f);
            }
            g.setColour(art.colour("muted"));g.setFont(art.fonts->font(11));g.drawText("Early / Tail",reading,Justification::centredLeft);
            const double endSec=reverbCurve["endSec"];
            g.drawText(endSec>=1?panelValueText(endSec)+" s":panelValueText(endSec*1000)+" ms",reading,Justification::centredRight);return;
        }
        if(delayName.isNotEmpty()){
            const int heads=delayName=="Tape"?3:1;
            const auto base=(float)wave.getBottom()-2.f;
            g.setColour(art.colour("edge"));g.drawHorizontalLine(roundToInt(base),(float)wave.getX(),(float)wave.getRight());
            for(int i=0;i<heads;++i){
                const bool on=(delayHeads&(1<<i))!=0;
                const float x=wave.getX()+(i+1)*wave.getWidth()/(heads+.25f);
                g.setColour(art.colour(on?"wireAudio":"edge"));g.drawLine(x,base,x,on?(float)wave.getY()+2:base-4,1.8f);
            }
            g.setColour(art.colour("muted"));g.setFont(art.fonts->font(11));
            g.drawText(delayName,reading,Justification::centredLeft);
            const String time=delayMs>=1000?panelValueText(delayMs/1000)+" s":panelValueText(delayMs)+" ms";
            g.drawText(time,reading,Justification::centredRight);return;
        }
        if(filterStatus.isNotEmpty()){
            const auto bounds=wave.toFloat();
            const float zeroY=bounds.getY()+(filterPhase?0.f:36.f/84.f)*bounds.getHeight();
            g.setColour(art.colour("edge"));g.drawHorizontalLine(roundToInt(zeroY),bounds.getX(),bounds.getRight());
            g.setColour(art.colour("wireAudio"));
            g.strokePath(filterCurve,PathStrokeType(1.5f),AffineTransform::scale(bounds.getWidth(),bounds.getHeight()).translated(bounds.getX(),bounds.getY()));
            g.setFont(art.fonts->font(11));g.setColour(art.colour("muted"));
            g.drawText(filterStatus,reading,Justification::centredLeft);
            g.drawText(filterPhase?String::fromUTF8("°"):"dB",reading,Justification::centredRight);
            return;
        }
        if(trace && !wave.isEmpty()) trace->draw(g,showTrace?.2f:1.f,RectanglePlacement(RectanglePlacement::stretchToFit)
                                      .getTransformToFit(Rectangle<float>(106,32),wave.toFloat()));
        if(sampler){
            if(playhead>=0 && !wave.isEmpty()){
                g.setColour(art.colour("ink"));g.drawVerticalLine(wave.getX()+roundToInt(playhead*wave.getWidth()),(float)wave.getY(),(float)wave.getBottom());
            }
            g.setFont(art.fonts->font(11));g.setColour(art.colour("muted"));
            g.drawText(sampleName.isEmpty()?String("No sample loaded"):sampleName,reading,Justification::centredLeft);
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
            const auto signal=art.colour("activity","wireMod");
            g.setColour(signal);g.strokePath(peaks,PathStrokeType(1.f));
            art.drawActivityTrace(g,centre,signal,1.5f);
            g.fillEllipse(plot.getRight()-2,y((float)value)-2,4,4);
        }
        g.setFont(art.fonts->font(11));g.setColour(art.colour("muted"));
        g.drawText((gate?String::fromUTF8("Gate · "):String())+art.fonts->tabular(panelValueText(value)),reading,Justification::centredRight);
        const auto lane=trace?reading.withWidth(reading.getWidth()/3).withSizeKeepingCentre(reading.getWidth()/3,3).toFloat():
            wave.withSizeKeepingCentre(wave.getWidth(),6).toFloat();
        const float zero=bipolar?.5f:0.f,level=(float)jlimit(0.,1.,bipolar?(value+1.)*.5:value);
        g.setColour(art.colour("edge"));g.fillRoundedRectangle(lane,1.5f);
        g.setColour(art.colour("activity","link"));g.fillRect(lane.getX()+jmin(zero,level)*lane.getWidth(),lane.getY(),
                                                   std::abs(level-zero)*lane.getWidth(),lane.getHeight());
    }
    void resized() override {auto r=getLocalBounds().reduced(9,6);title.setBounds(r.removeFromTop(22).reduced(3,0));button.setBounds(r.removeFromBottom(30));}
private:
    int scannerSelection(double position) const {
        const auto channel=position*(scannerChannels-1);
        int selection=0;
        for(int i=0;i<scannerChannels;++i)if(std::abs(i-channel)<1.-1.e-6)selection|=1<<i;
        return selection;
    }
    void drawScanner(Graphics& g,Rectangle<float> bounds) const {
        auto lanes=bounds.reduced(7.f,5.f);
        auto track=lanes.removeFromRight(9.f);
        lanes.removeFromRight(9.f);
        const float height=lanes.getHeight()/scannerChannels;
        const auto live=scannerBypassed?0.:scannerPosition;
        const int selection=scannerSelection(live);
        const auto* inputs=scannerInputs.getArray();
        g.setFont(art.fonts->font(10));
        for(int i=scannerChannels-1;i>=0;--i){
            auto row=lanes.removeFromTop(height);
            const bool active=(selection&(1<<i))!=0,missing=(scannerMissingInputs&(1<<i))!=0;
            g.setColour(art.colour(missing?"warning":active?"wireAudio":"muted"));
            g.drawText(String(i+1),row.removeFromLeft(13.f),Justification::centredLeft);
            if(missing){g.drawText(scannerWiringHint,row,Justification::centredLeft);continue;}
            row=row.reduced(0.f,2.f);
            g.setColour(art.colour("border"));g.drawLine(row.getX(),row.getCentreY(),row.getRight(),row.getCentreY(),.5f);
            if(!inputs || i>=inputs->size())continue;
            const auto& trace=inputs->getReference(i);
            const int bins=trace.size()/2;
            Path peaks;
            for(int bin=0;bin<bins;++bin){
                const float x=row.getX()+row.getWidth()*bin/jmax(1,bins-1);
                const auto y=[&](float value){return row.getCentreY()-jlimit(-1.f,1.f,value)*row.getHeight()*.5f;};
                peaks.startNewSubPath(x,y((float)trace[2*bin]));
                peaks.lineTo(x,y((float)trace[2*bin+1]));
            }
            g.setColour(art.colour("wireAudio").withAlpha(active?1.f:.6f));
            g.strokePath(peaks,PathStrokeType(.8f));
        }
        const auto rail=track.reduced(0.f,height*.5f);
        const float x=rail.getCentreX(),y=rail.getBottom()-(float)live*rail.getHeight();
        g.setColour(art.colour("border"));g.drawLine(x,rail.getY(),x,rail.getBottom(),1.f);
        const float manualY=rail.getBottom()-(float)scannerManual*rail.getHeight();
        g.setColour(art.colour("ink"));g.drawLine(x-3.f,manualY,x+3.f,manualY,1.5f);
        if(scannerModulated && !scannerBypassed){
            const auto accent=art.colour("buttonActive","wireMod");
            if(art.theme.hasProperty("buttonActive")){
                g.setColour(accent.withAlpha(.28f));g.fillEllipse(x-4.f,y-4.f,8.f,8.f);
            }
            g.setColour(accent);g.fillEllipse(x-2.5f,y-2.5f,5.f,5.f);
        }
    }
    void setFilterPlot(const var& data){
        if(!data.isObject() || data.getDynamicObject()==displayedFilter.getDynamicObject())return;
        displayedFilter=data;
        filterPhase=(bool)data["phase"];
        const double top=filterPhase?0:36,bottom=filterPhase?-360*(int)data["slope"]/12:-48;
        const auto& values=data["values"];
        const double cutX=jlimit(0.,1.,std::log(jmax(20.,double(data["cutoff"]))/20)/std::log(jmax(20.001,double(data["maxHz"]))/20));
        filterCurve.clear();
        for(int i=0;i<values.size();++i){
            const float x=(float)(i==(int)data["cutIndex"]?cutX:double(i)/(values.size()-1));
            const float y=(float)jlimit(0.,1.,(top-(filterBypassed?0.:double(values[i])))/(top-bottom));
            if(i==0)filterCurve.startNewSubPath(x,y);else filterCurve.lineTo(x,y);
        }
        repaint();
    }
    Recall& owner;PanelArtwork& art;uint64 generation;String id;std::unique_ptr<Drawable> trace;
    Path filterCurve;var displayedFilter;bool filterPhase=false,filterBypassed=false;
    inline static const auto scannerWiringHint=String("Not connected");
    var scannerInputs;double scannerPosition=0.,scannerManual=0.;int scannerChannels=0,scannerMissingInputs=0;
    bool scanner=false,scannerBypassed=false,scannerModulated=false;
    var warpPlot;
    var dispersionCurve;bool dispersionBypassed=false;
    var oscPlot;
    var macroStatus;
    String delayName;int delayHeads=1;double delayMs=0;
    var satCurve;bool satBypassed=false;
    var eqCurve;bool eqBypassed=false;
    var reverbCurve;bool reverbBypassed=false;
    std::array<ScopeWindow::Column,ScopeWindow::capacity> trail{};
    int head=0,filled=0;
    double lastRender=-1.e10,lastSignal=-1.e10;
    bool oscillator=false,showTrace=false;
    bool sampler=false;String sampleName,filterStatus;double playhead=-1.;
    Label title;SurfaceButton button;bool held=false,bipolar=false,gate=false;double value=0;
};

class PresetsButton final : public TextButton {
public:
    static constexpr int iconOnlyWidth = 32;

    explicit PresetsButton(PanelArtwork& skin) : TextButton("Presets"), artwork(skin) {}

    int labelledWidth(int padding) const {
        return iconSize + iconGap + textWidth() + 2 * padding;
    }

    void updateIcons() {
        const auto ink = findColour(textColourOffId);
        const auto selectedInk = findColour(textColourOnId);
        if (!icon || iconInk != ink) {
            icon = drawIcon(ink);
            iconInk = ink;
        }
        if (!selectedIcon || selectedIconInk != selectedInk) {
            selectedIcon = drawIcon(selectedInk);
            selectedIconInk = selectedInk;
        }
    }

private:
    int textWidth() const {
        return (int) std::ceil(GlyphArrangement::getStringWidth(artwork.fonts->font(14.f), getButtonText()));
    }

    std::unique_ptr<Drawable> drawIcon(Colour ink) const {
        const auto svg = String::fromUTF8(BinaryData::library_svg, BinaryData::library_svgSize);
        return artwork.drawing(svg.replace("currentColor", "#" + ink.toDisplayString(false)));
    }

    void paintButton(Graphics& g, bool over, bool down) override {
        const bool selected = getToggleState();
        artwork.paintToolbarButtonBackground(g, *this, findColour(selected ? buttonOnColourId : buttonColourId), over, down);
        const int label = textWidth();
        const bool showLabel = getWidth() >= iconSize + iconGap + label + 12;
        const auto bounds = getLocalBounds().toFloat();
        auto row = bounds.withSizeKeepingCentre((float)(showLabel ? iconSize + iconGap + label : iconSize), bounds.getHeight());
        const auto iconBounds = row.removeFromLeft((float) iconSize).withSizeKeepingCentre((float) iconSize, (float) iconSize);
        const float opacity = isEnabled() ? 1.f : .48f;
        if (auto* image = selected ? selectedIcon.get() : icon.get())
            image->draw(g, opacity, AffineTransform::scale(iconSize / 24.f).translated(iconBounds.getX(), iconBounds.getY()));
        if (showLabel) {
            row.removeFromLeft((float) iconGap);
            g.setColour(findColour(selected ? textColourOnId : textColourOffId).withMultipliedAlpha(opacity));
            g.setFont(artwork.fonts->font(14.f));
            g.drawText(getButtonText(), row, Justification::centredLeft, false);
        }
    }

    static constexpr int iconSize = 17, iconGap = 7;
    PanelArtwork& artwork;
    std::unique_ptr<Drawable> icon, selectedIcon;
    Colour iconInk, selectedIconInk;
};

class RecallEditor final : public AudioProcessorEditor, private Timer {
public:
    explicit RecallEditor(Recall& p) : AudioProcessorEditor(p), processor(p) {
        setOpaque(true);
        palette=currentPalette();
        theme = JSON::parse(String::fromUTF8(BinaryData::theme_json, BinaryData::theme_jsonSize));
        artwork.toolbar = theme["toolbar"];
        presets.setTitle("Preset Library");
        presets.setTooltip(String::fromUTF8("Browse snapshots in the preset folder")); presets.setWantsKeyboardFocus(true);
        presets.setClickingTogglesState(true);
        presets.onClick = [this] {
            if (presetBrowser.canClose()) showPresetBrowser(presets.getToggleState());
            else presets.setToggleState(true,dontSendNotification);
        };
        addAndMakeVisible(presets);
        saveControl.onSave = [this](bool saveAs) { startApplicationSave(saveAs); };
        saveControl.onOverlayChange = [this] { clipSharingan(); };
        addAndMakeVisible(saveControl);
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
        presetBrowser.onNew = [this] { choosePreset({}, true); };
        presetBrowser.onLoad = [this](const File& file) { choosePreset(file, false); };
        presetBrowser.onEditContent = [this](const File& file) { choosePreset(file, true); };
        presetBrowser.newPresetKind = processor.instrument ? PresetLibrary::Kind::instrument : PresetLibrary::Kind::effect;
        presetBrowser.onCreate=[this](const File& file,const PresetLibrary::Metadata& metadata,String& reviewed){
            const auto expected=pendingPresetSwitch ? pendingPresetSwitch->generation
                : applicationSave ? applicationSave->generation : editGeneration;
            auto result=processor.savePreset(file,&metadata,reviewed,expected);
            if (result.wasOk() && browsingInEditMode()) { createdPreset=file; renamedPreset.clear(); }
            if (result.wasOk() && applicationSave) showSavedPreset(metadata.name);
            return result;
        };
        presetBrowser.onSwitchAction=[this](PresetBrowser::SwitchAction action){ reviewPresetSwitch(action); };
        presetBrowser.onMetadataSaved = [this](const File& file, const String& name) {
            if (processor.renameLoadedPreset(file, name) && browsingInEditMode()) renamedPreset = name;
        };
        presetBrowser.onClose = [this] {
            if (browsingInEditMode()) finishPresetSelection({});
            else {
                showPresetBrowser(false);
                if (applicationSave && applicationSave->firstForm) finishApplicationSave();
            }
        };
        addAndMakeVisible(list);
        edit.setTitle("Edit");
        edit.setTooltip("Edit");
        edit.onClick = [this] {
            if (applicationSave || !presetBrowser.canClose()) return;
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
        setResizable(true,true);
        freeWindowBounds=getConstrainer();
        // Leave the horizontal extent to the host so it can fill any display.
        setResizeLimits(430,280,freeWindowBounds->getMaximumWidth(),1440);
        const auto& view=processor.editorView;
        if (view.application || view.editing) fittedGeneration=processor.generation;
        auto size=view.editing ? view.workspace.value_or(defaultEditSize()) : view.application.value_or(Point<int>(560,340));
        setSize(size.x,size.y);
        if (view.editing) {
            artwork.theme=theme[Identifier(palette)];
            hideApplication();
            applyChromeColours();
            edit.setTitle("Back");edit.setTooltip("Back");
            startTimerHz(30);
        } else refresh();
    }
    ~RecallEditor() override {
        stopTimer();cancelPresetMirror();stopSharingan();
        if (applicationSave) finishApplicationSave();
        saveRoutingDialog = {};
        savePathChooser.reset();
        warmMirror.reset();
        dismissPresetWindow(false);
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
    void visibilityChanged() override {
        if (isShowing()) return;
        if (isPresetWindowOpen()) {
            if (browsingInEditMode()) finishPresetSelection({},false);
            else dismissPresetWindow(false);
        }
        if (applicationSave) {
            finishApplicationSave();
            saveRoutingDialog = {};
            savePathChooser.reset();
        }
    }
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
        const int snapshotWidth=32;
        const int snapshotSpace=snapshotToggle.isVisible()?snapshotWidth+6:0;
        const int buttonHeight=(int)artwork.toolbar["button-height"];
        const int toolbarWidth=visible.getWidth();
        const int buttonGap=(int)artwork.toolbar[toolbarWidth>=821 && toolbarWidth<=1280?"compact-gap":"gap"];
        const int saveWidth=saveControl.isVisible()?SnapshotSaveControl::buttonWidth+buttonGap:0;
        const int editWidth=116;
        const int fullPresetsWidth=presets.isVisible()?presets.labelledWidth(11):0;
        const bool compact = bar.getWidth() < 32+6+editWidth+6+fullPresetsWidth+saveWidth+snapshotSpace+(mode.isVisible()?102:0);
        const int modeWidth=compact?56:96;
        bypass.setBounds(bar.removeFromLeft(32));
        bar.removeFromLeft(6);
        const bool editing=processor.editorView.editing;
        edit.setButtonText(editing ? "Back" : "Edit");
        edit.setBounds(bar.removeFromLeft(editing ? 130 : compact ? 80 : editWidth));
        bar.removeFromLeft(6);
        for(auto* b:{&undo,&redo}){
            b->setVisible(workspaceVisible && editing);
            if(b->isVisible()){b->setBounds(bar.removeFromLeft(32));bar.removeFromLeft(4);}
        }
        if (saveControl.isVisible()) {
            const auto button=bar.removeFromRight(SnapshotSaveControl::buttonWidth);
            saveControl.placeAt(button.withSizeKeepingCentre(button.getWidth(),buttonHeight));
            bar.removeFromRight(buttonGap);
        }
        if (presets.isVisible()) {
            const int labelled=compact?presets.labelledWidth(6):fullPresetsWidth;
            const int available=bar.getWidth()-snapshotSpace-(mode.isVisible()?modeWidth+6:0);
            const auto button=bar.removeFromRight(available>=labelled?labelled:PresetsButton::iconOnlyWidth);
            presets.setBounds(button.withSizeKeepingCentre(button.getWidth(),buttonHeight));
        }
        if(snapshotToggle.isVisible()){bar.removeFromRight(6);snapshotToggle.setBounds(bar.removeFromRight(snapshotWidth));}
        if (mode.isVisible()) {
            bar.removeFromRight(6);
            mode.setButtonText(showMods ? "Panel" : compact ? "Mods" : "Modulators");
            mode.setBounds(bar.removeFromRight(modeWidth));
        }
        bounds.removeFromTop(barGap);
        if (workspace) workspace->setBounds(bounds);
        if (workspaceVisible) return;
        errorMessage.setBounds(bounds.removeFromTop(errorRowHeight()));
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
        const auto bar = getLocalBounds().withHeight(margin+barHeight+barGap).reduced(5,4);
        const bool useRelief=theme[Identifier(palette)].hasProperty("surfaceBase");
        if (useRelief) artwork.relief(g,bar.toFloat(),9.f,colour("surfaceBase"),colour("chrome"),false);
        else artwork.card(g,bar.toFloat(),colour("chrome"),colour("edge"),4.f);
        if (!workspaceVisible && !restoring) {
            const auto bounds=performanceBackground().toFloat();
            if (useRelief) artwork.well(g,bounds);
            else artwork.card(g,bounds,colour("canvas"),colour("edge"),4.f);
        }
    }
    bool keyPressed(const KeyPress& key) override {
        const auto mods = key.getModifiers().getRawFlags();
        const auto code = key.getKeyCode();
        constexpr int saveModifiers=ModifierKeys::ctrlModifier, copyModifiers=ModifierKeys::ctrlModifier|ModifierKeys::shiftModifier;
        if (processor.editorView.editing || (mods!=saveModifiers && mods!=copyModifiers)
            || (code != 'S' && code != 's'))
            return AudioProcessorEditor::keyPressed(key);
        if (!saveKeyHeld) {
            saveKeyHeld = KeyPress::isKeyCurrentlyDown('S');
            startApplicationSave(mods==copyModifiers);
        }
        return true;
    }
    bool keyStateChanged(bool isKeyDown) override {
        if (!isKeyDown && !KeyPress::isKeyCurrentlyDown('S')) saveKeyHeld = false;
        return AudioProcessorEditor::keyStateChanged(isKeyDown);
    }
    void focusOfChildComponentChanged(FocusChangeType cause) override {
        if (!hasKeyboardFocus(true)) saveKeyHeld = false;
        AudioProcessorEditor::focusOfChildComponentChanged(cause);
    }
private:
    struct ApplicationSave {
        uint64 generation;
        bool saveAs;
        File target{};
        String reviewedRouting{};
        bool firstForm=false;
    };
    void startApplicationSave(bool saveAs) {
        if (processor.editorView.editing || applicationSave || presetMirror || pendingPresetSwitch || !presetBrowser.canClose())
            return;
        {
            const ScopedLock guard(processor.control);
            applicationSave.emplace(ApplicationSave{processor.generation,saveAs});
        }
        showPresetBrowser(false,false);
        saveControl.setEnabled(false);
        presets.setEnabled(false);
        continueApplicationSave();
    }
    void finishApplicationSave() {
        if (applicationSave->firstForm) presetBrowser.endNewPresetForm();
        applicationSave.reset();
        saveControl.setEnabled(true);
        presets.setEnabled(true);
    }
    void applicationSaveFailed(const String& message) {
        finishApplicationSave();
        saveControl.showFeedback(message,true);
    }
    void showSavedPreset(const String& name) {
        saveControl.showFeedback(String::fromUTF8(u8"Saved “") + name + String::fromUTF8(u8"”."));
    }
    void continueApplicationSave() {
        auto& request = *applicationSave;
        File source;
        String title, failure;
        var check;
        {
            const ScopedLock guard(processor.control);
            if (request.generation!=processor.generation) failure="The current effect chain has changed. Choose Save again.";
            else if (processor.unresolvedProject) failure=processor.error;
            else {
                source=processor.sourceFile;
                title=processor.name;
                check=processor.chain.exportConnections();
            }
        }
        if (failure.isNotEmpty()) { applicationSaveFailed(failure); return; }
        const auto issues = routingWarningSignature(check["issues"]);
        if ((bool)check["blocked"] || (check["issues"].size()>0 && request.reviewedRouting!=issues)) {
            reviewApplicationSave(check, issues);
            return;
        }
        if (source==File()) {
            request.firstForm=true;
            presetBrowser.setCurrentFile(source);
            if (presentPresetWindow(true)) presetBrowser.openNewPresetForm(request.reviewedRouting);
            else finishApplicationSave();
            return;
        }
        if (request.saveAs && request.target==File()) {
            chooseApplicationSavePath(source, title);
            return;
        }
        const auto target=request.target==File()?source:request.target;
        const auto savedTitle=target==source?title:target.getFileNameWithoutExtension();
        const auto result=processor.savePreset(target,nullptr,request.reviewedRouting,request.generation);
        if (result.failed()) { applicationSaveFailed(result.getErrorMessage()); return; }
        presetLibrary->refresh();
        finishApplicationSave();
        showSavedPreset(savedTitle);
    }
    void chooseApplicationSavePath(const File& source, const String& title) {
        const auto suggested=File::createLegalFileName(title).trim();
        const auto start=source.getSiblingFile((suggested.isNotEmpty()?suggested:source.getFileNameWithoutExtension())+".vspst");
        savePathChooser=std::make_unique<FileChooser>("Save Snapshot As", start, "*.vspst", true, false, this);
        Component::SafePointer<RecallEditor> safe(this);
        savePathChooser->launchAsync(FileBrowserComponent::saveMode | FileBrowserComponent::canSelectFiles | FileBrowserComponent::warnAboutOverwriting,
            [safe](const FileChooser& chooser) {
                if (!safe || !safe->applicationSave) return;
                const auto picked=chooser.getResult();
                if (picked==File()) { safe->finishApplicationSave(); return; }
                if (!picked.hasFileExtension(".vspst")) { safe->applicationSaveFailed("Choose a .vspst file."); return; }
                safe->applicationSave->target=picked;
                safe->continueApplicationSave();
            });
    }
    void reviewApplicationSave(const var& check, const String& signature) {
        const bool blocked=check["blocked"];
        String message=blocked?"No audio source is connected to OUT.":"OUT is connected. Check the unconnected ports before saving.";
        const auto& issues=check["issues"];
        for (int i=0;i<jmin(issues.size(),4);++i) {
            const auto port=issues[i]["port"].toString();
            const auto label=port=="midi"?"MIDI Input":port=="input"?"Audio Input":"Audio Output";
            message += "\n" + issues[i]["label"].toString() + "  ·  " + label;
        }
        if (issues.size()>4) message += "\nOpen Routing to review the remaining ports.";
        auto options=MessageBoxOptions().withIconType(blocked?MessageBoxIconType::WarningIcon:MessageBoxIconType::InfoIcon)
            .withTitle(blocked?"Could Not Save Snapshot":"Check Routing Before Saving").withMessage(message)
            .withAssociatedComponent(&saveControl).withButton("Review Connections");
        if (!blocked) options=options.withButton("Save Anyway");
        Component::SafePointer<RecallEditor> safe(this);
        saveRoutingDialog=AlertWindow::showScopedAsync(options.withButton("Cancel"), [safe,blocked,issue=issues[0],signature](int result) {
            if (!safe || !safe->applicationSave) return;
            if (result==2 && !blocked) {
                safe->applicationSave->reviewedRouting=signature;
                safe->continueApplicationSave();
                return;
            }
            safe->finishApplicationSave();
            if (result==1) {
                safe->pendingRoutingReview=object({{"issue",issue},{"blocked",blocked}});
                safe->enterEditMode();
            }
        });
    }
    bool browsingInEditMode() const { return selectingPreset; }
    bool isPresetWindowOpen() const { return presetWindow && presetWindow->isVisible(); }
    bool presentPresetWindow(bool activate) {
        if (!getPeer() || !isShowing()) return false;
        if (!presetWindow) presetWindow=std::make_unique<PresetBrowserWindow>(presetBrowser,artwork);
        const bool shown=presetWindow->showFor(*this,activate);
        if(shown && !processor.editorView.editing && !applicationSave) warmSharingan();
        return shown;
    }
    void dismissPresetWindow(bool returnFocus) {
        if (isPresetWindowOpen()) presetWindow->dismiss(returnFocus);
    }
    void beginPresetSelection(std::optional<String> acceptedRoutingWarnings = {}) {
        require(workspaceVisible && !exitPending && !browsingInEditMode(), "The editing workspace is unavailable.");
        chosenPreset=File(); createdPreset=File(); newPresetRequested=false; renamedPreset.clear();
        presetBrowser.setCurrentFile(processor.sourceFile);
        selectingPreset=true;
        // Return the bridge's synchronous IPC reply before creating or activating another HWND.
        const auto session=sessionNumber;
        Component::SafePointer<RecallEditor> safe(this);
        MessageManager::callAsync([safe,session,acceptedRoutingWarnings=std::move(acceptedRoutingWarnings)] {
            if (!safe || safe->sessionNumber!=session || !safe->selectingPreset) return;
            if (!safe->presentPresetWindow(true)) safe->finishPresetSelection({});
            else if (acceptedRoutingWarnings) safe->presetBrowser.openNewPresetForm(*acceptedRoutingWarnings);
        });
    }
    void finishPresetSelection(const File& file, bool returnFocus=true) {
        chosenPreset=file;
        selectingPreset=false;
        dismissPresetWindow(returnFocus);
        if (workspace) workspace->presetBrowserClosed();
    }
    void showPresetBrowser(bool show, bool activate=true) {
        processor.editorView.presetBrowserOpen=show;
        presets.setToggleState(show,dontSendNotification);
        if (show) presentPresetWindow(activate);
        else {
            pendingPresetSwitch.reset();
            presetBrowser.endSwitchReview();
            dismissPresetWindow(activate);
        }
    }
    struct PresetSwitch {
        File target;
        uint64 generation;
        bool edit;
        String reviewedRouting;
    };
    struct PresetMirror {
        std::unique_ptr<EmbeddedEditor> view;
        uint64 generation=0,session=0;
        double deadline=0.;
    };
    void choosePreset(const File& file, bool editContent) {
        const bool startingNew=file==File();
        bool isCurrent, dirty, canSave;
        uint64 generation;
        String title;
        File source;
        {
            const ScopedLock guard(processor.control);
            processor.flushAutomation();
            source=processor.sourceFile;
            isCurrent=!startingNew && source==file;
            dirty=processor.hasUnsavedChanges();
            canSave=source!=File() && processor.sourceRevision.isNotEmpty();
            generation=processor.generation;
            title=processor.name;
        }
        if (browsingInEditMode()) {
            newPresetRequested=startingNew;
            finishPresetSelection(editContent && isCurrent ? File{} : file);
        } else if (editContent && isCurrent) {
            enterEditMode();
        } else if (dirty) {
            pendingPresetSwitch=PresetSwitch{file,generation,editContent,{}};
            presetBrowser.reviewSwitch(title,source,file,canSave);
        } else openPresetTarget(file,generation,false,editContent);
    }
    void reviewPresetSwitch(PresetBrowser::SwitchAction action) {
        using Action = PresetBrowser::SwitchAction;
        if (!pendingPresetSwitch) return;
        if (action==Action::cancel) { pendingPresetSwitch.reset(); return; }
        if (action==Action::save) {
            auto result=processor.savePreset({},nullptr,pendingPresetSwitch->reviewedRouting,pendingPresetSwitch->generation);
            if (result.failed()) { presetBrowser.showError(result.getErrorMessage()); return; }
        }
        const auto request=std::exchange(pendingPresetSwitch,std::nullopt);
        if (!request) return;
        presetBrowser.endSwitchReview();
        openPresetTarget(request->target,request->generation,action==Action::discard,request->edit);
    }
    void openPresetTarget(const File& file, uint64 generation, bool discardEdits, bool editContent) {
        if (file != File()) {
            if (loadSnapshot(file,generation,discardEdits,editContent) && editContent) enterEditMode();
            return;
        }
        try {
            const ScopedLock guard(processor.control);
            processor.flushAutomation();
            require(processor.generation==generation,"The current effect chain has changed. Choose New again.");
            require(discardEdits || !processor.hasUnsavedChanges(),"The current effect chain has new edits. Choose New again.");
            processor.newPresetDraft();
        } catch (const std::exception& ex) {
            presetBrowser.showError(String::fromUTF8(ex.what()));
            return;
        }
        enterEditMode();
    }
    bool loadSnapshot(const File& file, uint64 generation, bool discardEdits, bool editContent) {
        editorError.clear();
        const bool wasBrowsing=isPresetWindowOpen();
        const bool loaded = processor.loadFile(file,generation,discardEdits);
        if (loaded) {
            if(wasBrowsing && !editContent && preparePresetMirror())return true;
            cancelPresetMirror();
            if(wasBrowsing)showPresetBrowser(false);
        }
        refresh();
        if (!loaded && wasBrowsing) {
            const ScopedLock guard(processor.control);
            presetBrowser.showError(processor.error);
        }
        return loaded;
    }
    enum class ContentPage { empty, panel, modulators };
    void updatePageVisibility() {
        mode.setVisible(hasBothPages);
        snapshotToggle.setVisible(!processor.editorView.editing);
        snapshotToggle.setToggleState(processor.snapshotsOpen.load(),dontSendNotification);
        snapshotPanel.setVisible(snapshotToggle.isVisible() && snapshotToggle.getToggleState());
        if(snapshotPanel.isVisible())snapshotPanel.sync();
        panel.setVisible(contentPage == ContentPage::panel);
        viewport.setVisible(contentPage == ContentPage::modulators);
        list.setVisible(contentPage == ContentPage::empty);
        startTimerHz(panel.isVisible() || viewport.isVisible() ? 25 : 4);
    }
    Point<int> defaultEditSize() const {
        const auto& displays=Desktop::getInstance().getDisplays();
        const auto* display=getPeer() ? displays.getDisplayForRect(getScreenBounds()) : displays.getPrimaryDisplay();
        const auto available=display ? getLocalArea(nullptr,display->userArea.reduced(16,32)) : Rectangle<int>(1240,820);
        return {jlimit(430,1240,available.getWidth()),jlimit(280,820,available.getHeight())};
    }
    void clearSharinganEditors(){
        const ScopedLock lock(processor.control);
        processor.studio->run(object({{"cmd","canvasEditors"},{"enabled",false}}));
    }
    void stopSharingan(){
        if(!sharingan)return;
        sharingan->disconnect();sharingan.reset();
        mirrorDeadline=0.;
        clearSharinganEditors();
    }
    bool isCurrentMirror(uint64 session) const {
        if(processor.editorView.editing)return false;
        if(presetMirror && session==presetMirror->session)return presetMirror->generation==processor.generation;
        return sharingan && session==mirrorSession && mirrorGeneration==processor.generation;
    }
    std::unique_ptr<EmbeddedEditor> createSharingan(uint64 session){
        auto view=std::make_unique<EmbeddedEditor>([this,session](const var& req)->var{
            const auto cmd=req["cmd"].toString();
            if(cmd=="appearance")return appearanceState();
            const ScopedLock guard(processor.control);
            if(cmd=="editorBoot")return object({{"active",isCurrentMirror(session)},{"sharingan",true},{"palette",currentPalette()}});
            if(cmd=="editorPresented" || cmd=="editorError"){
                Component::SafePointer<RecallEditor> safe(this);
                const auto failed=cmd=="editorError";
                const auto message=req["message"].toString();
                MessageManager::callAsync([safe,session,failed,message]{
                    if(!safe)return;
                    const ScopedLock lock(safe->processor.control);
                    if(safe->isCurrentMirror(session)){
                        if(safe->presetMirror && session==safe->presetMirror->session)safe->finishPresetMirror(!failed,message);
                        else if(failed)safe->failSharingan(message);
                        else safe->presentSharingan();
                    }else if(failed && safe->warmMirror && session==safe->warmMirrorSession){
                        safe->warmMirror.reset();
                    }
                });
                return {};
            }
            // Requests already queued by the displayed frame must leave its picture and the new graph alone.
            if(presetMirror && sharingan && session==mirrorSession)return {};
            require(isCurrentMirror(session),"Sharingan source changed.");
            static const StringArray allowed{"chain","patch","parameters","editContext","floatingEditors","editPatch","editModRoute","bypass","modGate","importSample","importImage","imagePreview","importOperatorBank","importStrataWave","strikePatchModule","drawPatchModule","snapSample","stopSample","graphStatus","canvasEditors","canvasEditorStatus"};
            require(allowed.contains(cmd),"Unavailable Sharingan command.");
            return processor.editCommand(req);
        });
        panel.addChildComponent(*view);
        view->setBounds(mirrorBounds.isEmpty()?panel.getLocalBounds():mirrorBounds);
        view->start(Chain::bridgeModule().getChildFile("Contents/Resources/Editor/RigLoom Editor.exe"),colour("canvas"));
        return view;
    }
    void warmSharingan(){
        if(presetMirror || (warmMirror && warmMirror->running()))return;
        warmMirror.reset();
        warmMirrorSession=++mirrorSequence;
        try{warmMirror=createSharingan(warmMirrorSession);}
        catch(const std::exception&){ /* Retry on actual preset load. */ }
    }
    std::unique_ptr<EmbeddedEditor> takeSharingan(uint64& session) {
        if(warmMirror && warmMirror->running()){
            session=warmMirrorSession;
            return std::move(warmMirror);
        }
        warmMirror.reset();
        session=++mirrorSequence;
        return createSharingan(session);
    }
    static Rectangle<int> mirrorCardBounds(const var& mirror) {
        const auto& r=mirror["bounds"];
        return {(int)r["x"],(int)r["y"],(int)r["width"],(int)r["height"]};
    }
    bool preparePresetMirror() {
        if(!isShowing() || !getPeer() || processor.editorView.editing)return false;
        const ScopedLock lock(processor.control);
        const auto patch=processor.chain.patch();
        Rectangle<int> extent;
        if(const auto* mirrors=patch["mirrors"].getArray())
            for(const auto& mirror:*mirrors)extent=extent.getUnion(mirrorCardBounds(mirror));
        if(extent.isEmpty())return false;

        if(sharingan)sharingan->suspendInput();
        if(sharingan || presetMirror)clearSharinganEditors();
        auto& next=presetMirror.emplace();
        next.generation=processor.generation;
        try {
            next.view=takeSharingan(next.session);
            next.view->setBounds(extent.withZeroOrigin());
            next.view->activate({extent.getWidth(),extent.getHeight()});
            next.deadline=Time::getMillisecondCounterHiRes()+editorStartupTimeout;
            startTimerHz(25);
        }catch(const std::exception& e){finishPresetMirror(false,String::fromUTF8(e.what()));}
        return true;
    }
    void cancelPresetMirror() {
        if(!presetMirror)return;
        presetMirror.reset();
        clearSharinganEditors();
    }
    void finishPresetMirror(bool ready,const String& message={}) {
        auto next=std::move(*presetMirror);
        presetMirror.reset();
        auto previous=std::move(sharingan);
        if(previous)previous->disconnect();
        mirrorGeneration=next.generation;
        mirrorSession=next.session;
        mirrorFailed=!ready;
        mirrorError=ready?String():sharinganError(message);
        mirrorDeadline=0.;
        if(ready)sharingan=std::move(next.view);
        else{
            next.view.reset();
            clearSharinganEditors();
        }
        // Rebuild and reveal in one message-loop turn while the previous frame can still cover the panel.
        refresh(std::nullopt, false);
        if(sharingan)presentSharingan();
        previous.reset();
        if(isPresetWindowOpen() && presetBrowser.canClose())showPresetBrowser(false);
    }
    void presentSharingan(){
        if(!panel.isShowing() || mirrorCards.empty())return;
        sharingan->setVisible(true);
        sharingan->updateHWNDBounds();
        clipSharingan();
        mirrorDeadline=0.;
    }
    void clipSharingan() {
        if (!sharingan) return;
        const auto bounds=saveControl.overlayBounds();
        if (bounds.isEmpty()) { sharingan->clipToCards(mirrorCards); return; }
        RectangleList<int> visible;
        for (const auto& card:mirrorCards) visible.addWithoutMerging(card);
        visible.subtract(sharingan->getLocalArea(&saveControl,bounds));
        sharingan->clipToCards(std::vector<Rectangle<int>>(visible.begin(),visible.end()));
    }
    static String sharinganError(const String& message) {
        return message.isNotEmpty()?message:String("Sharingan could not open. Reload the preset to try again.");
    }
    void failSharingan(const String& message){
        mirrorFailed=true;
        mirrorError=sharinganError(message);
        stopSharingan();
        refresh();
    }
    void syncSharingan(){
        if(mirrorCards.empty() || !panel.isShowing() || processor.editorView.editing || !getPeer()){
            stopSharingan();
            if(!isPresetWindowOpen())warmMirror.reset();
            return;
        }
        if(sharingan && mirrorGeneration!=viewGeneration)stopSharingan();
        if(!sharingan && !mirrorFailed){
            mirrorGeneration=viewGeneration;
            try {
                sharingan=takeSharingan(mirrorSession);
                sharingan->setBounds(mirrorBounds);
                sharingan->activate({mirrorBounds.getWidth(),mirrorBounds.getHeight()});
                mirrorDeadline=Time::getMillisecondCounterHiRes()+editorStartupTimeout;
            }catch(const std::exception& e){failSharingan(String::fromUTF8(e.what()));return;}
        }
        if(!isPresetWindowOpen())warmMirror.reset();
        if(!sharingan)return;
        if(!sharingan->running() || (mirrorDeadline>0. && Time::getMillisecondCounterHiRes()>=mirrorDeadline)){
            failSharingan({});return;
        }
        sharingan->setBounds(mirrorBounds);
        clipSharingan();
    }
    void ensureWorkspace() {
        if (workspace) return;
        const auto session=++sessionNumber;
        shellReady=false;
        editGeneration=processor.generation;
        workspace=std::make_unique<EmbeddedEditor>([this,session](const var& request)->var {
            const auto cmd=request["cmd"].toString();
            if (cmd=="appearance")
                return appearanceState();
            if(cmd=="setGpu"){
                const auto result=appearance->saveGpu((bool)request["enabled"]);
                require(result.wasOk(),result.getErrorMessage());return {};
            }
            if (cmd=="setAppearance") {
                const auto result=appearance->save(request["mode"].toString());
                require(result.wasOk(),result.getErrorMessage());
                return appearanceState();
            }
            const ScopedLock guard(processor.control);
            if (cmd=="editorBoot") {
                shellReady=true;
                return object({{"active",processor.editorView.editing},{"palette",currentPalette()}});
            }
            if (cmd=="editorPresented" || cmd=="exitEdit" || cmd=="editorError") {
                if (cmd=="exitEdit" && (bool)request["editorStateChanged"] && processor.generation==editGeneration) {
                    processor.presetEdited=processor.controlsEdited=true;
                    processor.updateHostDisplay(AudioProcessor::ChangeDetails().withNonParameterStateChanged(true));
                }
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
            if (cmd=="saveNewPreset") {
                require(processor.sourceFile==File(),"The current preset has already been saved.");
                beginPresetSelection(routingWarningSignature(request["acceptedWarnings"]));
                return {};
            }
            if (cmd=="presetChoice") return object({{"selected",chosenPreset.getFullPathName()},{"created",createdPreset.getFullPathName()},
                {"createdRevision",createdPreset==processor.sourceFile?processor.sourceRevision:String{}},
                {"createdDirty",processor.hasUnsavedChanges()},{"renamed",renamedPreset},{"newDraft",newPresetRequested}});
            auto result=cmd=="newPresetDraft"?processor.newPresetDraft():processor.editCommand(request);
            if (cmd=="editContext" && pendingRoutingReview.isObject())
                result.getDynamicObject()->setProperty("routingReview",std::exchange(pendingRoutingReview,var{}));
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
        showPresetBrowser(false,false);
        cancelPresetMirror();stopSharingan();warmMirror.reset();mirrorFailed=false;mirrorError.clear();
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
            workspaceDeadline=Time::getMillisecondCounterHiRes()+editorStartupTimeout;
            edit.setTitle("Back"); edit.setTooltip("Back");
            presets.setEnabled(false); mode.setEnabled(false);
            saveControl.setEnabled(false);
            panel.setEnabled(false); viewport.setEnabled(false);
            resized(); startTimerHz(25);
        } catch(const std::exception& e) {
            editorError=String::fromUTF8(e.what());
            leaveEditMode();
        }
    }
    void hideApplication() {
        for(Component* c : std::initializer_list<Component*>{&panel,&viewport,&list,&mode,&presets,&saveControl,&errorMessage,&snapshotToggle,&snapshotPanel}) c->setVisible(false);
    }
    void presentWorkspace() {
        if (!processor.editorView.editing || workspaceVisible || exitPending || editGeneration!=processor.generation) return;
        workspaceVisible=true;
        const auto current=getLocalBounds().getBottomRight();
        const auto size=restoring || current!=openingSize ? current : processor.editorView.workspace.value_or(defaultEditSize());
        restoring=false;
        // Nothing below the toolbar changes until the actual graph has finished laying out.
        hideApplication();
        setSize(size.x,size.y);
        resized();
        workspace->setVisible(true);
        workspace->updateHWNDBounds();
        workspaceDeadline=0.;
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
        workspaceDeadline=0.;
        selectingPreset=false;
        pendingRoutingReview=var{};
        showPresetBrowser(false,false);
        if (workspace && !keepStartingShell) {
            ++sessionNumber;
            workspace->disconnect();
            workspace->setVisible(false);
            processor.studio->closeViews();
            workspace.reset();
        }
        presets.setEnabled(true); mode.setEnabled(true);
        snapshotToggle.setEnabled(true);snapshotPanel.setEnabled(true);
        panel.setEnabled(true); viewport.setEnabled(true);
        edit.setEnabled(true);
        edit.setTitle("Edit"); edit.setTooltip("Edit");
        presets.setVisible(true);
        saveControl.setEnabled(true);
        saveControl.setVisible(true);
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
        Rectangle<int> available(1920,limits->getMaximumHeight());
        const auto& displays=Desktop::getInstance().getDisplays();
        const auto* display=getPeer()?displays.getDisplayForRect(getScreenBounds()):displays.getPrimaryDisplay();
        if(display!=nullptr){
            const auto workArea=getLocalArea(nullptr,display->userArea.reduced(16,32));
            available=Rectangle<int>(workArea.getWidth(),jmin(workArea.getHeight(),limits->getMaximumHeight()));
        }
        return {jmax(limits->getMinimumWidth(),available.getWidth()),jmax(limits->getMinimumHeight(),available.getHeight())};
    }
    void configurePanelBounds() {
        const int toolbarWidth=2*margin+248+SnapshotSaveControl::buttonWidth+(int)artwork.toolbar["gap"]+(hasBothPages?62:0);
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
    String currentPalette() const {
        return appearance->current();
    }
    var appearanceState() const {
        const auto mode=currentPalette();
        return object({{"mode",mode},{"palette",mode},{"gpu",appearance->gpuEnabled()}});
    }
    void timerCallback() override {
        const auto nextPalette=currentPalette();
        if (nextPalette!=palette) {
            palette=nextPalette;
            if (workspaceVisible || restoring || presetMirror) {
                artwork.theme=theme[Identifier(palette)];
                applyChromeColours();
            } else refresh();
            if(sharingan)sharingan->applyTheme(colour("canvas"));
            if(warmMirror)warmMirror->applyTheme(colour("canvas"));
            if(presetMirror && presetMirror->view)presetMirror->view->applyTheme(colour("canvas"));
            if (workspace) workspace->applyTheme(colour("canvas"));
        }
        if(presetMirror){
            const ScopedLock lock(processor.control);
            if(!isShowing() || presetMirror->generation!=processor.generation){
                cancelPresetMirror();
                refresh();
            }else if(presetMirror->view && (!presetMirror->view->running()
                    || Time::getMillisecondCounterHiRes()>=presetMirror->deadline)){
                finishPresetMirror(false);
            }
            return;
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
            const bool stopped=!workspace->running();
            const bool expired=workspaceDeadline>0. && Time::getMillisecondCounterHiRes()>=workspaceDeadline;
            if (stopped || expired || editGeneration!=processor.generation) {
                if(stopped)editorError="The editor has closed. Click Edit to reopen it.";
                else if(expired)editorError="The editor took too long to start. Click Edit to try again.";
                leaveEditMode();
            }
            return;
        }
        if(restoring)return;
        if (seen != processor.revision.load()) refresh();
        else syncSharingan();
        if(provisionalSize && getPeer()!=nullptr){
            // The editor may be created before the host places it on its final display.
            const auto initial=*provisionalSize;
            provisionalSize.reset();
            if(getLocalBounds().getBottomRight()==initial && isPreferredPage())fitWindowToContent();
        }
        if (presets.getToggleState() && !isPresetWindowOpen()) presentPresetWindow(false);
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
        if(metered && panel.isVisible())updatePanelReadings();
        if(viewport.isVisible()){
            auto data=processor.chain.graphStatus(false);
            for(const auto& w:widgets)if(auto* m=dynamic_cast<ModReadout*>(w.get()))m->update(data["levels"],(bool)data["rendered"]);
        }
    }
    Colour colour(const char* key) const { return Colour::fromString("ff" + theme[Identifier(palette)][key].toString().substring(1)); }
    void fitCurrentGeneration() {
        fittedGeneration=viewGeneration;
        fitWindowToContent();
    }
    void refresh(std::optional<Point<int>> restoreSize=std::nullopt, bool dismissBrowser=true) {
        if(presetMirror)return;
        {
            const ScopedLock lock(processor.control);
            rebuildContent();
            viewGeneration=processor.generation;
        }
        if(snapshotPanel.isVisible())snapshotPanel.sync(true);
        updateWindowFit(restoreSize);
        resized();
        syncSharingan();
        if (dismissBrowser && !presets.getToggleState() && !selectingPreset && !applicationSave) dismissPresetWindow(false);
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
    void updatePanelReadings(){
        const auto readings=hasPanelComponents?processor.panelReadings(true):processor.chain.panelMeters();
        for(const auto& w:widgets){
            if(auto* c=dynamic_cast<SurfaceControl*>(w.get()))c->updateMeter(readings);
            else if(auto* group=dynamic_cast<SurfaceControlGroup*>(w.get()))group->updateMeter(readings);
            else if(auto* v=dynamic_cast<SurfaceVector*>(w.get()))v->updateMeter(readings);
            else if(auto* a=dynamic_cast<SurfaceAnalyzer*>(w.get()))a->update(readings);
            else if(auto* item=dynamic_cast<SurfacePanelWidget*>(w.get()))item->update(readings);
        }
    }
    void rebuildContent() {
        const bool openingProject=seen<0 || viewGeneration!=processor.generation;
        seen = processor.revision.load();
        mirrorCards.clear();mirrorBounds={};
        if(openingProject && mirrorGeneration!=processor.generation){mirrorFailed=false;mirrorError.clear();}
        widgets.clear(); artwork.theme=theme[Identifier(palette)];
        auto model=processor.chain.patch();
        const bool hasMods=model["mods"].size()>0;
        const bool hasMirrors=model["mirrors"].size()>0;
        hasPanelComponents=model["panelWidgets"].size()>0;
        const bool hasPanel=hasPanelComponents || model["controls"].size()>0 || model["regions"].size()>0 || model["analyzers"].size()>0 || model["texts"].size()>0 || hasMirrors;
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
        if(openingProject && hasMirrors)showMods=false;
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
                addItem(std::make_unique<SurfaceAnalyzer>(artwork,m,itemColour(m,artwork.theme.hasProperty("activity")?"activity":"wireMod")),m["bounds"]);
            if(const auto* texts=model["texts"].getArray())for(const auto& item:*texts)
                addItem(std::make_unique<SurfaceText>(artwork,item,itemColour(item,"ink")),item["bounds"]);
            if(const auto* components=model["panelWidgets"].getArray();components && !components->isEmpty()){
                for(const auto& m:*components){
                    auto item=std::make_unique<SurfacePanelWidget>(processor,artwork,m,itemColour(m,m["kind"].toString()=="modulationScope"?"wireMod":"link"));
                    addItem(std::move(item),m["bounds"]);
                }
            }
            if(const auto* mirrors=model["mirrors"].getArray())for(const auto& m:*mirrors){
                const auto bounds=mirrorCardBounds(m);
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
        if(!displayMods)for(const auto& c:*model["controls"].getArray())
            if(c["type"]!=var("button") && (c["maps"].size()==1 || (c["vectorMode"]==var("xy") && c["maps"].size()>0))){metered=true;break;}
        if(metered)updatePanelReadings();
        if (openingProject) presets.setToggleState(processor.editorView.presetBrowserOpen.value_or(emptyProject),dontSendNotification);
        updatePageVisibility();
        presetBrowser.setCurrentFile(processor.sourceFile);
        const auto message = editorError.isNotEmpty() ? editorError : mirrorError.isNotEmpty() ? mirrorError : processor.error;
        errorMessage.setVisible(message.isNotEmpty());
        errorMessage.setText(message,false);
        applyChromeColours();
    }
    void applyChromeColours() {
        const bool useRelief=artwork.theme.hasProperty("surfaceBase");
        backdrop.setColour(colour("panel"));
        setColour(ResizableWindow::backgroundColourId,colour("panel"));
        errorMessage.applyColourToAllText(colour("danger"));
        list.setColour(TextEditor::backgroundColourId, useRelief ? Colours::transparentBlack : colour("canvas"));
        list.setColour(TextEditor::outlineColourId, useRelief ? Colours::transparentBlack : colour("edge"));
        list.setOpaque(!useRelief);
        bypass.setLookAndFeel(&artwork);
        list.applyColourToAllText(colour("ink"));
        for (auto* button : std::initializer_list<TextButton*>{&edit, &mode, &presets}) {
            button->setLookAndFeel(&artwork);
            button->setColour(TextButton::buttonColourId, colour("card"));
            button->setColour(TextButton::textColourOffId, colour("ink"));
        }
        snapshotPanel.applyTheme();
        saveControl.applyTheme();
        for(auto* b:{&undo,&redo}){
            b->setLookAndFeel(&artwork);b->setColour(TextButton::buttonColourId,colour("card"));
            const auto svg=b==&undo?String::fromUTF8(BinaryData::undo2_svg,BinaryData::undo2_svgSize)
                                   :String::fromUTF8(BinaryData::redo2_svg,BinaryData::redo2_svgSize);
            auto drawing=Drawable::createFromSVG(*parseXML(svg.replace("currentColor","#"+colour("ink").toDisplayString(false))));
            b->setImages(drawing.get());
        }
        snapshotToggle.setLookAndFeel(&artwork);
        snapshotToggle.setColour(TextButton::buttonColourId,colour("card"));
        snapshotToggle.setColour(TextButton::buttonOnColourId,artwork.colour("buttonActive","accent"));
        const auto camera=String::fromUTF8(BinaryData::camera_svg,BinaryData::camera_svgSize);
        auto cameraOff=Drawable::createFromSVG(*parseXML(camera.replace("currentColor","#"+colour("ink").toDisplayString(false))));
        auto cameraOn=Drawable::createFromSVG(*parseXML(camera.replace("currentColor","#101114")));
        snapshotToggle.setImages(cameraOff.get(),nullptr,nullptr,nullptr,cameraOn.get());
        presets.setColour(TextButton::buttonOnColourId,artwork.colour("buttonActive","accent"));
        presets.setColour(TextButton::textColourOnId,Colours::black);
        presets.updateIcons();
        presetBrowser.applyTheme();
        if (presetWindow) presetWindow->applyTheme();
        bypass.setColour(TextButton::buttonColourId, artwork.colour("primary","accent"));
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
    SnapshotSaveControl saveControl{*this,artwork};
    std::optional<ApplicationSave> applicationSave;
    ScopedMessageBox saveRoutingDialog;
    std::unique_ptr<FileChooser> savePathChooser;
    var pendingRoutingReview;
    bool saveKeyHeld=false;
    TextButton mode,edit;
    PresetsButton presets{artwork};
    DrawableButton snapshotToggle{"Snapshot",DrawableButton::ImageOnButtonBackground};
    DrawableButton undo{"Undo",DrawableButton::ImageOnButtonBackground},redo{"Redo",DrawableButton::ImageOnButtonBackground};
    SnapshotPanel snapshotPanel{processor,artwork};
    static constexpr int drawerSpace=196;
    DrawableButton bypass{"Bypass", DrawableButton::ImageOnButtonBackground};
    std::unique_ptr<ButtonParameterAttachment> bypassAttachment;
    TooltipWindow tooltips{this, 850};
    std::unique_ptr<EmbeddedEditor> sharingan,warmMirror,workspace;
    std::optional<PresetMirror> presetMirror;
    Rectangle<int> mirrorBounds;
    std::vector<Rectangle<int>> mirrorCards;
    uint64 mirrorGeneration=0;
    uint64 mirrorSequence=0,mirrorSession=0,warmMirrorSession=0;
    double mirrorDeadline=0.;
    bool mirrorFailed=false;
    Point<int> openingSize;
    static constexpr double editorStartupTimeout=30000.;
    double workspaceDeadline=0.;
    bool workspaceVisible=false,selectingPreset=false,exitPending=false,warmAttempted=false,shellReady=false;
    bool newPresetRequested=false;
    File chosenPreset,createdPreset;
    std::optional<PresetSwitch> pendingPresetSwitch;
    String renamedPreset;
    bool restoring=processor.editorView.editing;
    uint64 sessionNumber=0;
    uint64 editGeneration=0;
    String editorError,mirrorError;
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
    std::unique_ptr<PresetBrowserWindow> presetWindow;
    std::vector<std::unique_ptr<Component>> widgets;
    std::optional<uint64> fittedGeneration;
    uint64 viewGeneration = 0;
    std::optional<Point<int>> provisionalSize;
    var theme; String palette = "dark"; int seen = -1;
    ContentPage contentPage=ContentPage::empty;
    bool showMods=false,metered=false,hasBothPages=false,hasPanelComponents=false;
};
AudioProcessorEditor* Recall::createEditor() { return new RecallEditor(*this); }
AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Recall; }

