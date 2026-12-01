#include "CompareCore.h"

#include <unfurl/Biquad.h>
#include <unfurl/Fft.h>
#include <unfurl/SpectralAnalyser.h>

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <numeric>
#include <sstream>

namespace unfurl::compare
{
    std::vector<float> Audio::mono() const
    {
        std::vector<float> m (length(), 0.0f);
        for (const auto& ch : channels)
            for (std::size_t i = 0; i < m.size(); ++i)
                m[i] += ch[i] / static_cast<float> (channels.size());
        return m;
    }

    const std::vector<Region>& regions()
    {
        static const std::vector<Region> list {
            { "lows (20-120 Hz)", 20.0f, 120.0f },
            { "low mids (120-500 Hz)", 120.0f, 500.0f },
            { "mids (500 Hz-2 kHz)", 500.0f, 2000.0f },
            { "upper mids (2-6 kHz)", 2000.0f, 6000.0f },
            { "top (6-20 kHz)", 6000.0f, 20001.0f },
        };
        return list;
    }

    namespace
    {
        double toDb (double power) { return 10.0 * std::log10 (std::max (power, 1.0e-30)); }

        std::size_t nextPow2 (std::size_t n)
        {
            std::size_t p = 32;
            while (p < n)
                p *= 2;
            return p;
        }

        /** Band levels (dB density) averaged in power over a stretch of signal. */
        std::vector<double> bandLevels (const float* x, std::size_t n, double rate, std::size_t fft, std::vector<float>* centres = nullptr)
        {
            SpectralAnalyser analyser;
            SpectralAnalyser::Config c;
            c.sampleRate = rate;
            c.fftSize = fft;
            analyser.prepare (c);

            if (centres != nullptr)
                *centres = analyser.layout().centresHz();

            const auto bands = analyser.layout().numBands();
            std::vector<double> sum (bands, 0.0);
            int frames = 0;
            const auto hop = analyser.hopSize();

            for (std::size_t i = 0; i + hop <= n; i += hop)
                if (analyser.push (x + i, hop) > 0)
                {
                    for (std::size_t b = 0; b < bands; ++b)
                        sum[b] += std::pow (10.0, analyser.frameLevels()[b] / 10.0);
                    ++frames;
                }

            for (auto& s : sum)
                s = toDb (s / std::max (frames, 1));
            return sum;
        }

        /** Mean power after an approximation of ITU-R BS.1770's K-weighting. */
        double kWeightedPower (const std::vector<float>& x, double rate)
        {
            Biquad shelf, highPass;
            shelf.setCoefficients (Biquad::highShelf (rate, 1500.0, 4.0));
            highPass.setCoefficients (Biquad::highPass (rate, 38.0, 0.5));
            double sum = 0.0;
            for (auto v : x)
            {
                const double y = highPass.process (shelf.process (v));
                sum += y * y;
            }
            return x.empty() ? 0.0 : sum / static_cast<double> (x.size());
        }

        double power (const std::vector<float>& x)
        {
            double sum = 0.0;
            for (auto v : x)
                sum += static_cast<double> (v) * v;
            return x.empty() ? 0.0 : sum / static_cast<double> (x.size());
        }

        double peak (const std::vector<float>& x)
        {
            double p = 0.0;
            for (auto v : x)
                p = std::max (p, static_cast<double> (std::abs (v)));
            return p;
        }

        std::string signedDb (double v, int decimals = 1)
        {
            std::ostringstream s;
            s << std::fixed << std::setprecision (decimals) << (v >= 0.0 ? "+" : "") << v << " dB";
            return s.str();
        }
    }

    long findLag (const std::vector<float>& dry, const std::vector<float>& processed, long maxLag)
    {
        // Cross-correlation by FFT over (at most) the first 30 seconds' worth of samples.
        const auto n = std::min ({ dry.size(), processed.size(), static_cast<std::size_t> (1u << 21) });
        if (n < 64)
            return 0;

        const auto size = nextPow2 (2 * n);
        Fft fft (size);
        std::vector<float> a (size, 0.0f), b (size, 0.0f), fa (size + 2), fb (size + 2), product (size + 2), corr (size);
        std::copy (dry.begin(), dry.begin() + static_cast<std::ptrdiff_t> (n), a.begin());
        std::copy (processed.begin(), processed.begin() + static_cast<std::ptrdiff_t> (n), b.begin());

        fft.forward (a.data(), fa.data());
        fft.forward (b.data(), fb.data());

        // conj (A) B: correlation of processed against dry, peak at processed's delay.
        for (std::size_t k = 0; k < size / 2 + 1; ++k)
        {
            const auto ar = fa[2 * k], ai = fa[2 * k + 1], br = fb[2 * k], bi = fb[2 * k + 1];
            product[2 * k] = ar * br + ai * bi;
            product[2 * k + 1] = ar * bi - ai * br;
        }

        fft.inverse (product.data(), corr.data());

        long best = 0;
        float bestValue = -1.0e30f;
        for (long lag = -maxLag; lag <= maxLag; ++lag)
        {
            const auto index = static_cast<std::size_t> (lag >= 0 ? lag : static_cast<long> (size) + lag);
            if (index < size && corr[index] > bestValue)
            {
                bestValue = corr[index];
                best = lag;
            }
        }

        return best;
    }

    Analysis analyse (const Audio& dryAudio, const Audio& processedAudio, const std::string& label)
    {
        Analysis a;
        a.label = label;
        const auto rate = dryAudio.sampleRate;
        const auto fft = std::size_t { 4096 };

        auto dry = dryAudio.mono();
        auto wet = processedAudio.mono();

        // Line them up (a host or plug-in may add latency), then trim to the common length.
        a.lagSamples = findLag (dry, wet, static_cast<long> (rate));
        if (a.lagSamples > 0)
            wet.erase (wet.begin(), wet.begin() + std::min<std::ptrdiff_t> (a.lagSamples, static_cast<std::ptrdiff_t> (wet.size())));
        else if (a.lagSamples < 0)
            dry.erase (dry.begin(), dry.begin() + std::min<std::ptrdiff_t> (-a.lagSamples, static_cast<std::ptrdiff_t> (dry.size())));

        const auto n = std::min (dry.size(), wet.size());
        dry.resize (n);
        wet.resize (n);

        a.loudnessChangeDb = toDb (kWeightedPower (wet, rate)) - toDb (kWeightedPower (dry, rate));
        a.peakChangeDb = 20.0 * std::log10 (std::max (peak (wet), 1.0e-15) / std::max (peak (dry), 1.0e-15));

        std::vector<float> residual (n);
        for (std::size_t i = 0; i < n; ++i)
            residual[i] = wet[i] - dry[i];
        a.nullDepthDb = toDb (power (residual)) - toDb (power (dry));

        // Balance: the change in each band, less the median band's change, so a level
        // difference doesn't read as a tonal one and a boost shows only where it is.
        const auto before = bandLevels (dry.data(), n, rate, fft, &a.bandCentresHz);
        const auto after = bandLevels (wet.data(), n, rate, fft);
        std::vector<double> change (before.size());
        for (std::size_t b = 0; b < before.size(); ++b)
            change[b] = after[b] - before[b];
        auto sorted = change;
        std::nth_element (sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t> (sorted.size() / 2), sorted.end());
        const auto median = sorted[sorted.size() / 2];
        a.balanceChangeDb.resize (before.size());
        for (std::size_t b = 0; b < before.size(); ++b)
            a.balanceChangeDb[b] = change[b] - median;

        // Movement: the same change, second by second; its standard deviation per band.
        const auto chunk = static_cast<std::size_t> (rate);
        std::vector<std::vector<double>> perChunk;
        for (std::size_t start = 0; start + chunk <= n; start += chunk)
        {
            const auto d = bandLevels (dry.data() + start, chunk, rate, fft);
            const auto w = bandLevels (wet.data() + start, chunk, rate, fft);
            std::vector<double> change (d.size());
            for (std::size_t b = 0; b < d.size(); ++b)
                change[b] = w[b] - d[b];
            perChunk.push_back (change);
        }

        a.movementDb.assign (before.size(), 0.0);
        if (perChunk.size() > 1)
            for (std::size_t b = 0; b < before.size(); ++b)
            {
                double mean = 0.0;
                for (const auto& c : perChunk)
                    mean += c[b];
                mean /= static_cast<double> (perChunk.size());
                double var = 0.0;
                for (const auto& c : perChunk)
                    var += (c[b] - mean) * (c[b] - mean);
                a.movementDb[b] = std::sqrt (var / static_cast<double> (perChunk.size()));
            }

        // Width: side against mid, stereo files only (and only when the dry file has some side:
        // for a mono source in two channels it means nothing).
        a.widthChangeDb = std::numeric_limits<double>::quiet_NaN();
        if (dryAudio.channels.size() == 2 && processedAudio.channels.size() == 2)
        {
            const auto widthOf = [&] (const Audio& audio, long skip)
            {
                double mid = 0.0, side = 0.0;
                const auto& l = audio.channels[0];
                const auto& r = audio.channels[1];
                for (std::size_t i = static_cast<std::size_t> (std::max (skip, 0L)); i < l.size(); ++i)
                {
                    const double m = 0.5 * (l[i] + r[i]), s = 0.5 * (l[i] - r[i]);
                    mid += m * m;
                    side += s * s;
                }
                return toDb (side) - toDb (mid);
            };
            const auto dryWidth = widthOf (dryAudio, -a.lagSamples);
            if (dryWidth > -60.0)
                a.widthChangeDb = widthOf (processedAudio, a.lagSamples) - dryWidth;
        }

        return a;
    }

    double regionMean (const Analysis& a, const std::vector<double>& perBand, const Region& region)
    {
        double sum = 0.0;
        int count = 0;
        for (std::size_t b = 0; b < perBand.size(); ++b)
            if (a.bandCentresHz[b] >= region.lowHz && a.bandCentresHz[b] < region.highHz)
            {
                sum += perBand[b];
                ++count;
            }
        return count > 0 ? sum / count : 0.0;
    }

    std::string report (const std::string& dryName, const std::vector<Analysis>& analyses)
    {
        std::ostringstream out;
        out << std::fixed << std::setprecision (1);
        out << "# Comparison against " << dryName << "\n\n"
            << "What each processed file did to the dry file, measured. These are observations to listen "
               "against, not targets: write what you hear in docs/reference-listening.md, and never copy "
               "these numbers into Unfurl (clean-room rules, docs/PLAN.md).\n\n";

        out << "## Overall\n\n| File | Loudness | Peak | Null depth | Width | Lag |\n|---|---|---|---|---|---|\n";
        for (const auto& a : analyses)
            out << "| " << a.label << " | " << signedDb (a.loudnessChangeDb) << " | " << signedDb (a.peakChangeDb) << " | "
                << a.nullDepthDb << " dB | " << (std::isfinite (a.widthChangeDb) ? signedDb (a.widthChangeDb) : std::string ("n/a")) << " | "
                << a.lagSamples << " samples |\n";

        out << "\nLoudness is K-weighted RMS against the dry file. Null depth is what is left after subtracting "
               "the dry file (lower means a smaller change). Width is side against mid energy, change from dry "
               "(n/a for a mono source).\n";

        out << "\n## Balance change by region\n\nThe change relative to the median band's, and (in "
               "brackets) how much it moves from second to second.\n\n| Region |";
        for (const auto& a : analyses)
            out << " " << a.label << " |";
        out << "\n|---|";
        for (std::size_t i = 0; i < analyses.size(); ++i)
            out << "---|";
        out << "\n";

        for (const auto& r : regions())
        {
            out << "| " << r.name << " |";
            for (const auto& a : analyses)
                out << " " << signedDb (regionMean (a, a.balanceChangeDb, r)) << " (±" << regionMean (a, a.movementDb, r) << ") |";
            out << "\n";
        }

        out << "\n## Observations\n\n";
        bool any = false;

        for (const auto& a : analyses)
            for (const auto& r : regions())
            {
                const auto v = regionMean (a, a.balanceChangeDb, r);
                if (std::abs (v) >= 1.0)
                {
                    out << "- " << a.label << (v > 0 ? " lifts the " : " cuts the ") << r.name << " by "
                        << std::abs (v) << " dB relative to the rest.\n";
                    any = true;
                }
            }

        for (std::size_t i = 0; i < analyses.size(); ++i)
            for (std::size_t j = i + 1; j < analyses.size(); ++j)
            {
                const auto& a = analyses[i];
                const auto& b = analyses[j];

                for (const auto& r : regions())
                {
                    const auto d = regionMean (a, a.balanceChangeDb, r) - regionMean (b, b.balanceChangeDb, r);
                    if (std::abs (d) >= 0.5)
                    {
                        out << "- Compared with " << b.label << ", " << a.label << " leaves the " << r.name << " "
                            << std::abs (d) << " dB " << (d > 0 ? "higher" : "lower") << ".\n";
                        any = true;
                    }

                    const auto ma = regionMean (a, a.movementDb, r), mb = regionMean (b, b.movementDb, r);
                    if (std::abs (ma - mb) >= 0.5)
                    {
                        out << "- In the " << r.name << ", " << (ma > mb ? a.label : b.label) << "'s change moves more over time (±"
                            << std::max (ma, mb) << " dB against ±" << std::min (ma, mb) << " dB).\n";
                        any = true;
                    }
                }

                const auto loud = a.loudnessChangeDb - b.loudnessChangeDb;
                if (std::abs (loud) >= 0.5)
                {
                    out << "- " << (loud > 0 ? a.label : b.label) << " comes out " << std::abs (loud) << " dB louder than "
                        << (loud > 0 ? b.label : a.label) << ": match levels before judging tone.\n";
                    any = true;
                }
            }

        if (! any)
            out << "- No region differs by 0.5 dB or more.\n";

        return out.str();
    }

    std::string csv (const std::vector<Analysis>& analyses)
    {
        std::ostringstream out;
        out << std::fixed << std::setprecision (2) << "file,band_hz,balance_change_db,movement_db\n";
        for (const auto& a : analyses)
            for (std::size_t b = 0; b < a.bandCentresHz.size(); ++b)
                out << a.label << "," << a.bandCentresHz[b] << "," << a.balanceChangeDb[b] << "," << a.movementDb[b] << "\n";
        return out.str();
    }
} // namespace unfurl::compare
