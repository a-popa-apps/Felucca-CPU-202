#pragma once
#include <JuceHeader.h>
#include "PluginProcessor.h"
#include <array>
#include <memory>

class CPU202LabAudioProcessorEditor : public juce::AudioProcessorEditor {
public:
    explicit CPU202LabAudioProcessorEditor(CPU202LabAudioProcessor&);
    ~CPU202LabAudioProcessorEditor() override;
    void paint(juce::Graphics&) override;
    void resized() override;
private:
    void styleSlider(juce::Slider&, const juce::String&);
    CPU202LabAudioProcessor& processor;
    juce::LookAndFeel_V4 look;
    juce::ComboBox waveChoice, filterChoice;
    juce::Label waveLabel, filterLabel;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> waveAttachment, filterAttachment;
    std::array<juce::Slider, 11> sliders;
    std::array<juce::Label, 11> labels;
    std::array<std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>, 11> attachments;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(CPU202LabAudioProcessorEditor)
};
