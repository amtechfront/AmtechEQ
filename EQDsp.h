#pragma once

#include <juce_dsp/juce_dsp.h>
#include <array>
#include <cmath>
#include <complex>

// Peças de DSP do Amtech EQ: tipos de banda, projeto dos filtros e biquad.
namespace amtech
{
    constexpr int numBands  = 24;
    constexpr int maxStages = 16;  // brickwall = ordem 32 = 16 biquads

    enum FilterType { Bell = 0, LowShelf, HighShelf, LowCut, HighCut, Notch, BandPass, TiltShelf };
    enum StereoMode { StereoBoth = 0, LeftOnly, RightOnly, MidOnly, SideOnly };

    // índice do parâmetro "slope" -> ordem do filtro (6 dB/oitava por ordem)
    constexpr int slopeOrders[9] = { 1, 2, 3, 4, 6, 8, 12, 16, 32 };   // o último é o brickwall

    struct BandParams
    {
        bool   on = false;
        int    type = Bell;
        double freq = 1000.0, gain = 0.0, q = 0.707;
        int    slopeIndex = 1;
        int    mode = StereoBoth;
        bool   dyn = false;
        double thr = -30.0, range = -6.0, atk = 10.0, rel = 150.0;
        bool   sc = false;   // usar o sidechain externo no detector da dinâmica

        bool hasGain() const noexcept
        {
            return type == Bell || type == LowShelf || type == HighShelf || type == TiltShelf;
        }

        bool operator== (const BandParams& o) const noexcept
        {
            return on == o.on && type == o.type && freq == o.freq && gain == o.gain && q == o.q
                && slopeIndex == o.slopeIndex && mode == o.mode && dyn == o.dyn
                && thr == o.thr && range == o.range && sc == o.sc && atk == o.atk && rel == o.rel;
        }
    };

    struct Coeffs { double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0; };

    inline Coeffs norm (double b0, double b1, double b2, double a0, double a1, double a2) noexcept
    {
        return { b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0 };
    }

    inline double clampFreq (double f, double fs) noexcept { return juce::jlimit (10.0, fs * 0.49, f); }

    // ---- filtros (receitas RBJ) ----
    inline Coeffs peak (double fs, double f, double Q, double gDb) noexcept
    {
        const double A = std::pow (10.0, gDb / 40.0);
        const double w = juce::MathConstants<double>::twoPi * f / fs, c = std::cos (w), al = std::sin (w) / (2.0 * Q);
        return norm (1 + al * A, -2 * c, 1 - al * A, 1 + al / A, -2 * c, 1 - al / A);
    }

    inline Coeffs lowShelf (double fs, double f, double Q, double gDb) noexcept
    {
        const double A = std::pow (10.0, gDb / 40.0);
        const double w = juce::MathConstants<double>::twoPi * f / fs, c = std::cos (w), s = std::sin (w);
        const double sq = 2.0 * std::sqrt (A) * (s / (2.0 * Q));
        return norm (A * ((A + 1) - (A - 1) * c + sq), 2 * A * ((A - 1) - (A + 1) * c), A * ((A + 1) - (A - 1) * c - sq),
                     (A + 1) + (A - 1) * c + sq, -2 * ((A - 1) + (A + 1) * c), (A + 1) + (A - 1) * c - sq);
    }

    inline Coeffs highShelf (double fs, double f, double Q, double gDb) noexcept
    {
        const double A = std::pow (10.0, gDb / 40.0);
        const double w = juce::MathConstants<double>::twoPi * f / fs, c = std::cos (w), s = std::sin (w);
        const double sq = 2.0 * std::sqrt (A) * (s / (2.0 * Q));
        return norm (A * ((A + 1) + (A - 1) * c + sq), -2 * A * ((A - 1) + (A + 1) * c), A * ((A + 1) + (A - 1) * c - sq),
                     (A + 1) - (A - 1) * c + sq, 2 * ((A - 1) - (A + 1) * c), (A + 1) - (A - 1) * c - sq);
    }

    inline Coeffs notch (double fs, double f, double Q) noexcept
    {
        const double w = juce::MathConstants<double>::twoPi * f / fs, c = std::cos (w), al = std::sin (w) / (2.0 * Q);
        return norm (1, -2 * c, 1, 1 + al, -2 * c, 1 - al);
    }

    inline Coeffs bandPass (double fs, double f, double Q) noexcept
    {
        const double w = juce::MathConstants<double>::twoPi * f / fs, c = std::cos (w), al = std::sin (w) / (2.0 * Q);
        return norm (al, 0, -al, 1 + al, -2 * c, 1 - al);
    }

    inline Coeffs biquadHP (double fs, double f, double Q) noexcept
    {
        const double w = juce::MathConstants<double>::twoPi * f / fs, c = std::cos (w), al = std::sin (w) / (2.0 * Q);
        return norm ((1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + al, -2 * c, 1 - al);
    }

    inline Coeffs biquadLP (double fs, double f, double Q) noexcept
    {
        const double w = juce::MathConstants<double>::twoPi * f / fs, c = std::cos (w), al = std::sin (w) / (2.0 * Q);
        return norm ((1 - c) / 2, 1 - c, (1 - c) / 2, 1 + al, -2 * c, 1 - al);
    }

    inline Coeffs firstOrderHP (double fs, double f) noexcept
    {
        const double K = std::tan (juce::MathConstants<double>::pi * f / fs);
        return { 1.0 / (1 + K), -1.0 / (1 + K), 0.0, (K - 1) / (1 + K), 0.0 };
    }

    inline Coeffs firstOrderLP (double fs, double f) noexcept
    {
        const double K = std::tan (juce::MathConstants<double>::pi * f / fs);
        return { K / (1 + K), K / (1 + K), 0.0, (K - 1) / (1 + K), 0.0 };
    }

    // Butterworth de ordem N: N/2 biquads (+ 1 de primeira ordem se N for ímpar)
    inline int designCut (bool highPass, double fs, double f, int order, Coeffs* out) noexcept
    {
        int n = 0;
        for (int k = 0; k < order / 2; ++k)
        {
            const double q = 1.0 / (2.0 * std::cos (juce::MathConstants<double>::pi * (2 * k + 1) / (2.0 * order)));
            out[n++] = highPass ? biquadHP (fs, f, q) : biquadLP (fs, f, q);
        }
        if (order % 2 != 0)
            out[n++] = highPass ? firstOrderHP (fs, f) : firstOrderLP (fs, f);
        return n;
    }

    // Preenche 'out' com os biquads da banda e devolve quantos são. 'gDb' é o ganho efetivo
    // (já com a parte dinâmica aplicada, se houver).
    inline int designBand (const BandParams& p, double fs, double gDb, Coeffs* out) noexcept
    {
        const double f = clampFreq (p.freq, fs);
        const double Q = juce::jlimit (0.025, 50.0, p.q);

        switch (p.type)
        {
            case Bell:      out[0] = peak (fs, f, Q, gDb);      return 1;
            case LowShelf:  out[0] = lowShelf (fs, f, Q, gDb);  return 1;
            case HighShelf: out[0] = highShelf (fs, f, Q, gDb); return 1;
            case Notch:     out[0] = notch (fs, f, Q);          return 1;
            case BandPass:  out[0] = bandPass (fs, f, Q);       return 1;
            case TiltShelf: out[0] = lowShelf (fs, f, 0.5, -gDb * 0.5);
                            out[1] = highShelf (fs, f, 0.5, gDb * 0.5);
                            return 2;
            case LowCut:    return designCut (true,  fs, f, slopeOrders[juce::jlimit (0, 8, p.slopeIndex)], out);
            case HighCut:   return designCut (false, fs, f, slopeOrders[juce::jlimit (0, 8, p.slopeIndex)], out);
            default:        out[0] = Coeffs(); return 1;
        }
    }

    inline std::complex<double> response (const Coeffs& c, double w) noexcept
    {
        const std::complex<double> e1 = std::polar (1.0, -w), e2 = std::polar (1.0, -2.0 * w);
        return (c.b0 + c.b1 * e1 + c.b2 * e2) / (1.0 + c.a1 * e1 + c.a2 * e2);
    }

    // Biquad em precisão dupla (forma transposta II), com estado para 2 canais.
    struct Biquad
    {
        Coeffs c;
        double z1[2] = { 0, 0 }, z2[2] = { 0, 0 };

        void set (const Coeffs& n) noexcept { c = n; }
        void reset() noexcept { z1[0] = z1[1] = z2[0] = z2[1] = 0.0; }

        inline double process (int ch, double x) noexcept
        {
            const double y = c.b0 * x + z1[ch];
            z1[ch] = c.b1 * x - c.a1 * y + z2[ch];
            z2[ch] = c.b2 * x - c.a2 * y;
            return y;
        }
    };
}
