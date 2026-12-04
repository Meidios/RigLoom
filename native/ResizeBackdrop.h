#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

class ResizeBackdrop {
public:
    ResizeBackdrop();
    ~ResizeBackdrop();
    void attach(void* handle);
    void setColour(juce::Colour colour);
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
