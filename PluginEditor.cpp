#include "PluginEditor.h"

using namespace amtech;

//==============================================================================
NeonLookAndFeel::NeonLookAndFeel()
{
    setColour (juce::ResizableWindow::backgroundColourId, Palette::bg());
    setColour (juce::Label::textColourId, Palette::muted());
    setColour (juce::Slider::rotarySliderFillColourId, Palette::accent());
    setColour (juce::Slider::rotarySliderOutlineColourId, Palette::line());
    setColour (juce::Slider::thumbColourId, Palette::text());
    setColour (juce::Slider::trackColourId, Palette::accent());
    setColour (juce::Slider::textBoxTextColourId, Palette::text());
    setColour (juce::Slider::textBoxOutlineColourId, Palette::line());
    setColour (juce::Slider::textBoxBackgroundColourId, Palette::panel());
    setColour (juce::ComboBox::backgroundColourId, Palette::panel());
    setColour (juce::ComboBox::textColourId, Palette::text());
    setColour (juce::ComboBox::outlineColourId, Palette::line());
    setColour (juce::ComboBox::arrowColourId, Palette::accent());
    setColour (juce::PopupMenu::backgroundColourId, Palette::panel());
    setColour (juce::PopupMenu::textColourId, Palette::text());
    setColour (juce::PopupMenu::highlightedBackgroundColourId, Palette::line());
    setColour (juce::TextButton::buttonColourId, Palette::panel());
    setColour (juce::TextButton::buttonOnColourId, Palette::accent());
    setColour (juce::TextButton::textColourOffId, Palette::text());
    setColour (juce::TextButton::textColourOnId, Palette::bg());
    setColour (juce::ToggleButton::textColourId, Palette::text());
    setColour (juce::ToggleButton::tickColourId, Palette::accent());
    setColour (juce::ToggleButton::tickDisabledColourId, Palette::muted());
}

//==============================================================================
CurveView::CurveView (AmtechEQProcessor& p) : proc (p)
{
    setWantsKeyboardFocus (true);
}

juce::Rectangle<float> CurveView::plot() const
{
    return getLocalBounds().toFloat().withTrimmedLeft (40.0f).withTrimmedRight (46.0f)
                           .withTrimmedTop (10.0f).withTrimmedBottom (34.0f);
}

double CurveView::sampleRate() const
{
    const double fs = proc.getSampleRate();
    return fs > 0.0 ? fs : 44100.0;
}

float CurveView::xForFreq (double f) const
{
    const auto r = plot();
    return r.getX() + (float) (std::log (f / analyzerMinHz) / std::log (analyzerMaxHz / analyzerMinHz)) * r.getWidth();
}

double CurveView::freqForX (float x) const
{
    const auto r = plot();
    return analyzerMinHz * std::pow (analyzerMaxHz / analyzerMinHz, (double) ((x - r.getX()) / r.getWidth()));
}

double CurveView::rangeDb() const
{
    static const double ranges[4] = { 6.0, 12.0, 18.0, 30.0 };
    return ranges[juce::jlimit (0, 3, (int) proc.getParamPlain ("disp_range"))];
}

float CurveView::yForDb (double db) const
{
    const auto r = plot();
    return r.getCentreY() - (float) (db / rangeDb()) * (r.getHeight() * 0.5f);
}

double CurveView::dbForY (float y) const
{
    const auto r = plot();
    return (double) ((r.getCentreY() - y) / (r.getHeight() * 0.5f)) * rangeDb();
}

int CurveView::hit (juce::Point<float> p, float maxDist) const
{
    int best = -1;
    float bd = maxDist;

    for (int i = 0; i < numBands; ++i)
    {
        const auto b = proc.readBand (i);
        if (! b.on) continue;

        const float x = xForFreq (juce::jlimit (analyzerMinHz, analyzerMaxHz, b.freq));
        const float y = yForDb (b.hasGain() ? juce::jlimit (-rangeDb(), rangeDb(), b.gain) : 0.0);
        const float d = p.getDistanceFrom ({ x, y });

        if (d < bd) { bd = d; best = i; }
    }

    return best;
}

void CurveView::select (int i)
{
    selected = i;
    if (onSelect) onSelect (i);
}

void CurveView::setNow (const juce::String& id, float plain)
{
    if (auto* p = proc.apvts.getParameter (id))
        p->setValueNotifyingHost (p->convertTo0to1 (plain));
}

void CurveView::beginGestures (int band)
{
    for (const char* n : { "freq", "gain" })
        if (auto* p = proc.apvts.getParameter (AmtechEQProcessor::bandId (band, n)))
            p->beginChangeGesture();
}

void CurveView::endGestures()
{
    if (dragBand < 0) return;

    for (const char* n : { "freq", "gain" })
        if (auto* p = proc.apvts.getParameter (AmtechEQProcessor::bandId (dragBand, n)))
            p->endChangeGesture();
}

int CurveView::createBand (double freq, double gainDb)
{
    for (int i = 0; i < numBands; ++i)
    {
        if (proc.readBand (i).on) continue;

        proc.setParamPlain (AmtechEQProcessor::bandId (i, "type"), (float) Bell);
        proc.setParamPlain (AmtechEQProcessor::bandId (i, "freq"), (float) freq);
        proc.setParamPlain (AmtechEQProcessor::bandId (i, "gain"), (float) juce::jlimit (-30.0, 30.0, gainDb));
        proc.setParamPlain (AmtechEQProcessor::bandId (i, "q"), 1.0f);
        proc.setParamPlain (AmtechEQProcessor::bandId (i, "mode"), (float) StereoBoth);
        proc.setParamPlain (AmtechEQProcessor::bandId (i, "dyn"), 0.0f);
        proc.setParamPlain (AmtechEQProcessor::bandId (i, "on"), 1.0f);
        return i;
    }

    return -1;
}

//==============================================================================
void CurveView::mouseDown (const juce::MouseEvent& e)
{
    grabKeyboardFocus();
    const int i = hit (e.position, 18.0f);

    if (e.mods.isPopupMenu())
    {
        if (i < 0) return;
        select (i);

        juce::PopupMenu m;
        const auto b = proc.readBand (i);
        m.addItem (1, "Remover banda");
        m.addItem (2, "Ouvir só esta banda (solo)", true, (int) proc.getParamPlain ("solo_band") == i + 1);
        m.addItem (3, "Dinâmica", b.hasGain(), b.dyn);

        m.showMenuAsync (juce::PopupMenu::Options(), [this, i, b] (int r)
        {
            if (r == 1)
            {
                proc.resetBand (i);
                proc.commitEdit();
            }
            else if (r == 2)
            {
                proc.setParamPlain ("solo_band", (int) proc.getParamPlain ("solo_band") == i + 1 ? 0.0f : (float) (i + 1));
            }
            else if (r == 3)
            {
                proc.setParamPlain (AmtechEQProcessor::bandId (i, "dyn"), b.dyn ? 0.0f : 1.0f);
                proc.commitEdit();
            }
        });
        return;
    }

    if (i >= 0)
    {
        select (i);
        dragBand = i;
        grabbing = false;
        beginGestures (i);
        return;
    }

    // spectrum grab: o ponto "gruda" no pico do espectro mais perto do clique
    if ((grabMode || e.mods.isAltDown()) && plot().contains (e.position))
    {
        const double fClick = freqForX (e.position.x);
        const double binsPerOct = analyzerBins / std::log2 (analyzerMaxHz / analyzerMinHz);
        const int centre = juce::jlimit (0, analyzerBins - 1, (int) std::lround (std::log2 (fClick / analyzerMinHz) * binsPerOct));
        const int span = (int) std::lround (binsPerOct / 3.0);

        int bestBin = centre;
        float bestDb = -1000.0f;

        for (int k = juce::jmax (0, centre - span); k <= juce::jmin (analyzerBins - 1, centre + span); ++k)
        {
            const float v = juce::jmax (proc.getPostDb (k), proc.getPreDb (k));
            if (v > bestDb) { bestDb = v; bestBin = k; }
        }

        const int slot = createBand (analyzerFreq (bestBin), dbForY (e.position.y));
        if (slot >= 0)
        {
            select (slot);
            dragBand = slot;
            grabbing = true;
            beginGestures (slot);
        }
    }
}

void CurveView::mouseDrag (const juce::MouseEvent& e)
{
    if (dragBand < 0) return;

    const auto b = proc.readBand (dragBand);

    if (! grabbing)
        setNow (AmtechEQProcessor::bandId (dragBand, "freq"),
                (float) juce::jlimit (20.0, 20000.0, freqForX (e.position.x)));

    if (b.hasGain())
        setNow (AmtechEQProcessor::bandId (dragBand, "gain"),
                (float) juce::jlimit (-30.0, 30.0, dbForY (e.position.y)));
}

void CurveView::mouseUp (const juce::MouseEvent&)
{
    if (dragBand >= 0)
    {
        endGestures();
        proc.commitEdit();
    }

    dragBand = -1;
    grabbing = false;
}

void CurveView::mouseDoubleClick (const juce::MouseEvent& e)
{
    const int i = hit (e.position, 18.0f);

    if (i >= 0)
    {
        proc.setParamPlain (AmtechEQProcessor::bandId (i, "on"), 0.0f);   // duplo clique no ponto desliga a banda
        proc.commitEdit();
        return;
    }

    if (! plot().contains (e.position)) return;

    const int slot = createBand (freqForX (e.position.x), dbForY (e.position.y));
    if (slot >= 0)
    {
        select (slot);
        proc.commitEdit();
    }
}

void CurveView::mouseMove (const juce::MouseEvent& e)
{
    hover = e.position;
    hasHover = true;
    setMouseCursor (hit (e.position, 18.0f) >= 0 ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::CrosshairCursor);
}

void CurveView::mouseExit (const juce::MouseEvent&) { hasHover = false; }

void CurveView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    int i = hit (e.position, 26.0f);
    if (i < 0) i = selected;
    if (! proc.readBand (i).on) return;

    select (i);
    const double q = juce::jlimit (0.025, 40.0, proc.readBand (i).q * std::exp (-(double) w.deltaY * 0.8));
    proc.setParamPlain (AmtechEQProcessor::bandId (i, "q"), (float) q);
    proc.commitEdit();
}

bool CurveView::keyPressed (const juce::KeyPress& k)
{
    if (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey)
    {
        proc.resetBand (selected);
        proc.commitEdit();
        return true;
    }

    return false;
}

//==============================================================================
void CurveView::drawPiano (juce::Graphics& g, juce::Rectangle<float> r) const
{
    auto isBlack = [] (int note) { const int pc = note % 12; return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10; };

    const auto sb = proc.readBand (selected);
    const int selNote = sb.on ? (int) std::lround (69.0 + 12.0 * std::log2 (sb.freq / 440.0)) : -1;

    for (int pass = 0; pass < 2; ++pass)
        for (int n = 15; n <= 134; ++n)
        {
            const bool black = isBlack (n);
            if ((pass == 0) == black) continue;

            const double f = 440.0 * std::pow (2.0, (n - 69) / 12.0);
            const float x0 = juce::jlimit (r.getX(), r.getRight(), xForFreq (f * std::pow (2.0, -1.0 / 24.0)));
            const float x1 = juce::jlimit (r.getX(), r.getRight(), xForFreq (f * std::pow (2.0, 1.0 / 24.0)));
            if (x1 - x0 < 0.5f) continue;

            const bool sel = n == selNote;
            const float h = (black && ! sel) ? r.getHeight() * 0.62f : r.getHeight();
            g.setColour (sel ? bandColour (selected) : black ? juce::Colour (0xff3b4478) : Palette::text().withAlpha (0.85f));
            g.fillRect (x0 + 0.5f, r.getY(), juce::jmax (0.5f, x1 - x0 - 1.0f), h);
        }
}

void CurveView::paint (juce::Graphics& g)
{
    const auto area = getLocalBounds().toFloat();
    const auto r = plot();
    const double range = rangeDb();
    const double fs = sampleRate();

    g.setColour (Palette::panel());
    g.fillRoundedRectangle (area, 10.0f);
    g.setColour (Palette::line());
    g.drawRoundedRectangle (area.reduced (0.5f), 10.0f, 1.0f);

    g.saveState();
    g.reduceClipRegion (r.toNearestInt());

    // ---- grade ----
    g.setFont (juce::FontOptions (10.0f));
    for (double f : { 20.0, 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0, 20000.0 })
    {
        g.setColour (Palette::grid());
        g.drawVerticalLine ((int) xForFreq (f), r.getY(), r.getBottom());
    }

    const double step = range / 3.0;
    for (int k = -3; k <= 3; ++k)
    {
        g.setColour (k == 0 ? Palette::line().brighter (0.3f) : Palette::grid());
        g.drawHorizontalLine ((int) yForDb (k * step), r.getX(), r.getRight());
    }

    // ---- espectro ----
    static const double tilts[4] = { 0.0, 3.0, 4.5, 6.0 };
    const double tilt = tilts[juce::jlimit (0, 3, (int) proc.getParamPlain ("an_tilt"))];
    const int anMode = (int) proc.getParamPlain ("an_mode");

    auto drawSpectrum = [&] (bool post, juce::Colour c)
    {
        juce::Path line;
        float firstX = 0.0f, lastX = 0.0f;

        for (int i = 0; i < analyzerBins; ++i)
        {
            const double f = analyzerFreq (i);
            const double db = (post ? proc.getPostDb (i) : proc.getPreDb (i)) + tilt * std::log2 (f / 1000.0);
            const float x = xForFreq (f);
            const float y = r.getBottom() - juce::jlimit (0.0f, 1.0f, (float) ((db + 110.0) / 100.0)) * r.getHeight();

            if (i == 0) { line.startNewSubPath (x, y); firstX = x; }
            else        line.lineTo (x, y);
            lastX = x;
        }

        juce::Path fill (line);
        fill.lineTo (lastX, r.getBottom());
        fill.lineTo (firstX, r.getBottom());
        fill.closeSubPath();

        g.setColour (c.withAlpha (0.18f));
        g.fillPath (fill);
        g.setColour (c.withAlpha (0.75f));
        g.strokePath (line, juce::PathStrokeType (1.0f));
    };

    if (anMode == 1 || anMode == 3) drawSpectrum (false, Palette::muted());
    if (anMode == 2 || anMode == 3) drawSpectrum (true, Palette::accent());

    // ---- colisão com outras instâncias (mesma região do espectro, níveis parecidos) ----
    if (anMode != 0)
    {
        std::array<float, analyzerBins> others;
        proc.getOthersMaxDb (others);

        const auto red = juce::Colour (0xffff4d6d);
        for (int i = 0; i < analyzerBins; ++i)
        {
            const float mine = proc.getPostDb (i), other = others[(size_t) i];
            if (mine > -85.0f && other > -85.0f && std::abs (mine - other) < 6.0f)
            {
                const float x = xForFreq (analyzerFreq (i));
                g.setColour (red.withAlpha (0.06f));
                g.fillRect (x - 1.0f, r.getY(), 2.5f, r.getHeight());   // coluna quase invisível
                g.setColour (red.withAlpha (0.9f));
                g.fillRect (x - 1.0f, r.getY(), 2.5f, 5.0f);            // marca forte só no topo
            }
        }
    }

    // ---- curva das bandas ----
    std::array<std::array<Coeffs, maxStages>, numBands> cc;
    std::array<int, numBands> ns {};
    std::array<BandParams, numBands> bp;

    for (int i = 0; i < numBands; ++i)
    {
        bp[(size_t) i] = proc.readBand (i);
        if (bp[(size_t) i].on)
            ns[(size_t) i] = designBand (bp[(size_t) i], fs, bp[(size_t) i].gain, cc[(size_t) i].data());
    }

    auto bandDb = [&] (int i, double f)
    {
        const double w = juce::MathConstants<double>::twoPi * f / fs;
        double m = 1.0;
        for (int s = 0; s < ns[(size_t) i]; ++s)
            m *= std::abs (response (cc[(size_t) i][(size_t) s], w));
        return 20.0 * std::log10 (juce::jmax (m, 1.0e-6));
    };

    juce::Path curve;
    const float y0 = yForDb (0.0);

    for (float x = r.getX(); x <= r.getRight(); x += 2.0f)
    {
        const double f = freqForX (x);
        double sum = 0.0;
        for (int i = 0; i < numBands; ++i)
            if (bp[(size_t) i].on) sum += bandDb (i, f);

        const float y = yForDb (juce::jlimit (-range * 1.5, range * 1.5, sum));
        if (x == r.getX()) curve.startNewSubPath (x, y);
        else               curve.lineTo (x, y);
    }

    juce::Path fillPath (curve);
    fillPath.lineTo (r.getRight(), y0);
    fillPath.lineTo (r.getX(), y0);
    fillPath.closeSubPath();
    g.setColour (Palette::accent().withAlpha (0.16f));
    g.fillPath (fillPath);
    g.setColour (Palette::accent());
    g.strokePath (curve, juce::PathStrokeType (2.5f));

    if (bp[(size_t) selected].on)
    {
        juce::Path one;
        for (float x = r.getX(); x <= r.getRight(); x += 3.0f)
        {
            const float y = yForDb (juce::jlimit (-range * 1.5, range * 1.5, bandDb (selected, freqForX (x))));
            if (x == r.getX()) one.startNewSubPath (x, y);
            else               one.lineTo (x, y);
        }

        juce::Path dashed;
        const float dashes[2] = { 5.0f, 4.0f };
        juce::PathStrokeType (1.5f).createDashedStroke (dashed, one, dashes, 2);
        g.setColour (bandColour (selected));
        g.fillPath (dashed);
    }

    g.restoreState();

    // ---- rótulos ----
    g.setFont (juce::FontOptions (10.0f));
    g.setColour (Palette::muted());
    for (const auto& [f, t] : std::initializer_list<std::pair<double, const char*>> {
             { 20.0, "20" }, { 50.0, "50" }, { 100.0, "100" }, { 200.0, "200" }, { 500.0, "500" },
             { 1000.0, "1k" }, { 2000.0, "2k" }, { 5000.0, "5k" }, { 10000.0, "10k" }, { 20000.0, "20k" } })
        g.drawText (t, (int) xForFreq (f) - 14, (int) r.getBottom() + 1, 28, 12, juce::Justification::centred);

    for (int k = -3; k <= 3; ++k)
    {
        const double v = k * step;
        g.drawText ((v > 0 ? "+" : "") + juce::String (v, step < 4 ? 1 : 0), 2, (int) yForDb (v) - 6, 34, 12, juce::Justification::centredRight);
    }

    // escala do espectro (dBFS, valores em 1 kHz), na direita
    g.setColour (Palette::accent().withAlpha (0.8f));
    g.drawText ("dBFS", (int) r.getRight() + 4, (int) r.getY() - 2, 40, 12, juce::Justification::centredLeft);
    for (int d = -20; d >= -100; d -= 20)
        g.drawText (juce::String (d), (int) r.getRight() + 4, (int) (r.getBottom() - ((d + 110.0f) / 100.0f) * r.getHeight()) - 6,
                    40, 12, juce::Justification::centredLeft);

    // ---- pontos das bandas ----
    for (int i = 0; i < numBands; ++i)
    {
        const auto& b = bp[(size_t) i];
        if (! b.on) continue;

        const float x = xForFreq (juce::jlimit (analyzerMinHz, analyzerMaxHz, b.freq));
        const float y = yForDb (b.hasGain() ? juce::jlimit (-range, range, b.gain) : 0.0);
        const auto col = bandColour (i);

        if (i == selected)
        {
            g.setColour (col);
            g.drawEllipse (x - 13.0f, y - 13.0f, 26.0f, 26.0f, 2.0f);
        }

        g.setColour (col);
        g.fillEllipse (x - 9.0f, y - 9.0f, 18.0f, 18.0f);

        if (b.dyn && b.hasGain())
        {
            g.setColour (Palette::panel());
            g.fillEllipse (x - 6.5f, y - 6.5f, 13.0f, 13.0f);
            g.setColour (col);
            g.drawEllipse (x - 9.0f, y - 9.0f, 18.0f, 18.0f, 2.0f);
        }

        g.setColour (b.dyn && b.hasGain() ? col : Palette::bg());
        g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
        g.drawText (juce::String (i + 1), (int) x - 9, (int) y - 6, 18, 12, juce::Justification::centred);
    }

    // ---- teclado de piano ----
    drawPiano (g, juce::Rectangle<float> (r.getX(), r.getBottom() + 14.0f, r.getWidth(), 14.0f));

    // ---- leitura do mouse ----
    if (hasHover && r.contains (hover))
    {
        const double f = freqForX (hover.x);
        const double noteF = 69.0 + 12.0 * std::log2 (f / 440.0);
        const int note = (int) std::lround (noteF);
        const int cents = (int) std::lround ((noteF - note) * 100.0);
        const juce::String txt = juce::String (f, f < 1000.0 ? 1 : 0) + " Hz  "
                               + juce::MidiMessage::getMidiNoteName (note, true, true, 3)
                               + (cents >= 0 ? " +" : " ") + juce::String (cents) + "c   "
                               + juce::String (dbForY (hover.y), 1) + " dB";

        g.setColour (Palette::bg().withAlpha (0.8f));
        g.fillRoundedRectangle (r.getRight() - 214.0f, r.getY() + 4.0f, 210.0f, 18.0f, 4.0f);
        g.setColour (Palette::text());
        g.setFont (juce::FontOptions (11.0f));
        g.drawText (txt, (int) r.getRight() - 210, (int) r.getY() + 5, 204, 16, juce::Justification::centredRight);
    }
}

//==============================================================================
AmtechEQEditor::AmtechEQEditor (AmtechEQProcessor& p)
    : AudioProcessorEditor (&p), proc (p), curve (p)
{
    setLookAndFeel (&laf);
    setResizable (true, true);
    setResizeLimits (1060, 660, 2200, 1300);
    setSize (1100, 770);

    addAndMakeVisible (curve);
    curve.onSelect = [this] (int i) { sel = i; rebindBand(); };

    setupCombo (phaseBox,   "Fase",       "phase_mode");
    setupCombo (sizeBox,    "Qualidade",  "lin_size");
    setupCombo (anModeBox,  "Analisador", "an_mode");
    setupCombo (anSpeedBox, "Velocidade", "an_speed");
    setupCombo (rangeBox,   "Escala",     "disp_range");
    setupCombo (tiltBox,    "Inclinação", "an_tilt");

    for (auto* b : { &undoBtn, &redoBtn, &abBtn, &zoomBtn, &grabBtn, &capSrcBtn, &capRefBtn, &matchBtn, &clearMatchBtn, &learnBtn })
        addAndMakeVisible (*b);

    undoBtn.setButtonText ("Desfazer");
    redoBtn.setButtonText ("Refazer");
    abBtn.setButtonText ("A");
    zoomBtn.setButtonText ("Zoom");
    grabBtn.setButtonText ("Spectrum grab");
    capSrcBtn.setButtonText ("Capturar fonte");
    capRefBtn.setButtonText ("Capturar ref.");
    matchBtn.setButtonText ("Aplicar match");
    clearMatchBtn.setButtonText ("Limpar");
    learnBtn.setButtonText ("MIDI learn");
    grabBtn.setClickingTogglesState (true);
    learnBtn.setClickingTogglesState (true);

    undoBtn.onClick = [this] { proc.undo(); };
    redoBtn.onClick = [this] { proc.redo(); };
    abBtn.onClick = [this] { proc.toggleAB(); };
    zoomBtn.onClick = [this] { big = ! big; setSize (big ? 1500 : 1100, big ? 920 : 770); };
    grabBtn.onClick = [this] { curve.grabMode = grabBtn.getToggleState(); };
    learnBtn.onClick = [this] { proc.armLearn (learnBtn.getToggleState()); };
    capSrcBtn.onClick = [this] { if (proc.getCaptureKind() == 1) proc.stopCapture(); else proc.startCapture (1); };
    capRefBtn.onClick = [this] { if (proc.getCaptureKind() == 2) proc.stopCapture(); else proc.startCapture (2); };
    matchBtn.onClick = [this] { proc.applyMatch(); };
    clearMatchBtn.onClick = [this] { proc.clearMatch(); };

    addAndMakeVisible (autoGainBtn);
    autoGainBtn.setButtonText ("Ganho automático");
    autoAtt = std::make_unique<ButtonAtt> (proc.apvts, "auto_gain", autoGainBtn);
    autoGainBtn.onClick = [this] { proc.commitEdit(); };
    registerLearn (&autoGainBtn, "auto_gain");

    addAndMakeVisible (outGain);
    outGain.setSliderStyle (juce::Slider::LinearHorizontal);
    outGain.setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 20);
    outGain.setTextValueSuffix (" dB");
    outAtt = std::make_unique<SliderAtt> (proc.apvts, "out_gain", outGain);
    outGain.onDragEnd = [this] { proc.commitEdit(); };
    addAndMakeVisible (outLabel);
    outLabel.setText ("Saída", juce::dontSendNotification);
    registerLearn (&outGain, "out_gain");

    addAndMakeVisible (matchInfo);
    matchInfo.setJustificationType (juce::Justification::centredLeft);

    addAndMakeVisible (title);
    title.setColour (juce::Label::textColourId, Palette::text());
    title.setFont (juce::FontOptions (15.0f, juce::Font::bold));

    for (auto* b : { &onBtn, &soloBtn, &dynBtn, &scBtn })
        addAndMakeVisible (*b);

    onBtn.setButtonText ("Ligada");
    soloBtn.setButtonText ("Solo");
    dynBtn.setButtonText ("Dinâmica");
    scBtn.setButtonText ("Sidechain");

    soloBtn.onClick = [this] { proc.setParamPlain ("solo_band", soloBtn.getToggleState() ? (float) (sel + 1) : 0.0f); };

    setupCombo (typeBox,  "Tipo",       "b1_type");
    setupCombo (slopeBox, "Inclinação", "b1_slope");
    setupCombo (modeBox,  "Canal",      "b1_mode");

    setupKnob (freqS,  freqL,  "Freq");
    setupKnob (gainS,  gainL,  "Ganho");
    setupKnob (qS,     qL,     "Q");
    setupKnob (thrS,   thrL,   "Limiar");
    setupKnob (rangeS, rangeL, "Alcance");
    setupKnob (atkS,   atkL,   "Ataque");
    setupKnob (relS,   relL,   "Release");

    typeBox.att.reset();   // recriados em rebindBand()
    slopeBox.att.reset();
    modeBox.att.reset();

    rebindBand();
    startTimerHz (30);
}

AmtechEQEditor::~AmtechEQEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

void AmtechEQEditor::registerLearn (juce::Component* c, const juce::String& id)
{
    learnMap.erase (std::remove_if (learnMap.begin(), learnMap.end(), [c] (const auto& e) { return e.first == c; }), learnMap.end());
    learnMap.emplace_back (c, id);
}

void AmtechEQEditor::setupCombo (LabeledCombo& c, const juce::String& text, const juce::String& paramId)
{
    addAndMakeVisible (c.label);
    addAndMakeVisible (c.box);
    c.label.setText (text, juce::dontSendNotification);
    c.label.setJustificationType (juce::Justification::centredRight);

    if (auto* ch = dynamic_cast<juce::AudioParameterChoice*> (proc.apvts.getParameter (paramId)))
        c.box.addItemList (ch->choices, 1);

    c.att = std::make_unique<ComboAtt> (proc.apvts, paramId, c.box);
    c.box.onChange = [this] { proc.commitEdit(); };
    registerLearn (&c.box, paramId);
}

void AmtechEQEditor::setupKnob (juce::Slider& s, juce::Label& l, const juce::String& text)
{
    addAndMakeVisible (s);
    addAndMakeVisible (l);
    s.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    s.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 72, 18);
    s.setDoubleClickReturnValue (true, 0.0);
    s.onDragEnd = [this] { proc.commitEdit(); };
    s.onValueChange = [this, &s] { if (! s.isMouseButtonDown()) proc.commitEdit(); };
    l.setText (text, juce::dontSendNotification);
    l.setJustificationType (juce::Justification::centred);
}

void AmtechEQEditor::rebindBand()
{
    using P = AmtechEQProcessor;

    auto combo = [this] (LabeledCombo& c, int band, const char* name)
    {
        c.att.reset();
        c.box.clear (juce::dontSendNotification);

        if (auto* ch = dynamic_cast<juce::AudioParameterChoice*> (proc.apvts.getParameter (P::bandId (band, name))))
            c.box.addItemList (ch->choices, 1);

        c.att = std::make_unique<ComboAtt> (proc.apvts, P::bandId (band, name), c.box);
        registerLearn (&c.box, P::bandId (band, name));
    };

    auto knob = [this] (std::unique_ptr<SliderAtt>& a, juce::Slider& s, int band, const char* name)
    {
        a.reset();
        a = std::make_unique<SliderAtt> (proc.apvts, P::bandId (band, name), s);
        registerLearn (&s, P::bandId (band, name));
    };

    onA.reset(); dynA.reset(); scA.reset();
    onA  = std::make_unique<ButtonAtt> (proc.apvts, P::bandId (sel, "on"),  onBtn);
    dynA = std::make_unique<ButtonAtt> (proc.apvts, P::bandId (sel, "dyn"), dynBtn);
    scA  = std::make_unique<ButtonAtt> (proc.apvts, P::bandId (sel, "sc"),  scBtn);
    onBtn.onClick  = [this] { proc.commitEdit(); };
    dynBtn.onClick = [this] { proc.commitEdit(); };
    scBtn.onClick  = [this] { proc.commitEdit(); };
    registerLearn (&onBtn,  P::bandId (sel, "on"));
    registerLearn (&dynBtn, P::bandId (sel, "dyn"));
    registerLearn (&scBtn,  P::bandId (sel, "sc"));

    combo (typeBox, sel, "type");
    combo (slopeBox, sel, "slope");
    combo (modeBox, sel, "mode");
    typeBox.box.onChange = slopeBox.box.onChange = modeBox.box.onChange = [this] { proc.commitEdit(); };

    knob (freqA, freqS, sel, "freq");
    knob (gainA, gainS, sel, "gain");
    knob (qA, qS, sel, "q");
    knob (thrA, thrS, sel, "thr");
    knob (rangeA, rangeS, sel, "range");
    knob (atkA, atkS, sel, "atk");
    knob (relA, relS, sel, "rel");

    freqS.setTextValueSuffix (" Hz");
    for (auto* s : { &gainS, &thrS, &rangeS }) s->setTextValueSuffix (" dB");
    atkS.setTextValueSuffix (" ms");
    relS.setTextValueSuffix (" ms");

    title.setText ("BANDA " + juce::String (sel + 1), juce::dontSendNotification);
    title.setColour (juce::Label::textColourId, bandColour (sel));
    curve.selected = sel;
    lastVisKey = -1;
    updateVisibility();
}

void AmtechEQEditor::updateVisibility()
{
    const auto b = proc.readBand (sel);
    const bool cut = b.type == LowCut || b.type == HighCut;
    const bool dyn = b.dyn && b.hasGain();
    const int key = (b.type << 8) | (b.dyn ? 1 : 0) | (b.on ? 2 : 0);

    if (key == lastVisKey) return;
    lastVisKey = key;

    gainS.setVisible (b.hasGain());   gainL.setVisible (b.hasGain());
    qS.setVisible (! cut);            qL.setVisible (! cut);
    slopeBox.box.setVisible (cut);    slopeBox.label.setVisible (cut);
    dynBtn.setVisible (b.hasGain());
    for (auto* c : { (juce::Component*) &scBtn, (juce::Component*) &thrS, (juce::Component*) &thrL, (juce::Component*) &rangeS,
                     (juce::Component*) &rangeL, (juce::Component*) &atkS, (juce::Component*) &atkL, (juce::Component*) &relS,
                     (juce::Component*) &relL })
        c->setVisible (dyn);

    resized();
}

//==============================================================================
void AmtechEQEditor::mouseDown (const juce::MouseEvent& e)
{
    if (! proc.isLearnArmed()) return;

    for (auto* c = e.originalComponent; c != nullptr && c != this; c = c->getParentComponent())
        for (const auto& [comp, id] : learnMap)
            if (comp == c)
            {
                proc.setLearnTarget (id);
                return;
            }
}

void AmtechEQEditor::timerCallback()
{
    abBtn.setButtonText (proc.getAB() == 0 ? "A" : "B");
    undoBtn.setEnabled (proc.canUndo());
    redoBtn.setEnabled (proc.canRedo());

    const int cap = proc.getCaptureKind();
    capSrcBtn.setButtonText (cap == 1 ? "Parar (fonte)" : "Capturar fonte");
    capRefBtn.setButtonText (cap == 2 ? "Parar (ref.)" : "Capturar ref.");
    matchInfo.setText (juce::String ("Fonte: ") + (proc.hasSourceCapture() ? "ok" : "-")
                       + "   Ref.: " + (proc.hasReferenceCapture() ? "ok" : "-")
                       + (cap != 0 ? "   (gravando...)" : ""), juce::dontSendNotification);

    const bool linear = (int) proc.getParamPlain ("phase_mode") == AmtechEQProcessor::Linear;
    sizeBox.box.setEnabled (linear);
    sizeBox.label.setEnabled (linear);

    soloBtn.setToggleState ((int) proc.getParamPlain ("solo_band") == sel + 1, juce::dontSendNotification);
    learnBtn.setToggleState (proc.isLearnArmed(), juce::dontSendNotification);
    learnBtn.setButtonText (proc.isLearnArmed() ? "Mexa num controle..." : "MIDI learn (" + juce::String (proc.midiMapCount()) + ")");

    updateVisibility();
    curve.repaint();
}

//==============================================================================
void AmtechEQEditor::paint (juce::Graphics& g)
{
    g.fillAll (Palette::bg());
}

void AmtechEQEditor::resized()
{
    auto r = getLocalBounds().reduced (10);

    auto place = [] (juce::Rectangle<int>& row, LabeledCombo& c, int labelW, int boxW)
    {
        c.label.setBounds (row.removeFromLeft (labelW));
        c.box.setBounds (row.removeFromLeft (boxW));
        row.removeFromLeft (6);
    };

    auto row1 = r.removeFromTop (28);  r.removeFromTop (6);
    auto row2 = r.removeFromTop (28);  r.removeFromTop (6);
    auto row3 = r.removeFromTop (28);  r.removeFromTop (8);

    // linha 1: fase e analisador
    place (row1, phaseBox,   28, 120);
    place (row1, sizeBox,    62, 120);
    place (row1, anModeBox,  66, 110);
    place (row1, anSpeedBox, 68, 80);
    place (row1, rangeBox,   46, 70);
    place (row1, tiltBox,    68, 90);
    zoomBtn.setBounds (row1.removeFromRight (70));

    // linha 2: edição, ganho e ferramentas
    undoBtn.setBounds (row2.removeFromLeft (78));   row2.removeFromLeft (4);
    redoBtn.setBounds (row2.removeFromLeft (68));   row2.removeFromLeft (4);
    abBtn.setBounds (row2.removeFromLeft (40));     row2.removeFromLeft (12);
    autoGainBtn.setBounds (row2.removeFromLeft (140));
    outLabel.setBounds (row2.removeFromLeft (44));
    outGain.setBounds (row2.removeFromLeft (190));  row2.removeFromLeft (12);
    grabBtn.setBounds (row2.removeFromLeft (110));
    learnBtn.setBounds (row2.removeFromRight (160));

    // linha 3: EQ Match
    capSrcBtn.setBounds (row3.removeFromLeft (110));   row3.removeFromLeft (4);
    capRefBtn.setBounds (row3.removeFromLeft (100));   row3.removeFromLeft (4);
    matchBtn.setBounds (row3.removeFromLeft (100));    row3.removeFromLeft (4);
    clearMatchBtn.setBounds (row3.removeFromLeft (56)); row3.removeFromLeft (10);
    matchInfo.setBounds (row3);

    // painel da banda
    auto panel = r.removeFromBottom (186);
    r.removeFromBottom (8);
    curve.setBounds (r);

    auto top = panel.removeFromTop (28);
    title.setBounds (top.removeFromLeft (92));
    onBtn.setBounds (top.removeFromLeft (84));
    soloBtn.setBounds (top.removeFromLeft (70));
    top.removeFromLeft (8);
    place (top, typeBox, 34, 150);
    place (top, slopeBox, 70, 120);
    place (top, modeBox, 44, 110);

    panel.removeFromTop (22);   // espaço para os rótulos dos knobs
    auto knobRow = panel;
    const int kw = 84;

    auto putKnob = [&] (juce::Slider& s, juce::Label& l)
    {
        auto cell = knobRow.removeFromLeft (kw);
        l.setBounds (cell.getX(), cell.getY() - 20, cell.getWidth(), 18);
        s.setBounds (cell);
    };

    putKnob (freqS, freqL);
    putKnob (gainS, gainL);
    putKnob (qS, qL);
    knobRow.removeFromLeft (10);

    auto side = knobRow.removeFromLeft (110);
    dynBtn.setBounds (side.removeFromTop (26));
    scBtn.setBounds (side.removeFromTop (26));

    putKnob (thrS, thrL);
    putKnob (rangeS, rangeL);
    putKnob (atkS, atkL);
    putKnob (relS, relL);
}
