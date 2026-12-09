#pragma once
#include <JuceHeader.h>
#include <array>

class CPU202LabAudioProcessor : public juce::AudioProcessor {
public:
    CPU202LabAudioProcessor();
    ~CPU202LabAudioProcessor() override = default;
    void prepareToPlay(double, int) override;
    void releaseResources() override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override;
    const juce::String getName() const override;
    bool acceptsMidi() const override;
    bool producesMidi() const override;
    bool isMidiEffect() const override;
    double getTailLengthSeconds() const override;
    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram(int) override;
    const juce::String getProgramName(int) override;
    void changeProgramName(int, const juce::String&) override;
    void getStateInformation(juce::MemoryBlock&) override;
    void setStateInformation(const void*, int) override;
    bool isBusesLayoutSupported(const BusesLayout&) const override;

    juce::AudioProcessorValueTreeState parameters;
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

private:
    float processFilter(float, float, float, bool);
    void resetFilter();
    double sampleRate = 44100.0;
    float phase = 0.0f, subPhase = 0.0f;
    float env = 0.0f, noteHz = 110.0f;
    int midiNote = 45;
    bool gate = false;
    std::array<float, 4> otaState{};
    float feedbackState = 0.0f;
    float blockAlpha = 0.1f, blockG = 0.1f;
    float svfIc1 = 0.0f, svfIc2 = 0.0f, svfIc1b = 0.0f, svfIc2b = 0.0f;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(CPU202LabAudioProcessor)
};
