#include "PresetBrowser.h"
#include <stdexcept>

using namespace juce;
using vstools::PresetLibrary;

namespace {
void check(bool ok, const char* reason) { if (!ok) throw std::runtime_error(reason); }

struct PresetTestFolder {
    File base = File::getSpecialLocation(File::tempDirectory);
    File root = base.getChildFile("RigLoomPresetTest-" + Uuid().toString());
    ~PresetTestFolder() { if (root.getParentDirectory() == base) root.deleteRecursively(); }
};

void awaitIndex(const PresetLibrary& library, const File& folder, const StringArray& expected, bool failure = false) {
    const auto deadline = Time::getMillisecondCounterHiRes() + 8000;
    do {
        const auto state = library.snapshot();
        if (state->ready && state->folder == folder && state->files == expected && state->error.isNotEmpty() == failure) return;
        Thread::sleep(20);
    } while (Time::getMillisecondCounterHiRes() < deadline);
    throw std::runtime_error("Preset index did not reach the expected state for " + folder.getFullPathName().toStdString());
}

void checkBrowser(PresetLibrary& library,const File& root){
    vstools::PanelArtwork art;
    art.theme=JSON::parse(String::fromUTF8(BinaryData::theme_json,BinaryData::theme_jsonSize))["dark"];
    vstools::PresetBrowser browser(library,art);
    browser.applyTheme();
    TextEditor *search=nullptr,*name=nullptr;ComboBox* type=nullptr;ListBox* list=nullptr;
    Label* path=nullptr;Button* add=nullptr;
    for(auto* c:browser.getChildren()){
        if(auto* e=dynamic_cast<TextEditor*>(c)){if(e->getTitle()=="Search presets")search=e;else name=e;}
        if(auto* combo=dynamic_cast<ComboBox*>(c))type=combo;
        if(auto* l=dynamic_cast<ListBox*>(c))list=l;
        if(auto* label=dynamic_cast<Label*>(c);label&&label->getText()==root.getFullPathName())path=label;
        if(auto* b=dynamic_cast<Button*>(c);b&&b->getButtonText()=="New")add=b;
    }
    check(search&&name&&type&&list&&path&&add,"Missing preset browser controls");
    for(const int width:{300,510}){
        browser.setSize(width,370);
        check(search->getWidth()>=75&&search->getRight()<type->getX()&&type->getRight()<add->getX(),"Search, type and New fit in one row");
        check(list->getY()>search->getBottom()&&list->getBottom()<path->getY(),"Preset list sits between filters and folder path");
    }
    if(const auto preview=SystemStats::getEnvironmentVariable("RIGLOOM_PRESET_PREVIEW",{});preview.isNotEmpty()){
        browser.setCurrentFile(root.getChildFile("Bus 2.VSPST"));
        const auto image=browser.createComponentSnapshot(browser.getLocalBounds());
        MemoryOutputStream stream;
        check(PNGImageFormat().writeImageToStream(image,stream)&&File(preview).replaceWithData(stream.getData(),stream.getDataSize()),"Write preset browser preview");
    }
    File loaded;
    browser.onLoad=[&](const File& f){loaded=f;};
    auto query=[&](const String& text){search->setText(text,false);search->onTextChange();};
    auto& model=*list->getModel();
    query("bUs 2");check(model.getNumRows()==2,"Search is case-insensitive across subfolders");
    list->selectRow(1);list->getModel()->returnKeyPressed(1);
    check(loaded==root.getChildFile("Rooms/Bus 2.VSPST"),"Filtered keyboard selection loads the exact nested preset");
    query("missing");check(model.getNumRows()==0,"Empty search results");
    loaded=File();search->onReturnKey();check(loaded==File(),"Empty search cannot load another preset");
    query("");check(model.getNumRows()==3,"Clearing search restores all files");
    type->setSelectedId(3,sendNotificationSync);
    check(type->getText()=="Rooms"&&model.getNumRows()==1,"Top-level folder is a preset type");
    query("10");check(model.getNumRows()==0,"Search and type combine");
    query("2");search->onReturnKey();check(loaded==root.getChildFile("Rooms/Bus 2.VSPST"),"Search Enter loads within the selected type");
    type->setSelectedId(2,sendNotificationSync);
    check(model.getNumRows()==1&&model.getNameForRow(0)=="Bus 2","Uncategorized contains only root presets");
    type->setSelectedId(3,sendNotificationSync);
    const String xml="<VSPST version=\"1\" name=\"New Room\"/>";
    browser.onCreate=[&](const File& file,String&){return PresetLibrary::writeNew(file,xml,{});};
    add->onClick();check(name->isVisible()&&!search->isVisible(),"New shows the preset name field");
    name->setText("Bus 2",false);name->onReturnKey();
    check(name->isVisible()&&root.getChildFile("Rooms/Bus 2.VSPST").loadFileAsString()=="unopened archive","Duplicate name keeps existing file");
    name->setText("../Escape",false);name->onReturnKey();
    check(name->isVisible()&&!root.getChildFile("Escape.vspst").exists(),"New name must stay in the selected folder");
    name->onEscapeKey();check(!name->isVisible()&&search->getText()=="2","Cancelling New restores the search");
    add->onClick();name->setText("New Room",false);add->onClick();
    const auto created=root.getChildFile("Rooms/New Room.vspst");
    {
        ZipFile archive(created);
        std::unique_ptr<InputStream> stored(archive.createStreamForEntry(0));
        check(!name->isVisible()&&search->getText().isEmpty()&&archive.getEntry("chain.xml")&&stored&&stored->readEntireStreamAsString()==xml,
              "New saves a loadable archive in the selected category");
    }
    check(created.deleteFile(),"Remove temporary preset");
}
}

void testPresetLibrary() {
    PresetTestFolder sandbox;
    const auto initial = sandbox.root.getChildFile("Documents/RigLoom/Presets");
    const auto setting = sandbox.root.getChildFile("settings/preset-directory.txt");
    const auto other = sandbox.root.getChildFile(String::fromUTF8("其他目录"));
    {
        PresetLibrary library(initial,setting);
        awaitIndex(library,initial,{});
        check(initial.isDirectory(),"Default preset folder was not created");
        const auto sub = initial.getChildFile("Rooms");
        check(sub.createDirectory().wasOk(),"Create nested test directory");
        for (const auto* name : {"Bus 10.vspst","Bus 2.VSPST","wrong.vst3","copy.vspst.tmp"})
            check(initial.getChildFile(name).replaceWithText("fixture"),"Write synthetic file");
        check(sub.getChildFile("Bus 2.VSPST").replaceWithText("unopened archive"),"Write nested file");
        awaitIndex(library,initial,{"Bus 2.VSPST","Bus 10.vspst","Rooms\\Bus 2.VSPST"});
        checkBrowser(library,initial);
        check(sub.getChildFile("Bus 2.VSPST").moveFileTo(sub.getChildFile("Wide.vspst")),"Rename preset");
        check(initial.getChildFile("Bus 10.vspst").deleteFile(),"Remove test preset");
        awaitIndex(library,initial,{"Bus 2.VSPST","Rooms\\Wide.vspst"});
        check(other.createDirectory().wasOk() && other.getChildFile("Other.vspst").replaceWithText("file"),"Create alternate folder");
        check(library.selectFolder(other).wasOk(),"Persist alternate folder");
        awaitIndex(library,other,{"Other.vspst"});
    }
    {
        PresetLibrary reopened(initial,setting);
        awaitIndex(reopened,other,{"Other.vspst"});
        check(other.moveFileTo(sandbox.root.getChildFile("detached")),"Move test library offline");
        awaitIndex(reopened,other,{},true);
        check(other.createDirectory().wasOk() && other.getChildFile("Returned.vspst").replaceWithText("file"),"Restore directory");
        awaitIndex(reopened,other,{"Returned.vspst"});
        check(reopened.selectFolder(initial).wasOk(),"Restore default folder");
        awaitIndex(reopened,initial,{"Bus 2.VSPST","Rooms\\Wide.vspst"});
    }
    PresetLibrary reset(initial,setting);
    awaitIndex(reset,initial,{"Bus 2.VSPST","Rooms\\Wide.vspst"});
}
