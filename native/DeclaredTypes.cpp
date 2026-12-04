#include "Chain.h"
#include <public.sdk/source/vst/hosting/module.h>
#include <pluginterfaces/vst/ivstaudioprocessor.h>

namespace vstools {
var declaredTypes(const File& file) {
    Array<var> result;
    StringArray vendors;
    String factoryVendor;
    if (file.hasFileExtension("vst3")) {
        std::string error;
        auto module = VST3::Hosting::Module::create(file.getFullPathName().toStdString(), error);
        require(module != nullptr, String(error));
        const auto& factory = module->getFactory();
        factoryVendor = String(factory.info().vendor()).trim();
        for (const auto& info : factory.classInfos())
            if (info.category() == kVstAudioEffectClass) {
                result.add(String(info.subCategoriesString()));
                vendors.addIfNotAlreadyThere(String(info.vendor()).trim(), true);
            }
    }
#if JUCE_PLUGINHOST_VST
    else if (file.hasFileExtension("dll")) {
        VSTPluginFormat format;
        OwnedArray<PluginDescription> types;
        format.findAllTypesForFile(types, file.getFullPathName());
        for (auto* type : types) {
            result.add(type->isInstrument ? "Instrument|" + type->category : type->category);
            vendors.addIfNotAlreadyThere(type->manufacturerName.trim(), true);
        }
    }
#endif
    require(!result.isEmpty(), "Module returned no audio classes.");
    vendors.removeEmptyStrings();
    auto vendor = vendors.size() == 1 ? vendors[0] : factoryVendor;
    if (vendor.isEmpty()) vendor = vendors.joinIntoString(" / ");
    return object({{"Declarations", result}, {"Vendor", vendor}});
}
}
