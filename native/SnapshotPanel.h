#pragma once

// Native DAW sidebar. Selection edits an entry; Recall explicitly performs it.
class SnapshotPanel final : public Component, private ListBoxModel {
    using Action=Recall::SnapshotAction;
    struct Item {String id,name;};
    struct TimeField final : Slider {
        explicit TimeField(PanelArtwork& artwork):art(artwork){}
        void startedDragging() override {dragStart=valueToProportionOfLength(getValue());}
        double snapValue(double value,DragMode mode) override {
            if(mode==notDragging || value<=getMinimum() || value>=getMaximum())return value;
            const double steps=std::round((valueToProportionOfLength(value)-dragStart)*100.);
            return proportionOfLengthToValue(jlimit(0.,1.,dragStart+steps/100.));
        }
        void paint(Graphics& g) override {
            const auto bounds=getLocalBounds().toFloat();
            if(art.theme.hasProperty("surfaceBase"))art.well(g,bounds,5.f);
            else art.card(g,bounds,art.colour("canvas"),art.colour("edge"));
        }
        PanelArtwork& art;
        double dragStart=0.;
    };
public:
    SnapshotPanel(Recall& owner,PanelArtwork& artwork):processor(owner),art(artwork){
        setName("Snapshot panel");
        addAndMakeVisible(add);add.setButtonText("New");add.setTitle("New Snapshot");
        add.setTooltip("Record the current panel controls");add.onClick=[this]{perform(Action::create);};
        more.setTitle("Snapshot actions");more.setTooltip("Duplicate, rename or delete the selected Snapshot");
        more.onClick=[this]{menu(selectedId(),more);};addAndMakeVisible(more);
        transitionLabel.setText("Transition",dontSendNotification);addAndMakeVisible(transitionLabel);
        transition.setName("Snapshot Transition");transition.setTitle("Snapshot Transition (ms)");
        transition.setSliderStyle(Slider::LinearBarVertical);
        transition.setTextBoxStyle(Slider::TextBoxLeft,false,78,22);
        transition.setSliderSnapsToMousePosition(false);
        transition.setMouseDragSensitivity(150);
        transition.setMouseCursor(MouseCursor::UpDownResizeCursor);
        transition.setTooltip("Drag up or down to adjust. Click to type a time in ms.");
        addAndMakeVisible(transition);
        attachment=std::make_unique<SliderParameterAttachment>(*processor.transition,transition);
        transition.setTextValueSuffix(" ms");
        transition.setDoubleClickReturnValue(true,0.,ModifierKeys::ctrlModifier);
        list.setName("Snapshots");list.setModel(this);list.setRowHeight(30);list.setMultipleSelectionEnabled(false);
        list.setOutlineThickness(0);addAndMakeVisible(list);
    }
    ~SnapshotPanel() override {list.setModel(nullptr);add.setLookAndFeel(nullptr);transition.setLookAndFeel(nullptr);}
    void applyTheme(){
        transition.setLookAndFeel(art.theme.hasProperty("surfaceBase")?&art:nullptr);
        art.styleLabel(transitionLabel,11,art.colour("muted"),false);
        add.setLookAndFeel(art.theme.hasProperty("surfaceBase")?&art:nullptr);
        add.setColour(TextButton::buttonColourId,art.colour("card"));add.setColour(TextButton::textColourOffId,art.colour("ink"));
        list.setColour(ListBox::backgroundColourId,Colours::transparentBlack);
        transition.setColour(Slider::textBoxTextColourId,art.colour("ink"));
        transition.setColour(Slider::textBoxBackgroundColourId,art.colour("canvas"));
        transition.setColour(Slider::textBoxOutlineColourId,art.colour("edge"));
        icon(more,BinaryData::ellipsis_svg,art.colour("ink"));list.updateContent();repaint();
    }
    void sync(bool force=false){
        const ScopedTryLock lock(processor.control);if(!lock.isLocked())return;
        bool structure=force||bankVersion!=processor.bankVersion;
        const bool moving=processor.morphing.load();
        if(!structure && positionVersion==processor.positionVersion && moving==inMotion)return;
        auto selected=selectedId();
        if(structure){
            items.clear();for(const auto& row:processor.snapshots.rows)items.push_back({row.id,row.name});
            active=processor.snapshots.active;bankVersion=processor.bankVersion;
        }
        if(structure || !moving){
            const auto values=captureSnapshotValues(processor.chain.panelControls());
            hasControls=!values.empty();add.setEnabled(hasControls);
            dirty=!moving && active.isNotEmpty() && !processor.snapshots.matches(values);
        }else dirty=false;
        positionVersion=processor.positionVersion;inMotion=moving;
        list.updateContent();
        if(structure){
            if(indexOf(selected)<0)selected=active;
            select(selected);
        }
        more.setEnabled(!selectedId().isEmpty());list.repaint();repaint();
    }
    void paint(Graphics& g) override {
        art.surfaceCard(g,getLocalBounds().toFloat());art.well(g,list.getBounds().toFloat(),5.f);
        if(items.empty()){
            g.setColour(art.colour("muted"));g.setFont(art.fonts->font(12));
            g.drawFittedText(hasControls?"New records the current panel.":"Add a control in Edit Mode.",list.getBounds().reduced(8),Justification::centred,3);
        }
    }
    void resized() override {
        auto r=getLocalBounds().reduced(6);auto top=r.removeFromTop(25);
        more.setBounds(top.removeFromRight(25));top.removeFromRight(4);add.setBounds(top);
        r.removeFromTop(5);auto timing=r.removeFromBottom(23);transitionLabel.setBounds(timing.removeFromLeft(56));
        transition.setBounds(timing);r.removeFromBottom(5);list.setBounds(r);
    }
    bool keyPressed(const KeyPress& k) override {
        const auto id=selectedId();if(id.isEmpty())return false;
        if(k==KeyPress(KeyPress::deleteKey))perform(Action::remove,id);
        else if(k==KeyPress('D',ModifierKeys::ctrlModifier,0))perform(Action::duplicate,id);
        else if(k==KeyPress('R',ModifierKeys::ctrlModifier,0)||k==KeyPress(KeyPress::F2Key))rename(id);
        else return false;
        return true;
    }
    static void icon(DrawableButton& button,const char* svg,Colour colour){
        auto xml=parseXML(String::fromUTF8(svg).replace("currentColor","#"+colour.toDisplayString(false)));
        auto drawable=Drawable::createFromSVG(*xml);button.setImages(drawable.get());button.setEdgeIndent(5);
    }
private:
    struct Row final : Component {
        Row(SnapshotPanel& owner):panel(owner){
            addAndMakeVisible(name);name.setEditable(false,true);name.addMouseListener(this,false);
            name.onTextChange=[this]{if(name.getText().trim().isNotEmpty())panel.perform(Action::rename,id,name.getText());else panel.sync(true);};
            record.setTitle("Update Snapshot");recall.setTitle("Recall Snapshot");
            record.setTooltip("Update with the current panel values");recall.setTooltip("Recall the saved values");
            record.onClick=[this]{panel.perform(Action::update,id);};recall.onClick=[this]{panel.perform(Action::recall,id);};
            addAndMakeVisible(record);addAndMakeVisible(recall);
        }
        void bind(const Item& item,bool chosen){
            id=item.id;selected=chosen;const bool active=id==panel.active;
            name.setTitle(item.name);name.setName(item.name);
            name.setTooltip(active && panel.dirty?"Modified since recall":item.name);
            record.setEnabled(panel.hasControls);
            panel.art.styleLabel(name,12,panel.art.colour(active?"link":"ink"),active);
            name.setInterceptsMouseClicks(true,true);
            if(!name.isBeingEdited())name.setText(item.name,dontSendNotification);
            const auto colour=panel.art.colour("ink");
            if(colour!=iconColour){iconColour=colour;icon(record,BinaryData::camera_svg,colour);icon(recall,BinaryData::play_svg,colour);}
            repaint();
        }
        void paint(Graphics& g) override {
            if(selected){g.setColour(panel.art.colour("link").withAlpha(.15f));g.fillRoundedRectangle(getLocalBounds().reduced(1).toFloat(),4.f);}
            if(id==panel.active && panel.dirty){g.setColour(panel.art.colour("wireAudio"));g.fillEllipse((float)getWidth()-30.f,5.f,4.f,4.f);}
        }
        void resized() override {auto r=getLocalBounds().reduced(2);record.setBounds(r.removeFromLeft(23));recall.setBounds(r.removeFromRight(24));name.setBounds(r);}
        void mouseDown(const MouseEvent& e) override {
            panel.select(id);
            if(e.mods.isPopupMenu())panel.menu(id,*this);
            else if(panel.list.isShowing() && !name.isBeingEdited())panel.list.grabKeyboardFocus();
        }
        SnapshotPanel& panel;String id;Label name;bool selected=false;Colour iconColour;
        DrawableButton record{"Update Snapshot",DrawableButton::ImageFitted},recall{"Recall Snapshot",DrawableButton::ImageFitted};
    };
    int indexOf(const String& id) const {for(size_t i=0;i<items.size();++i)if(items[i].id==id)return (int)i;return -1;}
    String selectedId() const {int i=list.getSelectedRow();return isPositiveAndBelow(i,(int)items.size())?items[(size_t)i].id:String();}
    void select(const String& id){const int i=indexOf(id);if(i>=0)list.selectRow(i);else list.deselectAllRows();}
    void perform(Action action,String id={},String text={}){
        auto selected=processor.snapshotAction(action,id,text);sync(true);select(selected);
        if(auto i=indexOf(selected);i>=0)list.scrollToEnsureRowIsOnscreen(i);
    }
    void rename(const String& id){
        const int i=indexOf(id);if(i<0)return;select(id);list.scrollToEnsureRowIsOnscreen(i);
        if(auto* row=dynamic_cast<Row*>(list.getComponentForRowNumber(i)))row->name.showEditor();
    }
    void menu(String id,Component& anchor){
        if(indexOf(id)<0)return;
        PopupMenu menu;menu.addItem(1,"Duplicate");menu.addItem(2,"Rename");menu.addSeparator();menu.addItem(3,"Delete");
        Component::SafePointer<SnapshotPanel> safe(this);
        menu.showMenuAsync(PopupMenu::Options().withTargetComponent(&anchor),[safe,id](int choice){
            if(!safe||safe->indexOf(id)<0)return;
            if(choice==1)safe->perform(Action::duplicate,id);if(choice==2)safe->rename(id);if(choice==3)safe->perform(Action::remove,id);
        });
    }
    int getNumRows() override {return (int)items.size();}
    void paintListBoxItem(int,Graphics&,int,int,bool) override {}
    Component* refreshComponentForRow(int i,bool selected,Component* existing) override {
        if(!isPositiveAndBelow(i,(int)items.size())){delete existing;return nullptr;}
        auto* row=static_cast<Row*>(existing);if(!row)row=new Row(*this);row->bind(items[(size_t)i],selected);return row;
    }
    void selectedRowsChanged(int) override {more.setEnabled(selectedId().isNotEmpty());}
    void returnKeyPressed(int row) override {if(isPositiveAndBelow(row,(int)items.size()))perform(Action::recall,items[(size_t)row].id);}
    void deleteKeyPressed(int row) override {if(isPositiveAndBelow(row,(int)items.size()))perform(Action::remove,items[(size_t)row].id);}
    Recall& processor;PanelArtwork& art;
    std::vector<Item> items;String active;bool dirty=false,inMotion=false,hasControls=false;
    uint64 bankVersion=~uint64(0),positionVersion=~uint64(0);
    TextButton add;DrawableButton more{"Snapshot actions",DrawableButton::ImageFitted};Label transitionLabel;
    TimeField transition{art};std::unique_ptr<SliderParameterAttachment> attachment;ListBox list;
};
