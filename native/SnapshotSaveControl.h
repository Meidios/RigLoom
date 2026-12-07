#pragma once
#include "PanelArtwork.h"

namespace vstools {
class SnapshotSaveControl final : public Component, private KeyListener, private Timer {
public:
    static constexpr int buttonWidth = 32;

    SnapshotSaveControl(Component& owner, PanelArtwork& skin) : parent(owner), artwork(skin) {
        setInterceptsMouseClicks(false, true);
        setAlwaysOnTop(true);
        trigger.setTitle("Snapshot save menu");
        trigger.setTooltip("Save snapshot");
        trigger.setEdgeIndent(7);
        trigger.onClick = [this] { setMenuOpen(true); };
        addAndMakeVisible(trigger);
        addChildComponent(menu);
        menu.addAndMakeVisible(save);
        menu.addAndMakeVisible(saveAs);
        save.onClick = [this] { choose(false); };
        saveAs.onClick = [this] { choose(true); };
        for (auto* button : std::initializer_list<Button*>{&trigger, &save, &saveAs}) button->addKeyListener(this);
        feedback.setMinimumHorizontalScale(1.f);
        feedback.setInterceptsMouseClicks(false, false);
        addChildComponent(feedback);
        parent.addMouseListener(this, true);
    }

    ~SnapshotSaveControl() override {
        parent.removeMouseListener(this);
        trigger.setLookAndFeel(nullptr);
    }

    void applyTheme() {
        useRelief = artwork.theme.hasProperty("surfaceBase");
        trigger.setLookAndFeel(&artwork);
        trigger.setColour(TextButton::buttonColourId, artwork.theme.hasProperty("buttonActive")
            ? artwork.colour("buttonActive") : artwork.colour("primary","accent"));
        const auto svg = String::fromUTF8(BinaryData::save_svg, BinaryData::save_svgSize);
        const auto icon = artwork.drawing(svg.replace("currentColor", "#10161a"));
        trigger.setImages(icon.get());
        artwork.styleLabel(feedback, 13.f, artwork.colour(messageIsError ? "danger" : "ink"));
        feedback.setBorderSize(BorderSize<int>(5, 11, 5, 11));
        repaint();
        save.repaint();
        saveAs.repaint();
    }

    void placeAt(Rectangle<int> anchor) {
        setBounds(anchor.withLeft(anchor.getRight() - menuWidth).withHeight(anchor.getHeight() + menuGap + menuHeight));
    }

    void resized() override {
        auto area = getLocalBounds();
        trigger.setBounds(area.removeFromTop(getHeight() - menuGap - menuHeight).removeFromRight(buttonWidth));
        menu.setBounds(area);
        area.removeFromTop(menuGap);
        feedback.setBounds(area);
        auto rows = menu.getLocalBounds().withTrimmedTop(menuGap).reduced(5);
        save.setBounds(rows.removeFromTop(rows.getHeight() / 2));
        saveAs.setBounds(rows);
    }

    Rectangle<int> overlayBounds() const {
        if (!isVisible()) return {};
        if (menu.isVisible()) return menu.getBounds();
        return feedback.isVisible() ? feedback.getBounds() : Rectangle<int>{};
    }

    void showFeedback(const String& message, bool isError = false) {
        hideFeedback();
        setMenuOpen(false);
        messageIsError = isError;
        feedback.setColour(Label::textColourId, artwork.colour(isError ? "danger" : "ink"));
        feedback.setText(message, dontSendNotification);
        feedback.setVisible(true);
        startTimer(isError ? 9000 : 4000);
        overlayChanged();
    }

    std::function<void(bool saveAs)> onSave;
    std::function<void()> onOverlayChange;

private:
    class SaveButton final : public DrawableButton {
    public:
        explicit SaveButton(PanelArtwork& skin) : DrawableButton("Snapshot save menu", ImageOnButtonBackground), artwork(skin) {}

    private:
        void paintButton(Graphics& g, bool over, bool down) override {
            artwork.paintToolbarButtonBackground(g, *this, findColour(TextButton::buttonColourId), over, down);
        }
        PanelArtwork& artwork;
    };

    class MenuItem final : public TextButton {
    public:
        MenuItem(PanelArtwork& skin, const String& name, String key)
            : TextButton(name), artwork(skin), shortcut(std::move(key)) {
            setTitle(name);
            setTooltip(name + " (" + shortcut + ")");
        }

    private:
        void paintButton(Graphics& g, bool over, bool down) override {
            const auto bounds = getLocalBounds();
            if (over || down || hasKeyboardFocus(false)) {
                g.setColour(artwork.colour(down ? "pressed" : "hover"));
                g.fillRoundedRectangle(bounds.toFloat(), 5.f);
            }
            if (hasKeyboardFocus(false)) {
                g.setColour(artwork.colour("muted"));
                g.drawRoundedRectangle(bounds.toFloat().reduced(1.f), 5.f, 1.f);
            }
            g.setColour(artwork.colour("ink"));
            g.setFont(artwork.fonts->font(14.f));
            g.drawText(getButtonText(), bounds.reduced(11, 0), Justification::centredLeft);
            g.setColour(artwork.colour("muted"));
            g.setFont(artwork.fonts->font(11.f));
            g.drawText(shortcut, bounds.reduced(11, 0), Justification::centredRight);
        }
        PanelArtwork& artwork;
        String shortcut;
    };

    void paint(Graphics& g) override {
        auto frame = overlayBounds().toFloat();
        if (frame.isEmpty()) return;
        if (menu.isVisible()) frame = frame.withTrimmedTop(menuGap);
        if (useRelief) artwork.relief(g, frame, 9.f, artwork.colour("surfaceTop"), artwork.colour("surfaceBottom"), false);
        else artwork.card(g, frame, artwork.colour("card"), artwork.colour("border"));
    }

    void visibilityChanged() override {
        if (!isVisible()) {
            setMenuOpen(false);
            hideFeedback();
        }
    }

    void enablementChanged() override { if (!isEnabled()) setMenuOpen(false); }

    void focusOfChildComponentChanged(FocusChangeType) override {
        if (!hasKeyboardFocus(true)) setMenuOpen(false);
    }

    void mouseEnter(const MouseEvent& e) override {
        if (e.eventComponent == &trigger) setMenuOpen(true);
    }

    void mouseExit(const MouseEvent& e) override {
        if (!menu.isVisible() || !isParentOf(e.eventComponent) || menu.hasKeyboardFocus(true)) return;
        const auto next = e.getEventRelativeTo(this).getPosition();
        if (!trigger.getBounds().contains(next) && !menu.getBounds().contains(next)) setMenuOpen(false);
    }

    void mouseDown(const MouseEvent& e) override {
        if (!isParentOf(e.eventComponent)) setMenuOpen(false);
    }

    bool keyPressed(const KeyPress& key, Component* source) override {
        if (key == KeyPress(KeyPress::escapeKey) && menu.isVisible()) {
            trigger.grabKeyboardFocus();
            setMenuOpen(false);
            return true;
        }
        if (source == &trigger && key == KeyPress(KeyPress::returnKey)) {
            if (setMenuOpen(true)) save.grabKeyboardFocus();
            return true;
        }
        const auto code = key.getKeyCode();
        if (code != KeyPress::downKey && code != KeyPress::upKey && code != KeyPress::homeKey && code != KeyPress::endKey)
            return false;
        if (!setMenuOpen(true)) return false;
        const bool last = code == KeyPress::endKey || (code == KeyPress::upKey && source == &trigger)
                       || ((code == KeyPress::downKey || code == KeyPress::upKey) && source == &save);
        (last ? saveAs : save).grabKeyboardFocus();
        return true;
    }

    bool setMenuOpen(bool open) {
        if (open && (!isShowing() || !isEnabled())) return false;
        if (menu.isVisible() != open) {
            if (open) hideFeedback();
            menu.setVisible(open);
            overlayChanged();
        }
        return true;
    }

    void choose(bool saveCopy) {
        if (menu.hasKeyboardFocus(true)) trigger.grabKeyboardFocus();
        setMenuOpen(false);
        if (onSave) onSave(saveCopy);
    }

    void hideFeedback() {
        stopTimer();
        if (!feedback.isVisible()) return;
        feedback.setVisible(false);
        overlayChanged();
    }

    void timerCallback() override { hideFeedback(); }
    void overlayChanged() {
        repaint();
        if (onOverlayChange) onOverlayChange();
    }

    static constexpr int menuWidth = 194, menuGap = 4, menuHeight = 70;
    Component& parent;
    PanelArtwork& artwork;
    SaveButton trigger{artwork};
    Component menu;
    MenuItem save{artwork, "Save", "Ctrl+S"};
    MenuItem saveAs{artwork, String::fromUTF8(u8"Save As…"), "Ctrl+Shift+S"};
    Label feedback{"Save status"};
    bool useRelief = true, messageIsError = false;
};
}
