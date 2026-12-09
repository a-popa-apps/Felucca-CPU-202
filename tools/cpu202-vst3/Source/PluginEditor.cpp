#include <JuceHeader.h>
#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace {
const std::array<const char*, 11> parameterIDs = {
    "cutoff", "resonance", "pulseWidth", "sub", "drive",
    "attack", "decay", "sustain", "release", "level", "unused"
};
const std::array<const char*, 11> parameterNames = {
    "CUTOFF", "RESONANCE", "PULSE WIDTH", "SUB MIX", "DRIVE",
    "ATTACK", "DECAY", "SUSTAIN", "RELEASE", "OUTPUT", ""
};
}

CPU202LabAudioProcessorEditor::CPU202LabAudioProcessorEditor(CPU202LabAudioProcessor& p)
    : AudioProcessorEditor(&p), processor(p) {
    setLookAndFeel(&look);
    look.setColour(juce::Slider::rotarySliderFillColourId, juce::Colour(0xffd49a54));
    look.setColour(juce::Slider::rotarySliderOutlineColourId, juce::Colour(0xff46515b));
    look.setColour(juce::Slider::thumbColourId, juce::Colour(0xfff0dfc0));
    look.setColour(juce::Label::textColourId, juce::Colour(0xffd8d2c7));
    look.setColour(juce::ComboBox::backgroundColourId, juce::Colour(0xff202830));
    look.setColour(juce::ComboBox::textColourId, juce::Colour(0xfff0dfc0));
    look.setColour(juce::ComboBox::outlineColourId, juce::Colour(0xff53606b));

    waveChoice.addItem("SAW", 1);
    waveChoice.addItem("PULSE", 2);
    filterChoice.addItem("SVF", 1);
    filterChoice.addItem("OTA CASCADE", 2);
    addAndMakeVisible(waveChoice);
    addAndMakeVisible(filterChoice);
    waveLabel.setText("WAVEFORM", juce::dontSendNotification);
    filterLabel.setText("FILTER", juce::dontSendNotification);
    waveLabel.setJustificationType(juce::Justification::centredLeft);
    filterLabel.setJustificationType(juce::Justification::centredLeft);
    addAndMakeVisible(waveLabel);
    addAndMakeVisible(filterLabel);
    waveAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(processor.parameters, "wave", waveChoice);
    filterAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(processor.parameters, "filter", filterChoice);

    for (size_t i = 0; i < sliders.size(); ++i) {
        if (i >= 10) {
            sliders[i].setVisible(false);
            labels[i].setVisible(false);
            continue;
        }
        styleSlider(sliders[i], parameterNames[i]);
        addAndMakeVisible(sliders[i]);
        labels[i].setText(parameterNames[i], juce::dontSendNotification);
        labels[i].setJustificationType(juce::Justification::centred);
        addAndMakeVisible(labels[i]);
        attachments[i] = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
            processor.parameters, parameterIDs[i], sliders[i]);
    }
    setSize(720, 600);
}

CPU202LabAudioProcessorEditor::~CPU202LabAudioProcessorEditor() { setLookAndFeel(nullptr); }

void CPU202LabAudioProcessorEditor::styleSlider(juce::Slider& slider, const juce::String&) {
    slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 76, 20);
    slider.setColour(juce::Slider::textBoxTextColourId, juce::Colour(0xffd8d2c7));
    slider.setColour(juce::Slider::textBoxBackgroundColourId, juce::Colour(0xff171d23));
    slider.setColour(juce::Slider::textBoxOutlineColourId, juce::Colour(0xff38434d));
}

void CPU202LabAudioProcessorEditor::paint(juce::Graphics& g) {
    g.fillAll(juce::Colour(0xff11151a));
    g.setColour(juce::Colour(0xffd49a54));
    g.fillRect(18, 65, getWidth() - 36, 1);
    g.setColour(juce::Colour(0xffe6e0d2));
    g.setFont(juce::Font(juce::FontOptions(25.0f, juce::Font::bold)));
    g.drawText("CPU-202 LAB", 22, 12, 300, 38, juce::Justification::left);
    g.setColour(juce::Colour(0xff8e9aa6));
    g.setFont(juce::Font(juce::FontOptions(11.0f)));
    g.drawText("MONOPHONIC SYNTH  /  FILTER AUDITION", 24, 48, 360, 18, juce::Justification::left);
    g.setColour(juce::Colour(0xff202830));
    g.fillRoundedRectangle(18.0f, 82.0f, (float)getWidth() - 36.0f, (float)getHeight() - 100.0f, 8.0f);
    g.setColour(juce::Colour(0xff65717c));
    g.setFont(juce::Font(juce::FontOptions(10.0f, juce::Font::bold)));
    g.drawText("OSCILLATOR & FILTER", 34, 92, 240, 16, juce::Justification::left);
    g.drawText("AMPLIFIER ENVELOPE", 34, 326, 240, 16, juce::Justification::left);
}

void CPU202LabAudioProcessorEditor::resized() {
    const int left = 34;
    const int top = 116;
    const int colWidth = (getWidth() - 68) / 5;
    waveLabel.setBounds(left, top, 95, 18);
    waveChoice.setBounds(left, top + 20, 112, 28);
    filterLabel.setBounds(left + colWidth * 2, top, 95, 18);
    filterChoice.setBounds(left + colWidth * 2, top + 20, 150, 28);

    for (int i = 0; i < 5; ++i) {
        const int x = left + i * colWidth;
        labels[(size_t)i].setBounds(x, 180, colWidth - 8, 20);
        sliders[(size_t)i].setBounds(x + 2, 198, colWidth - 12, 112);
    }
    for (int i = 5; i < 10; ++i) {
        const int col = i - 5;
        const int x = left + col * colWidth;
        labels[(size_t)i].setBounds(x, 356, colWidth - 8, 20);
        sliders[(size_t)i].setBounds(x + 2, 374, colWidth - 12, 112);
    }
}
