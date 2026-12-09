#pragma once
#include <JuceHeader.h>
#include "PluginProcessor.h"

class CPU202LabAudioProcessorEditor : public juce::AudioProcessorEditor {
public:
    explicit CPU202LabAudioProcessorEditor(CPU202LabAudioProcessor&);
    ~CPU202LabAudioProcessorEditor() override;
    void paint(juce::Graphics&) override;
    void resized() override;
private:
    CPU202LabAudioProcessor& processor;
    juce::GenericAudioProcessorEditor controls;
    juce::LookAndFeel_V4 look;
};
