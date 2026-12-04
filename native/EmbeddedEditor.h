#pragma once
#include <juce_gui_extra/juce_gui_extra.h>

class EmbeddedEditor final : public juce::HWNDComponent {
public:
    using Command = std::function<juce::var(const juce::var&)>;
    explicit EmbeddedEditor(Command);
    ~EmbeddedEditor() override;
    void start(const juce::File& application, juce::Colour background);
    void activate(juce::Point<int> viewport);
    void applyTheme(bool dark, juce::Colour background);
    bool running() const;
    bool requestExit();
    void presetBrowserClosed();
    void disconnect();
private:
    struct Peer;
    std::unique_ptr<Peer> impl;
};
