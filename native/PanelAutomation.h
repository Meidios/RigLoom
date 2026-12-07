#pragma once

#include "Chain.h"

inline double panelTenth(double value) {
    const auto rounded=std::round(value*10.)/10.;
    return rounded==0.?0.:rounded;
}
inline juce::String panelValueText(double value) { return juce::String(panelTenth(value),1); }
inline double panelDefaultValue(const juce::var& control) {
    const double low=control["min"],high=control["max"];
    return control["type"].toString()=="button"?low:juce::jlimit(low,high,0.);
}

// VST3 hosts enumerate parameters before the user has selected a snapshot.
// The slot ID stays fixed while its title, range and bound control follow the instance.
class PanelParameter final : public juce::AudioProcessorParameterWithID {
public:
    PanelParameter(int index, std::atomic<bool>& flag)
        : AudioProcessorParameterWithID(juce::ParameterID{"panel" + juce::String(index + 1), 1},
                                        "Panel " + juce::String(index + 1)),
          pending(flag), fallback("Panel " + juce::String(index + 1)) {}

    float getValue() const override { return values.load().live; }
    float hostValue() const { return values.load().host; }
    void setValue(float v) override {
        if (!std::isfinite(v)) return;
        v = juce::jlimit(0.f, 1.f, v);
        if(const auto count=steps.load();count>1)v=std::round(v*(count-1))/(count-1);
        auto before=values.load();
        while(before.host!=v){
            if(values.compare_exchange_weak(before,{v,v})){pending.store(true);return;}
        }
    }
    void reflectSnapshot(float v,bool finished){
        auto before=values.load();
        if(before.host!=applied)return;
        // The host can return its last reported value while the next Snapshot is
        // already moving. Only a change on the host side takes over the ramp.
        if(!values.compare_exchange_strong(before,{finished?v:before.host,v}))return;
        if(!finished)return;
        applied=v;
        if(before.host!=v)sendValueChangedMessageToListeners(v);
    }
    void takeOverFromPanel(){
        auto before=values.load();
        if(before.host==applied && before.host!=before.live &&
           values.compare_exchange_strong(before,{before.live,before.live}))applied=before.live;
    }
    float getDefaultValue() const override {return initial.load();}
    int getNumSteps() const override {const auto count=steps.load();return count>1?count:AudioProcessorParameter::getNumSteps();}
    bool isDiscrete() const override {return steps.load()>1;}
    bool isBoolean() const override {return button.load();}
    juce::String getLabel() const override {
        const juce::ScopedLock lock(metadata);
        return id.isNotEmpty() && choices.isEmpty() && !toggle?"%":"";
    }
    juce::String getName(int length) const override {
        const juce::ScopedLock lock(metadata);
        const auto& name = title.isEmpty() ? fallback : title;
        return length > 0 ? name.substring(0, length) : name;
    }
    juce::String getText(float v,int length) const override {
        const juce::ScopedLock lock(metadata);
        auto s=toggle?juce::String(v>=.5f?"On":"Off"):choices.isEmpty()?panelValueText(actual(v)):choices[juce::jlimit(0,choices.size()-1,juce::roundToInt(actual(v)))];
        return length>0?s.substring(0,length):s;
    }
    float getValueForText(const juce::String& text) const override {
        const juce::ScopedLock lock(metadata);
        if(toggle){
            if(text.trim().equalsIgnoreCase("On"))return 1.f;
            if(text.trim().equalsIgnoreCase("Off"))return 0.f;
        }
        if(const int choice=choices.indexOf(text.trim(),true);choice>=0)return normal(choice);
        return normal(panelTenth(text.getDoubleValue()));
    }
    double actual(float v) const {
        if(const auto count=steps.load();count>1)v=std::round(v*(count-1))/(count-1);
        return v<=0?low:v>=1?high:juce::jlimit(low,high,low+(high-low)*v);
    }
    float normal(double v) const {return static_cast<float>(juce::jlimit(0.,1.,(v-low)/(high-low)));}
    void bind(const juce::var& c,int bindingAxis=0) {
        const juce::ScopedLock lock(metadata);
        id=c["id"].toString();title=c["name"].toString();
        axis=bindingAxis;
        if(axis)title+=axis==1?" X":" Y";
        low=id.isEmpty()?0.0:static_cast<double>(c["min"]);
        high=id.isEmpty()?1.0:static_cast<double>(c["max"]);
        button=c["type"].toString()=="button";
        toggle=button.load() && c["buttonMode"].toString()!="trigger";
        choices.clear();if(auto* list=c["choices"].getArray())for(const auto& option:*list)choices.add(option.toString());
        steps=button.load()?2:choices.size();
        applied=id.isEmpty()?0.f:normal(c[axis==2?"y":"value"]);
        initial=id.isEmpty()?0.f:normal(panelDefaultValue(c));
        values.store({applied,applied});
    }
    juce::String id;
    int axis=0; // 0 scalar, 1 vector X, 2 vector Y.
    float applied=0;
private:
    std::atomic<bool>& pending;
    juce::String fallback,title;
    juce::CriticalSection metadata;
    bool toggle=false;
    double low=0,high=1;
    struct Values {float host,live;};
    static_assert(std::atomic<Values>::is_always_lock_free);
    std::atomic<Values> values{Values{0,0}};
    std::atomic<float> initial{0};
    juce::StringArray choices;
    std::atomic<int> steps{0};
    std::atomic<bool> button{false};
};
