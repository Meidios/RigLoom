#include "Chain.h"
#include <pluginterfaces/gui/iplugview.h>
#include <pluginterfaces/vst/ivstaudioprocessor.h>
#include <pluginterfaces/vst/ivsteditcontroller.h>
#include <pluginterfaces/vst/ivstmessage.h>
#include <iostream>

using namespace vstools;

namespace {
MemoryBlock hostState(AudioPluginInstance& fx) {
    MemoryBlock result;
    fx.getStateInformation(result);
    require(!result.isEmpty(), "The hosted Bridge returned no state.");
    return result;
}

// Supply the same component stream a DAW writes to the plug-in, using JUCE's host-state container.
void loadChain(AudioPluginInstance& fx, const String& xml) {
    const auto old = hostState(fx);
    auto container = AudioProcessor::getXmlFromBinary(old.getData(), (int)old.getSize());
    auto* component = container ? container->getChildByName("IComponent") : nullptr;
    require(component != nullptr, "Missing VST3 component stream.");
    component->deleteAllChildElements();
    component->addTextElement(MemoryBlock(xml.toRawUTF8(), xml.getNumBytesAsUTF8()).toBase64Encoding());
    MemoryBlock state;
    AudioProcessor::copyXmlToBinary(*container, state);
    fx.setStateInformation(state.getData(), (int)state.getSize());
}

String wrapBridge(const PluginDescription& type, const MemoryBlock& state, bool parallel) {
    XmlElement doc("VSPST");
    doc.setAttribute("version", 2);
    auto patch = JSON::parse(R"({"links":[{"from":"IN","to":"bridge"},{"from":"bridge","to":"OUT"}],"positions":{},"controls":[]})");
    if (parallel) patch["links"].getArray()->add(object({{"from", "IN"}, {"to", "OUT"}}));
    doc.createNewChildElement("Patch")->addTextElement(JSON::toString(patch));
    auto* child = doc.createNewChildElement("Effect");
    child->setAttribute("id", "bridge");
    child->setAttribute("module", "RigLoom Bridge.vst3");
    child->setAttribute("name", type.name);
    child->setAttribute("format", type.pluginFormatName);
    child->setAttribute("vendor", type.manufacturerName);
    child->setAttribute("uid", type.uniqueId);
    child->addTextElement(Base64::toBase64(state.getData(), state.getSize()));
    return doc.toString();
}

void checkBypassLatency() {
    BypassDelay delay;
    for (int latency : {7, 193, 0}) {
        delay.prepare(latency);
        int position = 0;
        for (int block = 0; block < 10; ++block) {
            const bool bypassed = block % 3 != 1;
            AudioBuffer<float> audio(2, block % 2 ? 11 : 128);
            for (int i = 0; i < audio.getNumSamples(); ++i) {
                audio.setSample(0, i, (float)(position + i + 1));
                audio.setSample(1, i, (float)-(position + i + 1));
            }
            delay.process(audio, bypassed);
            for (int i = 0; i < audio.getNumSamples(); ++i) {
                const float expected = (float)jmax(0, position + i + 1 - (bypassed ? latency : 0));
                require(audio.getSample(0, i) == expected && audio.getSample(1, i) == -expected,
                        "Bypass shifted the stereo signal relative to the reported latency.");
            }
            position += audio.getNumSamples();
        }
    }
}

void checkAudio(AudioPluginInstance& fx, float gain) {
    constexpr int size = 128;
    fx.setPlayConfigDetails(2, 2, 48000, size);
    fx.prepareToPlay(48000, size);
    AudioBuffer<float> block(2, size);
    MidiBuffer midi;
    for (int n = 0; n < 4; ++n) {
        for (int sample = 0; sample < size; ++sample) {
            block.setSample(0, sample, (sample + n) / 1024.0f);
            block.setSample(1, sample, -(sample + n + 1) / 2048.0f);
        }
        fx.processBlock(block, midi);
        for (int sample = 0; sample < size; ++sample) {
            require(std::abs(block.getSample(0, sample) - gain * (sample + n) / 1024.0f) < 1.0e-6f
                 && std::abs(block.getSample(1, sample) + gain * (sample + n + 1) / 2048.0f) < 1.0e-6f,
                    "Nested Bridge produced the wrong stereo output.");
        }
    }
    fx.releaseResources();
}
void checkHostedAudioShapers(AudioPluginInstance& fx){
    struct Case {const char* kind;std::function<double(double)> expected;};
    const Case cases[]={
        {"chebyshev",[](double x){return 2*x*x-1;}},
        {"distortion",[](double x){return 4*x/(1+3*std::abs(x));}},
        {"hardClip",[](double x){return jlimit(-1.,1.,4*x);}},
        {"quantizer",[](double x){return std::round(x*4)/4;}},
        {"wavefolder",[](double x){const double v=4*x;return v>1?2-v:v<-1?-2-v:v;}},
        {"transfer",[](double x){return -jlimit(-1.,1.,4*x);}},
        {"curve",[](double x){return 1-2*std::abs(x);}}
    };
    Chain chain;auto model=chain.patch();
    model.getDynamicObject()->setProperty("links",JSON::parse(R"([{"from":"IN","to":"s"},{"from":"s","to":"OUT"}])"));
    for(const auto& test:cases){
        const String kind=test.kind;
        auto shaper=object({{"id","s"},{"kind",kind},{"aa",false},{"order",2},{"driveDb",Decibels::gainToDecibels(4.)},
                            {"stepDb",Decibels::gainToDecibels(.25)}});
        if(kind=="curve" || kind=="transfer")shaper.getDynamicObject()->setProperty("points",JSON::parse(
            kind=="curve"?R"([{"x":0,"y":0},{"x":0.5,"y":1},{"x":1,"y":0}])":R"([{"x":0,"y":1},{"x":1,"y":0}])"));
        model.getDynamicObject()->setProperty("mods",Array<var>{shaper});
        chain.editPatch(model);
        auto doc=chain.snapshot("Audio "+kind);
        require(doc->getIntAttribute("version")==9 && !(bool)chain.exportConnections()["blocked"],"Wired Shaper export");
        loadChain(fx,doc->toString());
        for(double rate:{44100.,48000.}){
            fx.setPlayConfigDetails(2,2,rate,256);fx.prepareToPlay(rate,256);
            MidiBuffer midi;
            for(int count:{1,7,63,129}){
                AudioBuffer<float> block(2,count);
                const auto input=[](int ch,int sample){return ch==0?(sample%2?.33f:-.41f):(sample%3?.19f:-.28f);};
                for(int ch=0;ch<2;++ch)for(int i=0;i<count;++i)block.setSample(ch,i,input(ch,i));
                fx.processBlock(block,midi);
                for(int ch=0;ch<2;++ch)for(int i=0;i<count;++i)
                    require(std::abs(block.getSample(ch,i)-test.expected(input(ch,i)))<1.e-5,kind+" hosted stereo transfer function");
            }
            fx.releaseResources();
        }
    }
}
void checkVst3ResizeEdges(const File& bundle) {
    using namespace Steinberg;
    using namespace Steinberg::Vst;

    DynamicLibrary library;
    require(library.open(bundle.getChildFile("Contents/x86_64-win/RigLoom.vst3").getFullPathName()),
            "Load the packaged VST3 for positioned resize proposals.");
    const auto getFactory=reinterpret_cast<decltype(&GetPluginFactory)>(library.getFunction("GetPluginFactory"));
    require(getFactory!=nullptr,"Missing VST3 factory.");
    const IPtr<IPluginFactory> factory(getFactory(),false);
    IComponent* componentRaw=nullptr;
    for(int32 i=0;i<factory->countClasses();++i){
        PClassInfo info{};
        if(factory->getClassInfo(i,&info)==kResultOk && String(info.category)==kVstAudioEffectClass
           && String(info.name)=="RigLoom"){
            require(factory->createInstance(info.cid,INLINE_UID_OF(IComponent),reinterpret_cast<void**>(&componentRaw))==kResultOk,
                    "Create the RigLoom component.");
            break;
        }
    }
    const IPtr<IComponent> component(componentRaw,false);
    TUID controllerId;
    require(component && component->initialize(nullptr)==kResultOk && component->getControllerClassId(controllerId)==kResultOk,
            "Initialize the RigLoom component.");
    IEditController* controllerRaw=nullptr;
    require(factory->createInstance(controllerId,INLINE_UID_OF(IEditController),reinterpret_cast<void**>(&controllerRaw))==kResultOk,
            "Create the RigLoom edit controller.");
    const IPtr<IEditController> controller(controllerRaw,false);
    IConnectionPoint* componentConnectionRaw=nullptr;
    IConnectionPoint* controllerConnectionRaw=nullptr;
    require(component->queryInterface(INLINE_UID_OF(IConnectionPoint),reinterpret_cast<void**>(&componentConnectionRaw))==kResultOk,
            "Find the VST3 component connection.");
    const IPtr<IConnectionPoint> componentConnection(componentConnectionRaw,false);
    require(controller->initialize(nullptr)==kResultOk
            && controller->queryInterface(INLINE_UID_OF(IConnectionPoint),reinterpret_cast<void**>(&controllerConnectionRaw))==kResultOk,
            "Find the VST3 controller connection.");
    const IPtr<IConnectionPoint> controllerConnection(controllerConnectionRaw,false);
    require(controllerConnection->connect(componentConnection)==kResultOk,"Connect the VST3 view to the test component.");
    {
        const IPtr<IPlugView> view(controller->createView(ViewType::kEditor),false);
        require(view && view->canResize()==kResultTrue,"Create the resizable VST3 view.");
        ViewRect previous{-950,80,-150,578};
        require(view->onSize(&previous)==kResultTrue,"Accept the initial position on a monitor to the left.");
        for(const int width:{2560,3840}){
            ViewRect wider{previous.right-width,previous.top,previous.right,previous.bottom};
            require(view->checkSizeConstraint(&wider)==kResultTrue && wider.getWidth()==width && wider.right==previous.right,
                    "Allow wide left-edge proposals while keeping the right edge fixed.");
        }
        ViewRect fromLeft{previous.right-100,previous.top,previous.right,previous.bottom};
        require(view->checkSizeConstraint(&fromLeft)==kResultTrue && fromLeft.getWidth()==430 && fromLeft.right==previous.right,
                "Clamping a left-edge proposal preserves the right edge at minimum width.");
        ViewRect fromRight{previous.left,previous.top,previous.left+100,previous.bottom};
        require(view->checkSizeConstraint(&fromRight)==kResultTrue && fromRight.getWidth()==430 && fromRight.left==previous.left,
                "Clamping a right-edge proposal preserves the left edge at minimum width.");
    }
    controllerConnection->disconnect(componentConnection);
    controller->terminate();
    component->terminate();
}
}

// The private-desktop fixture also exercises the actual VST3 IPlugView resize negotiation.
void testHostedWindowSize(const File& module) {
    AudioPluginFormatManager manager;
    auto* format=new VST3PluginFormat;
    manager.addFormat(format);
    OwnedArray<PluginDescription> classes;
    format->findAllTypesForFile(classes,module.getFullPathName());
    require(!classes.isEmpty(),"Missing in-package VST3 effect.");
    String error;
    auto effect=manager.createPluginInstance(*classes[0],48000,128,error);
    require(effect!=nullptr,error);
    const Point<int> size{3840,498};
    for (int pass=0;pass<2;++pass) {
        std::unique_ptr<AudioProcessorEditor> view(effect->createEditorIfNeeded());
        require(view!=nullptr,"VST3 has no editor.");
        view->addToDesktop(0); view->setVisible(true);
        if (pass==0) view->setSize(size.x,size.y);
        require(view->getLocalBounds().getBottomRight()==size,"VST3 IPlugView did not retain the host-negotiated size.");
        view->setVisible(false); view->removeFromDesktop();
        effect->editorBeingDeleted(view.get());
    }
    checkVst3ResizeEdges(module);
    Chain studio;
    auto patch=studio.patch();
    patch.getDynamicObject()->setProperty("regions",JSON::parse(R"([{"id":"region","name":"Panel","bounds":{"x":16,"y":16,"width":480,"height":304}}])"));
    studio.editPatch(patch);loadChain(*effect,studio.snapshot("Panel fit")->toString());
    Point<int> lastSize;
    for(int pass=0;pass<2;++pass){
        std::unique_ptr<AudioProcessorEditor> view(effect->createEditorIfNeeded());
        view->addToDesktop(0);view->setVisible(true);
        if(pass==0){
            const auto initial=view->getLocalBounds();view->setSize(initial.getWidth()+120,initial.getHeight());
            const auto wider=view->getLocalBounds();
            require(wider.getWidth()>initial.getWidth() && wider.getHeight()>initial.getHeight(),"VST3 width-only resize follows panel");
            view->setSize(wider.getWidth(),wider.getHeight()+55);
            require(view->getWidth()>wider.getWidth() && view->getHeight()>wider.getHeight(),"VST3 height-only resize follows panel");
            lastSize=view->getLocalBounds().getBottomRight();
            require(std::abs((lastSize.x-8)*304./480.-(lastSize.y-52))<2.,"VST3 negotiates toolbar outside panel aspect");
        }else require(view->getLocalBounds().getBottomRight()==lastSize,"VST3 reopens at the fitted panel zoom");
        view->setVisible(false);view->removeFromDesktop();effect->editorBeingDeleted(view.get());
    }
}

// Optional integration test for an installed VST2 insert. Only open the requested module.
void testVst2Insert(const File& module,const File& rigLoom) {
    AudioPluginFormatManager formats;
    formats.addFormat(new VSTPluginFormat);
    PluginDescription requested;
    requested.fileOrIdentifier=module.getFullPathName();requested.pluginFormatName="VST";
    String error;
    auto reference=formats.createPluginInstance(requested,48000,128,error);
    require(reference!=nullptr,error);
    const auto desc=reference->getPluginDescription();
    for(bool input:{true,false}){
        StringArray buses;
        for(int i=0;i<reference->getBusCount(input);++i){
            auto* bus=reference->getBus(input,i);
            buses.add(bus->getName()+" ("+bus->getCurrentLayout().getDescription()+")");
        }
        std::cout<<desc.name<<(input?" inputs: ":" outputs: ")<<buses.joinIntoString(", ")<<std::endl;
    }
    Chain chain;
    chain.prepare(48000,128);
    chain.add(module,desc.uniqueId);
    const auto saved=chain.snapshot("Stereo insert");
    chain.restore(*saved);
    require(chain.at(0).type.uniqueId==desc.uniqueId && chain.at(0).type.pluginFormatName=="VST","VST2 snapshot restore");
    auto* vst3=new VST3PluginFormat;
    formats.addFormat(vst3);
    OwnedArray<PluginDescription> types;
    vst3->findAllTypesForFile(types,rigLoom.getFullPathName());
    require(!types.isEmpty() && !types[0]->isInstrument,"Missing packaged RigLoom effect");
    auto hosted=formats.createPluginInstance(*types[0],48000,128,error);
    require(hosted!=nullptr,error);
    loadChain(*hosted,saved->toString());
    for(double rate:{44100.,48000.}){
        constexpr int block=128;
        chain.prepare(rate,block);
        reference->setRateAndBufferSizeDetails(rate,block);reference->prepareToPlay(rate,block);
        hosted->setPlayConfigDetails(2,2,rate,block);hosted->prepareToPlay(rate,block);
        const int channels=jmax(reference->getTotalNumInputChannels(),reference->getTotalNumOutputChannels());
        float peak[2]{};
        for(int n=0;n<80;++n){
            const int count=n%2==0?block:37;
            AudioBuffer<float> stereo(2,count),expected(channels,count);
            expected.clear();MidiBuffer events;
            for(int ch=0;ch<2;++ch)for(int i=0;i<count;++i){
                const float value=float(.3*std::sin((n*block+i)*(.037+ch*.021)));
                stereo.setSample(ch,i,value);expected.setSample(ch,i,value);
            }
            AudioBuffer<float> recalled(stereo);
            reference->processBlock(expected,events);chain.process(stereo);hosted->processBlock(recalled,events);
            for(int ch=0;ch<2;++ch){
                for(int i=0;i<count;++i){
                    require(std::abs(stereo.getSample(ch,i)-expected.getSample(ch,i))<1.e-4f,"Insert differs from native stereo output");
                    require(std::abs(recalled.getSample(ch,i)-expected.getSample(ch,i))<1.e-4f,"Packaged VST3 differs from native stereo output");
                }
                peak[ch]=jmax(peak[ch],stereo.getMagnitude(ch,0,count));
            }
        }
        require(jmin(peak[0],peak[1])>.001f,"Stereo output is silent");
        reference->releaseResources();hosted->releaseResources();
    }
    chain.bypass(0,true);
    AudioBuffer<float> dry(2,75);dry.clear();
    dry.setSample(0,3,.25f);dry.setSample(1,9,-.4f);
    const AudioBuffer<float> original(dry);
    chain.process(dry);
    for(int ch=0;ch<2;++ch)for(int i=0;i<75;++i)
        require(dry.getSample(ch,i)==original.getSample(ch,i),"VST2 bypass changed the dry input");
    std::cout<<"PASS: "<<desc.name<<" insert, snapshot, packaged VST3 stereo audio and bypass."<<std::endl;
}

std::unique_ptr<AudioPluginInstance> loadBouncePlugin(const File& file,const String& xml,bool instrument){
    AudioPluginFormatManager manager;manager.addFormat(new VST3PluginFormat);
    PluginDescription type;type.name=instrument?"RigLoom Instrument":"RigLoom";
    type.pluginFormatName="VST3";type.fileOrIdentifier=file.getFullPathName();
    type.isInstrument=instrument;
    // JUCE hashes of the published RigLoom classes.
    type.uniqueId=instrument?415889668:483787257;
    String error;auto make=[&]{
        auto plugin=manager.createPluginInstance(type,48000,113,error);
        require(plugin!=nullptr,"Open named RigLoom VST3: "+error);return plugin;
    };
    auto plugin=make();loadChain(*plugin,xml);
    const auto project=hostState(*plugin);plugin.reset();plugin=make();
    plugin->setStateInformation(project.getData(),(int)project.getSize());return plugin;
}

std::unique_ptr<AudioPluginInstance> loadBouncePlugin(const File& file,const String& xml){
    return loadBouncePlugin(file,xml,false);
}

void testNestedBridge(const File& module, const StringArray& archives) {
    checkBypassLatency();
    AudioPluginFormatManager manager;
    auto* format = new VST3PluginFormat;
    manager.addFormat(format);
    OwnedArray<PluginDescription> types;
    format->findAllTypesForFile(types, module.getFullPathName());
    require(types.size() == 2 && types[0]->name == "RigLoom" && types[0]->manufacturerName == "Meidios"
            && types[1]->isInstrument && types[1]->manufacturerName == "Meidios",
            "Expected Meidios as the vendor of both RigLoom classes.");
    auto create = [&] {
        String error;
        auto fx = manager.createPluginInstance(*types[0], 48000, 128, error);
        require(fx != nullptr, error);
        return fx;
    };
    auto inner = create(), outer = create();
    {
        auto macro=create();
        loadChain(*macro,R"(<VSPST version="2"><Patch>{"links":[{"from":"IN","to":"OUT"}],"positions":{},
            "controls":[{"id":"knob","type":"knob","name":"Macro","min":-30000000,"max":70000000,"value":-5000000,"maps":[]}]}</Patch></VSPST>)");
        const auto saved=hostState(*macro);
        const auto host=AudioProcessor::getXmlFromBinary(saved.getData(),(int)saved.getSize());
        MemoryBlock component;
        require(host && host->getChildByName("IComponent") && component.fromBase64Encoding(host->getChildByName("IComponent")->getAllSubText()),
                "Missing migrated VST3 project state");
        const auto doc=parseXML(component.toString());require(doc && doc->getChildByName("Patch"),"Missing migrated panel");
        const auto graph=JSON::parse(doc->getChildByName("Patch")->getAllSubText());
        const auto& knob=graph["controls"][0];
        require((double)knob["min"]==-100. && (double)knob["max"]==100. && (double)knob["value"]==-50.,
                "DAW project save must write percentage values even before the first edit");
    }
    {auto shaper=create();checkHostedAudioShapers(*shaper);}
    {
        Chain forge;auto model=forge.patch();
        model.getDynamicObject()->setProperty("mods",JSON::parse(R"([{"id":"mix","kind":"audioMixer"},{"id":"mod","kind":"modMixer"},{"id":"osc","kind":"lfo"}])"));
        model.getDynamicObject()->setProperty("modRoutes",JSON::parse(R"([{"from":"osc","to":"mod","key":"mix","depth":-0.4}])"));
        model.getDynamicObject()->setProperty("links",JSON::parse(R"([{"from":"IN","to":"mix","gainDb":-9},{"from":"mix","to":"OUT"}])"));
        forge.editPatch(model);
        auto mixer=create();loadChain(*mixer,forge.snapshot("Mixed")->toString());
        checkAudio(*mixer,Decibels::decibelsToGain(-9.f));
        auto output=forge.patch();output["mods"][0].getDynamicObject()->setProperty("outputGainDb",-3.5);
        forge.editPatch(output);loadChain(*mixer,forge.snapshot("Output trim")->toString());
        checkAudio(*mixer,Decibels::decibelsToGain(-12.5f));
    }
    {
        Chain forge;auto model=forge.patch();auto* patch=model.getDynamicObject();
        patch->setProperty("mods",JSON::parse(R"([{"id":"gain","kind":"gain","gainDb":6},{"id":"lr","kind":"lrSplit"},
            {"id":"ms","kind":"msSplit"},{"id":"bands","kind":"bandSplit","cuts":[100,1000,5000]}])"));
        patch->setProperty("links",JSON::parse(R"([{"from":"IN","to":"gain"},{"from":"gain","to":"lr"},
            {"from":"lr","to":"ms"},{"from":"lr","fromPort":1,"to":"ms"},
            {"from":"ms","to":"OUT"},{"from":"ms","fromPort":1,"to":"OUT"}])"));
        forge.editPatch(model);auto fx=create();loadChain(*fx,forge.snapshot("Utilities")->toString());
        checkAudio(*fx,Decibels::decibelsToGain(6.f));
        patch->setProperty("links",JSON::parse(R"([{"from":"IN","to":"bands"},{"from":"bands","fromPort":2,"to":"OUT"}])"));
        forge.editPatch(model);loadChain(*fx,forge.snapshot("Band 3")->toString());
        fx->setPlayConfigDetails(2,2,48000,128);fx->prepareToPlay(48000,128);
        MidiBuffer midi;
        for(int hz:{100,2500,16000}){
            AudioBuffer<float> b(2,128);double energy=0;
            for(int n=0;n<150;++n){
                for(int i=0;i<128;++i){
                    float tone=std::sin(MathConstants<double>::twoPi*hz*(128*n+i)/48000.);
                    b.setSample(0,i,tone);b.setSample(1,i,-tone);
                }
                fx->processBlock(b,midi);
                if(n>=75)for(int i=0;i<128;++i){float s=b.getSample(0,i);energy+=s*s;
                    require(std::abs(s+b.getSample(1,i))<1.e-5,"Bridge crossover changed stereo phase.");}
            }
            double amplitude=std::sqrt(2*energy/9600);
            require(hz==2500?amplitude>.9:amplitude<.02,"Bridge did not restore the selected frequency band.");
        }
        fx->releaseResources();
    }
    auto legacyType = *types[0];
    legacyType.manufacturerName = "Snapshot Tools";
    const auto parallel = wrapBridge(legacyType, hostState(*inner), true);
    loadChain(*inner, parallel);
    checkAudio(*inner, 2);
    checkAudio(*outer, 1);
    loadChain(*outer, wrapBridge(*types[0], hostState(*inner), false));
    checkAudio(*outer, 2);
    auto project = hostState(*outer);
    inner.reset();
    outer.reset();
    auto reopened = create();
    reopened->setStateInformation(project.getData(), (int)project.getSize());
    checkAudio(*reopened, 2);

    auto* bypass = dynamic_cast<HostedAudioProcessorParameter*>(reopened->getBypassParameter());
    require(bypass != nullptr && bypass->getParameterID() == String(0x62797073),
            "Bridge must keep the existing VST3 Bypass automation ID.");
    bypass->setValueNotifyingHost(1.f);
    checkAudio(*reopened, 1);
    auto bypassedProject = hostState(*reopened);
    auto bypassed = create();
    bypassed->setStateInformation(bypassedProject.getData(), (int)bypassedProject.getSize());
    require(bypassed->getBypassParameter()->getValue() == 1.f, "The project lost its Bypass state.");
    checkAudio(*bypassed, 1);
    bypassed->getBypassParameter()->setValueNotifyingHost(0.f);
    checkAudio(*bypassed, 2);
    checkAudio(*reopened, 1);
    bypass->setValueNotifyingHost(0.f);

    // Optionally replay Forge's exported parallel-chain fixture through this same DAW entry point.
    for (const auto& archive : archives) {
        ZipFile zip{File(archive)};
        const auto* entry = zip.getEntry("chain.xml");
        require(entry != nullptr, "Missing chain in the test archive.");
        std::unique_ptr<InputStream> xml(zip.createStreamForEntry(*entry));
        require(xml != nullptr, "Unreadable test archive.");
        loadChain(*reopened, xml->readEntireStreamAsString());
        checkAudio(*reopened, 2);
    }
    std::cout << "PASS: three Bridge levels, independent instances, stereo samples, DAW project recall and "
              << archives.size() << " Forge archives.\n";
}

void testInstrument(const File& module,const File& voice){
    AudioPluginFormatManager manager;
    auto* format=new VST3PluginFormat;
    manager.addFormat(format);
    OwnedArray<PluginDescription> types;
    format->findAllTypesForFile(types,module.getFullPathName());
    require(types.size()==2 && types[1]->isInstrument,"Expected the Bridge instrument class.");
    String error;
    auto instrument=manager.createPluginInstance(*types[1],48000,128,error);
    require(instrument && instrument->acceptsMidi() && instrument->getTotalNumInputChannels()==0
            && instrument->getTotalNumOutputChannels()==2,"Invalid instrument buses: "+error);
    Chain forge;
    if(voice!=File{}){
        const auto voices=forge.inspect(voice);
        require(voices.size()==1 && voices[0].isInstrument,"Expected a test voice in the isolated plug-in root.");
        forge.add(voice,voices[0].uniqueId);
        require(!forge.exportConnections()["blocked"],"Adding an instrument must make a playable graph.");
    }
    auto patch=forge.patch();
    if(!patch["midiLinks"].isArray())patch.getDynamicObject()->setProperty("midiLinks",Array<var>{});
    patch["midiLinks"].getArray()->add(object({{"from","IN"},{"to","OUT"}}));
    forge.editPatch(patch);
    loadChain(*instrument,forge.snapshot("Instrument track")->toString());
    instrument->prepareToPlay(48000,128);
    MidiBuffer events;
    AudioBuffer<float> audio(2,128);
    events.addEvent(MidiMessage::noteOn(1,60,(uint8)100),23);
    events.addEvent(MidiMessage::noteOff(1,60),91);
    instrument->processBlock(audio,events);
    int count=0;
    for(const auto e:events)if(e.getMessage().isNoteOnOrOff()){
        require(e.samplePosition==(count++==0?23:91),"Instrument shifted a MIDI event.");
    }
    require(count==2,"Host MIDI did not reach the instrument output.");
    for(int ch=0;ch<2;++ch)for(int i=0;i<128;++i){
        const float expected=voice!=File{} && i>=23 && i<91?.125f:0;
        require(std::abs(audio.getSample(ch,i)-expected)<1e-6f,"Wrong instrument output sample.");
    }
    instrument->releaseResources();
    std::cout<<"PASS: instrument class, buses, Forge state and host MIDI timing. Test voice: "<<(voice!=File{})<<".\n";
}
