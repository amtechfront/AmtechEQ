#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginProcessor.h"

//==============================================================================
// Cores e visual neon (mesmo clima dos protótipos)
namespace amtech
{
    inline juce::Colour bandColour (int i)
    {
        static const juce::uint32 c[8] = { 0xff22d3ee, 0xffe879f9, 0xffa3e635, 0xfffb923c, 0xff60a5fa, 0xfff472b6, 0xfffacc15, 0xff34d399 };
        return juce::Colour (c[i % 8]);
    }

    struct Palette
    {
        static juce::Colour bg()     { return juce::Colour (0xff0a0c1a); }
        static juce::Colour panel()  { return juce::Colour (0xff0f1328); }
        static juce::Colour line()   { return juce::Colour (0xff232a4d); }
        static juce::Colour grid()   { return juce::Colour (0xff1b2142); }
        static juce::Colour text()   { return juce::Colour (0xffe8ecff); }
        static juce::Colour muted()  { return juce::Colour (0xff8e97c4); }
        static juce::Colour accent() { return juce::Colour (0xff22d3ee); }
    };
}

class NeonLookAndFeel : public juce::LookAndFeel_V4
{
public:
    NeonLookAndFeel();
};

//==============================================================================
// Curva de resposta: espectro, colisões, curva das bandas, pontos arrastáveis e teclado de piano
class CurveView : public juce::Component
{
public:
    explicit CurveView (AmtechEQProcessor& p);

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    bool keyPressed (const juce::KeyPress&) override;

    std::function<void (int)> onSelect;
    int selected = 0;
    bool grabMode = false;

private:
    juce::Rectangle<float> plot() const;
    float xForFreq (double f) const;
    double freqForX (float x) const;
    float yForDb (double db) const;
    double dbForY (float y) const;
    double rangeDb() const;
    double sampleRate() const;
    int hit (juce::Point<float> p, float maxDist) const;
    int createBand (double freq, double gainDb);
    void setNow (const juce::String& id, float plain);
    void beginGestures (int band);
    void endGestures();
    void select (int i);
    void drawPiano (juce::Graphics&, juce::Rectangle<float> r) const;

    AmtechEQProcessor& proc;
    int dragBand = -1;
    bool grabbing = false;
    juce::Point<float> hover { -1.0f, -1.0f };
    bool hasHover = false;
};

//==============================================================================
class AmtechEQEditor : public juce::AudioProcessorEditor,
                       private juce::Timer
{
public:
    explicit AmtechEQEditor (AmtechEQProcessor&);
    ~AmtechEQEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;

private:
    using SliderAtt = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ComboAtt  = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
    using ButtonAtt = juce::AudioProcessorValueTreeState::ButtonAttachment;

    struct LabeledCombo
    {
        juce::Label label;
        juce::ComboBox box;
        std::unique_ptr<ComboAtt> att;
    };

    void timerCallback() override;
    void setupCombo (LabeledCombo& c, const juce::String& text, const juce::String& paramId);
    void setupKnob (juce::Slider& s, juce::Label& l, const juce::String& text);
    void setupButton (juce::Button& b, const juce::String& text);
    void rebindBand();
    void updateVisibility();
    void registerLearn (juce::Component* c, const juce::String& id);

    AmtechEQProcessor& proc;
    NeonLookAndFeel laf;
    CurveView curve;

    // barra superior
    LabeledCombo phaseBox, sizeBox, anModeBox, anSpeedBox, rangeBox, tiltBox;
    juce::TextButton undoBtn, redoBtn, abBtn, zoomBtn, grabBtn, capSrcBtn, capRefBtn, matchBtn, clearMatchBtn, learnBtn;
    juce::ToggleButton autoGainBtn;
    juce::Slider outGain;
    juce::Label outLabel, matchInfo;
    std::unique_ptr<SliderAtt> outAtt;
    std::unique_ptr<ButtonAtt> autoAtt;

    // painel da banda selecionada
    int sel = 0;
    juce::Label title;
    juce::ToggleButton onBtn, soloBtn, dynBtn, scBtn;
    LabeledCombo typeBox, slopeBox, modeBox;
    juce::Slider freqS, gainS, qS, thrS, rangeS, atkS, relS;
    juce::Label freqL, gainL, qL, thrL, rangeL, atkL, relL;
    std::unique_ptr<SliderAtt> freqA, gainA, qA, thrA, rangeA, atkA, relA;
    std::unique_ptr<ComboAtt> typeA, slopeA, modeA;
    std::unique_ptr<ButtonAtt> onA, dynA, scA;

    std::vector<std::pair<juce::Component*, juce::String>> learnMap;
    int lastVisKey = -1;
    bool big = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AmtechEQEditor)
};
