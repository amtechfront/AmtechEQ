#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>
#include "EQDsp.h"
#include "Analyzer.h"

class AmtechEQProcessor : public juce::AudioProcessor,
                          private juce::AudioProcessorValueTreeState::Listener,
                          private juce::Timer
{
public:
    enum PhaseMode { ZeroLatency = 0, Natural = 1, Linear = 2 };
    static constexpr int chunkSize = 64;
    static constexpr int maxChunk = chunkSize * 2;   // no modo natural o bloco é processado a 2x

    AmtechEQProcessor();
    ~AmtechEQProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Amtech EQ"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    // ---- parâmetros ----
    static juce::String bandId (int band, const char* name) { return "b" + juce::String (band + 1) + "_" + name; }
    amtech::BandParams readBand (int index) const;
    double getResponseDb (double freqHz) const;
    void setParamPlain (const juce::String& id, float plainValue);
    float getParamPlain (const juce::String& id) const;
    void resetBand (int index);

    // ---- analisador / colisão ----
    float getPreDb (int i) const noexcept  { return analyzerPre.get (i); }
    float getPostDb (int i) const noexcept { return analyzerPost.get (i); }
    void getOthersMaxDb (std::array<float, amtech::analyzerBins>& out) const;
    int getInstanceNumber() const noexcept { return instanceNumber; }

    // ---- EQ Match ----
    void startCapture (int kind);       // 1 = fonte, 2 = referência
    void stopCapture();
    int  getCaptureKind() const noexcept { return captureKind.load(); }
    bool hasSourceCapture() const noexcept    { return hasSrc; }
    bool hasReferenceCapture() const noexcept { return hasRef; }
    int  applyMatch (int maxBands = 8);   // devolve quantas bandas criou
    void clearMatch();

    // ---- histórico, A/B ----
    void commitEdit();
    void undo();
    void redo();
    bool canUndo() const noexcept { return histIdx > 0; }
    bool canRedo() const noexcept { return histIdx + 1 < (int) history.size(); }
    void toggleAB();
    int  getAB() const noexcept { return abCurrent; }

    // ---- MIDI learn ----
    void armLearn (bool shouldArm)       { learnArmed = shouldArm; if (! shouldArm) learnTarget = -1; }
    bool isLearnArmed() const noexcept   { return learnArmed.load(); }
    void setLearnTarget (const juce::String& paramId);
    void clearMidiMap();
    int  midiMapCount() const;

    juce::AudioProcessorValueTreeState apvts;

private:
    struct BandPtrs
    {
        std::atomic<float> *on, *type, *freq, *gain, *q, *slope, *mode, *dyn, *sc, *thr, *range, *atk, *rel;
    };

    struct BandState
    {
        amtech::BandParams params;
        std::array<amtech::Biquad, amtech::maxStages> stages;
        int numStages = 0;
        double lastFs = 0.0;
        amtech::Biquad detector;
        double detFreq = -1.0, detQ = -1.0, detFs = 0.0;
        int detType = -1;
        double env = 0.0;
        bool active = false, needsDesign = true;

        void resetStages() noexcept
        {
            for (auto& s : stages) s.reset();
            detector.reset();
        }
    };

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

    void parameterChanged (const juce::String&, float) override { irDirty = true; gainDirty = true; }
    void timerCallback() override;

    std::array<amtech::BandParams, amtech::numBands> readAll() const;
    void runDetectors (const std::array<amtech::BandParams, amtech::numBands>& now,
                       const float* l, const float* r, const float* sl, const float* sr, int n);
    void processIIR (const std::array<amtech::BandParams, amtech::numBands>& now, float* l, float* r, int n, double fs);
    void processBand (BandState& b, const amtech::BandParams& p, float* l, float* r, int n, double fs);
    void processZeroLatency (float* l, float* r, const float* sl, const float* sr, int n);
    void processNatural (juce::AudioBuffer<float>& mainBuf, float* l, float* r, const float* sl, const float* sr, int n);
    void processLinear (float* l, float* r, const float* sl, const float* sr, int n);
    void processSolo (float* l, float* r, int n, int soloBand);
    void handleMidi (juce::MidiBuffer& midi);

    void rebuildLinearIR();
    void updateAutoGain();
    void accumulateCapture();

    std::array<BandPtrs, amtech::numBands> ptrs {};
    std::array<BandState, amtech::numBands> bands;
    std::array<std::atomic<float>, amtech::numBands> envPub {};
    std::array<float, amtech::numBands> envBuilt {};
    std::atomic<float> *phaseModePtr = nullptr, *linSizePtr = nullptr, *outGainPtr = nullptr, *autoGainPtr = nullptr,
                       *soloPtr = nullptr, *anSpeedPtr = nullptr;

    // fase linear: 4 convolvers mono (L->L, R->R e os cruzados, usados só com bandas Mid/Side)
    juce::dsp::Convolution convLL, convRR, convLR, convRL;
    juce::AudioBuffer<float> firTmp;
    std::atomic<bool> irDirty { true }, gainDirty { true }, linearReady { false }, crossUsed { false };
    std::atomic<int> loadedSize { 0 };

    // fase natural: processamento a 2x (sem a distorção dos filtros perto de Nyquist)
    juce::dsp::Oversampling<float> oversampler;

    amtech::Biquad soloBq;
    int lastSolo = 0;

    std::atomic<double> currentSampleRate { 44100.0 };
    int maxBlockSize = 512;
    float prevOutGain = 1.0f;
    std::atomic<float> autoGainDb { 0.0f };
    int tick = 0;

    amtech::SpectrumChannel analyzerPre, analyzerPost;
    std::vector<float> monoTmp;

    // EQ Match
    std::atomic<int> captureKind { 0 };
    std::array<double, amtech::analyzerBins> capAcc {};
    int capCount = 0;
    std::array<float, amtech::analyzerBins> matchSrc {}, matchRef {};
    bool hasSrc = false, hasRef = false;

    // histórico e A/B
    std::vector<juce::ValueTree> history;
    int histIdx = 0;
    juce::ValueTree abSlot[2];
    int abCurrent = 0;

    // MIDI learn: cc -> índice do parâmetro (-1 = livre)
    std::array<std::atomic<int>, 128> midiMap {};
    std::atomic<bool> learnArmed { false };
    std::atomic<int> learnTarget { -1 };

    // registro das instâncias (para detectar colisões entre faixas)
    static juce::CriticalSection hubLock;
    static std::vector<AmtechEQProcessor*> hubList;
    int instanceNumber = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AmtechEQProcessor)
};
