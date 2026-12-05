#pragma once
#include <JuceHeader.h>
#include "BuiltinEffect.h"

// User patches are independent files; the complete sound also lives in the project.
namespace mixxSynthLibrary {
struct Patch {juce::String name,category;std::array<float,mixxdsp::Effect::maxParams> values{};juce::File file;};
inline juce::File folder(){return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory).getChildFile("mixx/Synth Presets");}
inline bool read(const juce::File&file,const mixxdsp::Effect&effect,Patch&result,juce::String&error){
    if(!file.existsAsFile()||file.getSize()>65536){error="Preset file is missing or too large.";return false;}
    auto data=juce::JSON::parse(file);auto* values=data["parameters"].getArray();
    if(!data.isObject()||data["format"].toString()!="mixx-synth"||!data["version"].isInt()||(int)data["version"]!=1
       ||!data["name"].isString()||!data["category"].isString()||!values||values->size()<35||values->size()>(int)effect.specs.size()){
        error="This is not a supported mixx Synth preset.";return false;}
    Patch p;p.name=data["name"].toString().trim();p.category=data["category"].toString().trim();p.file=file;
    if(p.name.isEmpty()||p.name.length()>80||p.category.isEmpty()||p.category.length()>40){error="Preset name or category is invalid.";return false;}
    for(size_t i=0;i<effect.specs.size();++i)p.values[i]=effect.specs[i].initial;
    for(int i=0;i<values->size();++i){const auto&v=values->getReference(i);const auto&s=effect.specs[(size_t)i];
        const double x=(double)v;if(!(v.isInt()||v.isDouble())||!std::isfinite(x)||x<s.min||x>s.max||(!s.choices.empty()&&x!=std::round(x))){error="Preset contains an invalid parameter.";return false;}
        p.values[(size_t)i]=(float)x;}
    result=std::move(p);error.clear();return true;
}
inline bool write(const juce::File&file,const mixxdsp::Effect&effect,juce::String name,juce::String category,juce::String&error){
    name=name.trim();category=category.trim();if(name.isEmpty()||name.length()>80||category.isEmpty()||category.length()>40){error="Enter a name of 1 to 80 characters.";return false;}
    if(!file.getParentDirectory().createDirectory()){error="Could not create the preset folder.";return false;}
    auto*data=new juce::DynamicObject;juce::var value(data);data->setProperty("format","mixx-synth");data->setProperty("version",1);
    data->setProperty("name",name);data->setProperty("category",category);juce::Array<juce::var> params;
    for(size_t i=0;i<effect.specs.size();++i)params.add(effect.get((int)i));data->setProperty("parameters",params);
    juce::TemporaryFile temp(file);if(!temp.getFile().replaceWithText(juce::JSON::toString(value))||!temp.overwriteTargetFileWithTemporary()){
        error="Could not save the preset.";return false;}error.clear();return true;
}
}
