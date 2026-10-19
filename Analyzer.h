#pragma once

#include <juce_dsp/juce_dsp.h>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <vector>

// Analisador de espectro: o áudio entra por uma fila (thread de áudio) e a FFT roda
// na thread da interface (timer), então nada pesado acontece no áudio.
namespace amtech
{
    constexpr int analyzerBins = 512;                       // pontos em escala logarítmica
    constexpr double analyzerMinHz = 20.0, analyzerMaxHz = 20000.0;

    inline double analyzerFreq (int i)
    {
        return analyzerMinHz * std::pow (analyzerMaxHz / analyzerMinHz, (i + 0.5) / analyzerBins);
    }

    class SpectrumChannel
    {
    public:
        static constexpr int fftOrder = 13;
        static constexpr int fftSize = 1 << fftOrder;
        static constexpr int hop = fftSize / 4;
        static constexpr int ringSize = 1 << 16;

        SpectrumChannel()
            : fifo (ringSize), ring ((size_t) ringSize, 0.0f), sliding ((size_t) fftSize, 0.0f),
              fftData ((size_t) fftSize * 2, 0.0f), hopBuf ((size_t) hop, 0.0f), fft (fftOrder),
              window ((size_t) fftSize, juce::dsp::WindowingFunction<float>::hann, false)
        {
            reset();
        }

        void reset()
        {
            smooth.fill (-120.0f);
            for (auto& d : db) d.store (-120.0f);
            std::fill (sliding.begin(), sliding.end(), 0.0f);
            fifo.reset();
        }

        // thread de áudio
        void push (const float* x, int n) noexcept
        {
            int s1, b1, s2, b2;
            fifo.prepareToWrite (n, s1, b1, s2, b2);
            if (b1 > 0) std::memcpy (ring.data() + s1, x, (size_t) b1 * sizeof (float));
            if (b2 > 0) std::memcpy (ring.data() + s2, x + b1, (size_t) b2 * sizeof (float));
            fifo.finishedWrite (b1 + b2);
        }

        // thread da interface
        void update (double sampleRate, float coef)
        {
            const int extra = fifo.getNumReady() - hop * 6;
            if (extra > 0) fifo.finishedRead (extra);       // se atrasou, descarta o mais antigo

            int loops = 0;
            while (fifo.getNumReady() >= hop && loops++ < 4)
            {
                int s1, b1, s2, b2;
                fifo.prepareToRead (hop, s1, b1, s2, b2);
                if (b1 > 0) std::memcpy (hopBuf.data(), ring.data() + s1, (size_t) b1 * sizeof (float));
                if (b2 > 0) std::memcpy (hopBuf.data() + b1, ring.data() + s2, (size_t) b2 * sizeof (float));
                fifo.finishedRead (b1 + b2);

                std::memmove (sliding.data(), sliding.data() + hop, (size_t) (fftSize - hop) * sizeof (float));
                std::memcpy (sliding.data() + (fftSize - hop), hopBuf.data(), (size_t) hop * sizeof (float));
                compute (sampleRate, coef);
            }
        }

        float get (int i) const noexcept { return db[(size_t) i].load (std::memory_order_relaxed); }

    private:
        void compute (double sampleRate, float coef)
        {
            std::memcpy (fftData.data(), sliding.data(), (size_t) fftSize * sizeof (float));
            std::fill (fftData.begin() + fftSize, fftData.end(), 0.0f);
            window.multiplyWithWindowingTable (fftData.data(), (size_t) fftSize);
            fft.performFrequencyOnlyForwardTransform (fftData.data());

            const double df = sampleRate / fftSize;
            const double ratio = analyzerMaxHz / analyzerMinHz;
            const int maxK = fftSize / 2 - 1;

            for (int i = 0; i < analyzerBins; ++i)
            {
                const double k0 = analyzerMinHz * std::pow (ratio, (double) i / analyzerBins) / df;
                const double k1 = analyzerMinHz * std::pow (ratio, (double) (i + 1) / analyzerBins) / df;
                double power = 0.0;

                if (k1 - k0 < 1.0)
                {
                    const double kc = juce::jlimit (0.0, (double) maxK - 1.0, 0.5 * (k0 + k1));
                    const int ka = (int) kc;
                    const double fr = kc - ka;
                    const double m = fftData[(size_t) ka] * (1.0 - fr) + fftData[(size_t) ka + 1] * fr;
                    power = m * m;
                }
                else
                {
                    const int ka = juce::jlimit (0, maxK, (int) std::ceil (k0));
                    const int kb = juce::jlimit (ka, maxK, (int) std::floor (k1));
                    double sum = 0.0, peakP = 0.0;
                    for (int k = ka; k <= kb; ++k)
                    {
                        const double pk = (double) fftData[(size_t) k] * fftData[(size_t) k];
                        sum += pk;
                        peakP = juce::jmax (peakP, pk);
                    }
                    // faixa estreita (graves): pega o pico, que mostra o tom certo;
                    // faixa larga (agudos): média de potência, que mostra o ruído certo
                    power = (kb - ka) < 4 ? peakP : sum / (kb - ka + 1);
                }

                const double amp = 4.0 * std::sqrt (power) / fftSize;   // senoide de amplitude A vira A
                const float v = (float) (20.0 * std::log10 (amp + 1.0e-9));
                smooth[(size_t) i] += (v - smooth[(size_t) i]) * coef;
                db[(size_t) i].store (smooth[(size_t) i], std::memory_order_relaxed);
            }
        }

        juce::AbstractFifo fifo;
        std::vector<float> ring, sliding, fftData, hopBuf;
        juce::dsp::FFT fft;
        juce::dsp::WindowingFunction<float> window;
        std::array<float, analyzerBins> smooth {};
        std::array<std::atomic<float>, analyzerBins> db {};
    };
}
