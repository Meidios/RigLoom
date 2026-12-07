#include "PresetBrowser.h"
#include "RigLoomPaths.h"
#include <windows.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include "EditorTransportKeys.h"
#include <climits>

namespace vstools {
namespace {
using Kind = PresetLibrary::Kind;
constexpr int all = 1, empty = 2, firstFacet = 3;
enum PresetColumn { nameColumn = 1, kindColumn, categoryColumn, authorColumn, ratingColumn };
constexpr std::array<int, 5> columnMinimums{116, 82, 76, 76, 104};
constexpr std::array presetKinds{Kind::unspecified, Kind::instrument, Kind::effect};
constexpr auto uncategorized = "Uncategorized";
constexpr int rowInset = 10;
constexpr int resizeGutter = 4;
constexpr int layoutSizeLimit = 65536;

std::optional<int> layoutNumber(const var& value, int minimum, int maximum) {
    if (value.isInt() || value.isInt64()) {
        const auto number = (int64) value;
        if (number >= minimum && number <= maximum) return (int) number;
    }
    return {};
}

String kindName(Kind kind) {
    if (kind == Kind::instrument) return "Instrument";
    if (kind == Kind::effect) return "Effect";
    return "Unspecified";
}

int kindId(Kind kind) { return empty + static_cast<int>(kind); }

void addKinds(ComboBox& box) {
    for (auto kind : presetKinds) box.addItem(kindName(kind), kindId(kind));
}

String columnText(const PresetLibrary::Metadata& data, int column) {
    switch (column) {
        case kindColumn: return kindName(data.kind);
        case categoryColumn: return data.category.isEmpty() ? uncategorized : data.category;
        case authorColumn: return data.author;
        case ratingColumn: return String(data.rating);
        default: return data.name;
    }
}

Font rowFont(const PanelArtwork& art, int column) {
    return art.fonts->font(column == nameColumn ? 14 : column == kindColumn ? 12 : 13, column == nameColumn);
}

std::array<int, 5> minimumPresetColumnWidths(const PanelArtwork& art) {
    auto widths = columnMinimums;
    const auto fitLabel = [&](int column, const String& label) {
        const int width = GlyphArrangement::getStringWidthInt(rowFont(art, column), label) + 2 * rowInset + 1;
        widths[column - 1] = jmax(widths[column - 1], width);
    };
    for (auto kind : presetKinds) fitLabel(kindColumn, kindName(kind));
    fitLabel(categoryColumn, uncategorized);
    widths[authorColumn - 1] = jmax(widths[authorColumn - 1], 88);
    return widths;
}

String ratingName(int value) {
    return value == 0 ? "Unrated" : String(value) + (value == 1 ? " star" : " stars");
}

std::unique_ptr<Drawable> starIcon(const char* data, int size, Colour colour) {
    auto svg = parseXML(String::fromUTF8(data, size).replace("currentColor", "#" + colour.toDisplayString(false)));
    return svg ? Drawable::createFromSVG(*svg) : nullptr;
}

String selectedFacet(const ComboBox& box, const StringArray& values) {
    return values[box.getSelectedId() - firstFacet];
}

std::optional<String> facetValue(const ComboBox& box, const StringArray& values, const std::optional<String>& pending) {
    return box.getSelectedId() >= empty ? std::optional{selectedFacet(box, values)} : pending;
}

void setFacetOptions(ComboBox& box, StringArray& values, bool hasEmpty, const char* allLabel, const char* emptyLabel) {
    values.sortNatural();
    box.clear(dontSendNotification);
    box.addItem(allLabel, all);
    if (hasEmpty) box.addItem(emptyLabel, empty);
    for (int i = 0; i < values.size(); ++i) box.addItem(values[i], firstFacet + i);
    box.setSelectedId(all, dontSendNotification);
}

void restoreFacet(ComboBox& box, const StringArray& values, std::optional<String>& pending, bool ready) {
    if (!pending) return;
    const auto id = pending->isEmpty() ? empty : firstFacet + values.indexOf(*pending, true);
    if ((pending->isEmpty() || id >= firstFacet) && box.indexOfItemId(id) >= 0) {
        box.setSelectedId(id, dontSendNotification);
        pending.reset();
    } else if (ready) pending.reset();
}

String topFolder(const String& relative) {
    const int separator = relative.indexOfAnyOf("\\/");
    return separator < 0 ? String{} : relative.substring(0, separator);
}

bool validFileName(const String& name) {
    if (name.isEmpty() || name.endsWithChar('.') || File::createLegalFileName(name) != name) return false;
    const auto base = name.upToFirstOccurrenceOf(".", false, false).trimEnd().toUpperCase();
    static const StringArray reserved{"CON", "PRN", "AUX", "NUL", "CONIN$", "CONOUT$"};
    return !reserved.contains(base) && !(base.length() == 4 && (base.startsWith("COM") || base.startsWith("LPT"))
                                        && String::fromUTF8(u8"123456789¹²³").containsChar(base[3]));
}
}

void PresetBrowser::BrowserStyle::positionComboBoxText(ComboBox& box, Label& label) {
    label.setBounds(box.getLocalBounds().withTrimmedLeft(8).withTrimmedRight(26));
    label.setFont(getComboBoxFont(box));
    label.setBorderSize(BorderSize<int>(1));
    label.setMinimumHorizontalScale(1.f);
}

void PresetBrowser::BrowserStyle::drawComboBox(Graphics& g, int width, int height, bool down,
        int buttonX, int buttonY, int buttonWidth, int buttonHeight, ComboBox& box) {
    fillInputBackground(g, box, 3.f);
    LookAndFeel_V4::drawComboBox(g, width, height, down, buttonX, buttonY, buttonWidth, buttonHeight, box);
}

void PresetBrowser::BrowserStyle::fillInputBackground(Graphics& g, const Component& control, float lightRadius) const {
    const auto bounds = control.getLocalBounds().toFloat();
    const bool focused = control.hasKeyboardFocus(true);
    if (artwork.theme.hasProperty("surfaceBase")) {
        if (focused) artwork.relief(g, bounds, 6.f, artwork.colour("surfaceWell"), artwork.colour("surfaceBase"), true);
        else artwork.well(g, bounds, 6.f);
    } else {
        g.setColour(artwork.colour(focused ? "pressed" : "card"));
        g.fillRoundedRectangle(bounds, lightRadius);
    }
}

void PresetBrowser::BrowserStyle::fillTextEditorBackground(Graphics& g, int, int, TextEditor& editor) {
    fillInputBackground(g, editor, 0.f);
}

void PresetBrowser::BrowserStyle::drawTextEditorOutline(Graphics& g, int width, int height, TextEditor& editor) {
    if (!editor.isEnabled()) return;
    g.setColour(editor.findColour(TextEditor::outlineColourId));
    g.drawRect(0, 0, width, height);
}

void PresetBrowser::BrowserStyle::drawButtonBackground(Graphics& g, Button& button, const Colour& base, bool over, bool down) {
    artwork.paintButtonBackground(g, button, base, over, down, false);
}

void PresetBrowser::BrowserStyle::drawDrawableButton(Graphics& g, DrawableButton& button, bool over, bool down) {
    LookAndFeel_V4::drawDrawableButton(g, button, over, down);
    if (button.hasKeyboardFocus(false)) {
        g.setColour(artwork.colour(artwork.theme.hasProperty("surfaceBase") ? "hover" : "pressed"));
        g.fillRoundedRectangle(button.getLocalBounds().toFloat().reduced(1.f), 4.f);
    }
}

void PresetBrowser::BrowserStyle::drawTableHeaderBackground(Graphics& g, TableHeaderComponent& columns) {
    g.fillAll(artwork.colour("sectionPlate", "chrome"));
    auto bounds = columns.getLocalBounds();
    g.setColour(artwork.colour("border").withAlpha(.65f));
    g.fillRect(bounds.removeFromBottom(1));
}

void PresetBrowser::BrowserStyle::drawTableHeaderColumn(Graphics& g, TableHeaderComponent&, const String& title,
        int, int width, int height, bool over, bool down, int flags) {
    const bool silver = artwork.theme.hasProperty("sectionPlate");
    const auto link = artwork.colour(silver ? "canvas" : "link");
    const bool ascending = (flags & TableHeaderComponent::sortedForwards) != 0;
    const bool sorted = ascending || (flags & TableHeaderComponent::sortedBackwards) != 0;
    if (over || down || sorted) {
        g.setColour(silver ? link.withAlpha(down ? .20f : over ? .12f : .06f)
                           : down ? artwork.colour("pressed") : over ? artwork.colour("hover") : link.withAlpha(.10f));
        g.fillRect(0, 0, width, height - 1);
    }
    g.setColour(artwork.colour("border"));
    g.fillRect(width - 1, 5, 1, height - 10);
    auto text = juce::Rectangle<int>(0, 0, width, height).reduced(10, 0);
    if (sorted) {
        const auto arrow = text.removeFromRight(9).toFloat().withSizeKeepingCentre(8.f, 5.f);
        const float tip = ascending ? arrow.getY() : arrow.getBottom();
        const float base = ascending ? arrow.getBottom() : arrow.getY();
        Path marker;
        marker.addTriangle(arrow.getX(), base, arrow.getCentreX(), tip, arrow.getRight(), base);
        g.setColour(link);
        g.fillPath(marker);
        text.removeFromRight(5);
    }
    g.setColour(silver || sorted ? link : artwork.colour("muted"));
    g.setFont(artwork.fonts->font(12, true));
    g.drawText(title, text, Justification::centredLeft, true);
}

PresetBrowser::PresetBrowser(PresetLibrary& source, PanelArtwork& style)
    : library(source), art(style), browserStyle(style), minimumWidths(minimumPresetColumnWidths(style)) {
    setTitle("Preset Library");
    setOpaque(true);
    setFocusContainerType(FocusContainerType::keyboardFocusContainer);

    search.setTitle("Search presets");
    search.setTooltip("Search by name, category, author, tag, or relative path");
    search.addKeyListener(this);
    search.onTextChange = [this] { confirmation.clear(); update(); };
    search.onReturnKey = [this] { loadRow(rows.getSelectedRow()); };
    search.onEscapeKey = [this] { keyPressed(KeyPress(KeyPress::escapeKey)); };
    typeFilter.setTitle("Filter by preset type");
    categoryFilter.setTitle("Filter by preset category");
    ratingFilter.setTitle("Filter by preset rating");
    tagFilter.setTitle("Filter by preset tag");
    typeFilter.addItem("All Types", all);
    addKinds(typeFilter);
    typeFilter.setSelectedId(all, dontSendNotification);
    typeFilter.onChange = [this] { confirmation.clear(); update(); };
    categoryFilter.onChange = [this] { pendingCategoryFilter.reset(); confirmation.clear(); update(); };
    ratingFilter.addItem("Any Rating", all);
    ratingFilter.addItem("Unrated", empty);
    for (int rating = 1; rating <= PresetLibrary::maxRating; ++rating) {
        const auto label = ratingName(rating) + (rating < PresetLibrary::maxRating ? String(" or more") : String{});
        ratingFilter.addItem(label, empty + rating);
    }
    ratingFilter.setSelectedId(all, dontSendNotification);
    ratingFilter.onChange = [this] { confirmation.clear(); update(); };
    tagFilter.onChange = [this] { pendingTagFilter.reset(); confirmation.clear(); update(); };
    rows.setTitle("Presets");
    rows.setModel(this);
    rows.setRowSelectedOnMouseDown(false);
    rows.setWantsKeyboardFocus(true);
    rows.setRowHeight(presetRowHeight);
    rows.addMouseListener(this, true);
    rows.getViewport()->setScrollBarsShown(true, true);
    auto columns = std::make_unique<TableHeaderComponent>();
    header = columns.get();
    header->setTitle("Preset columns");
    header->setSize(0, 26);
    header->setLookAndFeel(&browserStyle);
    header->setPopupMenuActive(false);
    const auto flags = TableHeaderComponent::visible | TableHeaderComponent::resizable | TableHeaderComponent::sortable;
    const StringArray titles{"Name", "Type", "Category", "Author", "Rating"};
    fittedWidths = minimumWidths;
    for (int i = 0; i < titles.size(); ++i)
        header->addColumn(titles[i], nameColumn + i, fittedWidths[i], minimumWidths[i], -1, flags);
    rows.setHeaderComponent(std::move(columns));
    header->addListener(this);
    header->setSortColumnId(nameColumn, true);
    count.setTitle("Search results");

    auto button = [this](TextButton& control, const String& label, const String& tooltip = {}) {
        control.setButtonText(label);
        control.setTitle(control.getButtonText());
        control.setTooltip(tooltip);
        control.setLookAndFeel(&browserStyle);
        control.setWantsKeyboardFocus(true);
    };
    button(add, "New", "Start a new preset in Routing");
    button(openFile, "Open File", "Choose a .vspst file from another folder");
    button(editInfo, "Edit Info", "Show preset info (F2 to edit)");
    button(editContent, "Edit Chain", "Open the selected preset in Edit Mode");
    button(load, "Load", "Load the selected preset (Enter)");
    button(save, "Save");
    button(cancel, "Cancel");
    button(saveCopy, "Save As", "Save the current chain as a new preset before switching");
    button(discard, "Discard", "Discard your changes and switch presets");
    button(showFilters, "Filters", "Show preset filters");
    button(clearFilters, "Clear Filters");
    add.onClick = [this] { if (onNew) onNew(); };
    openFile.onClick = [this] { choosePresetFile(); };
    editInfo.onClick = [this] { if (sidebarsFit()) startMetadataEdit(); else toggleSidePane(SidePane::info); };
    editContent.onClick = [this] {
        if (const auto* entry = entryAt(rows.getSelectedRow()); entry && onEditContent) onEditContent(fileFor(*entry));
    };
    load.onClick = [this] { loadRow(rows.getSelectedRow()); };
    save.onClick = [this] { saveForm(); };
    cancel.onClick = [this] { cancelForm(); };
    saveCopy.onClick = [this] { if (page == Page::switchReview) startNew(true); };
    discard.onClick = [this] { if (page == Page::switchReview && onSwitchAction) onSwitchAction(SwitchAction::discard); };
    showFilters.onClick = [this] { toggleSidePane(SidePane::filters); };
    clearFilters.onClick = [this] { clearFacetSelections(); confirmation.clear(); update(); };

    nameLabel.setText("Name", dontSendNotification);
    kindLabel.setText("Type", dontSendNotification);
    categoryLabel.setText("Category", dontSendNotification);
    authorLabel.setText("Author", dontSendNotification);
    commentsLabel.setText("Comments", dontSendNotification);
    tagsLabel.setText("Tags", dontSendNotification);
    ratingLabel.setText("Rating", dontSendNotification);
    filtersHeading.setText("Filters", dontSendNotification);
    filterTypeLabel.setText("Type", dontSendNotification);
    filterCategoryLabel.setText("Category", dontSendNotification);
    filterRatingLabel.setText("Rating", dontSendNotification);
    filterTagsLabel.setText("Tags", dontSendNotification);
    emptyInfo.setText("Select a preset", dontSendNotification);
    name.setTitle(nameLabel.getText());
    kind.setTitle(kindLabel.getText());
    category.setTitle(categoryLabel.getText());
    author.setTitle(authorLabel.getText());
    comments.setTitle(commentsLabel.getText());
    tagsEditor.setTitle(tagsLabel.getText());
    tagsEditor.setTooltip("Separate tags with commas or new lines");
    addKinds(kind);
    kind.onChange = [this] { formChanged(); };
    category.setEditableText(true);
    category.setTextWhenNothingSelected(uncategorized);
    category.setTooltip("Select a category or type a new one");
    category.onChange = [this] { formChanged(); };
    for (auto* box : {&typeFilter, &categoryFilter, &ratingFilter, &tagFilter, &kind, &category}) box->setLookAndFeel(&browserStyle);
    for (auto* editor : {&search, &name, &author}) {
        editor->setLookAndFeel(&browserStyle);
        editor->setMultiLine(false);
        editor->setIndents(10, 0);
        editor->setJustification(Justification::centredLeft);
        editor->setTabKeyUsedAsCharacter(false);
        if (editor != &search) {
            editor->onReturnKey = [this] { saveForm(); };
            editor->onEscapeKey = [this] { cancelForm(); };
            editor->onTextChange = [this] { formChanged(); };
        }
    }
    for (auto* editor : {&comments, &tagsEditor}) {
        editor->setLookAndFeel(&browserStyle);
        editor->setMultiLine(true);
        editor->setReturnKeyStartsNewLine(true);
        editor->setScrollbarsShown(true);
        editor->setIndents(10, 6);
        editor->setJustification(Justification::topLeft);
        editor->setTabKeyUsedAsCharacter(false);
        editor->onEscapeKey = [this] { cancelForm(); };
        editor->onTextChange = [this] { formChanged(); };
    }
    formViewport.setViewedComponent(&formFields, false);
    formViewport.setScrollBarsShown(true, false);
    formViewport.setScrollBarThickness(8);
    formViewport.setTitle("Preset info fields");
    int focusOrder = 0;
    for (auto* control : std::initializer_list<Component*>{&search, &showFilters, &editInfo, &add, &typeFilter, &categoryFilter, &ratingFilter,
             &tagFilter, &clearFilters, &rows, &openFile, &editContent, &load, &formViewport, &discard, &saveCopy, &cancel, &save}) {
        addChildComponent(*control);
        control->setExplicitFocusOrder(++focusOrder);
    }
    focusOrder = 0;
    for (auto* control : std::initializer_list<Component*>{&name, &kind, &category, &author}) {
        formFields.addAndMakeVisible(*control);
        control->setExplicitFocusOrder(++focusOrder);
    }
    for (int i = 0; i < (int) ratingButtons.size(); ++i) {
        const int value = i + 1;
        auto icon = std::make_unique<DrawableButton>(ratingName(value), DrawableButton::ImageFitted);
        icon->setTitle("Rate " + ratingName(value));
        icon->setWantsKeyboardFocus(true);
        icon->setExplicitFocusOrder(++focusOrder);
        icon->setLookAndFeel(&browserStyle);
        icon->setEdgeIndent(5);
        icon->onClick = [this, value] { formRating = formRating == value ? 0 : value; updateRatingButtons(); formChanged(); };
        formFields.addAndMakeVisible(*icon);
        ratingButtons[i] = std::move(icon);
    }
    for (auto* control : {&tagsEditor, &comments}) {
        formFields.addAndMakeVisible(*control);
        control->setExplicitFocusOrder(++focusOrder);
    }
    for (auto* label : {&nameLabel, &kindLabel, &categoryLabel, &authorLabel, &ratingLabel, &tagsLabel, &commentsLabel})
        formFields.addAndMakeVisible(*label);
    for (auto* label : {&heading, &count, &hint, &emptyInfo, &filtersHeading, &filterTypeLabel, &filterCategoryLabel,
                       &filterRatingLabel, &filterTagsLabel, &formMessage, &switchMessage})
        addChildComponent(*label);
    Desktop::getInstance().addFocusChangeListener(this);
    library.addChangeListener(this);
    setPage(Page::browse);
    update();
}

PresetBrowser::~PresetBrowser() {
    Desktop::getInstance().removeFocusChangeListener(this);
    rows.removeMouseListener(this);
    header->removeListener(this);
    header->setLookAndFeel(nullptr);
    search.removeKeyListener(this);
    library.removeChangeListener(this);
    rows.setModel(nullptr);
    for (auto* box : {&typeFilter, &categoryFilter, &ratingFilter, &tagFilter, &kind, &category}) box->setLookAndFeel(nullptr);
    for (auto* editor : {&search, &name, &author, &comments, &tagsEditor}) editor->setLookAndFeel(nullptr);
    for (auto& icon : ratingButtons) icon->setLookAndFeel(nullptr);
}

void PresetBrowser::applyTheme() {
    const auto ink = art.colour("ink"), muted = art.colour("muted"), link = art.colour("link");
    const bool dark = art.theme.hasProperty("surfaceBase");
    const auto outline = dark ? Colours::transparentBlack : art.colour("border");
    for (auto* label : {&heading, &filtersHeading}) {
        const bool silver = art.theme.hasProperty("sectionPlate");
        art.styleLabel(*label, label == &heading ? 21.f : 16.f, silver ? art.colour("canvas") : ink, true);
        label->setColour(Label::backgroundColourId, silver ? art.colour("sectionPlate") : Colours::transparentBlack);
    }
    art.styleLabel(count, 13, muted);
    art.styleLabel(hint, 14, muted);
    hint.setJustificationType(Justification::centred);
    art.styleLabel(emptyInfo, 13, muted);
    for (auto* label : {&nameLabel, &kindLabel, &categoryLabel, &authorLabel, &commentsLabel, &tagsLabel, &ratingLabel,
                       &filterTypeLabel, &filterCategoryLabel, &filterRatingLabel, &filterTagsLabel, &formMessage})
        art.styleLabel(*label, 13, muted);
    art.styleLabel(switchMessage, 14, ink);
    search.setTextToShowWhenEmpty("Search presets", muted);
    tagsEditor.setTextToShowWhenEmpty("Separate tags with commas", muted);
    for (auto* editor : {&search, &name, &author, &comments, &tagsEditor}) {
        editor->setFont(art.fonts->font(13));
        editor->setColour(TextEditor::textColourId, ink);
        editor->applyColourToAllText(ink);
        editor->setColour(TextEditor::backgroundColourId, dark ? Colours::transparentBlack : art.colour("card"));
        editor->setColour(TextEditor::outlineColourId, outline);
        editor->setColour(TextEditor::highlightColourId, link.withAlpha(.24f));
        editor->setColour(TextEditor::highlightedTextColourId, ink);
        editor->setColour(CaretComponent::caretColourId, ink);
    }
    browserStyle.setColour(PopupMenu::backgroundColourId, art.colour("card"));
    browserStyle.setColour(PopupMenu::textColourId, ink);
    browserStyle.setColour(PopupMenu::highlightedBackgroundColourId, art.colour("buttonActive", "accent"));
    browserStyle.setColour(PopupMenu::highlightedTextColourId, Colours::black);
    for (auto* box : {&typeFilter, &categoryFilter, &ratingFilter, &tagFilter, &kind, &category}) {
        box->setColour(ComboBox::backgroundColourId, Colours::transparentBlack);
        box->setColour(ComboBox::outlineColourId, outline);
        box->setColour(ComboBox::arrowColourId, muted);
        box->setColour(ComboBox::textColourId, ink);
    }
    for (auto* b : {&add, &openFile, &editInfo, &editContent, &load, &save, &cancel, &saveCopy, &discard, &showFilters, &clearFilters}) {
        const bool primary = b == &load || b == &save;
        b->setColour(TextButton::buttonColourId, primary ? art.colour("buttonActive", "accent") : art.colour("card"));
        const bool activeToggle = art.theme.hasProperty("buttonActive") && (b == &showFilters || b == &editInfo);
        b->setColour(TextButton::buttonOnColourId, art.colour(activeToggle ? "buttonActive" : "hover"));
        b->setColour(TextButton::textColourOffId, primary ? Colours::black : ink);
        b->setColour(TextButton::textColourOnId, activeToggle ? art.colour("canvas") : ink);
    }
    starOutline = starIcon(BinaryData::star_svg, BinaryData::star_svgSize, muted.interpolatedWith(art.colour("canvas"), .32f));
    starFilled = starIcon(BinaryData::starfilled_svg, BinaryData::starfilled_svgSize, link);
    for (auto& icon : ratingButtons) {
        icon->setColour(DrawableButton::backgroundColourId, Colours::transparentBlack);
        icon->setColour(DrawableButton::backgroundOnColourId, Colours::transparentBlack);
        icon->setImages(starOutline.get(), starFilled.get(), nullptr, nullptr, starFilled.get());
    }
    rows.setColour(ListBox::backgroundColourId, Colours::transparentBlack);
    for (auto* scrollbar : {&rows.getVerticalScrollBar(), &rows.getHorizontalScrollBar(), &formViewport.getVerticalScrollBar()})
        scrollbar->setColour(ScrollBar::thumbColourId, muted.withAlpha(.45f));
    updateFeedback();
    repaint();
    rows.repaint();
}

void PresetBrowser::opened() {
    sidePane = SidePane::none;
    if (!saving) setPage(Page::browse);
    actionError.clear();
    confirmation.clear();
    update(true);
    library.refresh();
}

void PresetBrowser::focusSearch() {
    if (isShowing() && search.isVisible()) search.grabKeyboardFocus();
}

void PresetBrowser::showError(const String& message) {
    actionError = message;
    updateFeedback();
}

void PresetBrowser::openNewPresetForm(const String& acceptedRoutingWarnings) {
    startNew();
    reviewedRouting = acceptedRoutingWarnings;
}

void PresetBrowser::endNewPresetForm() {
    if (page == Page::create) setPage(Page::browse);
}

void PresetBrowser::reviewSwitch(const String& currentName, const File& source, const File& target, bool canSave) {
    canSaveBeforeSwitch = canSave;
    switchSource = source;
    const auto from = currentName.isEmpty() ? String("The current effect chain") : currentName.quoted();
    auto message = from + " has unsaved changes. Choose what to do before ";
    if (target == File()) message += "starting a new preset.";
    else {
        const auto targetName = PresetLibrary::metadataForFile(target, index->folder).name;
        message += "loading " + (targetName.isNotEmpty() ? targetName : target.getFileNameWithoutExtension()).quoted() + ".";
    }
    if (!canSave) message += "\nUse Save As to keep a copy of the current chain.";
    switchMessage.setText(message, dontSendNotification);
    switchMessage.setTooltip(message);
    setPage(Page::switchReview);
}

void PresetBrowser::endSwitchReview() {
    if (page == Page::switchReview || page == Page::switchCopy) setPage(Page::browse);
}

void PresetBrowser::setCurrentFile(const File& loaded) {
    if (loaded != current) { current = loaded; update(true); }
}

void PresetBrowser::choosePresetFile() {
    if (page != Page::browse) return;
    const auto folder = current == File() ? index->folder : current.getParentDirectory();
    chooser = std::make_unique<FileChooser>("Load Preset", folder, "*.vspst", true, false, this);
    Component::SafePointer<PresetBrowser> safe(this);
    chooser->launchAsync(FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles,
                         [safe](const FileChooser& dialog) {
                             const auto file = dialog.getResult();
                             if (safe && safe->isShowing() && safe->isEnabled() && file != File() && safe->onLoad) safe->onLoad(file);
                         });
}

bool PresetBrowser::keyPressed(const KeyPress& key) {
    if (key == KeyPress::escapeKey) {
        if (page != Page::browse) cancelForm();
        else if (!sidebarsFit() && sidePane != SidePane::none) toggleSidePane(sidePane);
        else if (onClose) onClose();
        return true;
    }
    if (key == KeyPress::F2Key && page == Page::browse && entryAt(rows.getSelectedRow())) {
        startMetadataEdit();
        return true;
    }
    return false;
}

bool PresetBrowser::keyPressed(const KeyPress& key, Component*) {
    if (key != KeyPress::downKey || visible.empty() || page != Page::browse) return false;
    if (!sidebarsFit() && sidePane != SidePane::none) {
        sidePane = SidePane::none;
        resized();
    }
    if (rows.isShowing()) rows.grabKeyboardFocus();
    rows.scrollToEnsureRowIsOnscreen(rows.getSelectedRow());
    return true;
}

void PresetBrowser::mouseMove(const MouseEvent& event) {
    const auto p = event.getEventRelativeTo(&rows).getPosition();
    setHoveredRow(rows.getViewport()->getBounds().contains(p) ? rows.getRowContainingPosition(p.x, p.y) : -1);
}

void PresetBrowser::mouseExit(const MouseEvent&) { setHoveredRow(-1); }

void PresetBrowser::tableColumnsResized(TableHeaderComponent* columns) {
    columnsCustomized |= columnWidths() != fittedWidths;
    rows.setMinimumContentWidth(columns->getTotalWidth() + resizeGutter);
    rows.repaint();
}

void PresetBrowser::tableSortOrderChanged(TableHeaderComponent*) { update(); }

PresetBrowser::ColumnWidths PresetBrowser::columnWidths() const {
    ColumnWidths widths{};
    for (int i = 0; i < (int) widths.size(); ++i) widths[i] = header->getColumnWidth(nameColumn + i);
    return widths;
}

void PresetBrowser::setColumnWidths(const ColumnWidths& widths) {
    for (int i = 0; i < (int) widths.size(); ++i) header->setColumnWidth(nameColumn + i, widths[i]);
    rows.setMinimumContentWidth(header->getTotalWidth() + resizeGutter);
}

void PresetBrowser::fitColumnWidths() {
    if (columnsCustomized || rows.getWidth() == 0) return;
    const auto [name, type, category, author, rating] = minimumWidths;
    const int extra = jmax(0, rows.getWidth() - rows.getViewport()->getScrollBarThickness() - resizeGutter
                               - name - type - category - author - rating);
    const int typeExtra = jmin(20, extra * 5 / 100), categoryExtra = extra * 18 / 100, authorExtra = extra * 14 / 100;
    fittedWidths = {name + extra - typeExtra - categoryExtra - authorExtra, type + typeExtra,
                    category + categoryExtra, author + authorExtra, rating};
    setColumnWidths(fittedWidths);
}

void PresetBrowser::setHoveredRow(int row) {
    if (row == hoveredRow) return;
    const int previous = std::exchange(hoveredRow, row);
    if (previous >= 0) rows.repaintRow(previous);
    if (row >= 0) rows.repaintRow(row);
}

void PresetBrowser::paint(Graphics& g) {
    const bool dark = art.theme.hasProperty("surfaceBase");
    g.fillAll(art.colour(dark ? "panel" : "canvas"));
    art.surfaceCard(g, getLocalBounds().toFloat());
    for (const auto pane : {filtersPane, infoPane}) {
        if (pane.isEmpty()) continue;
        if (dark) art.card(g, pane.toFloat(), art.colour("panel"), art.colour("border"));
        else art.card(g, pane.toFloat(), art.colour("panel"), art.colour("edge"));
    }
    if (!table.isEmpty()) {
        if (dark) art.well(g, table.toFloat());
        else art.card(g, table.toFloat(), art.colour("card"), art.colour("edge"));
    }
}

void PresetBrowser::paintOverChildren(Graphics& g) {
    if (search.isVisible() && search.hasKeyboardFocus(false) && search.getTotalNumChars() == 0) {
        g.setColour(art.colour("muted"));
        g.setFont(art.fonts->font(13));
        g.drawText("Search presets", search.getBounds().withTrimmedLeft(15), Justification::centredLeft);
    }
}

void PresetBrowser::resized() {
    const bool shortWindow = getHeight() < 270;
    auto area = getLocalBounds().reduced(getWidth() < 480 ? 11 : 16, shortWindow ? 7 : 12);
    table = filtersPane = infoPane = {};
    if (!isBrowserPage()) {
        const bool reviewing = page == Page::switchReview;
        area = area.withSizeKeepingCentre(jmin(580, area.getWidth()), jmin(reviewing ? 250 : 410, area.getHeight()));
        if (!reviewing) layoutForm(area, shortWindow);
        else {
            heading.setBounds(area.removeFromTop(shortWindow ? 28 : 34));
            area.removeFromTop(shortWindow ? 5 : 9);
            auto footer = area.removeFromBottom(31);
            const int buttonWidth = jlimit(0, 100, (footer.getWidth() - 18) / 4);
            for (auto* action : {&save, &cancel, &saveCopy, &discard}) {
                action->setBounds(footer.removeFromRight(buttonWidth));
                footer.removeFromRight(6);
            }
            switchMessage.setBounds(area.removeFromTop(jmin(72, area.getHeight() / 2)));
            formMessage.setBounds(area);
        }
        updateVisibility();
        return;
    }

    if (sidebarsFit()) {
        filtersPane = area.removeFromLeft(jlimit(156, 208, getWidth() * 16 / 100));
        area.removeFromLeft(10);
        infoPane = area.removeFromRight(jlimit(218, 285, getWidth() * 23 / 100));
        area.removeFromRight(10);
    }
    auto toolbar = area.removeFromTop(shortWindow ? 27 : 32);
    add.setBounds(toolbar.removeFromRight(66));
    toolbar.removeFromRight(6);
    if (!sidebarsFit()) {
        editInfo.setBounds(toolbar.removeFromRight(82));
        toolbar.removeFromRight(6);
        showFilters.setBounds(toolbar.removeFromRight(68));
        toolbar.removeFromRight(6);
    }
    search.setBounds(toolbar);
    area.removeFromTop(8);

    if (!sidebarsFit() && sidePane == SidePane::filters) filtersPane = area;
    else if (!sidebarsFit() && sidePane == SidePane::info) infoPane = area;
    else {
        auto actions = area.removeFromBottom(31);
        const bool narrow = actions.getWidth() < 520;
        load.setBounds(actions.removeFromRight(narrow ? 56 : 72));
        actions.removeFromRight(6);
        editContent.setBounds(actions.removeFromRight(narrow ? 76 : 92));
        actions.removeFromRight(narrow ? 6 : 12);
        openFile.setBounds(actions.removeFromRight(narrow ? 72 : 95));
        count.setBounds(actions.withTrimmedRight(6));
        area.removeFromBottom(6);
        table = area;
        area.reduce(3, 2);
        rows.setBounds(area);
        fitColumnWidths();
        hint.setBounds(area.withTrimmedTop(header->getHeight()).reduced(8, 0));
    }
    if (!filtersPane.isEmpty()) layoutFilters(filtersPane.reduced(11, 10));
    if (!infoPane.isEmpty()) layoutForm(infoPane.reduced(12, 10), shortWindow);
    updateVisibility();
}

void PresetBrowser::layoutFilters(juce::Rectangle<int> area) {
    filtersHeading.setBounds(area.removeFromTop(24));
    area.removeFromTop(8);
    const int fieldHeight = area.getHeight() < 240 ? 25 : 30;
    const int gap = area.getHeight() < 240 ? 6 : 12;
    const auto place = [](juce::Rectangle<int> rect, Label& label, ComboBox& control) {
        label.setBounds(rect.removeFromTop(17));
        control.setBounds(rect);
    };
    const auto pair = [&](Label& leftLabel, ComboBox& left, Label& rightLabel, ComboBox& right) {
        auto line = area.removeFromTop(17 + fieldHeight);
        if (area.getWidth() >= 290) {
            place(line.removeFromLeft((line.getWidth() - 10) / 2), leftLabel, left);
            place(line.withTrimmedLeft(10), rightLabel, right);
        } else {
            place(line, leftLabel, left);
            area.removeFromTop(gap);
            place(area.removeFromTop(17 + fieldHeight), rightLabel, right);
        }
        area.removeFromTop(gap);
    };
    pair(filterTypeLabel, typeFilter, filterCategoryLabel, categoryFilter);
    pair(filterRatingLabel, ratingFilter, filterTagsLabel, tagFilter);
    clearFilters.setBounds(area.removeFromTop(29).withWidth(jmin(110, area.getWidth())));
}

void PresetBrowser::layoutForm(juce::Rectangle<int> area, bool compact) {
    heading.setBounds(area.removeFromTop(compact ? 26 : 32));
    area.removeFromTop(5);
    auto footer = area.removeFromBottom(31);
    save.setBounds(footer.removeFromRight(80));
    footer.removeFromRight(6);
    cancel.setBounds(footer.removeFromRight(72));
    area.removeFromBottom(5);
    formMessage.setBounds(area.removeFromBottom(compact ? 20 : 35));
    emptyInfo.setBounds(area.withHeight(23));
    formViewport.setBounds(area);

    const int labelHeight = 17, fieldHeight = compact ? 25 : 31, gap = compact ? 6 : 10;
    const auto positionFields = [&](int width) {
        juce::Rectangle<int> inner(0, 0, width, 1024);
        const auto field = [labelHeight](juce::Rectangle<int> rect, Label& label, Component& editor) {
            label.setBounds(rect.removeFromTop(labelHeight));
            editor.setBounds(rect);
        };
        const auto place = [&](Label& label, Component& editor, int height) {
            field(inner.removeFromTop(labelHeight + height), label, editor);
            inner.removeFromTop(gap);
        };
        const auto rating = [&](juce::Rectangle<int> rect) {
            ratingLabel.setBounds(rect.removeFromTop(labelHeight));
            const int buttonWidth = jmin(28, rect.getWidth() / PresetLibrary::maxRating);
            for (auto& icon : ratingButtons) icon->setBounds(rect.removeFromLeft(buttonWidth));
        };

        if (width >= 440) {
            auto first = inner.removeFromTop(labelHeight + fieldHeight);
            const auto type = first.removeFromRight((width - 12) / 3);
            field(first.withTrimmedRight(12), nameLabel, name);
            field(type, kindLabel, kind);
            inner.removeFromTop(gap);
            auto second = inner.removeFromTop(labelHeight + fieldHeight);
            const auto right = second.removeFromRight((width - 12) / 2);
            field(second.withTrimmedRight(12), categoryLabel, category);
            field(right, authorLabel, author);
            inner.removeFromTop(gap);
            auto third = inner.removeFromTop(labelHeight + 51);
            rating(third.removeFromLeft(154).withHeight(labelHeight + fieldHeight));
            field(third, tagsLabel, tagsEditor);
            inner.removeFromTop(gap);
        } else {
            place(nameLabel, name, fieldHeight);
            place(kindLabel, kind, fieldHeight);
            place(categoryLabel, category, fieldHeight);
            place(authorLabel, author, fieldHeight);
            rating(inner.removeFromTop(labelHeight + fieldHeight));
            inner.removeFromTop(gap);
            place(tagsLabel, tagsEditor, 51);
        }
        place(commentsLabel, comments, 75);
        return inner.getY() - gap;
    };
    int width = area.getWidth();
    int height = positionFields(width);
    if (height > area.getHeight()) {
        width = jmax(0, width - formViewport.getScrollBarThickness());
        height = positionFields(width);
    }
    formFields.setSize(width, height);
}

void PresetBrowser::globalFocusChanged(Component* focused) {
    if (const int selected = rows.getSelectedRow(); selected >= 0) rows.repaintRow(selected);
    if (focused == nullptr || !formFields.isParentOf(focused) || !formViewport.isVisible()) return;
    const auto bounds = formFields.getLocalArea(focused, focused->getLocalBounds());
    const int top = formViewport.getViewPositionY();
    if (bounds.getY() < top) formViewport.setViewPosition(0, bounds.getY());
    else if (bounds.getBottom() > top + formViewport.getHeight())
        formViewport.setViewPosition(0, bounds.getBottom() - formViewport.getHeight());
}

void PresetBrowser::updateVisibility() {
    const bool browser = isBrowserPage();
    const bool browsing = page == Page::browse;
    const bool reviewing = page == Page::switchReview;
    const bool listVisible = browser && !table.isEmpty();
    const bool hasError = index && index->error.isNotEmpty();
    const bool infoVisible = browser && !infoPane.isEmpty();
    const bool formVisible = infoVisible ? editing.has_value() : !browser && !reviewing;
    const bool filtersVisible = browser && !filtersPane.isEmpty();
    for (auto* control : std::initializer_list<Component*>{&typeFilter, &categoryFilter, &ratingFilter, &tagFilter, &clearFilters,
             &filtersHeading, &filterTypeLabel, &filterCategoryLabel, &filterRatingLabel, &filterTagsLabel})
        control->setVisible(filtersVisible);
    for (auto* control : std::initializer_list<Component*>{&count, &openFile, &editContent, &load})
        control->setVisible(listVisible);
    rows.setVisible(listVisible && !hasError);
    hint.setVisible(listVisible && (hasError || visible.empty()));
    search.setVisible(browser);
    add.setVisible(browser);
    showFilters.setVisible(browser && !sidebarsFit());
    editInfo.setVisible(browser && !sidebarsFit());
    heading.setVisible(infoVisible || !browser);
    formViewport.setVisible(formVisible);
    emptyInfo.setVisible(infoVisible && !formVisible);
    for (auto* action : {&save, &cancel}) action->setVisible(formVisible || reviewing);
    formMessage.setVisible((formVisible || reviewing) && formMessage.getText().isNotEmpty());
    for (auto* control : std::initializer_list<Component*>{&saveCopy, &discard, &switchMessage}) control->setVisible(reviewing);
    for (auto* control : std::initializer_list<Component*>{&search, &rows, &openFile, &showFilters, &typeFilter,
             &categoryFilter, &ratingFilter, &tagFilter}) control->setEnabled(browsing);
    formFields.setEnabled(!saving);
    save.setEnabled(!saving && !browsing && (!reviewing || canSaveBeforeSwitch));
    cancel.setEnabled(!saving && !browsing);
    const bool selected = entryAt(rows.getSelectedRow()) != nullptr && !hasError;
    editInfo.setEnabled(browsing && (selected || sidePane == SidePane::info));
    editContent.setEnabled(browsing && selected && (bool) onEditContent);
    load.setEnabled(browsing && selected);
    showFilters.setToggleState(sidePane == SidePane::filters, dontSendNotification);
    editInfo.setToggleState(sidePane == SidePane::info, dontSendNotification);
}

void PresetBrowser::setPage(Page next) {
    page = next;
    if (next == Page::browse) {
        editing.reset();
        syncSelectedInfo();
    }
    heading.setText(next == Page::switchReview ? "Unsaved Changes" : next == Page::create ? "New Preset"
        : next == Page::switchCopy ? "Save Preset As" : "Preset Info", dontSendNotification);
    actionError.clear();
    reviewedRouting.clear();
    resized();
    updateFeedback();
    if (!isShowing()) return;
    if (next == Page::switchReview) cancel.grabKeyboardFocus();
    else if (!isBrowserPage()) {
        name.grabKeyboardFocus();
        name.selectAll();
    }
}

void PresetBrowser::toggleSidePane(SidePane pane) {
    if (page != Page::browse) return;
    sidePane = sidePane == pane ? SidePane::none : pane;
    resized();
    if (!isShowing()) return;
    if (sidePane == SidePane::filters) typeFilter.grabKeyboardFocus();
    else if (sidePane == SidePane::info && editing) name.grabKeyboardFocus();
    else rows.grabKeyboardFocus();
}

void PresetBrowser::startNew(bool savingCopy) {
    formTarget = index->folder;
    const auto selectedCategory = filteredCategory();
    if (selectedCategory.isNotEmpty()) {
        for (const auto& entry : index->entries) {
            const auto folder = topFolder(entry.relativePath);
            if (folder.equalsIgnoreCase(selectedCategory)) { formTarget = index->folder.getChildFile(folder); break; }
        }
    }
    const auto source = savingCopy ? switchSource : current;
    const auto base = source == File() ? String("Untitled Preset") : source.getFileNameWithoutExtension();
    Metadata info;
    if (savingCopy) {
        info = PresetLibrary::metadataForFile(source, index->folder);
        if (source == File()) info.kind = newPresetKind;
    } else {
        info.category = selectedCategory;
        const int selectedType = typeFilter.getSelectedId();
        info.kind = selectedType == all ? newPresetKind : static_cast<Kind>(selectedType - empty);
    }
    info.name = formTarget.getNonexistentChildFile(base, ".vspst", false).getFileNameWithoutExtension();
    fillForm(info);
    setPage(savingCopy ? Page::switchCopy : Page::create);
}

void PresetBrowser::syncSelectedInfo() {
    if (page != Page::browse) return;
    const auto* entry = entryAt(rows.getSelectedRow());
    if (!entry) { editing.reset(); return; }
    const auto file = fileFor(*entry);
    if (editing && *editing == *entry && formTarget == file) return;
    editing = *entry;
    formTarget = file;
    fillForm(entry->metadata);
}

void PresetBrowser::startMetadataEdit(bool focusName) {
    if (page != Page::browse || !editing) return;
    sidePane = SidePane::info;
    setPage(Page::metadata);
    if (focusName && isShowing()) {
        name.grabKeyboardFocus();
        name.selectAll();
    }
}

void PresetBrowser::fillForm(const Metadata& data) {
    name.setText(data.name, false);
    category.setText(data.category, dontSendNotification);
    author.setText(data.author, false);
    comments.setText(data.comments, false);
    tagsEditor.setText(data.tags.joinIntoString(", "), false);
    kind.setSelectedId(kindId(data.kind), dontSendNotification);
    formRating = data.rating;
    updateRatingButtons();
    formViewport.setViewPosition(0, 0);
}

PresetBrowser::Metadata PresetBrowser::formData() const {
    return {name.getText().trim(), category.getSelectedId() == empty ? String{} : category.getText().trim(), author.getText().trim(),
            static_cast<Kind>(kind.getSelectedId() - empty), comments.getText(), formRating,
            PresetLibrary::parseTags(tagsEditor.getText())};
}

void PresetBrowser::formChanged() {
    if (page == Page::browse && editing && !(formData() == editing->metadata)) startMetadataEdit(false);
}

void PresetBrowser::updateRatingButtons() {
    ratingLabel.setTooltip(ratingName(formRating));
    for (int i = 0; i < (int) ratingButtons.size(); ++i) {
        auto& icon = *ratingButtons[i];
        const int value = i + 1;
        icon.setToggleState(formRating >= value, dontSendNotification);
        icon.setTooltip(formRating == value ? "Clear rating" : "Rate " + ratingName(value));
    }
}

void PresetBrowser::cancelForm() {
    if (saving) return;
    if (page == Page::browse) { keyPressed(KeyPress(KeyPress::escapeKey)); return; }
    if (page == Page::switchCopy) { setPage(Page::switchReview); return; }
    if (page == Page::create) { setPage(Page::browse); if (onClose) onClose(); return; }
    if (page == Page::switchReview && onSwitchAction) onSwitchAction(SwitchAction::cancel);
    const bool wasEditing = page == Page::metadata;
    setPage(Page::browse);
    if (isShowing()) {
        if (wasEditing && !sidebarsFit()) name.grabKeyboardFocus();
        else (wasEditing ? static_cast<Component&>(rows) : static_cast<Component&>(search)).grabKeyboardFocus();
    }
}

void PresetBrowser::saveForm() {
    if (saving || page == Page::browse) return;
    if (page == Page::switchReview) {
        if (canSaveBeforeSwitch && onSwitchAction) onSwitchAction(SwitchAction::save);
        return;
    }
    const bool savingCopy = page == Page::switchCopy;
    const bool creating = page == Page::create || savingCopy;
    const auto data = formData();
    if (data.name.isEmpty() || (creating && !validFileName(data.name))) {
        actionError = "Enter a valid preset name.";
        updateFeedback();
        return;
    }
    if (creating) {
        const auto file = formTarget.getChildFile(data.name + ".vspst");
        if (!onCreate) return;
        const auto result = onCreate(file, data, reviewedRouting);
        if (result.failed()) { actionError = result.getErrorMessage(); updateFeedback(); return; }
        current = file;
        saved(file, data);
        library.refresh();
        if (savingCopy) {
            if (onSwitchAction) onSwitchAction(SwitchAction::copied);
        } else if (onClose) onClose();
        return;
    }

    setSaving(true);
    Component::SafePointer<PresetBrowser> safe(this);
    library.saveMetadata(formTarget, *editing, data, [safe, file = formTarget, data](Result result) {
        if (!safe) return;
        safe->setSaving(false);
        if (result.failed()) {
            safe->actionError = result.getErrorMessage();
            safe->updateFeedback();
            return;
        }
        if (safe->onMetadataSaved) safe->onMetadataSaved(file, data.name);
        safe->saved(file, data);
    });
}

void PresetBrowser::setSaving(bool active) {
    saving = active;
    actionError.clear();
    updateFeedback();
}

void PresetBrowser::saved(const File& file, const PresetLibrary::Metadata& data) {
    confirmation = page == Page::metadata ? "Preset info saved" : "Preset created";
    if (page != Page::metadata) sidePane = SidePane::none;
    if (file.isAChildOf(index->folder)) {
        const Entry savedEntry{file.getRelativePathFrom(index->folder), data};
        if (!matches(savedEntry)) {
            search.setText({}, false);
            clearFacetSelections();
        }
        pendingSelection = file;
    }
    setPage(Page::browse);
    update();
    if (isShowing()) {
        if (sidebarsFit() || sidePane == SidePane::none) rows.grabKeyboardFocus();
        else name.grabKeyboardFocus();
    }
}

void PresetBrowser::changeListenerCallback(ChangeBroadcaster*) { update(); }

String PresetBrowser::filteredCategory() const { return selectedFacet(categoryFilter, categories); }

std::optional<String> PresetBrowser::categoryFilterValue() const {
    return facetValue(categoryFilter, categories, pendingCategoryFilter);
}

std::optional<String> PresetBrowser::tagFilterValue() const {
    return facetValue(tagFilter, tags, pendingTagFilter);
}

void PresetBrowser::rebuildFacets(bool folderChanged) {
    pendingCategoryFilter = folderChanged ? std::nullopt : categoryFilterValue();
    pendingTagFilter = folderChanged ? std::nullopt : tagFilterValue();
    categories.clear();
    tags.clear();
    bool hasUncategorized = false, hasUntagged = false;
    for (const auto& entry : index->entries) {
        const auto& categoryName = entry.metadata.category;
        if (categoryName.isEmpty()) hasUncategorized = true;
        else categories.addIfNotAlreadyThere(categoryName, true);
        hasUntagged |= entry.metadata.tags.isEmpty();
        for (const auto& tag : entry.metadata.tags) tags.addIfNotAlreadyThere(tag, true);
    }
    setFacetOptions(categoryFilter, categories, hasUncategorized, "All Categories", uncategorized);
    setFacetOptions(tagFilter, tags, hasUntagged, "All Tags", "Untagged");

    // Refresh choices independently of the search filters, preserving an open draft.
    const auto draft = category.getSelectedId() == empty ? String{} : category.getText();
    category.clear(dontSendNotification);
    category.addItem(categories.contains(uncategorized, true) ? "Uncategorized (none)" : uncategorized, empty);
    for (int i = 0; i < categories.size(); ++i) category.addItem(categories[i], firstFacet + i);
    category.setText(draft, dontSendNotification);
}

void PresetBrowser::clearFacetSelections() {
    pendingCategoryFilter.reset();
    pendingTagFilter.reset();
    for (auto* filter : {&typeFilter, &categoryFilter, &ratingFilter, &tagFilter}) filter->setSelectedId(all, dontSendNotification);
}

bool PresetBrowser::matches(const Entry& entry) const {
    const auto& data = entry.metadata;
    const int type = typeFilter.getSelectedId(), group = categoryFilter.getSelectedId();
    if (type != all && type != kindId(data.kind)) return false;
    if (group != all && !data.category.equalsIgnoreCase(filteredCategory())) return false;
    const int rating = ratingFilter.getSelectedId(), tag = tagFilter.getSelectedId();
    if (rating == empty && data.rating != 0) return false;
    if (rating > empty && data.rating < rating - empty) return false;
    if (tag == empty && !data.tags.isEmpty()) return false;
    if (tag > empty && !data.tags.contains(selectedFacet(tagFilter, tags), true)) return false;
    const auto term = search.getText().trim();
    return term.isEmpty() || data.name.containsIgnoreCase(term) || data.category.containsIgnoreCase(term)
        || data.author.containsIgnoreCase(term) || entry.relativePath.dropLastCharacters(6).containsIgnoreCase(term.replaceCharacter('/', '\\'))
        || std::any_of(data.tags.begin(), data.tags.end(), [&](const auto& label) { return label.containsIgnoreCase(term); });
}

void PresetBrowser::update(bool selectCurrent) {
    const auto next = library.snapshot();
    const bool folderChanged = !index || index->folder != next->folder;
    if (pendingBrowsePosition && pendingBrowsePosition->folder != next->folder) pendingBrowsePosition.reset();
    if (!pendingBrowsePosition && index != next && !folderChanged && !selectCurrent)
        pendingBrowsePosition = browsePosition();
    const auto browse = next->ready && next->error.isEmpty() ? std::exchange(pendingBrowsePosition, std::nullopt) : std::nullopt;
    const int oldRow = rows.getSelectedRow();
    const auto oldSelection = entryAt(oldRow);
    const auto selected = browse ? browse->selectedPath : oldSelection ? oldSelection->relativePath : String{};
    visible.clear();
    if (index != next) {
        index = next;
        rebuildFacets(folderChanged);
        if (folderChanged) {
            clearFacetSelections();
            pendingSelection = File{};
            confirmation.clear();
            actionError.clear();
            if (page != Page::browse && !saving) cancelForm();
        }
    }
    const bool ready = index->ready && index->error.isEmpty();
    restoreFacet(categoryFilter, categories, pendingCategoryFilter, ready);
    restoreFacet(tagFilter, tags, pendingTagFilter, ready);
    hoveredRow = -1;
    int keepRow = -1, currentRow = -1, pendingRow = -1, topRow = -1;
    const auto relativeToLibrary = [this](const File& file) {
        return file != File() && file.isAChildOf(index->folder) ? file.getRelativePathFrom(index->folder) : String{};
    };
    const auto currentPath = relativeToLibrary(current), pendingPath = relativeToLibrary(pendingSelection);
    for (const auto& entry : index->entries)
        if (matches(entry)) visible.push_back(&entry);
    const int column = header->getSortColumnId();
    const bool ascending = header->isSortedForwards();
    // The index is already in natural name/path order, so ties retain that order.
    if (column != nameColumn || !ascending)
        std::stable_sort(visible.begin(), visible.end(), [column, ascending](const Entry* a, const Entry* b) {
            const int order = columnText(a->metadata, column).compareNatural(columnText(b->metadata, column));
            return ascending ? order < 0 : order > 0;
        });
    for (int row = 0; row < (int) visible.size(); ++row) {
        const auto& path = visible[(size_t) row]->relativePath;
        if (path.equalsIgnoreCase(selected)) keepRow = row;
        if (path.equalsIgnoreCase(currentPath)) currentRow = row;
        if (path.equalsIgnoreCase(pendingPath)) pendingRow = row;
        if (browse && path.equalsIgnoreCase(browse->topPath)) topRow = row;
    }
    rows.updateContent();
    int preferred = selectCurrent || folderChanged || keepRow < 0 ? currentRow : keepRow;
    if (pendingRow >= 0) {
        preferred = pendingRow;
        pendingSelection = File{};
    }
    const bool restoreScroll = browse && pendingRow < 0;
    if (restoreScroll) {
        auto scroll = browse->scroll;
        const auto rowHeight = rows.getRowHeight();
        if (topRow >= 0) scroll.y = topRow * rowHeight + scroll.y % rowHeight;
        rows.getViewport()->setViewPosition(scroll);
        preferred = keepRow >= 0 ? keepRow : rows.getViewport()->getViewPositionY() / rowHeight;
    }
    if (visible.empty()) rows.deselectAllRows();
    else rows.selectRow(jmax(0, preferred), restoreScroll || (preferred == oldRow && !selectCurrent && !folderChanged && pendingRow < 0));
    selectedRowsChanged(rows.getSelectedRow());
    rows.repaint();
    repaint();
}

void PresetBrowser::updateFeedback() {
    if (!index) return;
    const bool browsing = page == Page::browse;
    const auto errorInk = art.theme.hasProperty("surfaceBase") ? art.colour("danger").interpolatedWith(art.colour("ink"), .6f) : art.colour("danger");
    const bool showActionError = browsing && actionError.isNotEmpty();
    auto text = confirmation.isNotEmpty() ? confirmation : String(getNumRows()) + (getNumRows() == 1 ? " preset" : " presets");
    if (!index->ready && confirmation.isEmpty()) text.clear();
    count.setText(showActionError ? actionError : text, dontSendNotification);
    count.setTooltip(showActionError ? actionError : String{});
    count.setColour(Label::textColourId, showActionError ? errorInk : art.colour("muted"));
    add.setEnabled(browsing && index->ready && index->error.isEmpty());
    clearFilters.setEnabled(browsing && (typeFilter.getSelectedId() != all || categoryFilter.getSelectedId() != all
        || ratingFilter.getSelectedId() != all || tagFilter.getSelectedId() != all));
    const auto& error = index->error;
    hint.setColour(Label::textColourId, error.isEmpty() ? art.colour("muted") : errorInk);
    hint.setText(error.isNotEmpty() ? error : !index->ready ? String::fromUTF8(u8"Finding presets…") : index->entries.empty()
                 ? "No presets in this folder yet" : "No matching presets", dontSendNotification);
    const auto savedInfo = browsing && confirmation == "Preset info saved" && !sidebarsFit() && sidePane == SidePane::info;
    formMessage.setText(saving ? String::fromUTF8(u8"Saving…") : savedInfo ? confirmation : actionError, dontSendNotification);
    formMessage.setTooltip(actionError);
    formMessage.setColour(Label::textColourId, actionError.isEmpty() ? art.colour("muted") : errorInk);
    updateVisibility();
}

const PresetBrowser::Entry* PresetBrowser::entryAt(int row) const {
    return isPositiveAndBelow(row, (int) visible.size()) ? visible[(size_t) row] : nullptr;
}

std::optional<PresetBrowser::BrowsePosition> PresetBrowser::browsePosition() const {
    if (pendingBrowsePosition) return pendingBrowsePosition;
    if (!index || !index->ready || index->error.isNotEmpty()) return {};
    const auto scroll = rows.getViewport()->getViewPosition();
    const auto* selected = entryAt(rows.getSelectedRow());
    const auto* top = scroll.y > 0 ? entryAt(scroll.y / rows.getRowHeight()) : nullptr;
    return BrowsePosition{index->folder, selected ? selected->relativePath : String{}, top ? top->relativePath : String{}, scroll};
}

File PresetBrowser::fileFor(const Entry& entry) const { return index->folder.getChildFile(entry.relativePath); }

int PresetBrowser::getNumRows() { return (int) visible.size(); }

String PresetBrowser::getNameForRow(int row) {
    const auto* entry = entryAt(row);
    if (!entry) return {};
    const auto& data = entry->metadata;
    auto label = data.name;
    if (data.kind != Kind::unspecified) label += ", " + kindName(data.kind);
    if (data.category.isNotEmpty()) label += ", " + data.category;
    if (data.author.isNotEmpty()) label += ", " + data.author;
    if (data.rating > 0) label += ", " + ratingName(data.rating);
    if (fileFor(*entry) == current) label += ", current";
    return label;
}

String PresetBrowser::getTooltipForRow(int row) {
    if (const auto* entry = entryAt(row)) return getNameForRow(row) + "\n" + fileFor(*entry).getFullPathName();
    return {};
}

void PresetBrowser::paintListBoxItem(int row, Graphics& g, int width, int height, bool selected) {
    const auto* entry = entryAt(row);
    if (!entry) return;
    const auto& data = entry->metadata;
    const auto link = art.colour("link"), ink = art.colour("ink"), muted = art.colour("muted");
    const juce::Rectangle<int> line(0, 0, width, height);
    const auto highlight = line.reduced(2, 1).toFloat();
    if (selected || row == hoveredRow) {
        const auto fill = selected ? link.withAlpha(rows.hasKeyboardFocus(true) ? .24f : .18f) : art.colour("hover").withAlpha(.6f);
        g.setColour(fill);
        g.fillRoundedRectangle(highlight, 5.f);
    } else if (row + 1 < getNumRows()) {
        g.setColour(art.colour("border").withAlpha(.35f));
        g.fillRect(line.reduced(11, 0).removeFromBottom(1));
    }

    for (int i = 0; i < header->getNumColumns(true); ++i) {
        auto cell = header->getColumnPosition(i).withHeight(height).reduced(rowInset, 0);
        if (!g.clipRegionIntersects(cell)) continue;
        const int column = header->getColumnIdOfIndex(i, true);
        if (column == ratingColumn) {
            constexpr int iconSize = 14, step = 17, count = PresetLibrary::maxRating;
            const int x = cell.getCentreX() - (iconSize + step * (count - 1)) / 2;
            const int y = cell.getCentreY() - iconSize / 2;
            for (int i = 0; i < count; ++i)
                if (const auto* star = i < data.rating ? starFilled.get() : starOutline.get())
                    star->drawWithin(g, juce::Rectangle<float>((float) (x + i * step), (float) y, (float) iconSize, (float) iconSize),
                                     RectanglePlacement::centred, i < data.rating ? 1.f : .60f);
            continue;
        }
        if (column == nameColumn && fileFor(*entry) == current) {
            g.setFont(art.fonts->font(12));
            g.setColour(link);
            g.drawText("Current", cell.removeFromRight(48), Justification::centredRight);
            cell.removeFromRight(6);
        }
        g.setFont(rowFont(art, column));
        g.setColour(column == nameColumn ? ink : muted);
        g.drawText(columnText(data, column), cell, Justification::centredLeft, true);
    }
}

void PresetBrowser::selectedRowsChanged(int) {
    syncSelectedInfo();
    updateFeedback();
}

void PresetBrowser::loadRow(int row) {
    if (page == Page::browse && index->error.isEmpty() && onLoad)
        if (const auto* entry = entryAt(row)) onLoad(fileFor(*entry));
}

void PresetBrowser::listBoxItemDoubleClicked(int row, const MouseEvent& event) {
    if (!event.mods.isPopupMenu()) loadRow(row);
}

void PresetBrowser::returnKeyPressed(int row) { loadRow(row); }

PresetBrowserWindow::PresetBrowserWindow(PresetBrowser& content, PanelArtwork& style)
    : DocumentWindow("RigLoom Presets", style.colour("chrome"), closeButton | maximiseButton, false),
      browser(content), art(style), layoutFile(rigLoomDataFolder().getChildFile("preset-layout.json")) {
    setUsingNativeTitleBar(true);
    setContentNonOwned(&browser, false);
    setResizable(true, false);
}

PresetBrowserWindow::~PresetBrowserWindow() {
    dismiss(false);
    clearContentComponent();
}

bool PresetBrowserWindow::showFor(Component& owner, bool activate) {
    auto* peer = owner.getPeer();
    if (!peer || !owner.isShowing()) return false;
    const auto anchor = static_cast<HWND>(peer->getNativeHandle());
    const auto root = GetAncestor(anchor, GA_ROOT);
    if (!root || !IsWindowVisible(anchor) || IsIconic(root)) return false;
    if (isVisible()) {
        if (activate) toFront(true);
        return true;
    }

    const auto layout = readLayout();
    const auto preferredSize = layout.size;
    const auto ownerBounds = owner.getScreenBounds();
    const auto& displays = Desktop::getInstance().getDisplays();
    const auto savedBounds = juce::Rectangle<int>(preferredSize.x, preferredSize.y).withPosition(layout.position.value_or(Point<int>{}));
    const auto* savedDisplay = layout.position ? displays.getDisplayForRect(savedBounds) : nullptr;
    const bool restorePosition = savedDisplay && savedDisplay->userArea.intersects(savedBounds);
    const auto* display = restorePosition ? savedDisplay : displays.getDisplayForRect(ownerBounds);
    const auto work = display ? display->userArea.reduced(restorePosition ? 0 : 12) : juce::Rectangle<int>(1024, 720);
    const auto boundsForSize = [&](int width, int height) {
        return restorePosition ? savedBounds.withSize(width, height) : ownerBounds.withSizeKeepingCentre(width, height);
    };
    setBounds(boundsForSize(preferredSize.x, preferredSize.y).constrainedWithin(work));
    addToDesktop();
    const auto window = static_cast<HWND>(getWindowHandle());
    SetWindowLongPtrW(window, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(root));
    if (GetWindow(window, GW_OWNER) != root) {
        removeFromDesktop();
        return false;
    }
    if (const auto target = GetAncestor(anchor, GA_PARENT)) {
        transportKeys = std::make_unique<EditorTransportKeys>();
        transportKeys->bind(window, target);
    }
    // Ownership keeps the window grouped with RigLoom. Use the normal Windows caption buttons.
    SetWindowLongPtrW(window, GWL_EXSTYLE, GetWindowLongPtrW(window, GWL_EXSTYLE) & ~WS_EX_TOOLWINDOW);
    SetWindowThemeNonClientAttributes(window, WTNCA_NODRAWICON, WTNCA_NODRAWICON);
    SetWindowPos(window, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    const auto frame = getPeer()->getFrameSizeIfPresent();
    const auto client = frame ? frame->subtractedFrom(work) : work;
    const int minWidth = jmin(640, client.getWidth()), minHeight = jmin(400, client.getHeight());
    setResizeLimits(minWidth, minHeight, client.getWidth(), client.getHeight());
    const int width = jlimit(minWidth, client.getWidth(), preferredSize.x);
    const int height = jlimit(minHeight, client.getHeight(), preferredSize.y);
    setBounds(boundsForSize(width, height).constrainedWithin(client));
    normalBounds = getBounds();
    browser.columnsCustomized = layout.widths.has_value();
    if (layout.widths) browser.setColumnWidths(*layout.widths);
    else browser.fitColumnWidths();
    browser.header->setSortColumnId(layout.sortColumn, layout.ascending);
    browser.search.setText(layout.search, false);
    browser.typeFilter.setSelectedId(layout.typeFilter, dontSendNotification);
    browser.ratingFilter.setSelectedId(layout.ratingFilter, dontSendNotification);
    browser.categoryFilter.setSelectedId(all, dontSendNotification);
    browser.pendingCategoryFilter = layout.categoryFilter;
    browser.tagFilter.setSelectedId(all, dontSendNotification);
    browser.pendingTagFilter = layout.tagFilter;
    browser.pendingBrowsePosition = layout.browse;
    applyTheme();
    browser.opened();
    restoreMaximised = layout.maximised;
    setVisible(true);
    if (activate) {
        if (std::exchange(restoreMaximised, false)) setFullScreen(true);
        toFront(true);
        browser.focusSearch();
    }
    lastSavedLayout = lastObservedLayout = currentLayout();
    if (!layout.position) lastSavedLayout.position.reset();
    lastSavedLayout.categoryFilter = layout.categoryFilter;
    lastSavedLayout.tagFilter = layout.tagFilter;
    lastSavedLayout.browse = layout.browse;
    startTimer(250);
    return true;
}

void PresetBrowserWindow::dismiss(bool returnFocus) {
    if (isTimerRunning()) saveLayout(currentLayout());
    stopTimer();
    restoreMaximised = false;
    if (auto window = static_cast<HWND>(getWindowHandle())) {
        EditorTransportKeys::unbind(window);
        const auto owner = GetWindow(window, GW_OWNER);
        if (returnFocus && GetForegroundWindow() == window && IsWindowVisible(owner) && !IsIconic(owner))
            SetActiveWindow(owner);
        setVisible(false);
        removeFromDesktop();
        setFullScreen(false);
    }
    transportKeys.reset();
}

void PresetBrowserWindow::moved() {
    DocumentWindow::moved();
    rememberNormalBounds();
}

void PresetBrowserWindow::resized() {
    DocumentWindow::resized();
    rememberNormalBounds();
}

void PresetBrowserWindow::rememberNormalBounds() {
    if (isTimerRunning() && !isFullScreen() && !isMinimised())
        normalBounds = getBounds();
}

void PresetBrowserWindow::activeWindowStatusChanged() {
    DocumentWindow::activeWindowStatusChanged();
    // The automatic startup popup must be activated by the user before maximising it.
    if (restoreMaximised && isActiveWindow()) {
        restoreMaximised = false;
        setFullScreen(true);
    }
}

bool PresetBrowserWindow::Layout::operator==(const Layout& other) const {
    return sortColumn == other.sortColumn && ascending == other.ascending && widths == other.widths
        && size == other.size && position == other.position && maximised == other.maximised
        && search == other.search && typeFilter == other.typeFilter && ratingFilter == other.ratingFilter
        && categoryFilter == other.categoryFilter && tagFilter == other.tagFilter && browse == other.browse;
}

PresetBrowserWindow::Layout PresetBrowserWindow::readLayout() const {
    const auto data = JSON::parse(layoutFile);
    Layout layout;
    if (const auto column = layoutNumber(data["sortColumn"], nameColumn, ratingColumn)) {
        layout.sortColumn = *column;
        if (data["ascending"].isBool()) layout.ascending = (bool) data["ascending"];
    }
    // Accept older widths here. The table widens columns to their current minimum when restoring them.
    if (const auto* widths = data["columnWidths"].getArray(); widths && (widths->size() == 4 || widths->size() == (int) columnMinimums.size())) {
        auto validWidths = columnMinimums;
        bool valid = true;
        for (int i = 0; i < widths->size(); ++i) {
            const auto width = layoutNumber((*widths)[i], columnMinimums[i], layoutSizeLimit);
            if (!width) { valid = false; break; }
            validWidths[i] = *width;
        }
        if (valid) layout.widths = validWidths;
    }
    const auto width = layoutNumber(data["width"], 1, layoutSizeLimit);
    const auto height = layoutNumber(data["height"], 1, layoutSizeLimit);
    if (width && height) layout.size = {*width, *height};
    const auto x = layoutNumber(data["x"], -layoutSizeLimit, layoutSizeLimit);
    const auto y = layoutNumber(data["y"], -layoutSizeLimit, layoutSizeLimit);
    if (x && y) layout.position = Point<int>{*x, *y};
    if (data["maximised"].isBool()) layout.maximised = (bool) data["maximised"];
    if (data["search"].isString()) layout.search = data["search"].toString();
    layout.typeFilter = layoutNumber(data["typeFilter"], all, kindId(Kind::effect)).value_or(all);
    layout.ratingFilter = layoutNumber(data["ratingFilter"], all, empty + PresetLibrary::maxRating).value_or(all);
    if (data["categoryFilter"].isString()) layout.categoryFilter = data["categoryFilter"].toString();
    if (data["tagFilter"].isString()) layout.tagFilter = data["tagFilter"].toString();
    const auto browse = data["browsePosition"];
    const auto& folder = browse["folder"];
    if (folder.isString() && File::isAbsolutePath(folder.toString())) {
        const auto& selected = browse["selected"];
        const auto& top = browse["top"];
        const Point<int> scroll{layoutNumber(browse["scrollX"], 0, INT_MAX).value_or(0),
                                layoutNumber(browse["scrollY"], 0, INT_MAX).value_or(0)};
        layout.browse = PresetBrowser::BrowsePosition{File(folder.toString()), selected.isString() ? selected.toString() : String{},
                                                      top.isString() ? top.toString() : String{}, scroll};
    }
    return layout;
}

PresetBrowserWindow::Layout PresetBrowserWindow::currentLayout() const {
    const auto widths = browser.columnWidths();
    const bool customised = browser.columnsCustomized || widths != browser.fittedWidths;
    return {browser.header->getSortColumnId(), browser.header->isSortedForwards(),
            customised ? std::optional{widths} : std::nullopt, {normalBounds.getWidth(), normalBounds.getHeight()},
            normalBounds.getPosition(), restoreMaximised || isFullScreen(), browser.search.getText(),
            browser.typeFilter.getSelectedId(), browser.ratingFilter.getSelectedId(), browser.categoryFilterValue(),
            browser.tagFilterValue(), browser.browsePosition()};
}

void PresetBrowserWindow::saveLayout(Layout current) {
    if (!current.browse) current.browse = lastSavedLayout.browse;
    if (current == lastSavedLayout) return;
    InterProcessLock lock("RigLoom Presets Layout " + String::toHexString(layoutFile.getFullPathName().toLowerCase().hashCode64()));
    if (!lock.enter(40)) return;
    const ScopeGuard unlock{[&] { lock.exit(); }};

    // Other DAW processes may have changed a different part of the layout.
    auto data = JSON::parse(layoutFile);
    if (!data.isObject()) data = object({});
    auto* settings = data.getDynamicObject();
    if (current.sortColumn != lastSavedLayout.sortColumn || current.ascending != lastSavedLayout.ascending) {
        settings->setProperty("sortColumn", current.sortColumn);
        settings->setProperty("ascending", current.ascending);
    }
    if (current.widths != lastSavedLayout.widths) {
        if (current.widths) {
            Array<var> widths;
            for (const auto width : *current.widths) widths.add(width);
            settings->setProperty("columnWidths", widths);
        } else {
            settings->removeProperty("columnWidths");
        }
    }
    if (current.size != lastSavedLayout.size) {
        settings->setProperty("width", current.size.x);
        settings->setProperty("height", current.size.y);
    }
    if (current.position && current.position != lastSavedLayout.position) {
        settings->setProperty("x", current.position->x);
        settings->setProperty("y", current.position->y);
    }
    if (current.maximised != lastSavedLayout.maximised) settings->setProperty("maximised", current.maximised);
    if (current.search != lastSavedLayout.search) settings->setProperty("search", current.search);
    if (current.typeFilter != lastSavedLayout.typeFilter) settings->setProperty("typeFilter", current.typeFilter);
    if (current.ratingFilter != lastSavedLayout.ratingFilter) settings->setProperty("ratingFilter", current.ratingFilter);
    if (current.categoryFilter != lastSavedLayout.categoryFilter) {
        if (current.categoryFilter) settings->setProperty("categoryFilter", *current.categoryFilter);
        else settings->removeProperty("categoryFilter");
    }
    if (current.tagFilter != lastSavedLayout.tagFilter) {
        if (current.tagFilter) settings->setProperty("tagFilter", *current.tagFilter);
        else settings->removeProperty("tagFilter");
    }
    if (current.browse && current.browse != lastSavedLayout.browse) {
        const auto& browse = *current.browse;
        settings->setProperty("browsePosition", object({{"folder", browse.folder.getFullPathName()}, {"selected", browse.selectedPath},
            {"top", browse.topPath}, {"scrollX", browse.scroll.x}, {"scrollY", browse.scroll.y}}));
    }
    if (layoutFile.getParentDirectory().createDirectory().wasOk() && layoutFile.replaceWithText(JSON::toString(data)))
        lastSavedLayout = current;
}

void PresetBrowserWindow::timerCallback() {
    const auto layout = currentLayout();
    if (layout == lastObservedLayout) saveLayout(layout);
    lastObservedLayout = layout;
}

void PresetBrowserWindow::applyTheme() {
    const auto chrome = art.colour("chrome"), ink = art.colour("ink");
    setBackgroundColour(chrome);
    if (auto window = static_cast<HWND>(getWindowHandle())) {
        const BOOL dark = chrome.getPerceivedBrightness() < .5f;
        if (FAILED(DwmSetWindowAttribute(window, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark))))
            DwmSetWindowAttribute(window, 19, &dark, sizeof(dark));
        const auto heading = art.colour("sectionPlate", "chrome");
        const auto foreground = art.theme.hasProperty("sectionPlate") ? art.colour("canvas") : ink;
        const auto caption = RGB(heading.getRed(), heading.getGreen(), heading.getBlue());
        const auto text = RGB(foreground.getRed(), foreground.getGreen(), foreground.getBlue());
        DwmSetWindowAttribute(window, DWMWA_CAPTION_COLOR, &caption, sizeof(caption));
        DwmSetWindowAttribute(window, DWMWA_TEXT_COLOR, &text, sizeof(text));
    }
}

void PresetBrowserWindow::closeButtonPressed() {
    SafePointer<PresetBrowserWindow> safe(this);
    MessageManager::callAsync([safe] {
        if (safe && safe->isVisible() && safe->browser.canClose() && safe->browser.onClose)
            safe->browser.onClose();
    });
}

int PresetBrowserWindow::getDesktopWindowStyleFlags() const {
    return DocumentWindow::getDesktopWindowStyleFlags() & ~ComponentPeer::windowAppearsOnTaskbar;
}
}
