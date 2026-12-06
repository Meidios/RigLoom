#include "PanelSnapshots.h"
#include <juce_audio_utils/juce_audio_utils.h>

using namespace vstools;
namespace {
Component* named(Component& root,const String& name){
    if(root.getName()==name||root.getTitle()==name)return &root;
    for(auto* c:root.getChildren())if(auto* child=named(*c,name))return child;
    return nullptr;
}
void near(double a,double b,const String& message){require(std::abs(a-b)<1.e-4,message+" ("+String(a,4)+")");}
void click(Component& root,const String& name){
    auto* button=dynamic_cast<Button*>(named(root,name));require(button!=nullptr,"Missing "+name);
    if(button->getClickingTogglesState())button->setToggleState(!button->getToggleState(),dontSendNotification);
    button->onClick();
}
std::unique_ptr<XmlElement> state(AudioProcessor& p){
    MemoryBlock memory;p.getStateInformation(memory);return parseXML(String::fromUTF8((const char*)memory.getData(),(int)memory.getSize()));
}
void load(AudioProcessor& p,const String& xml){p.setStateInformation(xml.toRawUTF8(),(int)xml.getNumBytesAsUTF8());}
void expectPanelName(Component& card,const String& name,bool shown){
    for(auto* child:card.getChildren()){
        const auto* label=dynamic_cast<Label*>(child);
        if(label && label->getText()==name){
            require(label->isVisible()==shown && (label->getHeight()>0)==shown,"Incorrect Panel name layout for "+name);
            return;
        }
    }
    require(false,"Missing Panel name label for "+name);
}
// Model a host that returns reported edits through its input parameter queue two blocks later.
struct QueuedHostEdit final : AudioProcessorParameter::Listener {
    explicit QueuedHostEdit(AudioProcessorParameter& p):parameter(p){parameter.addListener(this);}
    ~QueuedHostEdit() override {parameter.removeListener(this);}
    void parameterValueChanged(int,float value) override {reported=value;++reports;}
    void parameterGestureChanged(int,bool) override {}
    void nextBlock(){
        if(delayed)parameter.setValue(*delayed);
        delayed=reported;reported.reset();
    }
    AudioProcessorParameter& parameter;
    std::optional<float> reported,delayed;
    int reports=0;
};
void groupedSnapshots(){
    Chain studio;auto patch=studio.patch();Array<var> controls,groups;
    std::vector<float> values;
    for(const String type:{"knob","button","slider"})for(const int size:{2,4}){
        const auto name=type+"-"+String(size);
        Array<var> ids;
        for(int i=0;i<size;++i){
            const auto id=name+"-"+String(i);
            const double value=type=="button"?(i%2):(.15+.19*i);
            ids.add(id);values.push_back((float)value);
            controls.add(object({{"id",id},{"type",type},{"name",id},{"min",0},{"max",1},{"value",value},{"maps",Array<var>{}}}));
        }
        groups.add(object({{"id",name},{"name",name},{"type",type},{"members",ids},{"showName",size==4},
            {"bounds",object({{"x",(groups.size()%3)*200},{"y",(groups.size()/3)*220},{"width",192},{"height",208}})}}));
    }
    patch.getDynamicObject()->setProperty("controls",controls);
    patch.getDynamicObject()->setProperty("controlGroups",groups);
    studio.editPatch(patch);
    std::unique_ptr<AudioProcessor> p(createPluginFilter());load(*p,studio.snapshot("Groups")->toString());
    std::unique_ptr<AudioProcessorEditor> editor(p->createEditor());
    for(const auto& g:groups){
        auto* card=named(*editor,g["name"].toString());require(card!=nullptr,"Missing native group");
        expectPanelName(*card,g["name"].toString(),(bool)g["showName"]);
        for(const auto& id:*g["members"].getArray()){
            auto* channel=named(*card,id.toString());
            require(channel && channel->isVisible() && channel->getWidth()>0,"Missing native channel "+id.toString());
        }
    }
    click(*editor,"Snapshot");click(*editor,"New Snapshot");
    const auto& lanes=p->getParameters();
    for(int i=0;i<controls.size();++i)lanes[i+1]->setValue(1.f-values[(size_t)i]);
    click(*editor,"New Snapshot");
    auto* list=dynamic_cast<ListBox*>(named(*editor,"Snapshots"));
    require(list && list->getComponentForRowNumber(0),"Missing group Snapshot");
    click(*list->getComponentForRowNumber(0),"Recall Snapshot");
    for(int i=0;i<controls.size();++i)near(lanes[i+1]->getValue(),values[(size_t)i],"Independent channel recall");
    const auto saved=state(*p);double ms{};
    const auto bank=PanelSnapshots::read(*saved,ms);
    require(bank.rows[0].values.size()==values.size(),"Snapshot stores each channel exactly once");
    editor.reset();load(*p,saved->toString());editor.reset(p->createEditor());
    for(const auto& g:groups){
        const auto name=g["name"].toString();
        auto* card=named(*editor,name);require(card,"Group survives DAW project reload");
        expectPanelName(*card,name,(bool)g["showName"]);
    }
}
void performanceComponents(){
    Chain studio;
    studio.prepare(48000,127);
    auto patch=studio.patch();
    const auto put=[&](const char* name,const char* json){patch.getDynamicObject()->setProperty(name,JSON::parse(json));};
    put("mods",R"([{"id":"filter","kind":"filter","mode":"lp","cutoffHz":1725.18},
                  {"id":"lfo","kind":"lfo","rate":2,"bipolar":true}])");
    put("links",R"([{"from":"IN","to":"filter"},{"from":"filter","to":"OUT"}])");
    put("modRoutes",R"([{"from":"lfo","to":"filter","key":"cutoffHz","depth":0.16}])");
    put("controls",R"([
        {"id":"blend","type":"knob","name":"Blend","min":0,"max":100,"value":20,"maps":[]},
        {"id":"xy","type":"vector","vectorMode":"xy","name":"XY","showName":true,"min":-100,"max":100,"value":-100,"y":100,"maps":[]},
        {"id":"toggle","type":"button","buttonMode":"toggle","name":"Hold","showName":true,"min":0,"max":100,"value":0,"maps":[]}
    ])");
    put("panelWidgets",R"([
        {"id":"bar","kind":"snapshotBar","name":"Scenes","showName":true,"snapshots":["a","b"],"bounds":{"x":0,"y":220,"width":260,"height":80}},
        {"id":"mode","kind":"modeSelector","name":"Filter Mode","node":"filter","key":"mode","bounds":{"x":268,"y":220,"width":270,"height":80}},
        {"id":"scope","kind":"modulationScope","name":"CV View","source":"lfo","bounds":{"x":0,"y":310,"width":268,"height":114}},
        {"id":"read","kind":"parameterReadout","name":"Live Cutoff","node":"filter","key":"cutoffHz","showBase":true,"bounds":{"x":278,"y":310,"width":134,"height":114}},
        {"id":"morph","kind":"snapshotMorph","name":"Blend Snapshots","a":"a","b":"b","value":0,"bounds":{"x":0,"y":432,"width":270,"height":95}}
    ])");
    put("analyzers",R"([{"id":"correlation","kind":"correlation","name":"Stereo Check","source":"IN","showName":true,"bounds":{"x":280,"y":432,"width":160,"height":95}}])");
    studio.editPatch(patch);
    const auto render=[&](int samples,float relation){
        MidiBuffer midi;
        double power=0.;int measured=0;
        for(int offset=0;offset<samples;offset+=127){
            AudioBuffer<float> block(2,jmin(127,samples-offset));
            for(int i=0;i<block.getNumSamples();++i){
                const auto v=(float)(.1*std::sin((offset+i)*MathConstants<double>::twoPi*207./48000.));
                block.setSample(0,i,v);block.setSample(1,i,relation*v);
            }
            studio.process(block,nullptr,false,&midi);
            if(offset>=samples/2)for(int i=0;i<block.getNumSamples();++i){
                const double s=block.getSample(0,i);power+=s*s;++measured;
            }
        }
        return measured>0?std::sqrt(power/measured):0.;
    };
    for(float relation:{1.f,-1.f,0.f}){
        render(15360,relation);
        const auto data=studio.panelMeters();
        const auto& metric=data["correlation"]["correlation"];
        if(relation==0.f)require(metric.isVoid(),"A single channel has no stereo correlation");
        else near(metric,relation,"Rolling stereo correlation follows polarity");
    }
    render(96000,1.f);
    auto data=studio.panelMeters();
    require(data["scope"]["low"].size()==192 && data["scope"]["high"].size()==192,"Scope holds four beats of engine samples");
    require(data["read"]["base"].toString()=="1.7 kHz","Parameter Readout converts units before rounding");
    bool modulated=false;
    for(int i=0;i<12;++i){
        render(257,1.f);data=studio.panelMeters();
        modulated|=data["read"]["value"]!=data["read"]["base"];
    }
    require(modulated,"Parameter Readout distinguishes base and current modulation");
    const auto freeze=studio.panelMeters()["scope"]["sequence"];
    require(studio.panelMeters()["scope"]["sequence"]==freeze,"Polling a stopped graph leaves the waveform at its last sample");
    for(const int mode:{2,1,4,0,3,0}){
        studio.setPanelMode("mode",mode);render(512,1.f);
        require((int)studio.panelMeters()["mode"]["selected"]==mode,"Mode Selector tracks built-in mode");
    }
    const auto lowPass=render(8192,1.f);
    studio.setPanelMode("mode",2);
    require(render(8192,1.f)<lowPass*.3,"Mode Selector changes the rendered filter response");
    auto xml=studio.snapshot("Performance Components");
    require(xml->getIntAttribute("version")==33,"Performance components declare their file version");
    Chain reloaded;reloaded.restore(*xml);
    require(reloaded.patch()["panelWidgets"].size()==5 && reloaded.patch()["analyzers"][0]["source"].toString()=="IN","Component layout and audio binding restore");
    require((int)reloaded.panelMeters()["mode"]["selected"]==2,"Selector mode restores");
    reloaded.removeNodes({"lfo","filter"});
    const auto removed=reloaded.patch();
    require(removed["panelWidgets"][1]["node"].toString().isEmpty() && removed["panelWidgets"][2]["source"].toString().isEmpty(),
            "Deleting a source disconnects Panel monitors and controls");

    PanelSnapshots bank;
    bank.rows.push_back({"a","Dry",{{"blend",{"knob",.2,0.}},{"xy",{"vector",0.,1.}},{"toggle",{"button",0.,0.}}}});
    bank.rows.push_back({"b","Wash",{{"blend",{"knob",.8,0.}},{"xy",{"vector",1.,0.}},{"toggle",{"button",1.,0.}}}});
    bank.active="a";bank.write(*xml,0.);
    std::unique_ptr<AudioProcessor> plugin(createPluginFilter());
    load(*plugin,xml->toString());plugin->prepareToPlay(48000,127);
    std::unique_ptr<AudioProcessorEditor> editor(plugin->createEditor());
    auto widget=[&](const String& name)->Component&{
        auto* c=named(*editor,name);require(c && c->getWidth()>0,"Missing native Panel component "+name);return *c;
    };
    for(const auto* name:{"Scenes","Filter Mode","CV View","Live Cutoff","Blend Snapshots","Stereo Check"})widget(name);
    const auto checkNames=[&]{
        for(const auto* name:{"Scenes","XY","Stereo Check"})expectPanelName(widget(name),name,true);
        for(const auto* name:{"Filter Mode","CV View","Live Cutoff","Blend Snapshots"})expectPanelName(widget(name),name,false);
        expectPanelName(*widget("Hold").getParentComponent(),"Hold",true);
        expectPanelName(*widget("Blend").getParentComponent(),"Blend",false);
    };
    checkNames();
    auto& lanes=plugin->getParameters();
    require(lanes[5]->getName(96)=="Filter Mode" && lanes[5]->getNumSteps()==5 && lanes[5]->getText(.5f,16)=="HP","Discrete DAW parameter metadata");
    click(widget("Filter Mode"),"BP");
    near(lanes[5]->getValue(),.25,"Native selector reports choice to host");
    lanes[5]->setValue(1.f);
    AudioBuffer<float> audio(2,127);audio.clear();MidiBuffer midi;plugin->processBlock(audio,midi);
    const auto modeXml=state(*plugin);
    require(JSON::parse(modeXml->getChildByName("Patch")->getAllSubText())["mods"][0]["mode"].toString()=="notch","Host changes the built-in mode");
    click(widget("Scenes"),"Wash");near(lanes[1]->getValue(),.8,"Snapshot Bar recalls Wash");
    click(widget("Scenes"),"Dry");near(lanes[1]->getValue(),.2,"Snapshot Bar recalls Dry");
    auto* morph=dynamic_cast<Slider*>(named(widget("Blend Snapshots"),"Blend Snapshots position"));
    require(morph && morph->isEnabled(),"Snapshot Morph has both endpoints");
    morph->onDragStart();morph->setValue(.5,sendNotificationSync);
    near(lanes[1]->getValue(),.5,"Morph interpolates the scalar");
    near(lanes[2]->getValue(),.5,"Morph interpolates X");near(lanes[3]->getValue(),.5,"Morph interpolates Y");
    near(lanes[4]->getValue(),0.,"Morph leaves toggles at their current value");
    lanes[1]->setValue(.33f);plugin->processBlock(audio,midi);
    morph->setValue(1.,sendNotificationSync);
    near(lanes[1]->getValue(),.33,"Automation keeps ownership during the morph gesture");
    near(lanes[2]->getValue(),1.,"The other controls continue morphing to B");
    morph->onDragEnd();morph->setValue(0.,sendNotificationSync);
    near(lanes[1]->getValue(),.2,"New gesture can drive the scalar again");
    morph->setValue(.75,sendNotificationSync);
    auto saved=state(*plugin);editor.reset();load(*plugin,saved->toString());editor.reset(plugin->createEditor());
    checkNames();
    morph=dynamic_cast<Slider*>(named(widget("Blend Snapshots"),"Blend Snapshots position"));
    require(morph,"Native Morph survives reopen");near(morph->getValue(),.75,"Morph fader position persists");near(lanes[1]->getValue(),.65,"Morphed sound controls persist");
    click(widget("Scenes"),"Wash");near(lanes[1]->getValue(),.8,"Snapshot Bar retains its ID binding after reload");
    click(*editor,"Snapshot");
    auto* drawer=named(*editor,"Snapshot panel");require(drawer,"Snapshot drawer is available");
    auto* list=dynamic_cast<ListBox*>(named(*drawer,"Snapshots"));require(list && list->getComponentForRowNumber(1),"Snapshot B row is available");
    list->selectRow(1);
    require(drawer->keyPressed(KeyPress('R',ModifierKeys::ctrlModifier,0)),"Rename Snapshot from the drawer");
    auto* label=dynamic_cast<Label*>(named(*list->getComponentForRowNumber(1),"Wash"));
    require(label && label->getCurrentTextEditor(),"Open the Snapshot name editor");
    label->getCurrentTextEditor()->setText("Wide");label->hideEditor(false);
    const auto refresh=[&](auto ready){
        const auto deadline=Time::getMillisecondCounterHiRes()+1500.;
        while(!ready() && Time::getMillisecondCounterHiRes()<deadline){Thread::sleep(20);Timer::callPendingTimersSynchronously();}
        require(ready(),"Panel component did not reflect the Snapshot edit");
    };
    refresh([&]{return named(widget("Scenes"),"Wide")!=nullptr;});
    click(widget("Scenes"),"Wide");
    near(lanes[1]->getValue(),.8,"Renaming preserves the Snapshot Bar target");
    list->selectRow(1);list->getModel()->deleteKeyPressed(1);
    refresh([&]{return !named(widget("Scenes"),"Wide") && !morph->isEnabled();});
    near(lanes[1]->getValue(),.8,"Deleting a bound Snapshot preserves live values");
    const auto preview=SystemStats::getEnvironmentVariable("RIGLOOM_PANEL_COMPONENT_PREVIEW",{});
    if(preview.isNotEmpty()){
        editor.reset();load(*plugin,saved->toString());editor.reset(plugin->createEditor());
        for(int block=0;block<150;++block){
            for(int i=0;i<audio.getNumSamples();++i){
                const auto sample=(float)(.08*std::sin((block*audio.getNumSamples()+i)*MathConstants<double>::twoPi*207./48000.));
                audio.setSample(0,i,sample);audio.setSample(1,i,sample);
            }
            plugin->processBlock(audio,midi);
        }
        refresh([&]{return widget("Stereo Check").getDescription()=="Stereo Correlation 1";});
        MemoryOutputStream png;require(PNGImageFormat().writeImageToStream(editor->createComponentSnapshot(editor->getLocalBounds()),png),"Render native Panel components");
        require(File(preview).replaceWithData(png.getData(),png.getDataSize()),"Save native Panel preview");
    }
    plugin->releaseResources();
}
}
void testPerformanceComponents(){performanceComponents();}
void testPanelSnapshots(){
    groupedSnapshots();
    performanceComponents();
    Chain studio;auto patch=studio.patch();
    patch.getDynamicObject()->setProperty("regions",JSON::parse(R"([{"id":"room","name":"Performance","bounds":{"x":8,"y":8,"width":416,"height":232}}])"));
    patch.getDynamicObject()->setProperty("controls",JSON::parse(R"([
      {"id":"mix","type":"knob","name":"Blend","min":0,"max":100,"value":0,"maps":[{"node":"wave","key":"index","low":0.2,"high":0.8}],"bounds":{"x":16,"y":48,"width":144,"height":178}},
      {"id":"v","type":"vector","vectorMode":"xy","name":"Position","min":-100,"max":100,"value":-100,"y":100,"maps":[],"bounds":{"x":168,"y":48,"width":144,"height":178}},
      {"id":"b","type":"button","buttonMode":"toggle","name":"Enable","min":0,"max":1,"value":0,"maps":[],"bounds":{"x":320,"y":48,"width":96,"height":84}},
      {"id":"t","type":"button","buttonMode":"trigger","name":"Pulse","min":0,"max":1,"value":0,"maps":[],"bounds":{"x":320,"y":142,"width":96,"height":84}}
    ])"));
    patch.getDynamicObject()->setProperty("mods",JSON::parse(R"([{"id":"wave","kind":"wavetable","index":0.2}])"));
    studio.editPatch(patch);
    const auto legacy=studio.snapshot("Performance")->toString();
    std::unique_ptr<AudioProcessor> p(createPluginFilter());load(*p,legacy);p->prepareToPlay(48000,2048);
    const auto& lanes=p->getParameters();
    auto* time=dynamic_cast<AudioParameterFloat*>(lanes.getLast());
    require(time && time->getParameterID()=="snapshotTransition" && lanes[1]->getName(40)=="Blend","stable automation layout");
    std::unique_ptr<AudioProcessor> reopened;
    std::unique_ptr<AudioProcessorEditor> ed(p->createEditor());
    const auto closed=ed->getLocalBounds();
    auto* camera=dynamic_cast<DrawableButton*>(named(*ed,"Snapshot"));
    require(camera && camera->getCurrentImage(),"Snapshot toolbar camera");
    click(*ed,"Snapshot");
    auto* drawer=named(*ed,"Snapshot panel");require(drawer && drawer->isVisible(),"Snapshot toggle opens drawer");
    auto list=[&](){return dynamic_cast<ListBox*>(named(*drawer,"Snapshots"));};
    auto row=[&](int i)->Component&{auto* r=list()->getComponentForRowNumber(i);require(r!=nullptr,"Missing Snapshot row");return *r;};
    require(ed->getWidth()>closed.getWidth() && list()->getModel()->getNumRows()==0,"old presets load with empty bank");
    click(*ed,"New Snapshot");
    lanes[1]->setValue(1.);lanes[2]->setValue(1.);lanes[3]->setValue(0.);lanes[4]->setValue(1.);
    click(*ed,"New Snapshot");
    require(list()->getModel()->getNumRows()==2 && lanes[1]->getValue()==1.f,"capture flushes pending automation");
    click(row(0),"Recall Snapshot");near(lanes[1]->getValue(),0.,"instant recall");
    auto render=[&](int n){AudioBuffer<float> audio(2,n);audio.clear();MidiBuffer midi;p->processBlock(audio,midi);};
    time->setValueNotifyingHost(time->convertTo0to1(1000.f));
    {
        QueuedHostEdit knob(*lanes[1]),axis(*lanes[3]);
        click(row(1),"Recall Snapshot");
        for(int block=0;block<375;++block){
            knob.nextBlock();axis.nextBlock();render(128);
            if(block==149){
                near(lanes[1]->getValue(),.4,"1000 ms knob at 400 ms with delayed host feedback");
                near(lanes[3]->getValue(),.6,"1000 ms descending axis at 400 ms");
                near(lanes[4]->getValue(),0.,"1000 ms toggle waits for endpoint");
            }
        }
        near(lanes[1]->getValue(),1.,"1000 ms knob endpoint");
        near(lanes[2]->getValue(),1.,"1000 ms X endpoint");
        near(lanes[3]->getValue(),0.,"1000 ms Y endpoint");
        near(lanes[4]->getValue(),1.,"1000 ms toggle endpoint");
        require(knob.reports==1 && axis.reports==1,"Host receives the endpoint of each moving lane");
        const auto saved=state(*p);
        const auto patch=JSON::parse(saved->getChildByName("Patch")->getAllSubText());
        near(patch["mods"][0]["index"],.8,"1000 ms mapped target endpoint");
        double ms=0.;require(PanelSnapshots::read(*saved,ms).matches(captureSnapshotValues(patch["controls"])),"All recalled values match the saved Snapshot");
        // Immediately reverse direction while the previous endpoint is still in the host queue.
        click(row(0),"Recall Snapshot");
        for(int block=0;block<375;++block){
            knob.nextBlock();axis.nextBlock();render(128);
            if(block==149)near(lanes[1]->getValue(),.6,"Previous endpoint echo does not interrupt the next recall");
        }
        near(lanes[1]->getValue(),0.,"Return recall knob endpoint");
        near(lanes[3]->getValue(),1.,"Return recall vector endpoint");
    }
    time->setValueNotifyingHost(0.f);click(row(0),"Recall Snapshot");
    time->setValueNotifyingHost(time->convertTo0to1(100.f));
    click(row(1),"Recall Snapshot");render(2400);
    near(lanes[1]->getValue(),.5,"half-time knob");near(lanes[2]->getValue(),.5,"half-time X");near(lanes[3]->getValue(),.5,"half-time Y");
    near(lanes[4]->getValue(),0.,"hold toggle until endpoint");
    auto current=state(*p);auto mid=JSON::parse(current->getChildByName("Patch")->getAllSubText());
    near(mid["mods"][0]["index"],.5,"transition reaches mapped parameter base");
    click(row(0),"Recall Snapshot");render(2400);near(lanes[1]->getValue(),.25,"interrupted recall starts at current value");
    lanes[1]->setValue(.75f);render(2400);near(lanes[1]->getValue(),.75,"automation takes over the moving control");
    click(row(0),"Update Snapshot");
    list()->selectRow(0);require(drawer->keyPressed(KeyPress('D',ModifierKeys::ctrlModifier,0)),"duplicate shortcut");
    require(list()->getModel()->getNumRows()==3,"duplicate inserted");
    auto* label=dynamic_cast<Label*>(named(row(1),"Snapshot 1 Copy"));require(label!=nullptr,"copy is named");
    require(drawer->keyPressed(KeyPress('R',ModifierKeys::ctrlModifier,0)),"rename shortcut");
    auto* edit=label->getCurrentTextEditor();require(edit!=nullptr,"inline rename");edit->setText("Wide");label->hideEditor(false);
    require(named(row(1),"Wide")!=nullptr,"rename saved");
    click(row(2),"Recall Snapshot");render(4800);
    near(lanes[1]->getValue(),1.,"second snapshot retained");near(lanes[4]->getValue(),1.,"toggle at endpoint");
    click(row(1),"Recall Snapshot");ed.reset();render(4800);near(lanes[1]->getValue(),.75,"duplicate recalls stored values with editor closed");
    auto saved=state(*p);double ms=0.;const auto bank=PanelSnapshots::read(*saved,ms);
    require(bank.rows.size()==3 && bank.rows[1].name=="Wide" && bank.rows[1].id==bank.active,"project stores bank and active UUID");
    require(bank.rows[0].values.count("t")==0,"trigger is excluded");near(ms,100.,"transition persists");
    reopened.reset(createPluginFilter());load(*reopened,saved->toString());
    ed.reset(reopened->createEditor());drawer=named(*ed,"Snapshot panel");
    require(drawer->isVisible()&&list()->getModel()->getNumRows()==3,"sidebar and entries restore on reopen");
    auto* slider=dynamic_cast<Slider*>(named(*drawer,"Snapshot Transition"));require(slider!=nullptr,"Transition input");near(slider->getValue(),100.,"transition field restored");
    auto* field=dynamic_cast<Label*>(slider->getComponentAt(slider->getLocalBounds().getCentre()));
    require(field && field->getBounds()==slider->getLocalBounds(),"The complete Transition field handles drag and text input");
    auto dragTime=[&](float dy){
        const auto start=slider->getLocalBounds().getCentre().toFloat();
        const auto now=Time::getCurrentTime();
        auto event=[&](float offset,int mods){
            return MouseEvent(Desktop::getInstance().getMainMouseSource(),start.translated(0.f,offset),ModifierKeys(mods),
                0,0,0,0,0,slider,slider,now,start,now,1,offset!=0.f);
        };
        slider->mouseDown(event(0,ModifierKeys::leftButtonModifier));
        slider->mouseDrag(event(dy,ModifierKeys::leftButtonModifier));slider->mouseUp(event(dy,0));
    };
    dragTime(-15);const auto raised=slider->getValue();require(raised>100.,"Upward drag increases Transition");
    near(slider->valueToProportionOfLength(raised)-slider->valueToProportionOfLength(100.),.1,"Drag follows the time scale in one-percent steps");
    dragTime(8);require(slider->getValue()<raised,"Downward drag decreases Transition");
    require(field->isEditableOnSingleClick(),"Click the field to enter an exact time");
    slider->showTextBox();
    auto* timeEditor=field->getCurrentTextEditor();require(timeEditor,"Transition opens a numeric editor");
    timeEditor->setText("1000.1");field->hideEditor(false);
    near(dynamic_cast<AudioParameterFloat*>(reopened->getParameters().getLast())->get(),1000.1,"Typed tenths reach the processor");
    require(field->getText()=="1000.1 ms","Visible Transition precision and unit");
    const auto preview=SystemStats::getEnvironmentVariable("RIGLOOM_SNAPSHOT_PREVIEW",{});
    if(preview.isNotEmpty()){
        MemoryOutputStream png;require(PNGImageFormat().writeImageToStream(ed->createComponentSnapshot(ed->getLocalBounds()),png),"render Snapshot panel");
        require(File(preview).replaceWithData(png.getData(),png.getDataSize()),"save Snapshot preview");
    }
    click(row(0),"Recall Snapshot");click(row(2),"Recall Snapshot");
    auto waitForStoppedRecall=[&](float target){
        const auto deadline=Time::getMillisecondCounterHiRes()+1500.;
        while(std::abs(reopened->getParameters()[1]->getValue()-target)>1.e-5f && Time::getMillisecondCounterHiRes()<deadline){
            AudioBuffer<float> empty(2,0);MidiBuffer midi;
            reopened->processBlock(empty,midi);
            Thread::sleep(12);Timer::callPendingTimersSynchronously();
        }
    };
    waitForStoppedRecall(1.f);
    near(reopened->getParameters()[1]->getValue(),1.,"transition finishes with suspended audio callbacks");
    click(row(1),"Recall Snapshot");waitForStoppedRecall(.75f);
    list()->selectRow(1);list()->getModel()->deleteKeyPressed(1);
    require(list()->getModel()->getNumRows()==2,"delete active entry");near(reopened->getParameters()[1]->getValue(),.75,"delete preserves sound");
    click(*ed,"Snapshot");require(!drawer->isVisible()&&ed->getLocalBounds()==closed,"closing drawer restores panel size");
    ed.reset();load(*reopened,legacy);ed.reset(reopened->createEditor());click(*ed,"Snapshot");
    drawer=named(*ed,"Snapshot panel");require(list()->getModel()->getNumRows()==0,"loading legacy preset replaces previous bank");
    p->releaseResources();
}
