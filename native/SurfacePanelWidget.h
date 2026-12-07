#pragma once

class SurfacePanelWidget final : public Component {
public:
    SurfacePanelWidget(Recall& owner,PanelArtwork& skin,const var& definition,Colour accent)
        : processor(owner),art(skin),model(definition),id(model["id"].toString()),kind(model["kind"].toString()),
          ink(art.colour("ink")),muted(art.colour("muted")),colour(accent),generation(owner.generation) {
        setName(model["name"].toString());setTitle(getName());
        addPanelNameLabel(*this,title,art,model);
        if(isStrip()){
            strip.setViewedComponent(&buttons,false);strip.setScrollBarsShown(false,true);
            strip.setScrollBarThickness(7);addAndMakeVisible(strip);
            art.styleLabel(value,11,muted);value.setJustificationType(Justification::centred);
            value.setText(kind=="snapshotBar"?"Choose Snapshots":"Choose a discrete parameter",dontSendNotification);
            addAndMakeVisible(value);
        }
        if(kind=="parameterReadout"){
            art.styleLabel(value,20,ink,true);value.setJustificationType(Justification::centred);
            art.styleLabel(base,11,muted);base.setJustificationType(Justification::centred);
            addAndMakeVisible(value);addAndMakeVisible(base);
        }
        if(kind=="snapshotMorph"){
            art.styleLabel(left,11,muted);art.styleLabel(right,11,muted);right.setJustificationType(Justification::centredRight);
            art.styleLabel(value,12,ink);value.setJustificationType(Justification::centred);
            addAndMakeVisible(left);addAndMakeVisible(right);addAndMakeVisible(value);
            slider.setSliderStyle(Slider::LinearHorizontal);slider.setTextBoxStyle(Slider::NoTextBox,false,0,0);
            slider.setRange(0.,1.);slider.setValue((double)model["value"],dontSendNotification);slider.setEnabled(false);
            slider.setLookAndFeel(&art);slider.setColour(Slider::thumbColourId,colour);
            slider.setColour(Slider::trackColourId,colour);slider.setColour(Slider::backgroundColourId,art.colour("edge"));
            slider.setWantsKeyboardFocus(true);slider.setName(getName()+" position");
            slider.textFromValueFunction=[](double v){return panelValueText(100.*v)+"%";};
            slider.valueFromTextFunction=[](const String& v){return v.getDoubleValue()/100.;};
            slider.onDragStart=[this]{dragging=true;begin=true;};
            slider.onDragEnd=[this]{finishMorph();};
            slider.onValueChange=[this]{
                const ScopedLock guard(processor.control);
                if(generation!=processor.generation)return;
                const auto v=slider.getValue();updatePosition(v);
                processor.movePanelMorph(id,v,begin || !dragging,false);begin=false;
                if(!dragging)processor.movePanelMorph(id,0.,false,true);
            };
            addAndMakeVisible(slider);updatePosition(slider.getValue());
        }
        if(kind=="modulationScope")setDescription(model["source"].toString().isEmpty()?"Disconnected":"Last four beats of modulation");
    }
    ~SurfacePanelWidget() override {
        finishMorph();slider.setLookAndFeel(nullptr);
        for(auto& button:choices)button->setLookAndFeel(nullptr);
        strip.setViewedComponent(nullptr,false);
    }
    void update(const var& readings){
        const auto& frame=readings[Identifier(id)];
        const auto& bank=readings["@snapshots"];
        if(isStrip()){
            StringArray ids,names;
            String selected;
            if(kind=="snapshotBar"){
                for(const auto& key:*model["snapshots"].getArray()){
                    const auto name=snapshotName(bank,key.toString());if(name.isEmpty())continue;
                    ids.add(key.toString());names.add(name);
                }
                selected=bank["active"].toString();
            }else if(auto* entries=frame["choices"].getArray()){
                for(int i=0;i<entries->size();++i){ids.add(String(i));names.add((*entries)[i].toString());}
                selected=frame["selected"].toString();
            }
            updateChoices(ids,names,selected);
        }else if(kind=="parameterReadout"){
            const auto text=frame.hasProperty("value")?frame["value"].toString():String::fromUTF8("—");
            const auto reference=(bool)model["showBase"] && frame.hasProperty("base")?"Base "+frame["base"].toString():String();
            if(value.getText()!=text)value.setText(text,dontSendNotification);
            if(base.getText()!=reference){base.setText(reference,dontSendNotification);resized();}
        }else if(kind=="modulationScope"){
            if(trace["sequence"]!=frame["sequence"]){trace=frame;repaint();}
        }else if(kind=="snapshotMorph"){
            const auto a=snapshotName(bank,model["a"].toString()),b=snapshotName(bank,model["b"].toString());
            if(left.getText()!=a)left.setText(a.isEmpty()?"A":a,dontSendNotification);
            if(right.getText()!=b)right.setText(b.isEmpty()?"B":b,dontSendNotification);
            slider.setEnabled((bool)frame["available"]);
            if(!dragging && frame.hasProperty("value")){
                slider.setValue((double)frame["value"],dontSendNotification);updatePosition(slider.getValue());
            }
        }
    }
    void paint(Graphics& g) override {
        art.surfaceCard(g,getLocalBounds().toFloat());
        if(kind=="parameterReadout" || kind=="snapshotMorph"){
            auto area=value.getBounds();
            if(kind=="parameterReadout" && base.getText().isNotEmpty())area=area.getUnion(base.getBounds());
            art.readoutBackground(g,area.toFloat(),kind=="snapshotMorph"?14.f:10.f);
        }
        if(kind!="modulationScope")return;
        auto area=body().toFloat();auto labels=area.removeFromBottom(13.f);
        art.readoutBackground(g,labels);labels=labels.reduced(4.f,0.f);
        if(art.theme.hasProperty("surfaceBase"))art.well(g,area,4.f);
        else{g.setColour(art.colour("canvas"));g.fillRoundedRectangle(area,4.f);g.setColour(art.colour("edge"));g.drawRoundedRectangle(area,4.f,1.f);}
        area=area.reduced(2.f);
        g.setColour(art.colour("edge"));
        g.drawHorizontalLine(roundToInt(area.getCentreY()),area.getX(),area.getRight());
        for(int i=1;i<4;++i)g.drawVerticalLine(roundToInt(area.getX()+i*area.getWidth()/4.f),area.getY(),area.getBottom());
        const int count=trace["low"].size(),capacity=(int)trace.getProperty("capacity",192);
        if(count>0 && capacity>0){
            auto point=[&](int i,float v){return Point<float>{area.getRight()-(count-1-i)*area.getWidth()/capacity,
                area.getCentreY()-jlimit(-1.f,1.f,v)*area.getHeight()*.48f};};
            Path wave;wave.startNewSubPath(point(0,(float)trace["high"][0]));
            for(int i=1;i<count;++i)wave.lineTo(point(i,(float)trace["high"][i]));
            for(int i=count-1;i>=0;--i)wave.lineTo(point(i,(float)trace["low"][i]));
            wave.closeSubPath();g.setColour(colour.withAlpha(.24f));g.fillPath(wave);
            g.setColour(colour);g.strokePath(wave,PathStrokeType(1.f));
        }
        g.setColour(muted);g.setFont(art.fonts->font(10));
        g.drawText(String::fromUTF8("−4 beats"),labels,Justification::centredLeft);
        g.drawText("Now",labels,Justification::centredRight);
    }
    void resized() override {
        if(title.isVisible())title.setBounds(getLocalBounds().reduced(9,4).removeFromTop(20));
        auto area=body();
        if(isStrip()){
            strip.setBounds(area);value.setBounds(area);
            const int gap=3,available=area.getWidth();
            int needed=0;
            const auto font=art.fonts->font(12);
            for(const auto& b:choices)needed+=jlimit(39,135,GlyphArrangement::getStringWidthInt(font,b->getButtonText())+16)+gap;
            needed=jmax(0,needed-gap);
            buttons.setSize(jmax(available,needed),jmax(0,area.getHeight()-(needed>available?8:0)));
            const int spare=choices.empty()?0:jmax(0,available-needed)/(int)choices.size();
            auto row=buttons.getLocalBounds().withSizeKeepingCentre(buttons.getWidth(),jmin(29,buttons.getHeight()));
            for(auto& b:choices){
                b->setBounds(row.removeFromLeft(jlimit(39,135,GlyphArrangement::getStringWidthInt(font,b->getButtonText())+16)+spare));
                row.removeFromLeft(gap);
            }
        }else if(kind=="parameterReadout"){
            const int reference=base.getText().isEmpty()?0:14;
            auto text=area.withSizeKeepingCentre(area.getWidth(),jmin(area.getHeight(),25+reference));
            base.setBounds(text.removeFromBottom(reference));value.setBounds(text);
        }else if(kind=="snapshotMorph"){
            auto endpoints=area.removeFromTop(14);left.setBounds(endpoints.removeFromLeft(endpoints.getWidth()/2).reduced(2,0));
            right.setBounds(endpoints.reduced(2,0));value.setBounds(area.removeFromBottom(15));slider.setBounds(area);
        }
    }
private:
    bool isStrip() const {return kind=="snapshotBar" || kind=="modeSelector";}
    Rectangle<int> body() const {
        auto area=getLocalBounds().reduced(8,6);
        if(title.isVisible())area.removeFromTop(21);
        return area;
    }
    static String snapshotName(const var& bank,const String& key){
        if(auto* rows=bank["rows"].getArray())for(const auto& row:*rows)
            if(row["id"].toString()==key)return row["name"].toString();
        return {};
    }
    void updateChoices(const StringArray& ids,const StringArray& names,const String& selected){
        bool layout=ids!=choiceIds;
        if(layout){
            for(auto& b:choices)b->setLookAndFeel(nullptr);
            choices.clear();choiceIds=ids;
            for(const auto& key:ids){
                auto b=std::make_unique<TextButton>();
                b->setLookAndFeel(&art);b->setColour(TextButton::buttonColourId,art.colour("card"));
                const bool graphite=art.theme.hasProperty("buttonActive");
                b->setColour(TextButton::buttonOnColourId,graphite ? art.colour("buttonActive") : art.colour("card").interpolatedWith(colour,.48f));
                b->setColour(TextButton::textColourOnId,graphite ? art.colour("canvas") : ink);b->setColour(TextButton::textColourOffId,ink);
                b->onClick=[this,key]{
                    const ScopedLock guard(processor.control);
                    if(generation!=processor.generation)return;
                    if(kind=="snapshotBar")processor.snapshotAction(Recall::SnapshotAction::recall,key);
                    else processor.changePanelMode(id,key.getIntValue());
                    update(processor.panelReadings(true));
                };
                buttons.addAndMakeVisible(*b);choices.push_back(std::move(b));
            }
        }
        for(int i=0;i<ids.size();++i){
            auto& b=*choices[(size_t)i];
            if(b.getButtonText()!=names[i]){
                b.setButtonText(names[i]);b.setTitle(names[i]);b.setTooltip(names[i]);layout=true;
            }
            b.setToggleState(ids[i]==selected,dontSendNotification);
        }
        strip.setVisible(!ids.isEmpty());value.setVisible(ids.isEmpty());
        if(layout)resized();
    }
    void updatePosition(double position){
        const auto text=panelValueText(100.*position)+"%";
        if(value.getText()!=text){value.setText(text,dontSendNotification);slider.setDescription(text);}
    }
    void finishMorph(){
        const ScopedLock guard(processor.control);
        if(dragging && generation==processor.generation)processor.movePanelMorph(id,0.,false,true);
        dragging=begin=false;
    }
    Recall& processor;
    PanelArtwork& art;
    var model,trace;
    String id,kind;
    Colour ink,muted,colour;
    uint64 generation;
    Label title,value,base,left,right;
    Component buttons;
    Viewport strip;
    Slider slider;
    std::vector<std::unique_ptr<TextButton>> choices;
    StringArray choiceIds;
    bool dragging=false,begin=false;
};
