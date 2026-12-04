#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

// The authored panel scales uniformly. The toolbar and the outer rim stay in editor units.
class PanelWindowBounds final : public juce::BorderedComponentBoundsConstrainer {
public:
    void configure(juce::Point<int> extent, juce::BorderSize<int> chrome, int toolbarWidth,
                   juce::Point<int> maximum,int minContentHeight=1) {
        panel=extent;
        border=chrome;
        const int w=maximum.x-border.getLeftAndRight(), h=maximum.y-border.getTopAndBottom();
        const auto maxScale=juce::jmin(double(w)/panel.x,double(h)/panel.y);
        const auto minScale=juce::jmin(maxScale,juce::jmax(double(toolbarWidth-border.getLeftAndRight())/panel.x,double(minContentHeight)/panel.y));
        inner.setFixedAspectRatio(double(panel.x)/panel.y);
        inner.setSizeLimits(juce::jmax(1,juce::roundToInt(minScale*panel.x)),juce::jmax(1,juce::roundToInt(minScale*panel.y)),
                            juce::jmax(1,juce::roundToInt(maxScale*panel.x)),juce::jmax(1,juce::roundToInt(maxScale*panel.y)));
        setSizeLimits(juce::jmax(toolbarWidth,inner.getMinimumWidth()+border.getLeftAndRight()),inner.getMinimumHeight()+border.getTopAndBottom(),
                      juce::jmax(toolbarWidth,inner.getMaximumWidth()+border.getLeftAndRight()),
                      inner.getMaximumHeight()+border.getTopAndBottom());
    }
    juce::Point<int> fitInside(juce::Point<int> room) const {
        const auto ratio=inner.getFixedAspectRatio();
        const int w=room.x-border.getLeftAndRight(),h=room.y-border.getTopAndBottom();
        // A rounded host size is already a valid fit. Repeated opens must not shave off pixels.
        if(room.x>=getMinimumWidth() && room.x<=getMaximumWidth() && room.y>=getMinimumHeight() && room.y<=getMaximumHeight()
           && (juce::roundToInt(w/ratio)==h || juce::roundToInt(h*ratio)==w))return room;
        const auto scale=juce::jmin(double(room.x-border.getLeftAndRight())/panel.x,
                                    double(room.y-border.getTopAndBottom())/panel.y);
        return {juce::jlimit(getMinimumWidth(),getMaximumWidth(),border.getLeftAndRight()+juce::roundToInt(panel.x*scale)),
                juce::jlimit(getMinimumHeight(),getMaximumHeight(),border.getTopAndBottom()+juce::roundToInt(panel.y*scale))};
    }
    void checkBounds(juce::Rectangle<int>& r,const juce::Rectangle<int>& old,const juce::Rectangle<int>& limits,
                     bool top,bool left,bool bottom,bool right) override {
        BorderedComponentBoundsConstrainer::checkBounds(r,old,limits,top,left,bottom,right);
        // A very tall panel can reach the display height before it reaches toolbar width.
        if(r.getWidth()<getMinimumWidth()){
            if(left)r.setLeft(r.getRight()-getMinimumWidth());else r.setWidth(getMinimumWidth());
        }
    }
    juce::ComponentBoundsConstrainer* getWrappedConstrainer() const override {return &inner;}
    juce::BorderSize<int> getAdditionalBorder() const override {return border;}
private:
    mutable juce::ComponentBoundsConstrainer inner;
    juce::Point<int> panel;
    juce::BorderSize<int> border;
};
