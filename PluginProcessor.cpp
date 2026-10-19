#include "PluginProcessor.h"
#include "PluginEditor.h"

using namespace amtech;

juce::CriticalSection AmtechEQProcessor::hubLock;
std::vector<AmtechEQProcessor*> AmtechEQProcessor::hubList;

//==============================================================================
AmtechEQProcessor::AmtechEQProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",     juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output",    juce::AudioChannelSet::stereo(), true)
                          .withInput  ("Sidechain", juce::AudioChannelSet::stereo(), false)),
      apvts (*this, nullptr, "PARAMS", createLayout()),
      oversampler (2, 1, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true, true)
{
    for (int i = 0; i < numBands; ++i)
    {
        auto get = [&] (const char* name) { return apvts.getRawParameterValue (bandId (i, name)); };
        ptrs[(size_t) i] = { get ("on"), get ("type"), get ("freq"), get ("gain"), get ("q"), get ("slope"), get ("mode"),
                             get ("dyn"), get ("sc"), get ("thr"), get ("range"), get ("atk"), get ("rel") };
        envPub[(size_t) i].store (0.0f);
    }

    phaseModePtr = apvts.getRawParameterValue ("phase_mode");
    linSizePtr   = apvts.getRawParameterValue ("lin_size");
    outGainPtr   = apvts.getRawParameterValue ("out_gain");
    autoGainPtr  = apvts.getRawParameterValue ("auto_gain");
    soloPtr      = apvts.getRawParameterValue ("solo_band");
    anSpeedPtr   = apvts.getRawParameterValue ("an_speed");

    for (auto& m : midiMap) m.store (-1);

    for (auto* p : getParameters())
        if (auto* pp = dynamic_cast<juce::AudioProcessorParameterWithID*> (p))
            apvts.addParameterListener (pp->paramID, this);

    history.push_back (apvts.copyState());

    {
        const juce::ScopedLock sl (hubLock);
        hubList.push_back (this);
        static int counter = 0;
        instanceNumber = ++counter;
    }

    startTimerHz (30);
}

AmtechEQProcessor::~AmtechEQProcessor()
{
    stopTimer();

    {
        const juce::ScopedLock sl (hubLock);
        hubList.erase (std::remove (hubList.begin(), hubList.end(), this), hubList.end());
    }

    for (auto* p : getParameters())
        if (auto* pp = dynamic_cast<juce::AudioProcessorParameterWithID*> (p))
            apvts.removeParameterListener (pp->paramID, this);
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout AmtechEQProcessor::createLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout layout;

    auto skewed = [] (float lo, float hi, float centre, float step = 0.0f)
    {
        NormalisableRange<float> r (lo, hi, step);
        r.setSkewForCentre (centre);
        return r;
    };

    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { "phase_mode", 1 }, "Modo de Fase",
                                                        StringArray { "Latencia zero", "Natural", "Fase linear" }, 0));
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { "lin_size", 1 }, "Qualidade Fase Linear",
                                                        StringArray { "Media (4096)", "Alta (8192)", "Maxima (16384)" }, 1));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { "out_gain", 1 }, "Ganho de Saida",
                                                       NormalisableRange<float> (-24.0f, 24.0f, 0.1f), 0.0f,
                                                       AudioParameterFloatAttributes().withLabel ("dB")));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { "auto_gain", 1 }, "Ganho Automatico", false));
    layout.add (std::make_unique<AudioParameterInt> (ParameterID { "solo_band", 1 }, "Solo de Banda", 0, numBands, 0,
                                                     AudioParameterIntAttributes().withAutomatable (false)));

    const auto noAuto = AudioParameterChoiceAttributes().withAutomatable (false);
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { "an_mode", 1 }, "Analisador",
                                                        StringArray { "Desligado", "Antes", "Depois", "Antes e depois" }, 2, noAuto));
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { "an_speed", 1 }, "Velocidade do Analisador",
                                                        StringArray { "Lento", "Medio", "Rapido" }, 1, noAuto));
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { "disp_range", 1 }, "Escala de dB",
                                                        StringArray { "6 dB", "12 dB", "18 dB", "30 dB" }, 2, noAuto));
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { "an_tilt", 1 }, "Inclinacao do Analisador",
                                                        StringArray { "0 dB/oit", "3 dB/oit", "4,5 dB/oit", "6 dB/oit" }, 1, noAuto));

    const StringArray typeNames  { "Sino", "Shelf grave", "Shelf agudo", "Corte grave", "Corte agudo", "Notch", "Passa-banda", "Tilt" };
    const StringArray slopeNames { "6 dB/oit", "12 dB/oit", "18 dB/oit", "24 dB/oit", "36 dB/oit", "48 dB/oit", "72 dB/oit", "96 dB/oit", "Brickwall" };
    const StringArray modeNames  { "Estereo", "Esquerdo", "Direito", "Mid", "Side" };

    // Bandas 1 a 4 já vêm ligadas (planas), as outras ficam desligadas.
    const int   defType[4] = { LowShelf, Bell, Bell, HighShelf };
    const float defFreq[4] = { 100.0f, 500.0f, 2500.0f, 8000.0f };

    for (int i = 0; i < numBands; ++i)
    {
        const String id = "b" + String (i + 1) + "_";
        const String nm = "Banda " + String (i + 1) + " ";

        layout.add (std::make_unique<AudioParameterBool> (ParameterID { id + "on", 1 }, nm + "Ligada", i < 4));
        layout.add (std::make_unique<AudioParameterChoice> (ParameterID { id + "type", 1 }, nm + "Tipo", typeNames, i < 4 ? defType[i] : (int) Bell));
        layout.add (std::make_unique<AudioParameterFloat> (ParameterID { id + "freq", 1 }, nm + "Freq",
                                                           skewed (10.0f, 30000.0f, 1000.0f), i < 4 ? defFreq[i] : 1000.0f,
                                                           AudioParameterFloatAttributes().withLabel ("Hz")));
        layout.add (std::make_unique<AudioParameterFloat> (ParameterID { id + "gain", 1 }, nm + "Ganho",
                                                           NormalisableRange<float> (-30.0f, 30.0f, 0.1f), 0.0f,
                                                           AudioParameterFloatAttributes().withLabel ("dB")));
        layout.add (std::make_unique<AudioParameterFloat> (ParameterID { id + "q", 1 }, nm + "Q",
                                                           skewed (0.025f, 40.0f, 1.0f, 0.001f), 0.707f));
        layout.add (std::make_unique<AudioParameterChoice> (ParameterID { id + "slope", 1 }, nm + "Inclinacao", slopeNames, 1));
        layout.add (std::make_unique<AudioParameterChoice> (ParameterID { id + "mode", 1 }, nm + "Canal", modeNames, 0));
        layout.add (std::make_unique<AudioParameterBool> (ParameterID { id + "dyn", 1 }, nm + "Dinamica", false));
        layout.add (std::make_unique<AudioParameterBool> (ParameterID { id + "sc", 1 }, nm + "Sidechain", false));
        layout.add (std::make_unique<AudioParameterFloat> (ParameterID { id + "thr", 1 }, nm + "Limiar",
                                                           NormalisableRange<float> (-60.0f, 0.0f, 0.1f), -30.0f,
                                                           AudioParameterFloatAttributes().withLabel ("dB")));
        layout.add (std::make_unique<AudioParameterFloat> (ParameterID { id + "range", 1 }, nm + "Alcance",
                                                           NormalisableRange<float> (-30.0f, 30.0f, 0.1f), -6.0f,
                                                           AudioParameterFloatAttributes().withLabel ("dB")));
        layout.add (std::make_unique<AudioParameterFloat> (ParameterID { id + "atk", 1 }, nm + "Ataque",
                                                           skewed (1.0f, 200.0f, 20.0f, 0.1f), 10.0f,
                                                           AudioParameterFloatAttributes().withLabel ("ms")));
        layout.add (std::make_unique<AudioParameterFloat> (ParameterID { id + "rel", 1 }, nm + "Release",
                                                           skewed (10.0f, 2000.0f, 150.0f, 1.0f), 150.0f,
                                                           AudioParameterFloatAttributes().withLabel ("ms")));
    }

    return layout;
}

//==============================================================================
BandParams AmtechEQProcessor::readBand (int index) const
{
    const auto& q = ptrs[(size_t) index];
    BandParams p;
    p.on         = q.on->load() > 0.5f;
    p.type       = (int) q.type->load();
    p.freq       = q.freq->load();
    p.gain       = q.gain->load();
    p.q          = q.q->load();
    p.slopeIndex = (int) q.slope->load();
    p.mode       = (int) q.mode->load();
    p.dyn        = q.dyn->load() > 0.5f;
    p.sc         = q.sc->load() > 0.5f;
    p.thr        = q.thr->load();
    p.range      = q.range->load();
    p.atk        = q.atk->load();
    p.rel        = q.rel->load();
    return p;
}

std::array<BandParams, numBands> AmtechEQProcessor::readAll() const
{
    std::array<BandParams, numBands> a;
    for (int i = 0; i < numBands; ++i) a[(size_t) i] = readBand (i);
    return a;
}

double AmtechEQProcessor::getResponseDb (double freqHz) const
{
    const double fs = currentSampleRate.load();
    const double w = juce::MathConstants<double>::twoPi * freqHz / fs;
    double mag = 1.0;

    for (int i = 0; i < numBands; ++i)
    {
        const auto p = readBand (i);
        if (! p.on) continue;

        Coeffs c[maxStages];
        const int ns = designBand (p, fs, p.gain, c);
        for (int s = 0; s < ns; ++s)
            mag *= std::abs (response (c[s], w));
    }

    return juce::Decibels::gainToDecibels (mag, -120.0);
}

void AmtechEQProcessor::setParamPlain (const juce::String& id, float plainValue)
{
    if (auto* p = apvts.getParameter (id))
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (plainValue));
        p->endChangeGesture();
    }
}

float AmtechEQProcessor::getParamPlain (const juce::String& id) const
{
    if (auto* p = apvts.getRawParameterValue (id)) return p->load();
    return 0.0f;
}

void AmtechEQProcessor::resetBand (int index)
{
    for (const char* name : { "type", "freq", "gain", "q", "slope", "mode", "dyn", "sc", "thr", "range", "atk", "rel" })
        if (auto* p = apvts.getParameter (bandId (index, name)))
        {
            p->beginChangeGesture();
            p->setValueNotifyingHost (p->getDefaultValue());
            p->endChangeGesture();
        }

    setParamPlain (bandId (index, "on"), 0.0f);

    if ((int) soloPtr->load() == index + 1)
        setParamPlain ("solo_band", 0.0f);
}

//==============================================================================
void AmtechEQProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate = sampleRate;
    maxBlockSize = juce::jmax (64, samplesPerBlock);

    juce::dsp::ProcessSpec spec { sampleRate, (juce::uint32) maxBlockSize, 1 };
    for (auto* c : { &convLL, &convRR, &convLR, &convRL })
    {
        c->prepare (spec);
        c->reset();
    }

    oversampler.initProcessing ((size_t) maxBlockSize);
    oversampler.reset();

    firTmp.setSize (2, maxBlockSize);
    monoTmp.assign ((size_t) maxBlockSize, 0.0f);

    for (auto& b : bands)
    {
        b.active = false;
        b.needsDesign = true;
        b.env = 0.0;
    }

    soloBq.reset();
    lastSolo = 0;
    analyzerPre.reset();
    analyzerPost.reset();

    prevOutGain = juce::Decibels::decibelsToGain (outGainPtr->load());
    linearReady = false;   // o timer reconstrói a resposta ao impulso para este sample rate
    irDirty = true;
    gainDirty = true;
}

bool AmtechEQProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
        return false;

    if (out != layouts.getMainInputChannelSet())
        return false;

    if (layouts.inputBuses.size() > 1)
    {
        const auto sc = layouts.getChannelSet (true, 1);
        if (! sc.isDisabled() && sc != juce::AudioChannelSet::mono() && sc != juce::AudioChannelSet::stereo())
            return false;
    }

    return true;
}

//==============================================================================
void AmtechEQProcessor::handleMidi (juce::MidiBuffer& midi)
{
    for (const auto meta : midi)
    {
        const auto msg = meta.getMessage();
        if (! msg.isController()) continue;

        const int cc = msg.getControllerNumber() & 127;

        if (learnArmed.load() && learnTarget.load() >= 0)
        {
            midiMap[(size_t) cc].store (learnTarget.load());
            learnTarget = -1;
            learnArmed = false;
        }

        const int idx = midiMap[(size_t) cc].load();
        if (idx >= 0 && idx < getParameters().size())
            if (auto* p = getParameters()[idx])
                p->setValueNotifyingHost ((float) msg.getControllerValue() / 127.0f);
    }
}

void AmtechEQProcessor::setLearnTarget (const juce::String& paramId)
{
    if (auto* p = apvts.getParameter (paramId))
        learnTarget = p->getParameterIndex();
}

void AmtechEQProcessor::clearMidiMap()
{
    for (auto& m : midiMap) m.store (-1);
}

int AmtechEQProcessor::midiMapCount() const
{
    int n = 0;
    for (auto& m : midiMap) if (m.load() >= 0) ++n;
    return n;
}

//==============================================================================
void AmtechEQProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;

    handleMidi (midi);

    auto mainBuf = getBusBuffer (buffer, true, 0);
    const int numCh = juce::jmin (mainBuf.getNumChannels(), 2);
    const int n = juce::jmin (mainBuf.getNumSamples(), maxBlockSize);

    if (numCh == 0 || n == 0)
        return;

    float* l = mainBuf.getWritePointer (0);
    float* r = numCh > 1 ? mainBuf.getWritePointer (1) : nullptr;

    const float *sl = nullptr, *sr = nullptr;
    if (getBusCount (true) > 1 && getBus (true, 1) != nullptr && getBus (true, 1)->isEnabled())
    {
        auto sc = getBusBuffer (buffer, true, 1);
        if (sc.getNumChannels() > 0)
        {
            sl = sc.getReadPointer (0);
            sr = sc.getNumChannels() > 1 ? sc.getReadPointer (1) : sl;
        }
    }

    auto feed = [&] (SpectrumChannel& ch)
    {
        for (int i = 0; i < n; ++i)
            monoTmp[(size_t) i] = r != nullptr ? 0.5f * (l[i] + r[i]) : l[i];
        ch.push (monoTmp.data(), n);
    };

    feed (analyzerPre);

    const int solo = (int) soloPtr->load();
    const int mode = (int) phaseModePtr->load();

    if (solo >= 1 && solo <= numBands)
        processSolo (l, r, n, solo - 1);
    else if (mode == Linear && linearReady.load())
        processLinear (l, r, sl, sr, n);
    else if (mode == Natural)
        processNatural (mainBuf, l, r, sl, sr, n);
    else
        processZeroLatency (l, r, sl, sr, n);

    const float gDb = outGainPtr->load() + (autoGainPtr->load() > 0.5f ? autoGainDb.load() : 0.0f);
    const float g = juce::Decibels::decibelsToGain (gDb);
    mainBuf.applyGainRamp (0, n, prevOutGain, g);
    prevOutGain = g;

    feed (analyzerPost);
}

void AmtechEQProcessor::processSolo (float* l, float* r, int n, int soloBand)
{
    const double fs = currentSampleRate.load();
    const auto p = readBand (soloBand);

    if (lastSolo != soloBand + 1)
    {
        soloBq.reset();
        lastSolo = soloBand + 1;
    }

    soloBq.set (bandPass (fs, clampFreq (p.freq, fs), juce::jlimit (0.5, 10.0, p.q)));

    for (int i = 0; i < n; ++i)
    {
        l[i] = (float) soloBq.process (0, l[i]);
        if (r != nullptr) r[i] = (float) soloBq.process (1, r[i]);
    }
}

//==============================================================================
void AmtechEQProcessor::runDetectors (const std::array<BandParams, numBands>& now,
                                      const float* l, const float* r, const float* sl, const float* sr, int n)
{
    const double fs = currentSampleRate.load();

    for (int i = 0; i < numBands; ++i)
    {
        auto& b = bands[(size_t) i];
        const auto& p = now[(size_t) i];

        if (! p.on || ! p.dyn || ! p.hasGain())
        {
            b.env = 0.0;
            envPub[(size_t) i].store (0.0f, std::memory_order_relaxed);
            continue;
        }

        if (p.freq != b.detFreq || p.q != b.detQ || p.type != b.detType || fs != b.detFs)
        {
            const double dq = p.type == Bell ? juce::jlimit (0.7, 10.0, p.q) : 1.0;
            b.detector.set (bandPass (fs, clampFreq (p.freq, fs), dq));
            b.detFreq = p.freq;
            b.detQ = p.q;
            b.detType = p.type;
            b.detFs = fs;
        }

        const bool useSc = p.sc && sl != nullptr;
        const float* a = useSc ? sl : l;
        const float* c = useSc ? sr : r;
        double sum = 0.0;

        for (int k = 0; k < n; ++k)
        {
            const double x = a[k];
            const double y = c != nullptr ? (double) c[k] : x;
            double s;

            switch (p.mode)
            {
                case LeftOnly:  s = x; break;
                case RightOnly: s = y; break;
                case SideOnly:  s = (x - y) * 0.5; break;
                default:        s = (x + y) * 0.5; break;
            }

            const double d = b.detector.process (0, s);
            sum += d * d;
        }

        const double levelDb = 10.0 * std::log10 (sum / n + 1.0e-12);
        const double target = juce::jlimit (0.0, 1.0, (levelDb - p.thr) / 6.0);   // abre em 6 dB acima do limiar
        const double dtMs = 1000.0 * n / fs;
        const double tau = juce::jmax (0.1, target > b.env ? p.atk : p.rel);

        b.env += (target - b.env) * (1.0 - std::exp (-dtMs / tau));
        envPub[(size_t) i].store ((float) b.env, std::memory_order_relaxed);
    }
}

void AmtechEQProcessor::processIIR (const std::array<BandParams, numBands>& now, float* l, float* r, int n, double fs)
{
    for (int i = 0; i < numBands; ++i)
    {
        auto& b = bands[(size_t) i];
        const auto& p = now[(size_t) i];

        if (! p.on)
        {
            b.active = false;
            continue;
        }

        processBand (b, p, l, r, n, fs);
    }
}

void AmtechEQProcessor::processBand (BandState& b, const BandParams& p, float* l, float* r, int n, double fs)
{
    if (! b.active)
    {
        b.active = true;
        b.needsDesign = true;
    }

    if (fs != b.lastFs)
    {
        b.lastFs = fs;
        b.needsDesign = true;
        b.resetStages();
    }

    const bool changed = b.needsDesign || ! (p == b.params);

    if (changed && (b.needsDesign || p.type != b.params.type || p.slopeIndex != b.params.slopeIndex || p.mode != b.params.mode))
        b.resetStages();

    const bool dynOn = p.dyn && p.hasGain();

    if (changed || dynOn)
    {
        Coeffs c[maxStages];
        const double gainDb = p.gain + (dynOn ? p.range * b.env : 0.0);
        const int ns = designBand (p, fs, gainDb, c);

        for (int s = 0; s < ns; ++s)
            b.stages[(size_t) s].set (c[s]);

        b.numStages = ns;
        b.params = p;
        b.needsDesign = false;
    }

    const bool stereo = (r != nullptr);
    std::array<double, maxChunk> x0, x1;

    for (int i = 0; i < n; ++i)
    {
        x0[(size_t) i] = l[i];
        x1[(size_t) i] = stereo ? r[i] : 0.0;
    }

    auto run = [&b] (double* x, int ch, int count)
    {
        for (int s = 0; s < b.numStages; ++s)
            for (int i = 0; i < count; ++i)
                x[i] = b.stages[(size_t) s].process (ch, x[i]);
    };

    switch (p.mode)
    {
        case LeftOnly:
            run (x0.data(), 0, n);
            break;

        case RightOnly:
            if (stereo) run (x1.data(), 1, n);
            break;

        case MidOnly:
        case SideOnly:
            if (! stereo)
            {
                run (x0.data(), 0, n);
                break;
            }

            for (int i = 0; i < n; ++i)
            {
                const double m = (x0[(size_t) i] + x1[(size_t) i]) * 0.5;
                const double s = (x0[(size_t) i] - x1[(size_t) i]) * 0.5;
                x0[(size_t) i] = m;
                x1[(size_t) i] = s;
            }

            if (p.mode == MidOnly) run (x0.data(), 0, n);
            else                   run (x1.data(), 1, n);

            for (int i = 0; i < n; ++i)
            {
                const double m = x0[(size_t) i], s = x1[(size_t) i];
                x0[(size_t) i] = m + s;
                x1[(size_t) i] = m - s;
            }
            break;

        default:
            run (x0.data(), 0, n);
            if (stereo) run (x1.data(), 1, n);
            break;
    }

    for (int i = 0; i < n; ++i)
    {
        l[i] = (float) x0[(size_t) i];
        if (stereo) r[i] = (float) x1[(size_t) i];
    }
}

void AmtechEQProcessor::processZeroLatency (float* l, float* r, const float* sl, const float* sr, int n)
{
    const double fs = currentSampleRate.load();
    const auto now = readAll();

    for (int start = 0; start < n; start += chunkSize)
    {
        const int len = juce::jmin (chunkSize, n - start);

        runDetectors (now, l + start, r != nullptr ? r + start : nullptr,
                      sl != nullptr ? sl + start : nullptr, sr != nullptr ? sr + start : nullptr, len);
        processIIR (now, l + start, r != nullptr ? r + start : nullptr, len, fs);
    }
}

void AmtechEQProcessor::processNatural (juce::AudioBuffer<float>& mainBuf, float* l, float* r,
                                        const float* sl, const float* sr, int n)
{
    juce::dsp::AudioBlock<float> block (mainBuf);
    auto sub = block.getSubBlock (0, (size_t) n);
    auto up = oversampler.processSamplesUp (sub);

    float* ul = up.getChannelPointer (0);
    float* ur = r != nullptr ? up.getChannelPointer (1) : nullptr;
    const double fs2 = currentSampleRate.load() * 2.0;
    const auto now = readAll();

    for (int start = 0; start < n; start += chunkSize)
    {
        const int len = juce::jmin (chunkSize, n - start);

        runDetectors (now, l + start, r != nullptr ? r + start : nullptr,
                      sl != nullptr ? sl + start : nullptr, sr != nullptr ? sr + start : nullptr, len);
        processIIR (now, ul + start * 2, ur != nullptr ? ur + start * 2 : nullptr, len * 2, fs2);
    }

    oversampler.processSamplesDown (sub);
}

void AmtechEQProcessor::processLinear (float* l, float* r, const float* sl, const float* sr, int n)
{
    const auto now = readAll();

    for (int start = 0; start < n; start += chunkSize)
    {
        const int len = juce::jmin (chunkSize, n - start);
        runDetectors (now, l + start, r != nullptr ? r + start : nullptr,
                      sl != nullptr ? sl + start : nullptr, sr != nullptr ? sr + start : nullptr, len);
    }

    const bool cross = r != nullptr && crossUsed.load();

    if (cross)
    {
        std::memcpy (firTmp.getWritePointer (0), l, (size_t) n * sizeof (float));
        std::memcpy (firTmp.getWritePointer (1), r, (size_t) n * sizeof (float));
    }

    {
        float* ch = l;
        juce::dsp::AudioBlock<float> blk (&ch, 1, (size_t) n);
        juce::dsp::ProcessContextReplacing<float> ctx (blk);
        convLL.process (ctx);
    }

    if (r != nullptr)
    {
        float* ch = r;
        juce::dsp::AudioBlock<float> blk (&ch, 1, (size_t) n);
        juce::dsp::ProcessContextReplacing<float> ctx (blk);
        convRR.process (ctx);
    }

    if (cross)
    {
        float* t0 = firTmp.getWritePointer (0);   // entrada L
        float* t1 = firTmp.getWritePointer (1);   // entrada R

        {
            juce::dsp::AudioBlock<float> blk (&t1, 1, (size_t) n);
            juce::dsp::ProcessContextReplacing<float> ctx (blk);
            convLR.process (ctx);
        }
        {
            juce::dsp::AudioBlock<float> blk (&t0, 1, (size_t) n);
            juce::dsp::ProcessContextReplacing<float> ctx (blk);
            convRL.process (ctx);
        }

        for (int i = 0; i < n; ++i)
        {
            l[i] += t1[i];   // L' = LL*L + LR*R
            r[i] += t0[i];   // R' = RL*L + RR*R
        }
    }
}

//==============================================================================
// Fase linear: junta a resposta (em magnitude) das bandas ligadas numa matriz 2x2 por frequência
// (L/R com cruzamento quando há bandas Mid/Side), transforma cada entrada numa resposta ao
// impulso de fase zero, centraliza, aplica janela e carrega nos convolvers.
void AmtechEQProcessor::rebuildLinearIR()
{
    const int sizeIdx = juce::jlimit (0, 2, (int) linSizePtr->load());
    const int order = 12 + sizeIdx;
    const int N = 1 << order;
    const int H = N / 2;
    const double fs = currentSampleRate.load();

    std::vector<double> mLL ((size_t) H + 1, 1.0), mRR ((size_t) H + 1, 1.0),
                        mLR ((size_t) H + 1, 0.0), mRL ((size_t) H + 1, 0.0);
    std::vector<double> g ((size_t) H + 1);
    bool cross = false;

    for (int b = 0; b < numBands; ++b)
    {
        const auto p = readBand (b);
        if (! p.on) continue;

        const bool dynOn = p.dyn && p.hasGain();
        const float env = envPub[(size_t) b].load();
        envBuilt[(size_t) b] = dynOn ? env : 0.0f;

        Coeffs c[maxStages];
        const int ns = designBand (p, fs, p.gain + (dynOn ? p.range * env : 0.0), c);

        for (int k = 0; k <= H; ++k)
        {
            const double w = juce::MathConstants<double>::twoPi * k / N;
            double m = 1.0;
            for (int s = 0; s < ns; ++s)
                m *= std::abs (response (c[s], w));
            g[(size_t) k] = m;
        }

        for (int k = 0; k <= H; ++k)
        {
            const size_t i = (size_t) k;
            const double gk = g[i];

            switch (p.mode)
            {
                case LeftOnly:
                    mLL[i] *= gk; mLR[i] *= gk;
                    break;

                case RightOnly:
                    mRL[i] *= gk; mRR[i] *= gk;
                    break;

                case MidOnly:
                case SideOnly:
                {
                    const double a = p.mode == MidOnly ? (gk + 1.0) * 0.5 : (1.0 + gk) * 0.5;
                    const double d = p.mode == MidOnly ? (gk - 1.0) * 0.5 : (1.0 - gk) * 0.5;
                    const double nLL = a * mLL[i] + d * mRL[i], nLR = a * mLR[i] + d * mRR[i];
                    const double nRL = d * mLL[i] + a * mRL[i], nRR = d * mLR[i] + a * mRR[i];
                    mLL[i] = nLL; mLR[i] = nLR; mRL[i] = nRL; mRR[i] = nRR;
                    cross = true;
                    break;
                }

                default:
                    mLL[i] *= gk; mLR[i] *= gk; mRL[i] *= gk; mRR[i] *= gk;
                    break;
            }
        }
    }

    juce::dsp::FFT fft (order);
    std::vector<float> data ((size_t) 2 * N);

    auto load = [&] (juce::dsp::Convolution& conv, const std::vector<double>& spec)
    {
        std::fill (data.begin(), data.end(), 0.0f);
        double expected = 0.0;

        for (int k = 0; k < N; ++k)
        {
            const double m = spec[(size_t) (k <= H ? k : N - k)];
            data[(size_t) 2 * k] = (float) m;     // parte real; a imaginária fica em zero (fase zero)
            expected += m * m;
        }
        expected /= N;

        fft.performRealOnlyInverseTransform (data.data());

        // acerta a escala pelo teorema de Parseval, assim não depende da convenção da FFT
        double actual = 0.0;
        for (int i = 0; i < N; ++i)
            actual += (double) data[(size_t) i] * data[(size_t) i];

        const double scale = actual > 0.0 ? std::sqrt (expected / actual) : 1.0;

        juce::AudioBuffer<float> ir (1, N);
        auto* dst = ir.getWritePointer (0);

        for (int i = 0; i < N; ++i)
        {
            const double window = 0.5 - 0.5 * std::cos (juce::MathConstants<double>::twoPi * i / N);
            dst[i] = (float) (data[(size_t) ((i + N / 2) % N)] * scale * window);
        }

        conv.loadImpulseResponse (std::move (ir), fs,
                                  juce::dsp::Convolution::Stereo::no,
                                  juce::dsp::Convolution::Trim::no,
                                  juce::dsp::Convolution::Normalise::no);
    };

    load (convLL, mLL);
    load (convRR, mRR);

    if (cross)
    {
        load (convLR, mLR);
        load (convRL, mRL);
    }

    crossUsed = cross;
    loadedSize = N;
    linearReady = true;
}

//==============================================================================
void AmtechEQProcessor::updateAutoGain()
{
    const double fs = currentSampleRate.load();
    const auto now = readAll();

    std::array<std::array<Coeffs, maxStages>, numBands> cc;
    std::array<int, numBands> ns {};

    for (int i = 0; i < numBands; ++i)
        if (now[(size_t) i].on)
            ns[(size_t) i] = designBand (now[(size_t) i], fs, now[(size_t) i].gain, cc[(size_t) i].data());

    const int P = 96;
    double acc = 0.0;

    for (int k = 0; k < P; ++k)
    {
        const double f = 20.0 * std::pow (1000.0, (k + 0.5) / P);   // ruído rosa: peso igual por oitava
        const double w = juce::MathConstants<double>::twoPi * f / fs;
        double m = 1.0;

        for (int i = 0; i < numBands; ++i)
            for (int s = 0; s < ns[(size_t) i]; ++s)
                m *= std::abs (response (cc[(size_t) i][(size_t) s], w));

        acc += m * m;
    }

    const double db = -10.0 * std::log10 (juce::jmax (1.0e-9, acc / P));
    autoGainDb = (float) juce::jlimit (-24.0, 24.0, db);
}

//==============================================================================
void AmtechEQProcessor::timerCallback()
{
    ++tick;

    static const float speeds[3] = { 0.06f, 0.16f, 0.4f };
    const float coef = speeds[juce::jlimit (0, 2, (int) anSpeedPtr->load())];
    const double fs = currentSampleRate.load();
    analyzerPre.update (fs, coef);
    analyzerPost.update (fs, coef);

    if (captureKind.load() != 0)
        accumulateCapture();

    if (gainDirty.exchange (false))
        updateAutoGain();

    const int mode = (int) phaseModePtr->load();

    if (mode == Linear)
    {
        bool need = irDirty.exchange (false);

        if (! need && (tick % 2) == 0)
        {
            for (int i = 0; i < numBands && ! need; ++i)
            {
                const auto p = readBand (i);
                if (p.on && p.dyn && p.hasGain()
                    && std::abs (envPub[(size_t) i].load() - envBuilt[(size_t) i]) > 0.03f)
                    need = true;
            }
        }

        if (need)
            rebuildLinearIR();
    }

    // a latência informada ao Ableton depende do modo
    int target = 0;
    if (mode == Linear && linearReady.load())  target = loadedSize.load() / 2;
    else if (mode == Natural)                  target = (int) std::lround (oversampler.getLatencyInSamples());

    if (target != getLatencySamples())
        setLatencySamples (target);
}

//==============================================================================
void AmtechEQProcessor::getOthersMaxDb (std::array<float, analyzerBins>& out) const
{
    out.fill (-200.0f);
    const juce::ScopedLock sl (hubLock);

    for (auto* other : hubList)
    {
        if (other == this) continue;
        for (int i = 0; i < analyzerBins; ++i)
            out[(size_t) i] = juce::jmax (out[(size_t) i], other->analyzerPost.get (i));
    }
}

//==============================================================================
// EQ Match: captura o espectro médio da fonte e da referência e cria bandas de sino para
// aproximar a diferença entre elas.
void AmtechEQProcessor::startCapture (int kind)
{
    capAcc.fill (0.0);
    capCount = 0;
    captureKind = kind;
}

void AmtechEQProcessor::accumulateCapture()
{
    for (int i = 0; i < analyzerBins; ++i)
        capAcc[(size_t) i] += std::pow (10.0, analyzerPre.get (i) / 10.0);

    ++capCount;
}

void AmtechEQProcessor::stopCapture()
{
    const int kind = captureKind.exchange (0);
    if (kind == 0 || capCount < 5) return;

    auto& dst = kind == 1 ? matchSrc : matchRef;
    for (int i = 0; i < analyzerBins; ++i)
        dst[(size_t) i] = (float) (10.0 * std::log10 (capAcc[(size_t) i] / capCount + 1.0e-12));

    (kind == 1 ? hasSrc : hasRef) = true;
}

void AmtechEQProcessor::clearMatch()
{
    hasSrc = hasRef = false;
    captureKind = 0;
}

int AmtechEQProcessor::applyMatch (int maxBands)
{
    if (! hasSrc || ! hasRef) return 0;

    const int B = analyzerBins;
    const double fs = currentSampleRate.load();
    std::vector<double> diff ((size_t) B), res ((size_t) B);
    std::vector<bool> valid ((size_t) B);

    for (int i = 0; i < B; ++i)
    {
        const double f = analyzerFreq (i);
        valid[(size_t) i] = f >= 30.0 && f <= 16000.0;
        diff[(size_t) i] = (double) matchRef[(size_t) i] - matchSrc[(size_t) i];
    }

    // suaviza (cerca de meia oitava) e tira a média, para não mexer no volume geral
    const int half = 12;
    for (int i = 0; i < B; ++i)
    {
        double s = 0.0;
        int c = 0;
        for (int j = juce::jmax (0, i - half); j <= juce::jmin (B - 1, i + half); ++j) { s += diff[(size_t) j]; ++c; }
        res[(size_t) i] = s / c;
    }

    double mean = 0.0;
    int cnt = 0;
    for (int i = 0; i < B; ++i) if (valid[(size_t) i]) { mean += res[(size_t) i]; ++cnt; }
    mean /= juce::jmax (1, cnt);

    for (int i = 0; i < B; ++i)
        res[(size_t) i] = juce::jlimit (-15.0, 15.0, res[(size_t) i] - mean);

    // bandas livres, de trás para frente
    std::vector<int> freeSlots;
    for (int i = numBands - 1; i >= 0 && (int) freeSlots.size() < maxBands; --i)
        if (! readBand (i).on) freeSlots.push_back (i);

    const double binsPerOct = B / std::log2 (analyzerMaxHz / analyzerMinHz);
    int created = 0;

    for (int slot : freeSlots)
    {
        int idx = -1;
        double best = 1.0;   // só cria banda se o erro passar de 1 dB

        for (int i = 0; i < B; ++i)
            if (valid[(size_t) i] && std::abs (res[(size_t) i]) > best) { best = std::abs (res[(size_t) i]); idx = i; }

        if (idx < 0) break;

        const double f = analyzerFreq (idx);
        const double g = juce::jlimit (-18.0, 18.0, res[(size_t) idx] * 0.85);
        const double sgn = res[(size_t) idx] > 0 ? 1.0 : -1.0;

        int lo = idx, hi = idx;
        while (lo > 0 && res[(size_t) lo] * sgn > best * 0.5) --lo;
        while (hi < B - 1 && res[(size_t) hi] * sgn > best * 0.5) ++hi;

        const double bwOct = juce::jmax (0.25, (hi - lo) / binsPerOct);
        const double q = juce::jlimit (0.4, 8.0, std::sqrt (std::pow (2.0, bwOct)) / (std::pow (2.0, bwOct) - 1.0));

        setParamPlain (bandId (slot, "type"), (float) Bell);
        setParamPlain (bandId (slot, "freq"), (float) f);
        setParamPlain (bandId (slot, "gain"), (float) g);
        setParamPlain (bandId (slot, "q"), (float) q);
        setParamPlain (bandId (slot, "mode"), (float) StereoBoth);
        setParamPlain (bandId (slot, "dyn"), 0.0f);
        setParamPlain (bandId (slot, "on"), 1.0f);
        ++created;

        const auto c = peak (fs, clampFreq (f, fs), q, g);
        for (int i = 0; i < B; ++i)
            res[(size_t) i] -= 20.0 * std::log10 (std::abs (response (c, juce::MathConstants<double>::twoPi * analyzerFreq (i) / fs)));
    }

    commitEdit();
    return created;
}

//==============================================================================
void AmtechEQProcessor::commitEdit()
{
    auto cur = apvts.copyState();

    if (! history.empty() && history[(size_t) histIdx].isEquivalentTo (cur))
        return;

    history.resize ((size_t) histIdx + 1);
    history.push_back (cur);

    if (history.size() > 100)
        history.erase (history.begin());

    histIdx = (int) history.size() - 1;
}

void AmtechEQProcessor::undo()
{
    commitEdit();   // garante que o estado atual entrou no histórico

    if (histIdx > 0)
    {
        --histIdx;
        apvts.replaceState (history[(size_t) histIdx].createCopy());
    }
}

void AmtechEQProcessor::redo()
{
    if (histIdx + 1 < (int) history.size())
    {
        ++histIdx;
        apvts.replaceState (history[(size_t) histIdx].createCopy());
    }
}

void AmtechEQProcessor::toggleAB()
{
    abSlot[abCurrent] = apvts.copyState();
    abCurrent ^= 1;

    if (abSlot[abCurrent].isValid())
        apvts.replaceState (abSlot[abCurrent].createCopy());
    else
        abSlot[abCurrent] = apvts.copyState();   // o lado B começa igual ao A

    commitEdit();
}

//==============================================================================
juce::AudioProcessorEditor* AmtechEQProcessor::createEditor()
{
    return new AmtechEQEditor (*this);
}

void AmtechEQProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    if (auto xml = apvts.copyState().createXml())
    {
        juce::String map;
        for (int cc = 0; cc < 128; ++cc)
        {
            const int idx = midiMap[(size_t) cc].load();
            if (idx >= 0 && idx < getParameters().size())
                if (auto* pp = dynamic_cast<juce::AudioProcessorParameterWithID*> (getParameters()[idx]))
                    map += juce::String (cc) + "=" + pp->paramID + ";";
        }

        xml->setAttribute ("midimap", map);
        copyXmlToBinary (*xml, destData);
    }
}

void AmtechEQProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
    {
        if (! xml->hasTagName (apvts.state.getType()))
            return;

        clearMidiMap();
        for (const auto& entry : juce::StringArray::fromTokens (xml->getStringAttribute ("midimap"), ";", ""))
        {
            const int eq = entry.indexOfChar ('=');
            if (eq <= 0) continue;

            const int cc = entry.substring (0, eq).getIntValue();
            if (auto* p = apvts.getParameter (entry.substring (eq + 1)))
                if (cc >= 0 && cc < 128)
                    midiMap[(size_t) cc].store (p->getParameterIndex());
        }

        xml->removeAttribute ("midimap");
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
        history.clear();
        history.push_back (apvts.copyState());
        histIdx = 0;
    }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new AmtechEQProcessor();
}
