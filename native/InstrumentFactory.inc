static const FUID instrumentID (0xABCDEF01, 0x9182FAEB, 0x56737074, 0x5267496E);
        static const FUID instrumentControllerID (0xABCDEF01, 0x1234ABCD, 0x56737074, 0x5267496E);
        static const PClassInfo2 instrumentClass { instrumentID, PClassInfo::kManyInstances,
            kVstAudioEffectClass, "RigLoom Instrument", Vst::kSimpleModeSupported, "Instrument|Synth",
            JucePlugin_Manufacturer, JucePlugin_VersionString, kVstVersionString };
        static const PClassInfo2 instrumentController { instrumentControllerID, PClassInfo::kManyInstances,
            kVstComponentControllerClass, "RigLoom Instrument", Vst::kSimpleModeSupported, "Instrument|Synth",
            JucePlugin_Manufacturer, JucePlugin_VersionString, kVstVersionString };
        const auto makeInstrumentEntry = [] { return ClassEntry { instrumentClass, [] (const VSTComSmartPtr<Vst::IHostApplication>& h,
                                                                      const RunLoop& l) -> FUnknown* {
            const juce::ScopedValueSetter<bool> instrumentScope (::rigLoomInstrument, true);
            return static_cast<Vst::IAudioProcessor*> (new JuceVST3Component (h, l));
        } }; };
        const auto makeInstrumentControllerEntry = [] { return ClassEntry { instrumentController, [] (const VSTComSmartPtr<Vst::IHostApplication>& h,
                                                                                     const RunLoop& l) -> FUnknown* {
            return static_cast<Vst::IEditController*> (new JuceVST3EditController (h, l));
        } }; };
