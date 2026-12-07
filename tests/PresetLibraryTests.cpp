#include "PresetBrowser.h"
#include <stdexcept>
#include <windows.h>

using namespace juce;
using vstools::PresetLibrary;

namespace {
void check(bool ok, const char* reason) { if (!ok) throw std::runtime_error(reason); }

struct PresetTestFolder {
    File base = File::getSpecialLocation(File::tempDirectory);
    File root = base.getChildFile("RigLoomPresetTest-" + Uuid().toString());
    ~PresetTestFolder() { if (root.getParentDirectory() == base) root.deleteRecursively(); }
};

void awaitIndex(const PresetLibrary& library, const File& folder, StringArray expected, bool failure = false) {
    expected.sortNatural();
    const auto deadline = Time::getMillisecondCounterHiRes() + 8000;
    do {
        const auto state = library.snapshot();
        StringArray paths;
        for (const auto& entry : state->entries) paths.add(entry.relativePath);
        paths.sortNatural();
        if (state->ready && state->folder == folder && paths == expected && state->error.isNotEmpty() == failure) return;
        Thread::sleep(20);
    } while (Time::getMillisecondCounterHiRes() < deadline);
    throw std::runtime_error("Preset index did not reach the expected state for " + folder.getFullPathName().toStdString());
}

void awaitUI(std::function<bool()> ready, const char* failure) {
    const auto deadline = Time::getMillisecondCounterHiRes() + 8000;
    do {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        if (ready()) return;
        Thread::sleep(15);
    } while (Time::getMillisecondCounterHiRes() < deadline);
    throw std::runtime_error(failure);
}

constexpr auto legacyXml = "<VSPST version=\"1\" name=\"Old Bus\"/>";
constexpr auto previewJson = "{\"start\":0.125}";
const unsigned char payload[]{0, 1, 128, 255, 32, 0, 5};

void writeLegacyPreset(const File& file) {
    ZipFile::Builder zip;
    const auto time = Time::getCurrentTime();
    zip.addEntry(new MemoryInputStream(legacyXml, std::strlen(legacyXml), false), 6, "chain.xml", time);
    zip.addEntry(new MemoryInputStream(previewJson, std::strlen(previewJson), false), 6, "preview.json", time);
    zip.addEntry(new MemoryInputStream(payload, sizeof(payload), false), 0, "media/preview.wav", time);
    zip.addEntry(new MemoryInputStream(payload, sizeof(payload), false), 0, "media/future.bin", time);
    auto stream = file.createOutputStream();
    check(stream && zip.writeToStream(*stream, nullptr), "Write a legacy archive with optional entries");
}

MemoryBlock readEntry(ZipFile& archive, const char* path) {
    const auto* entry = archive.getEntry(path);
    check(entry != nullptr, "Missing archive entry");
    std::unique_ptr<InputStream> stream(archive.createStreamForEntry(*entry));
    MemoryBlock bytes;
    check(stream && stream->readIntoMemoryBlock(bytes) == (size_t) entry->uncompressedSize, "Read the entire archive entry");
    return bytes;
}

void writePreview(Component& browser, const char* filename) {
    const auto output = SystemStats::getEnvironmentVariable("RIGLOOM_PRESET_PREVIEW_DIR", {});
    if (output.isEmpty()) return;
    const auto image = browser.createComponentSnapshot(browser.getLocalBounds());
    MemoryOutputStream stream;
    check(PNGImageFormat().writeImageToStream(image, stream) &&
          File(output).getChildFile(filename).replaceWithData(stream.getData(), stream.getDataSize()), "Write preset browser preview");
}

template<class Control> Control* findControlWithTitle(Component& parent, const String& title) {
    if (auto* control = dynamic_cast<Control*>(&parent); control && control->getTitle() == title) return control;
    for (auto* child : parent.getChildren())
        if (auto* control = findControlWithTitle<Control>(*child, title)) return control;
    return nullptr;
}

template<class Control> Control& controlWithTitle(Component& browser, const String& title) {
    if (auto* control = findControlWithTitle<Control>(browser, title)) return *control;
    throw std::runtime_error("Missing preset browser control: " + title.toStdString());
}

void checkBrowser(PresetLibrary& library, const File& root) {
    const auto theme = JSON::parse(String::fromUTF8(BinaryData::theme_json, BinaryData::theme_jsonSize));
    vstools::PanelArtwork art;
    art.theme = theme["dark"];
    vstools::PresetBrowser browser(library, art);
    browser.newPresetKind = PresetLibrary::Kind::effect;
    File loaded, openedForEdit;
    int newRequests = 0, closeRequests = 0;
    browser.onNew = [&] { ++newRequests; };
    browser.onClose = [&] { ++closeRequests; };
    browser.onLoad = [&](const File& file) { loaded = file; };
    browser.onEditContent = [&](const File& file) { openedForEdit = file; };
    browser.onCreate = [&](const File& file, const auto& metadata, String&) {
        return PresetLibrary::writeNew(file, legacyXml, {}, &metadata);
    };
    browser.applyTheme();
    browser.opened();

    auto& search = controlWithTitle<TextEditor>(browser, "Search presets");
    auto& type = controlWithTitle<ComboBox>(browser, "Filter by preset type");
    auto& categories = controlWithTitle<ComboBox>(browser, "Filter by preset category");
    auto& ratings = controlWithTitle<ComboBox>(browser, "Filter by preset rating");
    auto& tagsFilter = controlWithTitle<ComboBox>(browser, "Filter by preset tag");
    auto& list = controlWithTitle<ListBox>(browser, "Presets");
    auto& name = controlWithTitle<TextEditor>(browser, String::fromUTF8(u8"Name"));
    auto& category = controlWithTitle<ComboBox>(browser, String::fromUTF8(u8"Category"));
    auto& author = controlWithTitle<TextEditor>(browser, String::fromUTF8(u8"Author"));
    auto& comments = controlWithTitle<TextEditor>(browser, "Comments");
    auto& tags = controlWithTitle<TextEditor>(browser, "Tags");
    auto& rateThree = controlWithTitle<Button>(browser, "Rate 3 stars");
    auto& rateFive = controlWithTitle<Button>(browser, "Rate 5 stars");
    auto& fields = controlWithTitle<Viewport>(browser, "Preset info fields");
    auto& kind = controlWithTitle<ComboBox>(browser, String::fromUTF8(u8"Type"));
    auto& add = controlWithTitle<Button>(browser, String::fromUTF8(u8"New"));
    auto& editInfo = controlWithTitle<Button>(browser, String::fromUTF8(u8"Edit Info"));
    auto& showFilters = controlWithTitle<Button>(browser, "Filters");
    auto& editContent = controlWithTitle<Button>(browser, String::fromUTF8(u8"Edit Chain"));
    auto& load = controlWithTitle<Button>(browser, String::fromUTF8(u8"Load"));
    auto& save = controlWithTitle<Button>(browser, String::fromUTF8(u8"Save"));
    auto& resultCount = controlWithTitle<Label>(browser, "Search results");
    auto& model = *list.getModel();
    const auto room = root.getChildFile("Rooms/Bus 2.VSPST");

    const auto fitsFilter = [](ComboBox& box, const String& text) {
        for (auto* child : box.getChildren())
            if (auto* label = dynamic_cast<Label*>(child))
                return GlyphArrangement::getStringWidthInt(label->getFont(), text)
                    <= label->getWidth() - label->getBorderSize().getLeftAndRight();
        return false;
    };
    for (const auto size : {Point<int>(406, 222), Point<int>(672, 400)}) {
        browser.setSize(size.x, size.y);
        check(search.getWidth() >= 140 && !type.isVisible() && list.isVisible(), "Compact layouts give the list the full width");
        showFilters.onClick();
        check(type.isVisible() && !list.isVisible() && type.getRight() < categories.getX()
              && tagsFilter.getBottom() < browser.getHeight(), "Compact filters remain accessible without covering the controls");
        check(fitsFilter(type, "Instrument") && fitsFilter(type, "Unspecified") && fitsFilter(categories, "All Categories")
              && fitsFilter(categories, "Uncategorized"), "English filter labels fit without truncation");
        showFilters.onClick();
        check(list.getY() > search.getBottom() && list.getBottom() < load.getY()
              && resultCount.getY() == load.getY() && browser.getHeight() - load.getBottom() <= 12,
              "List fills the window above the results and actions");
    }
    browser.setSize(1000, 680);
    check(type.isVisible() && fields.isVisible() && type.getRight() < list.getX() && list.getRight() < fields.getX(),
          "Wide browsers show filters, the list, and preset information together");
    for (const auto* child : browser.getChildren())
        check(!StringArray{"Preset folder", "Open Folder", "Change Folder", "Reset"}.contains(child->getTitle()),
              "Folder settings are no longer in the preset browser");
    browser.showError("Could not load the preset.");
    check(resultCount.getText() == "Could not load the preset.", "The browser still displays action errors");
    browser.opened();
    auto query = [&](const String& text) { search.setText(text, false); search.onTextChange(); };
    query("bUs 2");
    check(model.getNumRows() == 2, "Search is case-insensitive across subfolders");
    list.selectRow(1);
    check(loaded == File(), "Selection alone leaves the current patch in place");
    model.returnKeyPressed(1);
    check(loaded == room, "Enter loads the exact nested preset");
    query("missing");
    check(model.getNumRows() == 0 && !load.isEnabled() && !editInfo.isEnabled(), "Empty search disables preset actions");
    loaded = File(); search.onReturnKey();
    check(loaded == File(), "Empty search cannot load another preset");
    query("");
    check(model.getNumRows() == 3, "Clearing search restores all files");
    categories.setSelectedId(3, sendNotificationSync);
    check(categories.getText() == "Rooms" && model.getNumRows() == 1, "Legacy presets inherit their top-level category");
    editContent.onClick();
    check(openedForEdit == room && loaded == File(), "Edit content targets the selected file");
    query("10");
    check(model.getNumRows() == 0, "Search and category combine");
    query("2"); search.onReturnKey();
    check(loaded == room, "Search Enter loads within the selected category");
    categories.setSelectedId(2, sendNotificationSync);
    check(model.getNumRows() == 1 && model.getNameForRow(0) == "Bus 2", "Root legacy presets are uncategorized");
    categories.setSelectedId(3, sendNotificationSync);
    add.onClick();
    check(newRequests == 1 && search.isVisible(), "New requests a draft before opening the save form");
    browser.openNewPresetForm({});
    check(fields.isVisible() && !search.isVisible() && category.getText() == "Rooms" && kind.getText() == "Effect", "First Save shows the form with category and type defaults");
    check(category.isTextEditable() && category.getSelectedId() == 3 && category.getItemText(0) == "Uncategorized",
          "New preset offers existing categories and an explicit empty option");
    category.setSelectedItemIndex(0, sendNotificationSync);
    check(category.getSelectedId() == 2 && categories.getText() == "Rooms", "Clearing the draft category leaves the filter alone");
    category.setSelectedItemIndex(1, sendNotificationSync);
    check(category.getText() == "Rooms", "Choose an existing category for a new preset");
    check(comments.isVisible() && comments.isEmpty() && comments.isMultiLine(), "First Save has an optional multiline Comments field");
    comments.setText("Discard this draft comment", false);
    name.setText("Bus 2", false); name.onReturnKey();
    check(name.isVisible() && room.existsAsFile(), "Duplicate filename retains the original preset");
    for (const auto* invalid : {"../Escape", "CON", ""}) {
        name.setText(invalid, false); name.onReturnKey();
        check(name.isVisible(), "Reject invalid Windows preset filenames");
    }
    name.onEscapeKey();
    check(closeRequests == 1 && search.isVisible() && search.getText() == "2", "Cancelling the first Save closes the form and restores the search");

    browser.openNewPresetForm({});
    name.setText("Felt Keys", false); category.setText("Keys", sendNotificationSync); author.setText("Iris Chen", false);
    kind.setSelectedId(3, dontSendNotification);
    const String firstLine = "  Layer with warm pads.";
    const auto secondLine = String::fromUTF8(u8"副歌使用，保留长尾。 ");
    const auto notes = firstLine + "\n" + secondLine;
    check(comments.isEmpty(), "Reopening the save form clears comments from the previous form");
    comments.setText(firstLine, false);
    comments.moveCaretToEnd();
    check(comments.keyPressed(KeyPress(KeyPress::returnKey)) && comments.getText() == firstLine + "\n" && name.isVisible(),
          "Enter adds a line break in Comments");
    comments.insertTextAtCaret(secondLine);
    const auto sampleTag = String::fromUTF8(u8"采样");
    tags.setText("Warm, warm, " + sampleTag, false);
    rateThree.onClick();
    browser.setSize(1000, 680);
    writePreview(browser, "preset-new-dark.png");
    art.theme = theme["graphite"];
    browser.applyTheme(); writePreview(browser, "preset-new-graphite.png");
    art.theme = theme["dark"];
    browser.applyTheme();
    save.onClick();
    check(closeRequests == 2, "Saving a new preset closes the form");
    const auto created = root.getChildFile("Rooms/Felt Keys.vspst");
    awaitUI([&] { return model.getNumRows() == 4; }, "New preset did not appear in the library");
    {
        ZipFile archive(created);
        const auto json = JSON::parse(readEntry(archive, "preset.json").toString());
        check(search.isVisible() && search.getText().isEmpty() && json["name"].toString() == "Felt Keys" && json["type"].toString() == "instrument" &&
              json["category"].toString() == "Keys" && json["author"].toString() == "Iris Chen" && json["comments"].toString() == notes &&
              (int) json["rating"] == 3 && json["tags"].size() == 2 && json["tags"][1].toString() == sampleTag,
              "New saves the full metadata together with the snapshot");
    }
    check(list.getSelectedRow() >= 0 && model.getNameForRow(list.getSelectedRow()).startsWith("Felt Keys"), "Created preset is selected");
    check(fields.isVisible() && comments.getText() == notes && rateThree.getToggleState()
          && tags.getText() == "Warm, " + sampleTag, "The selected preset shows its comments, rating, and tags in the side panel");
    ratings.setSelectedId(5, sendNotificationSync);
    tagsFilter.setText(sampleTag, sendNotificationSync);
    check(model.getNumRows() == 1 && model.getNameForRow(0).startsWith("Felt Keys"), "Rating and tag filters combine");
    ratings.setSelectedId(6, sendNotificationSync);
    check(model.getNumRows() == 0, "Minimum rating excludes a preset with fewer stars");
    ratings.setSelectedId(1, sendNotificationSync);
    tagsFilter.setSelectedId(1, sendNotificationSync);
    query(sampleTag);
    check(model.getNumRows() == 1, "Search finds tags");
    browser.setCurrentFile(created);
    query("");
    check(browser.keyPressed(KeyPress(KeyPress::F2Key)), "Start editing the selected preset");
    comments.clear();
    save.onClick();
    awaitUI([&] { return browser.canClose(); }, "Clearing comments did not finish");
    check(fields.isVisible() && !save.isEnabled() && PresetLibrary::metadataForFile(created, root).comments.isEmpty(),
          "Saving a cleared comment returns the side panel to browsing");
    type.setSelectedId(3, sendNotificationSync);
    check(model.getNumRows() == 1, "Instrument filter uses stored kind");
    query("iris");
    check(model.getNumRows() == 1, "Author query combines with kind");
    type.setSelectedId(4, sendNotificationSync);
    check(model.getNumRows() == 0, "Effect filter excludes instruments");

    type.setSelectedId(1, sendNotificationSync);
    query("Rooms/Bus");
    check(model.getNumRows() == 1, "Relative path search still works");
    browser.setCurrentFile(room);
    check(browser.keyPressed(KeyPress(KeyPress::F2Key)), "F2 opens preset metadata");
    check(name.getText() == "Bus 2" && category.getText() == "Rooms" && kind.getSelectedId() == 2, "Legacy name and category populate the editor");
    check(comments.isEmpty() && tags.isEmpty() && !rateThree.getToggleState(), "Legacy presets have empty notes and tags and no rating");
    name.setText("Discard this title", false);
    name.onEscapeKey();
    check(name.getText() == "Bus 2" && model.getNameForRow(0).startsWith("Bus 2"), "Cancelling metadata edits restores the selected preset");
    name.setText(String::fromUTF8(u8"Tape Hall 远景"), false);
    check(category.getItemText(1) == "Keys" && category.getItemText(2) == "Rooms",
          "Metadata editor includes newly created categories even while search is filtered");
    category.setSelectedItemIndex(1, sendNotificationSync);
    check(!list.isEnabled() && save.isEnabled(), "Choosing a category starts an inline metadata edit");
    author.setText(String::fromUTF8(u8"林 梅"), false);
    comments.setText(notes, false);
    kind.setSelectedId(4, dontSendNotification);
    tags.setText("Hall", false);
    rateFive.onClick();
    check(!list.isEnabled() && save.isEnabled(), "An inline edit protects the draft until Save or Cancel");
    browser.setSize(406, 222);
    check(fields.isVisible() && fields.getViewedComponent()->getHeight() > fields.getHeight() && fields.getBottom() < save.getY(),
          "The compact editor scrolls its fields while keeping Save accessible");
    browser.setSize(565, 276);
    writePreview(browser, "preset-edit.png");
    String renamed;
    browser.onMetadataSaved = [&](const File& file, const String& title) { if (file == room) renamed = title; };
    save.onClick();
    awaitUI([&] { return browser.canClose(); }, "Metadata write did not finish");
    if (save.isEnabled()) {
        StringArray labels;
        for (auto* child : browser.getChildren())
            if (auto* label = dynamic_cast<Label*>(child); label && label->isVisible()) labels.add(label->getText());
        throw std::runtime_error(("Rename failed: " + labels.joinIntoString(" / ")).toStdString());
    }
    check(renamed.startsWith("Tape Hall"), "Saving reports the renamed title");
    awaitUI([&] { return model.getNameForRow(list.getSelectedRow()).startsWith("Tape Hall"); }, "Library did not display the renamed preset");
    {
        ZipFile archive(room);
        check(PresetLibrary::displayName(archive, room) == renamed && readEntry(archive, "chain.xml") == MemoryBlock(legacyXml, std::strlen(legacyXml)) &&
              readEntry(archive, "preview.json") == MemoryBlock(previewJson, std::strlen(previewJson)) &&
              readEntry(archive, "media/preview.wav") == MemoryBlock(payload, sizeof(payload)) &&
              readEntry(archive, "media/future.bin") == MemoryBlock(payload, sizeof(payload)), "Metadata edits keep the path, chain and all other archive contents");
    }
    type.setSelectedId(4, sendNotificationSync);
    query(String::fromUTF8(u8"林 梅"));
    check(model.getNumRows() == 1 && model.getNameForRow(0).startsWith(renamed), "Edited metadata is searchable without reopening the browser");
    load.onClick();
    check(loaded == room, "Renamed preset loads the same .vspst");

    const auto source = library.snapshot();
    const auto found = std::find_if(source->entries.begin(), source->entries.end(), [&](const auto& e) { return e.metadata.name == renamed; });
    check(found != source->entries.end() && found->metadata.category == "Keys" && found->metadata.comments == notes && found->metadata.rating == 5
          && found->metadata.tags == StringArray{"Hall"}, "Index reads the metadata added to a legacy preset");
    auto cleared = found->metadata;
    cleared.category.clear();
    std::optional<Result> first, stale;
    library.saveMetadata(room, *found, cleared, [&](Result result) { first = result; });
    library.saveMetadata(room, *found, found->metadata, [&](Result result) { stale = result; });
    awaitUI([&] { return first && stale; }, "Complete concurrent writes");
    check(first->wasOk() && stale->failed(), "Reject changes from stale metadata editors");
    awaitUI([&] {
        const auto latest = library.snapshot();
        return std::any_of(latest->entries.begin(), latest->entries.end(), [&](const auto& e) { return e.metadata == cleared; });
    }, "Explicit empty category keeps a nested preset uncategorized");

    query("");
    type.setSelectedId(1, sendNotificationSync);
    browser.setCurrentFile(created);
    auto& header = dynamic_cast<TableHeaderComponent&>(*list.getHeaderComponent());
    const auto inOrder = [&](std::initializer_list<const char*> names) {
        if (names.size() != (size_t) model.getNumRows()) return false;
        int row = 0;
        for (const auto* prefix : names)
            if (!model.getNameForRow(row++).startsWith(prefix)) return false;
        return true;
    };
    const auto sort = [&](int column, bool ascending, std::initializer_list<const char*> names) {
        header.columnClicked(column, {});
        check(header.getSortColumnId() == column && header.isSortedForwards() == ascending, "Header switches sort direction");
        awaitUI([&] { return inOrder(names); }, "Preset column sorts by its displayed metadata");
        check(model.getTooltipForRow(list.getSelectedRow()).endsWith(created.getFullPathName()),
              "Sorting keeps the selected archive even when its row changes");
    };
    check(inOrder({"Bus 2", "Bus 10", "Felt Keys", "Tape Hall"}), "Default order is natural by name");
    sort(1, false, {"Tape Hall", "Felt Keys", "Bus 10", "Bus 2"});
    sort(1, true, {"Bus 2", "Bus 10", "Felt Keys", "Tape Hall"});
    sort(2, true, {"Tape Hall", "Felt Keys", "Bus 2", "Bus 10"});
    sort(2, false, {"Bus 2", "Bus 10", "Felt Keys", "Tape Hall"});
    sort(3, true, {"Felt Keys", "Bus 2", "Bus 10", "Tape Hall"});
    sort(3, false, {"Bus 2", "Bus 10", "Tape Hall", "Felt Keys"});
    sort(4, true, {"Bus 2", "Bus 10", "Felt Keys", "Tape Hall"});
    sort(4, false, {"Tape Hall", "Felt Keys", "Bus 2", "Bus 10"});
    sort(5, true, {"Bus 2", "Bus 10", "Felt Keys", "Tape Hall"});
    sort(5, false, {"Tape Hall", "Felt Keys", "Bus 2", "Bus 10"});
    query("iris");
    check(inOrder({"Felt Keys"}), "Search keeps the sorted selection");
    query("");
    check(inOrder({"Tape Hall", "Felt Keys", "Bus 2", "Bus 10"}), "Clearing search restores the selected sort order");
    load.onClick();
    check(loaded == created, "Load resolves the selected archive after sorting and filtering");

    browser.setSize(406, 222); writePreview(browser, "preset-compact.png");
    browser.setSize(672, 400); writePreview(browser, "preset-dark.png");
    art.theme = theme["graphite"];
    browser.applyTheme(); writePreview(browser, "preset-graphite.png");
    check(created.deleteFile(), "Remove temporary preset");
}
}

void testPresetLibrary() {
    PresetTestFolder sandbox;
    const auto initial = sandbox.root.getChildFile("Documents/RigLoom/Presets");
    const auto setting = sandbox.root.getChildFile("settings/preset-directory.txt");
    const auto other = sandbox.root.getChildFile(String::fromUTF8(u8"其他目录"));
    {
        PresetLibrary library(initial, setting);
        awaitIndex(library, initial, {});
        check(initial.isDirectory(), "Default preset folder was not created");
        const auto sub = initial.getChildFile("Rooms");
        check(sub.createDirectory().wasOk(), "Create nested test directory");
        for (const auto* name : {"Bus 10.vspst", "Bus 2.VSPST", "wrong.vst3", "copy.vspst.tmp"})
            check(initial.getChildFile(name).replaceWithText("fixture"), "Write discovery fixture");
        writeLegacyPreset(sub.getChildFile("Bus 2.VSPST"));
        awaitIndex(library, initial, {"Bus 2.VSPST", "Bus 10.vspst", "Rooms\\Bus 2.VSPST"});
        checkBrowser(library, initial);
        const auto source = sub.getChildFile("Bus 2.VSPST");
        const auto copy = sandbox.root.getChildFile("Saved Copy.vspst");
        const String copyXml(R"(<VSPST version="1" name="Saved Copy"/>)");
        MemoryBlock original;
        check(source.loadFileAsData(original) && copy.replaceWithText("Existing destination"), "Set up a Save As destination");
        check(PresetLibrary::writeCopy(copy, copyXml, source).wasOk(), "Save As publishes the new chain to the chosen file");
        {
            ZipFile archive(copy);
            auto metadata = PresetLibrary::metadataForFile(source, initial);
            metadata.name = "Saved Copy";
            check(PresetLibrary::metadataForFile(copy, initial) == metadata
                && readEntry(archive, "chain.xml").toString() == copyXml
                && readEntry(archive, "preview.json") == MemoryBlock(previewJson, std::strlen(previewJson))
                && readEntry(archive, "media/preview.wav") == MemoryBlock(payload, sizeof(payload)),
                "Save As uses the destination name and preserves metadata and preview media");
            MemoryBlock after;
            check(source.loadFileAsData(after) && after == original, "Save As leaves the original archive intact");
        }
        check(sub.getChildFile("Bus 2.VSPST").moveFileTo(sub.getChildFile("Wide.vspst")), "External rename of temporary preset");
        check(initial.getChildFile("Bus 10.vspst").deleteFile(), "Remove test preset");
        awaitIndex(library, initial, {"Bus 2.VSPST", "Rooms\\Wide.vspst"});
        PresetLibrary otherHost(initial, setting);
        awaitIndex(otherHost, initial, {"Bus 2.VSPST", "Rooms\\Wide.vspst"});
        check(other.createDirectory().wasOk() && other.getChildFile("Other.vspst").replaceWithText("file"), "Create alternate folder");
        check(setting.getParentDirectory().createDirectory().wasOk() && setting.replaceWithText(other.getFullPathName()),
              "Save an alternate folder from Settings");
        awaitIndex(library, other, {"Other.vspst"});
        awaitIndex(otherHost, other, {"Other.vspst"});
    }
    {
        PresetLibrary reopened(initial, setting);
        awaitIndex(reopened, other, {"Other.vspst"});
        check(other.moveFileTo(sandbox.root.getChildFile("detached")), "Move test library offline");
        awaitIndex(reopened, other, {}, true);
        check(other.createDirectory().wasOk() && other.getChildFile("Returned.vspst").replaceWithText("file"), "Restore directory");
        awaitIndex(reopened, other, {"Returned.vspst"});
        check(setting.replaceWithText("default"), "Reset the folder from Settings");
        awaitIndex(reopened, initial, {"Bus 2.VSPST", "Rooms\\Wide.vspst"});
    }
    PresetLibrary reset(initial, setting);
    awaitIndex(reset, initial, {"Bus 2.VSPST", "Rooms\\Wide.vspst"});
    const auto metadata = reset.snapshot()->entries.back().metadata;
    check(metadata.name.startsWith("Tape Hall") && metadata.comments.contains(String::fromUTF8(u8"保留长尾")),
          "Edited title and comments persist across library instances and external moves");
}
