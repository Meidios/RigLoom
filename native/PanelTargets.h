#pragma once

#include "Chain.h"

namespace vstools {
struct PanelChoice { const char* value; const char* label; };

inline const char* panelModeKey(const String& kind){
    if(kind=="filter" || kind=="delay")return "mode";
    if(kind=="osc")return "oscWave";
    return "";
}
inline const std::vector<PanelChoice>& panelModeChoices(const String& kind){
    static const std::vector<PanelChoice> filter={{"lp","LP"},{"bp","BP"},{"hp","HP"},{"ap","AP"},{"notch","Notch"}};
    static const std::vector<PanelChoice> delay={{"clean","Clean"},{"digital","Digital"},{"tape","Tape"}};
    static const std::vector<PanelChoice> osc={{"triSaw","Tri-Saw"},{"saw","Saw"},{"pulse","Pulse"},{"triangle","Triangle"}},none;
    if(kind=="filter")return filter;
    if(kind=="delay")return delay;
    if(kind=="osc")return osc;
    return none;
}
inline int panelModeIndex(const var& node,const std::vector<PanelChoice>& choices){
    const auto value=node[panelModeKey(node["kind"].toString())].toString();
    for(size_t i=0;i<choices.size();++i)if(value==choices[i].value)return (int)i;
    return 0;
}
inline StringArray pluginPanelChoices(AudioProcessorParameter& parameter){
    const int steps=parameter.getNumSteps();
    if(!parameter.isDiscrete() || steps<2 || steps>16)return {};
    auto labels=parameter.getAllValueStrings();
    if(labels.size()==steps)return labels;
    labels.clear();
    for(int i=0;i<steps;++i)labels.add(parameter.getText(float(i)/float(steps-1),96));
    return labels;
}
inline String panelDecimal(double value,bool integer=false){
    if(integer)return String((int64)std::llround(value));
    const auto rounded=std::round(value*10.)/10.;
    return rounded==std::round(rounded)?String((int64)std::llround(rounded)):String(rounded,1);
}
inline String panelUnitText(double value,String unit,bool integer=false){
    if(unit.equalsIgnoreCase("Hz") && std::abs(value)>=1000.){value/=1000.;unit="kHz";integer=false;}
    if(unit.equalsIgnoreCase("ms") && std::abs(value)>=1000.){value/=1000.;unit="s";integer=false;}
    return panelDecimal(value,integer)+(unit=="%"?unit:unit.isEmpty()?String():" "+unit);
}
inline String pluginPanelText(AudioProcessorParameter& parameter,double value){
    auto text=parameter.getText((float)value,96).trim(),unit=parameter.getLabel().trim();
    if(parameter.isDiscrete())return text;
    // Hosts often include the unit in the display string and leave getLabel empty.
    const auto displayed=text.replaceCharacter(0x2212,'-');
    int end=0;
    if(displayed.startsWithChar('-') || displayed.startsWithChar('+'))++end;
    while(CharacterFunctions::isDigit(displayed[end]) || displayed[end]=='.')++end;
    const auto numeric=displayed.substring(0,end),suffix=displayed.substring(end).trim();
    if(numeric.containsAnyOf("0123456789") && !suffix.containsAnyOf("0123456789")){
        const auto amount=numeric.getDoubleValue();
        if(std::isfinite(amount) && std::abs(amount)<1.e15)return panelUnitText(amount,suffix.isEmpty()?unit:suffix);
    }
    return text;
}
inline double builtinPanelBase(const var& node,const BuiltinBinding& binding){
    const auto& spec=*binding.spec;
    if(spec.bandParameter())return eqBand(node,binding.element)->getProperty(spec.key,spec.low);
    if(spec.scale==BuiltinControl::point)return node["points"][binding.element]["y"];
    if(spec.scale==BuiltinControl::crossover)return node["cuts"][binding.element];
    return node.getProperty(spec.key,patchModuleType(node["kind"].toString())?spec.initial:spec.low);
}
inline String builtinPanelText(const var& node,const BuiltinControl& spec,double value){
    const String key(spec.key),kind=node["kind"].toString();
    if(spec.scale==BuiltinControl::toggle)return value>=.5?"On":"Off";
    if(patchModuleType(kind)){
        if(spec.names[0]!='\0'){
            const auto choices=StringArray::fromTokens(String::fromUTF8(spec.names),"|","");
            return choices[jlimit(0,choices.size()-1,roundToInt(value-spec.low))];
        }
        const auto unit=String::fromUTF8(spec.unit);
        return panelUnitText(unit=="%"?value*100.:value,unit,spec.scale==BuiltinControl::integer);
    }
    if(spec.scale==BuiltinControl::division || spec.scale==BuiltinControl::triggerDivision){
        for(int n=1;n<=256;n*=2){
            if(std::abs(value-4./n)<1.e-7)return "1/"+String(n);
            if(std::abs(value-6./n)<1.e-7)return "1/"+String(n)+"D";
            if(std::abs(value-8./(3*n))<1.e-7)return "1/"+String(n)+"T";
        }
        return panelUnitText(value,"beats");
    }
    if(key.endsWith("Hz") || spec.scale==BuiltinControl::crossover)return panelUnitText(value,"Hz");
    if(key.endsWith("Db") || (kind=="follower" && (key=="threshold" || key=="hysteresis")))return panelUnitText(value,"dB");
    if(key.endsWith("Ms") || key=="attack" || key=="decay" || key=="release" || key=="duration" || key=="smooth" || key=="hold")return panelUnitText(value,"ms");
    if(key.endsWith("Sec") || key=="loopCrossfade")return panelUnitText(value,"s");
    if(key=="rate")return panelUnitText(value,"Hz");
    if(key=="fineTune" || key=="detune")return panelUnitText(value,"ct");
    if(key=="macroModel")return MacroOscillator::modelNames()[jlimit(0,MacroOscillator::modelCount-1,roundToInt(value))];
    if(key=="macroTune" || key=="operatorTune")return panelUnitText(value,"st");
    if(key=="rootNote" && (kind=="macroOscillator" || kind=="operatorFm"))return MidiMessage::getMidiNoteName(roundToInt(value),true,true,4);
    if(key=="operatorBank" || key=="operatorVoice")return panelDecimal(value+1,true);
    if(key=="feedbackOffset")return panelDecimal(value,true);
    if(key=="tune")return panelUnitText(value,"st",kind=="osc");
    if(key=="pan" || key=="stereoWidth")return panelUnitText(value,"%");
    if(key=="q" || key=="order" || key=="seed" || key=="correlation")return panelDecimal(value,spec.scale==BuiltinControl::integer);
    return panelUnitText(value*100.,"%");
}
}
