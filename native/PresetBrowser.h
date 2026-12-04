#pragma once
#include "PanelArtwork.h"
#include "PresetLibrary.h"

namespace vstools {
class PresetBrowser final : public Component, private ListBoxModel, private ChangeListener, private KeyListener {
public:
    PresetBrowser(PresetLibrary& source, PanelArtwork& style) : library(source), art(style) {
        setTitle(String::fromUTF8("Preset Library"));
        setOpaque(true);
        path.setJustificationType(Justification::centredLeft);
        path.setBorderSize(BorderSize<int>(0));
        path.setMinimumHorizontalScale(1.f);
        path.setFont(art.fonts->font(13));
        hint.setJustificationType(Justification::centred);
        hint.setFont(art.fonts->font(14));
        hint.setInterceptsMouseClicks(false,false);
        search.setTitle("Search presets");
        search.setMultiLine(false);
        search.addKeyListener(this);
        search.onTextChange=[this]{update();};
        search.onReturnKey=[this]{loadRow(rows.getSelectedRow());};
        search.onEscapeKey=[this]{if(onClose)onClose();};
        type.setTitle("Preset type");type.setTooltip("Filter by preset type");
        type.addItem("All Types",1);type.setSelectedId(1,dontSendNotification);
        type.onChange=[this]{update();};
        add.setButtonText("New");add.setTitle("New preset");
        add.onClick=[this]{if(name.isVisible())saveNew();else startNew();};
        name.setTitle("Preset name");name.setMultiLine(false);addChildComponent(name);
        name.onReturnKey=[this]{saveNew();};name.onEscapeKey=[this]{finishNaming();};
        cancel.setButtonText("Cancel");cancel.onClick=[this]{finishNaming();};addChildComponent(cancel);
        addAndMakeVisible(search);addAndMakeVisible(type);addAndMakeVisible(add);
        addAndMakeVisible(path); addAndMakeVisible(rows); addAndMakeVisible(hint);
        rows.setTitle(String::fromUTF8("Presets"));
        rows.setModel(this); rows.setRowHeight(29); rows.setOutlineThickness(1);
        rows.setMultipleSelectionEnabled(false); rows.setRowSelectedOnMouseDown(false); rows.setWantsKeyboardFocus(true);
        reveal.setButtonText(String::fromUTF8("打开目录"));
        choose.setButtonText(String::fromUTF8("更换目录…"));
        reset.setButtonText(String::fromUTF8("恢复默认目录"));
        for (auto* b : {&reveal,&choose,&reset}) { b->setWantsKeyboardFocus(true); addAndMakeVisible(b); }
        reveal.onClick = [this] {
            if (!index->folder.isDirectory() || !index->folder.startAsProcess()) {
                actionError = String::fromUTF8("无法打开这个目录。"); update();
            }
        };
        choose.onClick = [this] {
            chooser = std::make_unique<FileChooser>(String::fromUTF8("Choose Preset Folder"),index->folder,String{},true,false,this);
            Component::SafePointer<PresetBrowser> safe(this);
            chooser->launchAsync(FileBrowserComponent::openMode | FileBrowserComponent::canSelectDirectories,
                [safe](const FileChooser& dialog) {
                    if (safe && dialog.getResult() != File()) safe->useFolder(dialog.getResult());
                });
        };
        reset.onClick = [this] { useFolder(library.defaultFolder); };
        library.addChangeListener(this);
        update();
    }
    ~PresetBrowser() override {
        search.removeKeyListener(this);
        library.removeChangeListener(this);
        rows.setModel(nullptr);
    }
    void applyTheme() {
        const bool dark = art.theme.hasProperty("surfaceBase");
        rows.setColour(ListBox::backgroundColourId,dark ? Colours::transparentBlack : art.colour("card"));
        rows.setOutlineThickness(dark ? 0 : 1);
        rows.setColour(ListBox::outlineColourId,art.colour("border"));
        search.setTextToShowWhenEmpty("Search...",art.colour("muted"));
        for(auto* field:{&search,&name}){
            field->setFont(art.fonts->font(13));
            field->setColour(TextEditor::textColourId,art.colour("ink"));
            field->applyColourToAllText(art.colour("ink"));
            field->setColour(TextEditor::backgroundColourId,dark?Colours::transparentBlack:art.colour("card"));
            field->setColour(TextEditor::outlineColourId,dark?Colours::transparentBlack:art.colour("border"));
            field->setColour(TextEditor::focusedOutlineColourId,art.colour("link"));
            field->setColour(CaretComponent::caretColourId,art.colour("ink"));
        }
        type.setColour(ComboBox::backgroundColourId,art.colour(dark?"surfaceWell":"card"));
        type.setColour(ComboBox::outlineColourId,art.colour("border"));
        type.setColour(ComboBox::arrowColourId,art.colour("muted"));
        type.setColour(ComboBox::textColourId,art.colour("ink"));
        add.setLookAndFeel(dark?&art:nullptr);
        add.setColour(TextButton::buttonColourId,art.colour("accent"));
        add.setColour(TextButton::textColourOffId,Colours::black);
        for (auto* b : {&reveal,&choose,&reset,&cancel}) {
            b->setLookAndFeel(dark ? &art : nullptr);
            b->setColour(TextButton::buttonColourId,art.colour("card"));
            b->setColour(TextButton::textColourOffId,art.colour("ink"));
        }
        updateHint(); repaint(); rows.repaint();
    }
    void opened() {
        if(name.isVisible())finishNaming();
        actionError.clear(); update(true); library.refresh();
        if(isShowing())search.grabKeyboardFocus();
    }
    void setCurrentFile(const File& loaded) {
        if (loaded != current) { current = loaded; update(true); }
    }
    void choosePresetFile() {
        const auto folder=current==File()?index->folder:current.getParentDirectory();
        chooser=std::make_unique<FileChooser>("Load preset",folder,"*.vspst",true,false,this);
        Component::SafePointer<PresetBrowser> safe(this);
        chooser->launchAsync(FileBrowserComponent::openMode|FileBrowserComponent::canSelectFiles,
            [safe](const FileChooser& dialog){
                const auto file=dialog.getResult();
                if(safe&&safe->isShowing()&&safe->isEnabled()&&file!=File()&&safe->onLoad)safe->onLoad(file);
            });
    }
    bool keyPressed(const KeyPress& key) override {
        if (key != KeyPress::escapeKey) return false;
        if(name.isVisible())finishNaming();else if (onClose) onClose();
        return true;
    }
    void paint(Graphics& g) override {
        if (!art.theme.hasProperty("surfaceBase")) { g.fillAll(art.colour("canvas")); return; }
        g.fillAll(art.colour("panel"));
        art.surfaceCard(g,getLocalBounds().toFloat());
        art.well(g,(name.isVisible()?name:search).getBounds().toFloat(),4.f);
        art.well(g,rows.getBounds().toFloat());
    }
    void resized() override {
        auto area=getLocalBounds().reduced(8,6);
        auto tools=area.removeFromTop(26);
        add.setBounds(tools.removeFromRight(jmin(58,tools.getWidth()/5)));tools.removeFromRight(5);
        auto choice=tools.removeFromRight(jmin(name.isVisible()?64:138,tools.getWidth()*2/5));tools.removeFromRight(5);
        type.setBounds(choice);cancel.setBounds(choice);
        search.setBounds(tools);name.setBounds(tools);
        auto buttons=area.removeFromBottom(29);
        reveal.setBounds(buttons.removeFromLeft(76)); buttons.removeFromLeft(6);
        choose.setBounds(buttons.removeFromLeft(88)); buttons.removeFromLeft(6);
        reset.setBounds(buttons.removeFromLeft(100));
        area.removeFromBottom(3);path.setBounds(area.removeFromBottom(21));
        area.removeFromTop(5); area.removeFromBottom(3);
        rows.setBounds(area);
        hint.setBounds(area.reduced(8,0));
    }
    std::function<void(const File&)> onLoad;
    std::function<void()> onClose;
    std::function<Result(const File&,String& reviewedRouting)> onCreate;

private:
    bool keyPressed(const KeyPress& key,Component*) override{
        if(key!=KeyPress::downKey||visibleFiles.isEmpty())return false;
        if(rows.isShowing())rows.grabKeyboardFocus();
        rows.scrollToEnsureRowIsOnscreen(rows.getSelectedRow());return true;
    }
    void setNaming(bool naming){
        search.setVisible(!naming);type.setVisible(!naming);name.setVisible(naming);cancel.setVisible(naming);
        add.setButtonText(naming?"Save":"New");add.setTitle(naming?"Save new preset":"New preset");
        rows.setEnabled(!naming);actionError.clear();reviewedRouting.clear();updateHint();resized();repaint();
    }
    void startNew(){
        const auto category=categories[type.getSelectedId()-3];
        newFolder=category.isEmpty()?index->folder:index->folder.getChildFile(category);
        auto base=current==File()?String("Untitled Preset"):current.getFileNameWithoutExtension();
        name.setText(newFolder.getNonexistentChildFile(base,".vspst",false).getFileNameWithoutExtension(),false);
        setNaming(true);if(isShowing())name.grabKeyboardFocus();name.selectAll();
    }
    void finishNaming(){
        setNaming(false);if(isShowing())search.grabKeyboardFocus();
    }
    void saveNew(){
        const auto title=name.getText().trim();
        if(title.isEmpty()||title.endsWithChar('.')||title.containsAnyOf("\\/:*?\"<>|")){
            actionError="Enter a valid preset name.";updateHint();return;
        }
        if(!onCreate)return;
        const auto file=newFolder.getChildFile(title+".vspst");
        const auto result=onCreate(file,reviewedRouting);
        if(result.failed()){actionError=result.getErrorMessage();updateHint();return;}
        current=pendingSelection=file;
        search.clear();finishNaming();library.refresh();update(true);
    }
    void useFolder(const File& folder) {
        actionError = library.selectFolder(folder).getErrorMessage();
        update(true);
    }
    void changeListenerCallback(ChangeBroadcaster*) override { update(); }
    static String folderType(const String& relative){
        const int separator=relative.indexOfAnyOf("\\/");
        return separator<0?String():relative.substring(0,separator);
    }
    void rebuildTypes(bool folderChanged){
        const int previous=type.getSelectedId();
        const auto selected=categories[previous-3];
        categories.clear();
        bool hasRootFiles=false;
        for(const auto& file:index->files){
            const auto category=folderType(file);
            if(category.isEmpty())hasRootFiles=true;
            else categories.addIfNotAlreadyThere(category,true);
        }
        categories.sortNatural();
        type.clear(dontSendNotification);type.addItem("All Types",1);
        if(hasRootFiles)type.addItem("Uncategorized",2);
        for(int i=0;i<categories.size();++i)type.addItem(categories[i],i+3);
        int id=1;
        if(!folderChanged){
            if(previous==2&&hasRootFiles)id=2;
            if(const int i=categories.indexOf(selected,true);previous>=3&&i>=0)id=i+3;
        }
        type.setSelectedId(id,dontSendNotification);
    }
    void update(bool selectCurrent = false) {
        const int oldRow = rows.getSelectedRow();
        const auto selected = visibleFiles[oldRow];
        const auto oldFolder = index ? index->folder : File{};
        const auto next=library.snapshot();
        if(index!=next){
            index=next;rebuildTypes(oldFolder!=index->folder);
            if(oldFolder!=index->folder&&name.isVisible())finishNaming();
        }
        const auto location = index->folder.getFullPathName();
        path.setTooltip(location); reveal.setTooltip(location);
        reset.setEnabled(index->folder != library.defaultFolder);
        visibleFiles.clearQuick();
        const auto term=search.getText().trim().replaceCharacter('/','\\');
        const int typeId=type.getSelectedId();
        const auto category=categories[typeId-3];
        for(const auto& file:index->files){
            if(typeId!=1&&!folderType(file).equalsIgnoreCase(category))continue;
            if(term.isEmpty()||file.dropLastCharacters(6).containsIgnoreCase(term))visibleFiles.add(file);
        }
        rows.updateContent();
        int row = selectCurrent || oldFolder != index->folder ? -1 : visibleFiles.indexOf(selected,true);
        if(pendingSelection!=File()){
            const int preferred=visibleFiles.indexOf(pendingSelection.getRelativePathFrom(index->folder),true);
            if(preferred>=0){row=preferred;pendingSelection=File();selectCurrent=true;}
        }
        if (row < 0 && current != File() && current.isAChildOf(index->folder))
            row = visibleFiles.indexOf(current.getRelativePathFrom(index->folder),true);
        if (row < 0 && !visibleFiles.isEmpty()) row = 0;
        if (row >= 0) rows.selectRow(row,!selectCurrent);
        else rows.deselectAllRows();
        updateHint(); rows.repaint();
    }
    void updateHint() {
        if (!index) return;
        path.setText(actionError.isNotEmpty() ? actionError : index->folder.getFullPathName(),dontSendNotification);
        path.setTooltip(path.getText());
        path.setColour(Label::textColourId,art.colour(actionError.isEmpty()?"muted":"danger"));
        const auto& error = index->error;
        const bool showHint = error.isNotEmpty() || visibleFiles.isEmpty();
        hint.setVisible(showHint);
        hint.setColour(Label::textColourId,art.colour(error.isEmpty()?"muted":"danger"));
        hint.setText(error.isNotEmpty()?error:!index->ready?String::fromUTF8("Finding presets…"):
                     index->files.isEmpty()?"No .vspst presets in this folder":"No matching presets",dontSendNotification);
        rows.setVisible(error.isEmpty());
    }
    int getNumRows() override { return visibleFiles.size(); }
    String getNameForRow(int row) override {
        return isPositiveAndBelow(row,getNumRows()) ? visibleFiles[row].dropLastCharacters(6).replace("\\"," / ") : String{};
    }
    String getTooltipForRow(int row) override {
        return isPositiveAndBelow(row,getNumRows()) ? index->folder.getChildFile(visibleFiles[row]).getFullPathName() : String{};
    }
    void paintListBoxItem(int row, Graphics& g, int width, int height, bool selected) override {
        if (!isPositiveAndBelow(row,getNumRows())) return;
        Rectangle<int> line(1,1,width-2,height-2);
        if (selected) { g.setColour(art.colour("link").withAlpha(.18f)); g.fillRoundedRectangle(line.toFloat(),5.f); }
        line.reduce(9,0);
        if (current != File() && index->folder.getChildFile(visibleFiles[row]) == current) {
            g.setFont(art.fonts->font(12)); g.setColour(art.colour("link"));
            g.drawText(String::fromUTF8("当前"),line.removeFromRight(40),Justification::centredRight);
        }
        g.setFont(art.fonts->font(14)); g.setColour(art.colour("ink"));
        g.drawText(getNameForRow(row),line,Justification::centredLeft);
    }
    void loadRow(int row) {
        if (isPositiveAndBelow(row,getNumRows()) && onLoad) onLoad(index->folder.getChildFile(visibleFiles[row]));
    }
    void listBoxItemClicked(int row,const MouseEvent& e) override { if (e.mods.isLeftButtonDown()) loadRow(row); }
    void returnKeyPressed(int row) override { loadRow(row); }

    PresetLibrary& library;
    PanelArtwork& art;
    std::shared_ptr<const PresetLibrary::Index> index;
    File current,newFolder,pendingSelection;
    StringArray visibleFiles,categories;
    String actionError,reviewedRouting;
    Label path,hint;
    TextEditor search,name;
    ComboBox type;
    TextButton add,cancel,reveal,choose,reset;
    ListBox rows;
    std::unique_ptr<FileChooser> chooser;
};
}
