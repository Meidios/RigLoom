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
        groups.add(object({{"id",name},{"name",name},{"type",type},{"members",ids},
            {"bounds",object({{"x",(groups.size()%3)*200},{"y",(groups.size()/3)*220},{"width",192},{"height",208}})}}));
    }
    patch.getDynamicObject()->setProperty("controls",controls);
    patch.getDynamicObject()->setProperty("controlGroups",groups);
    studio.editPatch(patch);
    std::unique_ptr<AudioProcessor> p(createPluginFilter());load(*p,studio.snapshot("Groups")->toString());
    std::unique_ptr<AudioProcessorEditor> editor(p->createEditor());
    for(const auto& g:groups){
        auto* card=named(*editor,g["name"].toString());require(card!=nullptr,"Missing native group");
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
    for(const auto& g:groups)require(named(*editor,g["name"].toString()),"Group survives DAW project reload");
}
}
void testPanelSnapshots(){
    groupedSnapshots();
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
