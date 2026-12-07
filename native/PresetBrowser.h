#pragma once
#include "PanelArtwork.h"
#include "PresetLibrary.h"
#include <array>
#include <optional>

namespace vstools {
class EditorTransportKeys;
class PresetBrowser final : public Component, private ListBoxModel, private ChangeListener, private KeyListener,
                            private TableHeaderComponent::Listener, private FocusChangeListener {
public:
    PresetBrowser(PresetLibrary&, PanelArtwork&);
    ~PresetBrowser() override;
    void applyTheme();
    void opened();
    void focusSearch();
    void setCurrentFile(const File&);
    void showError(const String&);
    void openNewPresetForm(const String& acceptedRoutingWarnings);
    void endNewPresetForm();
    void reviewSwitch(const String& currentName, const File& source, const File& target, bool canSave);
    void endSwitchReview();
    bool canClose() const { return !saving; }
    bool keyPressed(const KeyPress&) override;

    PresetLibrary::Kind newPresetKind = PresetLibrary::Kind::unspecified;
    std::function<void(const File&)> onLoad, onEditContent;
    std::function<void(const File&, const String& name)> onMetadataSaved;
    std::function<void()> onNew, onClose;
    std::function<Result(const File&, const PresetLibrary::Metadata&, String& reviewedRouting)> onCreate;
    enum class SwitchAction { save, copied, discard, cancel };
    std::function<void(SwitchAction)> onSwitchAction;

private:
    friend class PresetBrowserWindow;
    enum class Page { browse, create, metadata, switchReview, switchCopy };
    enum class SidePane { none, filters, info };
    using Entry = PresetLibrary::Entry;
    using Kind = PresetLibrary::Kind;
    using Metadata = PresetLibrary::Metadata;
    using ColumnWidths = std::array<int, 5>;
    static constexpr int presetRowHeight = 32;

    struct BrowsePosition {
        File folder;
        String selectedPath, topPath;
        Point<int> scroll;
        bool operator==(const BrowsePosition& other) const {
            // The absolute Y offset is a fallback when the top preset is missing.
            return folder == other.folder && selectedPath == other.selectedPath && topPath == other.topPath && scroll.x == other.scroll.x
                && (topPath.isEmpty() ? scroll.y == other.scroll.y : scroll.y % presetRowHeight == other.scroll.y % presetRowHeight);
        }
        bool operator!=(const BrowsePosition& other) const { return !(*this == other); }
    };

    class BrowserStyle final : public LookAndFeel_V4 {
    public:
        explicit BrowserStyle(PanelArtwork& art) : artwork(art) {}
        Font getComboBoxFont(ComboBox&) override { return artwork.fonts->font(13); }
        Font getPopupMenuFont() override { return artwork.fonts->font(13); }
        void positionComboBoxText(ComboBox&, Label&) override;
        void drawComboBox(Graphics&, int, int, bool, int, int, int, int, ComboBox&) override;
        void fillTextEditorBackground(Graphics&, int, int, TextEditor&) override;
        void drawTextEditorOutline(Graphics&, int, int, TextEditor&) override;
        void drawButtonBackground(Graphics&, Button&, const Colour&, bool, bool) override;
        void drawDrawableButton(Graphics&, DrawableButton&, bool, bool) override;
        void drawTableHeaderBackground(Graphics&, TableHeaderComponent&) override;
        void drawTableHeaderColumn(Graphics&, TableHeaderComponent&, const String&, int, int, int, bool, bool, int) override;
    private:
        void fillInputBackground(Graphics&, const Component&, float lightRadius) const;
        PanelArtwork& artwork;
    };

    void paint(Graphics&) override;
    void paintOverChildren(Graphics&) override;
    void resized() override;
    void globalFocusChanged(Component*) override;
    void changeListenerCallback(ChangeBroadcaster*) override;
    bool keyPressed(const KeyPress&, Component*) override;
    void mouseMove(const MouseEvent&) override;
    void mouseExit(const MouseEvent&) override;
    void tableColumnsChanged(TableHeaderComponent*) override {}
    void tableColumnsResized(TableHeaderComponent*) override;
    void tableSortOrderChanged(TableHeaderComponent*) override;
    void fitColumnWidths();
    ColumnWidths columnWidths() const;
    void setColumnWidths(const ColumnWidths&);
    void setHoveredRow(int);

    void setPage(Page);
    bool isBrowserPage() const { return page == Page::browse || page == Page::metadata; }
    bool sidebarsFit() const { return getWidth() >= 920; }
    void toggleSidePane(SidePane);
    void layoutFilters(Rectangle<int>);
    void layoutForm(Rectangle<int>, bool compact);
    void updateVisibility();
    void syncSelectedInfo();
    void choosePresetFile();
    void startNew(bool savingCopy = false);
    void startMetadataEdit(bool focusName = true);
    void fillForm(const Metadata&);
    Metadata formData() const;
    void formChanged();
    void updateRatingButtons();
    void cancelForm();
    void saveForm();
    void setSaving(bool);
    void saved(const File&, const PresetLibrary::Metadata&);
    void update(bool selectCurrent = false);
    void rebuildFacets(bool folderChanged);
    void clearFacetSelections();
    void updateFeedback();
    String filteredCategory() const;
    std::optional<String> categoryFilterValue() const;
    std::optional<String> tagFilterValue() const;
    std::optional<BrowsePosition> browsePosition() const;
    bool matches(const Entry&) const;
    const Entry* entryAt(int) const;
    File fileFor(const Entry&) const;
    void loadRow(int);

    int getNumRows() override;
    String getNameForRow(int) override;
    String getTooltipForRow(int) override;
    void paintListBoxItem(int, Graphics&, int, int, bool) override;
    void selectedRowsChanged(int) override;
    void listBoxItemDoubleClicked(int, const MouseEvent&) override;
    void returnKeyPressed(int) override;

    PresetLibrary& library;
    PanelArtwork& art;
    BrowserStyle browserStyle;
    const ColumnWidths minimumWidths;
    std::shared_ptr<const PresetLibrary::Index> index;
    std::vector<const Entry*> visible;
    StringArray categories, tags;
    std::optional<String> pendingCategoryFilter, pendingTagFilter;
    std::optional<BrowsePosition> pendingBrowsePosition;
    File current, pendingSelection, formTarget, switchSource;
    std::optional<Entry> editing;
    String actionError, confirmation, reviewedRouting;
    Page page = Page::browse;
    SidePane sidePane = SidePane::none;
    bool saving = false, columnsCustomized = false, canSaveBeforeSwitch = false;
    int hoveredRow = -1, formRating = 0;
    Rectangle<int> table, filtersPane, infoPane;
    ColumnWidths fittedWidths{};
    Component formFields;
    Viewport formViewport;
    Label heading, count, hint, formMessage, emptyInfo, filtersHeading;
    Label nameLabel, kindLabel, categoryLabel, authorLabel, commentsLabel, tagsLabel, ratingLabel, switchMessage;
    Label filterTypeLabel, filterCategoryLabel, filterRatingLabel, filterTagsLabel;
    TextEditor search, name, author, comments, tagsEditor;
    ComboBox typeFilter, categoryFilter, ratingFilter, tagFilter, kind, category;
    TextButton add, openFile, editInfo, editContent, load, save, cancel, saveCopy, discard, showFilters, clearFilters;
    std::array<std::unique_ptr<DrawableButton>, PresetLibrary::maxRating> ratingButtons;
    std::unique_ptr<Drawable> starOutline, starFilled;
    ListBox rows;
    TableHeaderComponent* header = nullptr;
    std::unique_ptr<FileChooser> chooser;
};

class PresetBrowserWindow final : public DocumentWindow, private Timer {
public:
    PresetBrowserWindow(PresetBrowser&, PanelArtwork&);
    ~PresetBrowserWindow() override;
    bool showFor(Component& owner, bool activate);
    void dismiss(bool returnFocus);
    void applyTheme();

private:
    struct Layout {
        int sortColumn = 1;
        bool ascending = true;
        std::optional<PresetBrowser::ColumnWidths> widths;
        Point<int> size{1000, 680};
        std::optional<Point<int>> position;
        bool maximised = false;
        String search;
        int typeFilter = 1;
        int ratingFilter = 1;
        std::optional<String> categoryFilter, tagFilter;
        std::optional<PresetBrowser::BrowsePosition> browse;
        bool operator==(const Layout&) const;
    };

    void moved() override;
    void resized() override;
    void activeWindowStatusChanged() override;
    void timerCallback() override;
    void closeButtonPressed() override;
    int getDesktopWindowStyleFlags() const override;
    void rememberNormalBounds();
    Layout readLayout() const;
    Layout currentLayout() const;
    void saveLayout(Layout);

    PresetBrowser& browser;
    PanelArtwork& art;
    std::unique_ptr<EditorTransportKeys> transportKeys;
    const File layoutFile;
    Layout lastSavedLayout, lastObservedLayout;
    juce::Rectangle<int> normalBounds;
    bool restoreMaximised = false;
    TooltipWindow tooltips{this, 850};
};
}
