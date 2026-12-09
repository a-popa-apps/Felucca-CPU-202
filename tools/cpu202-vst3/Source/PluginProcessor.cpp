#include <JuceHeader.h>
#include <cmath>
#include <array>
#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace {
constexpr float kPi = 3.14159265358979323846f;
constexpr float kMinCutoff = 30.0f;
constexpr float kMaxCutoff = 16000.0f;

float polyBlep(float t, float dt) {
    if (t < dt) {
        t /= dt;
        return t + t - t * t - 1.0f;
    }
    if (t > 1.0f - dt) {
        t = (t - 1.0f) / dt;
        return t * t + t + t + 1.0f;
    }
    return 0.0f;
}

float saw(float phase, float dt) {
    float y = 2.0f * phase - 1.0f;
    y -= polyBlep(phase, dt);
    return y;
}

float pulse(float phase, float dt, float width) {
    float y = phase < width ? 1.0f : -1.0f;
    y += polyBlep(phase, dt);
    float t = std::fmod(phase - width + 1.0f, 1.0f);
    y -= polyBlep(t, dt);
    return y;
}

float softClip(float x) {
    // Host floating-point equivalent of the firmware's bounded soft clip.
    return std::tanh(x * 1.15f) / std::tanh(1.15f);
}

float otaAlpha(float cutoff, double sampleRate) {
    // Solve the same four-stage TPT cascade calibration target used by
    // tools/gen_tables.py: each pole is 2^(-1/8) at the requested cutoff.
    const double f = juce::jlimit(1.0, sampleRate * 0.45, (double) cutoff) / sampleRate;
    const double w = 2.0 * juce::MathConstants<double>::pi * f;
    const double target = std::pow(2.0, -1.0 / 8.0);
    auto magnitude = [w](double g) {
        const double numerator = 2.0 * g * std::cos(w * 0.5);
        const double re = (1.0 + g) + (g - 1.0) * std::cos(w);
        const double im = -(g - 1.0) * std::sin(w);
        return std::abs(numerator) / std::hypot(re, im);
    };
    double lo = 1.0e-9, hi = 1024.0;
    for (int i = 0; i < 64; ++i) {
        const double mid = (lo + hi) * 0.5;
        if (magnitude(mid) < target) lo = mid; else hi = mid;
    }
    const double g = (lo + hi) * 0.5;
    return (float) (g / (1.0 + g));
}
}

CPU202LabAudioProcessor::CPU202LabAudioProcessor()
    : AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      parameters(*this, nullptr, "CPU202", createParameterLayout()) {}

juce::AudioProcessorValueTreeState::ParameterLayout CPU202LabAudioProcessor::createParameterLayout() {
    using APF = juce::AudioParameterFloat;
    using Choice = juce::AudioParameterChoice;
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> p;
    p.push_back(std::make_unique<Choice>("wave", "Wave", juce::StringArray{"Saw", "Pulse"}, 0));
    p.push_back(std::make_unique<Choice>("filter", "Filter", juce::StringArray{"SVF", "OTA Cascade"}, 1));
    p.push_back(std::make_unique<APF>("cutoff", "Cutoff", juce::NormalisableRange<float>(kMinCutoff, kMaxCutoff, 0.01f, 0.28f), 1800.0f, "Hz"));
    p.push_back(std::make_unique<APF>("resonance", "Resonance", juce::NormalisableRange<float>(0.0f, 127.0f, 0.01f), 24.0f));
    p.push_back(std::make_unique<APF>("pulseWidth", "Pulse Width", juce::NormalisableRange<float>(0.05f, 0.95f, 0.001f), 0.5f));
    p.push_back(std::make_unique<APF>("sub", "Sub Mix", juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.0f));
    p.push_back(std::make_unique<APF>("drive", "Drive", juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.0f));
    p.push_back(std::make_unique<APF>("attack", "Attack", juce::NormalisableRange<float>(0.001f, 5.0f, 0.001f, 0.35f), 0.01f, "s"));
    p.push_back(std::make_unique<APF>("decay", "Decay", juce::NormalisableRange<float>(0.005f, 8.0f, 0.001f, 0.35f), 0.25f, "s"));
    p.push_back(std::make_unique<APF>("sustain", "Sustain", juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.75f));
    p.push_back(std::make_unique<APF>("release", "Release", juce::NormalisableRange<float>(0.005f, 10.0f, 0.001f, 0.35f), 0.3f, "s"));
    p.push_back(std::make_unique<APF>("level", "Output", juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.7f));
    return {p.begin(), p.end()};
}

void CPU202LabAudioProcessor::prepareToPlay(double sr, int) {
    sampleRate = sr > 1000.0 ? sr : 44100.0;
    phase = subPhase = 0.0f;
    env = 0.0f;
    gate = false;
    resetFilter();
}

void CPU202LabAudioProcessor::releaseResources() {}

void CPU202LabAudioProcessor::resetFilter() {
    otaState.fill(0.0f);
    feedbackState = 0.0f;
    svfIc1 = svfIc2 = 0.0f;
}

float CPU202LabAudioProcessor::processFilter(float input, float cutoff, float resonance, bool ota) {
    const float res = juce::jlimit(0.0f, 1.2f, resonance / 127.0f * 1.2f);
    if (ota) {
        const float alpha = otaAlpha(cutoff, sampleRate);
        float x = juce::jlimit(-1.0f, 1.0f, input - feedbackState * res);
        for (auto& state : otaState) {
            const float y = alpha * x + (1.0f - alpha) * state;
            state = juce::jlimit(-1.5f, 1.5f, 2.0f * y - state);
            x = y;
        }
        feedbackState = x;
        return softClip(x * (1.0f + res));
    }

    // Trapezoidal state-variable low-pass, cascaded at the two
    // Butterworth Q values used by the firmware's default SVF design.
    const float g = std::tan(kPi * juce::jlimit(1.0f, (float) sampleRate * 0.45f, cutoff) / (float) sampleRate);
    const float k1 = 1.0f / 0.5412f;
    const float k2 = 1.0f / 1.3065f;
    float x = juce::jlimit(-1.0f, 1.0f, input - svfIc2 * res);
    auto stage = [g](float in, float k, float& ic1, float& ic2) {
        const float a1 = 1.0f / (1.0f + g * (g + k));
        const float v1 = a1 * ic1 + a1 * g * (in - ic2);
        const float v2 = ic2 + g * v1;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;
        return v2;
    };
    float y = stage(x, k1, svfIc1, svfIc2);
    // Independent second section has its own integrator state.
    y = stage(y, k2, svfIc1b, svfIc2b);
    return softClip(y * (1.0f + res));
}

void CPU202LabAudioProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) {
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    const int channels = buffer.getNumChannels();
    for (int c = 0; c < channels; ++c) buffer.clear(c, 0, n);

    auto get = [this](const char* id) { return parameters.getRawParameterValue(id)->load(); };
    const bool isPulse = get("wave") >= 0.5f;
    const bool ota = get("filter") >= 0.5f;
    const float cutoff = get("cutoff");
    const float resonance = get("resonance");
    const float pw = get("pulseWidth");
    const float subMix = get("sub");
    const float drive = get("drive");
    const float attack = get("attack");
    const float decay = get("decay");
    const float sustain = get("sustain");
    const float release = get("release");
    const float level = get("level");
    const float mainMix = 1.0f - subMix;
    const float invRate = 1.0f / (float) sampleRate;
    const float alpha = otaAlpha(cutoff, sampleRate);
    const float g = std::tan(kPi * juce::jlimit(1.0f, (float) sampleRate * 0.45f, cutoff) / (float) sampleRate);
    juce::MidiBuffer::Iterator it(midi);
    juce::MidiMessage msg;
    int eventPos = 0;
    bool hasEvent = it.getNextEvent(msg, eventPos);

    for (int i = 0; i < n; ++i) {
        while (hasEvent && eventPos <= i) {
            if (msg.isNoteOn()) {
                midiNote = msg.getNoteNumber();
                noteHz = (float) juce::MidiMessage::getMidiNoteInHertz(midiNote);
                gate = true;
            } else if (msg.isNoteOff() && msg.getNoteNumber() == midiNote) {
                gate = false;
            } else if (msg.isAllNotesOff() || msg.isAllSoundOff()) {
                gate = false;
            }
            hasEvent = it.getNextEvent(msg, eventPos);
        }

        if (gate) {
            if (env < 1.0f) env = juce::jmin(1.0f, env + invRate / attack);
            else env += (sustain - env) * juce::jmin(1.0f, invRate / decay);
        } else if (env > 0.0f) {
            env = juce::jmax(0.0f, env - invRate / release);
        }

        const float dt = juce::jlimit(1.0e-6f, 0.49f, noteHz * invRate);
        float osc = isPulse ? pulse(phase, dt, pw) : saw(phase, dt);
        float sub = pulse(subPhase, dt * 0.5f, 0.5f);
        phase += dt; if (phase >= 1.0f) phase -= 1.0f;
        subPhase += dt * 0.5f; if (subPhase >= 1.0f) subPhase -= 1.0f;
        float x = osc * mainMix + sub * subMix;
        if (drive > 0.0f) x = softClip(x * (1.0f + drive * 5.0f));
        const float y = processFilter(x, cutoff, resonance, ota) * env * level * 0.25f;
        for (int c = 0; c < channels; ++c) buffer.setSample(c, i, y);
    }
    midi.clear();
    (void) alpha;
    (void) g;
}

juce::AudioProcessorEditor* CPU202LabAudioProcessor::createEditor() { return new CPU202LabAudioProcessorEditor(*this); }
bool CPU202LabAudioProcessor::hasEditor() const { return true; }
const juce::String CPU202LabAudioProcessor::getName() const { return "CPU-202 Lab"; }
bool CPU202LabAudioProcessor::acceptsMidi() const { return true; }
bool CPU202LabAudioProcessor::producesMidi() const { return false; }
bool CPU202LabAudioProcessor::isMidiEffect() const { return false; }
double CPU202LabAudioProcessor::getTailLengthSeconds() const { return 10.0; }
int CPU202LabAudioProcessor::getNumPrograms() { return 1; }
int CPU202LabAudioProcessor::getCurrentProgram() { return 0; }
void CPU202LabAudioProcessor::setCurrentProgram(int) {}
const juce::String CPU202LabAudioProcessor::getProgramName(int) { return {}; }
void CPU202LabAudioProcessor::changeProgramName(int, const juce::String&) {}
void CPU202LabAudioProcessor::getStateInformation(juce::MemoryBlock& dest) {
    auto state = parameters.copyState();
    std::unique_ptr<juce::XmlElement> xml(state.createXml());
    copyXmlToBinary(*xml, dest);
}
void CPU202LabAudioProcessor::setStateInformation(const void* data, int size) {
    std::unique_ptr<juce::XmlElement> xml(getXmlFromBinary(data, size));
    if (xml && xml->hasTagName(parameters.state.getType())) parameters.replaceState(juce::ValueTree::fromXml(*xml));
}
bool CPU202LabAudioProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const {
    return layouts.getMainOutputChannelSet() == juce::AudioChannelSet::mono()
        || layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new CPU202LabAudioProcessor(); }
