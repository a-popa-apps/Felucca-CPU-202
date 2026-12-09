#include <JuceHeader.h>
#include "PluginProcessor.h"
#include "PluginEditor.h"

CPU202LabAudioProcessorEditor::CPU202LabAudioProcessorEditor(CPU202LabAudioProcessor& p)
    : AudioProcessorEditor(&p), processor(p), controls(p) {
    setLookAndFeel(&look);
    addAndMakeVisible(controls);
    setSize(720, 600);
}
CPU202LabAudioProcessorEditor::~CPU202LabAudioProcessorEditor() { setLookAndFeel(nullptr); }
void CPU202LabAudioProcessorEditor::paint(juce::Graphics& g) {
    g.fillAll(juce::Colour(0xff11151a));
    g.setColour(juce::Colour(0xffe6e0d2));
    g.setFont(juce::Font(juce::FontOptions(25.0f, juce::Font::bold)));
    g.drawText("CPU-202 LAB", 22, 12, 300, 38, juce::Justification::left);
    g.setColour(juce::Colour(0xff8e9aa6));
    g.setFont(juce::Font(juce::FontOptions(11.0f)));
    g.drawText("MONOPHONIC SYNTH  /  FILTER AUDITION", 24, 48, 360, 18, juce::Justification::left);
}
void CPU202LabAudioProcessorEditor::resized() {
    controls.setBounds(18, 76, getWidth() - 36, getHeight() - 90);
}
