#pragma once
#include "Chain.h"
#include "BinaryData.h"
#include <juce_javascript/juce_javascript.h>
#include <optional>

namespace vstools {
struct PanelFonts {
    PanelFonts() {
        const auto folder = Chain::bridgeModule().getChildFile("Contents/Resources/fonts");
        for (const auto* name : {"Inter-Regular.ttf", "Inter-SemiBold.ttf", "NotoSansSC.ttf"}) {
            MemoryBlock data;
            if (folder.getChildFile(name).loadFileAsData(data))
                faces.add(Typeface::createSystemTypefaceFor(data.getData(), data.getSize()));
            else faces.add(nullptr);
        }
    }
    Font font(float size, bool semibold = false) const {
        auto face = faces[semibold ? 1 : 0];
        auto options = face != nullptr ? FontOptions(face) : FontOptions("Inter", semibold ? "Semi Bold" : "Regular", size);
        return Font(options.withPointHeight(size).withFallbacks({"Noto Sans SC", "Microsoft YaHei UI"}));
    }
    String tabular(const String& text) const {
        if (faces[0] == nullptr) return text;
        // Inter exposes the glyphs selected by CSS font-variant-numeric: tabular-nums
        // in its cmap. Use them only for drawing so editing and accessibility keep plain text.
        static const String characters = String::fromUTF8(u8"0123456789-.,+\u2212");
        static const String glyphs = String::fromUTF8(u8"\ue071\ue072\ue073\ue074\ue075\ue076\ue077\ue078\ue079\ue07a\uee54\ue094\ue093\uee5c\uee5d");
        return text.replaceCharacters(characters, glyphs);
    }
    Array<Typeface::Ptr> faces;
};

class PanelArtwork : public LookAndFeel_V4 {
public:
    PanelArtwork() {
        const auto status = engine.execute(String::fromUTF8(BinaryData::surfaceart_js, BinaryData::surfaceart_jsSize)
                                        + "\n" + String::fromUTF8(BinaryData::surfacesvg_js, BinaryData::surfacesvg_jsSize));
        jassert(status.wasOk());
    }
    var call(const char* function, std::initializer_list<var> args) {
        Result status = Result::ok();
        auto result = engine.callFunction(function, {var{}, args.begin(), (int)args.size()}, &status);
        jassert(status.wasOk());
        return result;
    }
    std::unique_ptr<Drawable> drawing(const var& svg) const {
        auto xml = parseXML(svg.toString());
        if (xml == nullptr) return {};
        for (auto* label : xml->getChildWithTagNameIterator("text"))
            if (auto* content = label->getFirstChildElement(); content && content->isTextElement())
                content->setText(fonts->tabular(content->getText()));
        return Drawable::createFromSVG(*xml);
    }
    Colour colour(const char* token, const char* fallback = nullptr) const {
        if (fallback && !theme.hasProperty(token)) token = fallback;
        return Colour::fromString("ff" + theme[token].toString().substring(1));
    }
    void readoutBackground(Graphics& g, Rectangle<float> area, float inset=0.f, bool rightAligned=false) const {
        if(area.isEmpty())return;
        const auto trim=jlimit(0.f,inset,(area.getWidth()-68.f)*.5f);
        area=rightAligned?area.withTrimmedLeft(2.f*trim):area.reduced(trim,0.f);
        const auto radius=theme.hasProperty("surfaceBase")?10.5f:8.5f;
        g.setColour(colour("pressed").withAlpha(.60f));
        g.fillRoundedRectangle(area,jmin(radius,area.getHeight()*.5f,area.getWidth()*.5f));
    }
    void drawActivityReadout(Graphics& g, const String& text, Rectangle<float> area, Justification align, Colour ink, bool active = true) const {
        if (active && theme.hasProperty("activity")) {
            g.setColour(ink.withMultipliedAlpha(.12f));
            for (const auto offset : {Point<float>{-1,0}, Point<float>{1,0}, Point<float>{0,-1}, Point<float>{0,1}})
                g.drawText(text,area.translated(offset.x,offset.y),align);
        }
        g.setColour(ink);
        g.drawText(text,area,align);
    }
    void drawActivityTrace(Graphics& g, const Path& path, Colour ink, float width) const {
        if (theme.hasProperty("activity")) {
            g.setColour(ink.withMultipliedAlpha(.10f)); g.strokePath(path,PathStrokeType(width+5.f));
            g.setColour(ink.withMultipliedAlpha(.25f)); g.strokePath(path,PathStrokeType(width+2.f));
        }
        g.setColour(ink);
        g.strokePath(path,PathStrokeType(width));
    }
    void drawActivityHalo(Graphics& g, Rectangle<float> area, Colour ink) const {
        if (!theme.hasProperty("activity") || area.isEmpty()) return;
        g.setColour(ink.withMultipliedAlpha(.12f)); g.fillRoundedRectangle(area.expanded(3.f),4.f);
        g.setColour(ink.withMultipliedAlpha(.28f)); g.fillRoundedRectangle(area.expanded(1.25f),2.5f);
    }
    void styleLabel(Label& label, float size, Colour ink, bool semibold = false) const {
        label.setFont(fonts->font(size, semibold));
        label.setJustificationType(Justification::centredLeft);
        label.setBorderSize(BorderSize<int>(0));
        label.setMinimumHorizontalScale(1.f);
        label.setColour(Label::textColourId, ink);
        label.setInterceptsMouseClicks(false, false);
    }
    void card(Graphics& g, Rectangle<float> bounds, Colour background, Colour border, float radius = 8.5f) const {
        const auto frame = bounds.reduced(.5f);
        g.setColour(background); g.fillRoundedRectangle(frame, radius);
        g.setColour(border); g.drawRoundedRectangle(frame, radius, 1.f);
    }
    void relief(Graphics& g, Rectangle<float> bounds, float radius, Colour top, Colour bottom, bool inset) const {
        if (bounds.isEmpty()) return;
        const auto frame = bounds.reduced(.5f);
        const auto start = frame.getTopLeft(), end = frame.getBottomRight();
        g.setGradientFill(ColourGradient(top,start,bottom,end,false));
        g.fillRoundedRectangle(frame,radius);
        const auto highlight = colour("surfaceHighlight"), shadow = colour("surfaceShadow");
        g.setGradientFill(ColourGradient(inset ? shadow : highlight,start,inset ? highlight : shadow,end,false));
        g.drawRoundedRectangle(frame,radius,1.f);
    }
    void well(Graphics& g, Rectangle<float> bounds, float radius = 8.f) const {
        relief(g,bounds,radius,colour("surfaceShadow"),colour("surfaceWell"),true);
    }
    void drawButtonBackground(Graphics& g, Button& button, const Colour& base, bool over, bool down) override {
        paintButtonBackground(g,button,base,over,down,true);
    }
    void paintToolbarButtonBackground(Graphics& g, Button& button, const Colour& base, bool over, bool down) {
        paintButtonBackground(g, button, base, over, down, true, (float) toolbar["button-radius"]);
    }
    void paintButtonBackground(Graphics& g, Button& button, const Colour& base, bool over, bool down, bool outlineFocus,
                               std::optional<float> outerRadius = {}) {
        const bool focused = button.hasKeyboardFocus(false);
        const bool focusFill = focused && !outlineFocus;
        const bool dark = theme.hasProperty("surfaceBase");
        if (!dark && !outerRadius && !theme.hasProperty("controlFill")) {
            LookAndFeel_V4::drawButtonBackground(g,button,focusFill ? base.darker(.12f) : base,over,down);
            return;
        }
        const bool pressed = down || button.getToggleState();
        const bool neutral = base == colour("card");
        const auto bounds = button.getLocalBounds().toFloat();
        const auto frame = outerRadius ? bounds : bounds.reduced(1.25f,1.5f);
        const float radius = outerRadius ? *outerRadius - .5f : 6.f;
        const bool hovered = over && button.isEnabled();
        Graphics::ScopedSaveState scope(g);
        if (!button.isEnabled()) g.beginTransparencyLayer(.5f);
        if (dark) {
            auto top = neutral ? colour("surfaceTop") : base.brighter(.14f);
            auto bottom = neutral ? colour("surfaceBottom") : base.darker(.12f);
            if (hovered) top = top.brighter(.12f);
            if (focusFill) {
                top = top.brighter(.16f);
                bottom = bottom.brighter(.16f);
            }
            if (pressed) std::swap(top,bottom);
            if (!pressed && !outerRadius) {
                g.setColour(Colours::black.withAlpha(.30f));
                g.fillRoundedRectangle(frame.translated(.75f,1.25f),radius);
            }
            relief(g,frame,radius,top,bottom,pressed);
        } else {
            const auto fill = base == colour("buttonActive", "accent") && theme.hasProperty("buttonActive") ? base
                : neutral ? colour(down ? "pressed" : hovered ? "hover" : "card")
                : down ? base.darker(.12f) : hovered ? base.brighter(.05f) : base;
            card(g,frame,fill,neutral ? colour("border") : fill,radius);
        }
        if (focused && outlineFocus) {
            g.setColour(colour("muted"));
            g.drawRoundedRectangle(frame.reduced(.5f),radius,1.4f);
        }
        if (!button.isEnabled()) g.endTransparencyLayer();
    }
    void surfaceCard(Graphics& g, Rectangle<float> bounds, bool region = false, Colour accent = {}) const {
        const auto edge = colour(region ? "border" : "edge");
        if (!theme.hasProperty("surfaceBase")) {
            card(g,bounds,colour("panel").withAlpha(region ? .72f : 1.f),
                 accent.isTransparent() ? edge : edge.interpolatedWith(accent,.55f));
            return;
        }
        const auto frame = bounds.reduced(.5f);
        const auto start = frame.getTopLeft(), end = frame.getBottomRight();
        const auto alpha = region ? .72f : 1.f;
        ColourGradient body(colour(region ? "surfaceWell" : "surfaceTop").withAlpha(alpha),start,
                            colour("surfaceBottom").withAlpha(alpha),end,false);
        if (!region) body.addColour(.48,colour("surfaceBase"));
        g.setGradientFill(body);
        g.fillRoundedRectangle(frame,10.5f);
        const auto light = colour("surfaceHighlight"), shadow = colour("surfaceShadow");
        g.setGradientFill(ColourGradient(region ? shadow : light,start,region ? light : shadow,end,false));
        g.drawRoundedRectangle(frame,10.5f,1.f);
        if (region && !accent.isTransparent()) {
            g.setColour(accent.withAlpha(.55f)); g.drawRoundedRectangle(frame,10.5f,1.f);
        }
    }
    Slider::SliderLayout getSliderLayout(Slider& slider) override {
        if (slider.isBar() || slider.getSliderStyle() == Slider::IncDecButtons)
            return LookAndFeel_V4::getSliderLayout(slider);
        auto face = slider.getLocalBounds();
        const auto readout = face.removeFromBottom(16);
        face.removeFromBottom(1);
        if (!face.isEmpty() && !slider.isRotary()) {
            const auto track = call("bridgeFaderTrack", {slider.isVertical(),face.getWidth(),face.getHeight()});
            const int length = roundToInt((double)track["length"]);
            if (slider.isVertical()) face = face.withY(roundToInt((double)track["y"]-(double)track["length"])).withHeight(length);
            else face = face.withX(roundToInt((double)track["x"])).withWidth(length);
        }
        return {face,readout};
    }
    Label* createSliderTextBox(Slider& slider) override {
        auto* label = LookAndFeel_V4::createSliderTextBox(slider);
        label->setFont(fonts->font(13));
        label->setJustificationType(Justification::centred);
        label->setBorderSize(BorderSize<int>(0));
        return label;
    }
    // Keep the underlying editable value in controller coordinates.
    static void setReadout(Component& component,const String& text){
        auto& props=component.getProperties();
        if(props["mappedText"].toString()==text)return;
        props.set("mappedText",text);
        component.setDescription(text);
        component.repaint();
    }
    void drawLabel(Graphics& g, Label& label) override {
        // The background follows the label, including visibility and channel layout.
        const auto area=label.getLocalBounds().toFloat();
        if(label.getText().isNotEmpty())readoutBackground(g,area,18.f);
        if (label.isBeingEdited()) { LookAndFeel_V4::drawLabel(g,label); return; }
        g.setFont(label.getFont());
        auto* slider=dynamic_cast<Slider*>(label.getParentComponent());
        const auto mapped=(slider?slider->getProperties():label.getProperties())["mappedText"].toString();
        drawActivityReadout(g,fonts->tabular(mapped.isEmpty()?label.getText():mapped),area,
            label.getJustificationType(),label.findColour(Label::textColourId));
    }
    SharedResourcePointer<PanelFonts> fonts;
    var theme;
    var toolbar;
    int nextId = 0;
private:
    JavascriptEngine engine;
};

class ControlArtwork {
public:
    ControlArtwork(PanelArtwork& art, const var& control)
        : artwork(art), id(++art.nextId), knob(control["type"].toString()=="knob") {
        model = object({{"type",control["type"]}, {"orientation",control["orientation"]}, {"buttonMode",control["buttonMode"]},
                        {"min",control["min"]}, {"max",control["max"]}, {"color",control["color"]}});
    }
    ~ControlArtwork() { if (size.x > 0) artwork.call("bridgeFaceRemove", {id}); }
    bool setMeter(const var& next) {
        const bool active = next.isObject();
        if (active == meterActive && (!active || (lo == (double)next["low"] && hi == (double)next["high"]
                                                                          && live == (double)next["value"]))) return false;
        meterActive = active; lo = next["low"]; hi = next["high"]; live = next["value"]; meterDirty = true;
        return true;
    }
    void paint(Graphics& g, Rectangle<int> bounds, double fraction) {
        if (bounds.isEmpty()) return;
        const auto dimensions = knob ? Point<int>(112,78) : Point<int>(bounds.getWidth(),bounds.getHeight());
        if (size != dimensions) {
            size = dimensions;
            artwork.call("bridgeFaceCreate", {id,model,size.x,size.y,artwork.theme});
            face.reset(); meterDirty = true;
        }
        if (face == nullptr || value != fraction) {
            value = fraction;
            face = artwork.drawing(artwork.call("bridgeFaceValue", {id,value}));
        }
        Graphics::ScopedSaveState scope(g);
        g.addTransform(RectanglePlacement(RectanglePlacement::centred).getTransformToFit(
            Rectangle<float>((float)size.x,(float)size.y),bounds.toFloat()));
        if (face) face->draw(g,1.f);
        if (!meterActive) return;
        if (meterDirty) {
            meterDirty = false;
            const auto overlay = artwork.call("bridgeFaceMeter", {id,object({{"low",lo},{"high",hi},{"value",live}})});
            if (overlay.size() != 2) return;
            const auto& path = overlay[0]; const auto& dot = overlay[1];
            band = Drawable::parseSVGPath(path["d"].toString());
            bandWidth = path["stroke-width"]; bandInk = svgColour(path["stroke"]);
            dotCentre = {(float)dot["cx"],(float)dot["cy"]}; dotRadius = dot["r"];
            dotInk = svgColour(dot["fill"]); dotEdge = svgColour(dot["stroke"]); dotStroke = dot["stroke-width"];
        }
        g.setColour(bandInk); g.strokePath(band,PathStrokeType(bandWidth,PathStrokeType::curved,PathStrokeType::rounded));
        const auto dot = Rectangle<float>(dotRadius*2,dotRadius*2).withCentre(dotCentre);
        g.setColour(dotInk); g.fillEllipse(dot); g.setColour(dotEdge); g.drawEllipse(dot,dotStroke);
    }
private:
    static Colour svgColour(const var& value) {return Colour::fromString("ff"+value.toString().substring(1));}
    PanelArtwork& artwork;
    const int id; const bool knob;
    var model;
    Point<int> size;
    double value=0, lo=0, hi=0, live=0;
    std::unique_ptr<Drawable> face;
    bool meterDirty=false, meterActive=false;
    Path band; Point<float> dotCentre; float bandWidth=0, dotRadius=0, dotStroke=0;
    Colour bandInk,dotInk,dotEdge;
};
}
