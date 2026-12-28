#include "MeasureCore.h"

#include "CompareCore.h"
#include "ProgrammeMaterial.h"

#include <unfurl/Biquad.h>
#include <unfurl/Fft.h>
#include <unfurl/GainComputer.h>
#include <unfurl/SpectralAnalyser.h>
#include <unfurl/Squash.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <limits>
#include <numeric>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace unfurl::measure
{
    namespace
    {
        constexpr double pi = 3.14159265358979323846;
        constexpr std::size_t analysisFft = 4096;

        double toDb (double x) { return 20.0 * std::log10 (std::max (x, 1.0e-30)); }

        double rmsOf (const Signal& s, std::size_t from = 0)
        {
            double sum = 0.0;
            for (auto i = from; i < s.size(); ++i)
                sum += static_cast<double> (s[i]) * s[i];
            return s.size() > from ? std::sqrt (sum / static_cast<double> (s.size() - from)) : 0.0;
        }

        Signal scaled (Signal s, float gain)
        {
            for (auto& x : s)
                x *= gain;
            return s;
        }

        double median (std::vector<double> v)
        {
            if (v.empty())
                return 0.0;
            const auto mid = v.begin() + static_cast<std::ptrdiff_t> (v.size() / 2);
            std::nth_element (v.begin(), mid, v.end());
            auto m = *mid;
            if (v.size() % 2 == 0)
                m = 0.5 * (m + *std::max_element (v.begin(), mid));
            return m;
        }

        bool inScoredRange (float hz) { return hz >= 40.0f && hz <= 16000.0f; }

        const char* qualityName (Quality q)
        {
            switch (q)
            {
                case Quality::lowLatency: return "lowlat";
                case Quality::normal: return "normal";
                case Quality::high: return "high";
            }
            return "?";
        }

        const char* qualityLabel (Quality q)
        {
            switch (q)
            {
                case Quality::lowLatency: return "Low latency";
                case Quality::normal: return "Normal";
                case Quality::high: return "High";
            }
            return "?";
        }

        constexpr Quality allQualities[] { Quality::lowLatency, Quality::normal, Quality::high };

        // The artefact and CPU figures per Quality mode, and again for the phase option where
        // it applies (Low latency is minimum phase whatever Phase says).
        // And for Clean, in both phases (it changes only the Normal and High paths).
        struct Variant { Quality quality; Phase phase; bool clean = false; };
        constexpr Variant allVariants[] { { Quality::lowLatency, Phase::linear }, { Quality::normal, Phase::linear }, { Quality::high, Phase::linear },
                                          { Quality::normal, Phase::minimum }, { Quality::high, Phase::minimum },
                                          { Quality::normal, Phase::linear, true }, { Quality::high, Phase::linear, true },
                                          { Quality::normal, Phase::minimum, true }, { Quality::high, Phase::minimum, true } };

        std::string variantName (Variant v)
        {
            return std::string (qualityName (v.quality)) + (v.phase == Phase::minimum ? ".minphase" : "") + (v.clean ? ".clean" : "");
        }

        std::string variantLabel (Variant v)
        {
            return std::string (qualityLabel (v.quality)) + (v.phase == Phase::minimum ? ", minimum phase" : "") + (v.clean ? ", Clean" : "");
        }

        ToneShaperParameters defaults (Quality q = Quality::normal)
        {
            ToneShaperParameters p;
            p.quality = q;
            return p;
        }

        // A new instance's settings (decided 2026-12-17): Steady, Long-term match with Full
        // reach, Precise and Band fit, and Clean, at the given Amount and target.
        ToneShaperParameters newInstance (float amount, TargetProfile profile = TargetProfile::universal)
        {
            auto p = defaults();
            p.amount = amount;
            p.profile = profile;
            p.steadyLevel = true;
            p.longTermMatch = p.fullReach = p.preciseMatch = p.bandFit = true;
            p.clean = true;
            return p;
        }
    } // namespace

    Channels render (const Channels& input, double sampleRate, const ToneShaperParameters& parameters,
                     int blockSize, bool compensate, const BlockProbe& probe,
                     const std::vector<TargetCurve::Point>& capturedTarget, const Channels* key)
    {
        const auto chans = input.size();
        const auto length = chans > 0 ? input[0].size() : 0;

        ToneShaper shaper;
        shaper.prepare (sampleRate, blockSize, static_cast<int> (chans));
        shaper.setCapturedTarget (capturedTarget.data(), capturedTarget.size());
        shaper.setParameters (parameters);

        const auto latency = static_cast<std::size_t> (std::max (0, ToneShaper::latencyFor (parameters.quality, sampleRate)));
        const auto total = length + (compensate ? latency : 0);

        Channels out (chans, Signal (total, 0.0f));
        for (std::size_t c = 0; c < chans; ++c)
            std::copy (input[c].begin(), input[c].end(), out[c].begin());

        Channels keyed;
        if (key != nullptr)
            for (const auto& k : *key)
            {
                keyed.emplace_back (total, 0.0f);
                std::copy_n (k.begin(), std::min (k.size(), total), keyed.back().begin());
            }

        std::vector<float*> pointers (chans);
        std::vector<const float*> keyPointers (keyed.size());
        for (std::size_t start = 0; start < total; start += static_cast<std::size_t> (blockSize))
        {
            const auto n = std::min (static_cast<std::size_t> (blockSize), total - start);
            for (std::size_t c = 0; c < chans; ++c)
                pointers[c] = out[c].data() + start;
            for (std::size_t c = 0; c < keyed.size(); ++c)
                keyPointers[c] = keyed[c].data() + start;

            shaper.process (pointers.data(), static_cast<int> (chans), static_cast<int> (n),
                            keyed.empty() ? nullptr : keyPointers.data(), static_cast<int> (keyed.size()));

            if (probe)
                probe (shaper);
        }

        if (compensate)
            for (auto& ch : out)
                ch.erase (ch.begin(), ch.begin() + static_cast<std::ptrdiff_t> (latency));

        return out;
    }

    std::vector<double> longTermBands (const Signal& signal, double sampleRate, double skipSeconds)
    {
        SpectralAnalyser analyser;
        SpectralAnalyser::Config c;
        c.sampleRate = sampleRate;
        c.fftSize = analysisFft;
        analyser.prepare (c);

        const auto bands = analyser.layout().numBands();
        std::vector<double> sum (bands, 0.0);
        int frames = 0;
        const auto hop = analyser.hopSize();
        const auto skip = static_cast<std::size_t> (skipSeconds * sampleRate);

        for (std::size_t i = 0; i + hop <= signal.size(); i += hop)
        {
            if (analyser.push (signal.data() + i, hop) > 0 && i >= skip)
            {
                for (std::size_t b = 0; b < bands; ++b)
                    sum[b] += std::pow (10.0, analyser.frameLevels()[b] / 10.0);
                ++frames;
            }
        }

        for (auto& s : sum)
            s = 10.0 * std::log10 (std::max (s / std::max (frames, 1), 1.0e-30));

        return sum;
    }

    std::vector<float> bandCentres (double sampleRate)
    {
        BandLayout layout;
        layout.prepare (sampleRate, analysisFft, {});
        return layout.centresHz();
    }

    std::vector<double> targetBands (double sampleRate, const TargetHandles& handles, TargetProfile profile)
    {
        BandLayout layout;
        layout.prepare (sampleRate, analysisFft, {});
        TargetCurve target;
        target.prepare (layout);
        target.setProfile (profile);
        target.setHandles (handles);
        return { target.bandsDb().begin(), target.bandsDb().end() };
    }

    std::vector<TargetCurve::Point> captureFileCurve (const Signal& reference, double sampleRate)
    {
        // As the plug-in reads a file: pieces of 65536 samples.
        constexpr std::size_t piece = 65536;
        ReferenceCapture capture;
        capture.prepare (sampleRate, 1, piece);
        for (std::size_t i = 0; i < reference.size(); i += piece)
        {
            const float* channels[] { reference.data() + i };
            capture.push (channels, 1, std::min (piece, reference.size() - i));
        }

        std::vector<TargetCurve::Point> points (TargetCurve::maxCapturedPoints);
        points.resize (capture.finish (points.data(), points.size()));
        return points;
    }

    std::vector<TargetCurve::Point> captureCurve (const Signal& reference, double sampleRate, const Signal* source)
    {
        constexpr int block = 512;
        ToneShaper shaper;
        shaper.prepare (sampleRate, block, 1);
        ToneShaperParameters p;
        p.capturing = true;
        p.sidechain = source != nullptr;
        shaper.setParameters (p);

        Signal buffer (block);
        for (std::size_t i = 0; i < reference.size(); i += block)
        {
            const auto n = std::min<std::size_t> (block, reference.size() - i);
            const float* key[] { reference.data() + i };
            if (source != nullptr)
            {
                // The source plays through; the reference arrives on the sidechain.
                std::fill (buffer.begin(), buffer.end(), 0.0f);
                if (i < source->size())
                    std::copy_n (source->begin() + static_cast<std::ptrdiff_t> (i), std::min (n, source->size() - i), buffer.begin());
            }
            else
            {
                std::copy_n (reference.begin() + static_cast<std::ptrdiff_t> (i), n, buffer.begin());
            }

            float* io[] { buffer.data() };
            shaper.process (io, 1, static_cast<int> (n), source != nullptr ? key : nullptr, source != nullptr ? 1 : 0);
        }

        p.capturing = false;
        shaper.setParameters (p);
        std::fill (buffer.begin(), buffer.end(), 0.0f);
        float* io[] { buffer.data() };
        shaper.process (io, 1, block);

        std::vector<TargetCurve::Point> points (TargetCurve::maxCapturedPoints);
        points.resize (shaper.capturedTarget (points.data(), points.size()));
        return points;
    }

    double targetError (const std::vector<double>& bandsDb, const std::vector<double>& targetDb,
                        const std::vector<float>& centresHz, const std::vector<double>* scoredFromDb)
    {
        // Which bands are essentially empty (more than 30 dB short once the level is taken
        // out), on the reference spectrum if there is one.
        const auto& reference = scoredFromDb != nullptr ? *scoredFromDb : bandsDb;
        std::vector<double> referenceDiff;
        for (std::size_t b = 0; b < reference.size(); ++b)
            if (inScoredRange (centresHz[b]))
                referenceDiff.push_back (targetDb[b] - reference[b]);
        const auto referenceOffset = median (referenceDiff);

        std::vector<double> diff;
        for (std::size_t b = 0; b < bandsDb.size(); ++b)
            if (inScoredRange (centresHz[b]))
                diff.push_back (targetDb[b] - bandsDb[b]);

        const auto offset = median (diff);
        double sum = 0.0;
        int count = 0;
        for (std::size_t i = 0; i < diff.size(); ++i)
        {
            if (referenceDiff[i] - referenceOffset > 30.0)
                continue;
            const auto dev = diff[i] - offset;
            sum += dev * dev;
            ++count;
        }

        return count > 0 ? std::sqrt (sum / count) : 0.0;
    }

    double reachableFloor (const std::vector<double>& dryDb, const std::vector<double>& targetDb,
                           const std::vector<float>& centresHz, double maxBoostDb, double maxCutDb)
    {
        // The deviations the bands would need (target minus dry, median taken out), on the
        // bands targetError() scores.
        std::vector<double> diff;
        for (std::size_t b = 0; b < dryDb.size(); ++b)
            if (inScoredRange (centresHz[b]))
                diff.push_back (targetDb[b] - dryDb[b]);
        const auto offset = median (diff);
        std::vector<double> need;
        for (const auto d : diff)
            if (d - offset <= 30.0)
                need.push_back (d - offset);

        if (need.empty())
            return 0.0;

        // Level is free, so slide the gain window (-maxCut to +maxBoost) to where it leaves
        // the least: what each band can't get is its need less the clamped gain.
        auto best = std::numeric_limits<double>::max();
        std::vector<double> left (need.size());
        for (double shift = -40.0; shift <= 40.0; shift += 0.05)
        {
            for (std::size_t i = 0; i < need.size(); ++i)
                left[i] = need[i] + shift - std::clamp (need[i] + shift, -maxCutDb, maxBoostDb);
            const auto m = median (left);
            double sum = 0.0;
            for (const auto l : left)
                sum += (l - m) * (l - m);
            best = std::min (best, std::sqrt (sum / static_cast<double> (left.size())));
        }

        return best;
    }

    std::vector<double> longTermBinPowers (const Signal& signal, double sampleRate, double skipSeconds)
    {
        SpectralAnalyser analyser;
        SpectralAnalyser::Config c;
        c.sampleRate = sampleRate;
        c.fftSize = analysisFft;
        analyser.prepare (c);

        const auto bins = analyser.layout().numBins();
        std::vector<double> sum (bins, 0.0);
        int frames = 0;
        const auto hop = analyser.hopSize();
        const auto skip = static_cast<std::size_t> (skipSeconds * sampleRate);

        for (std::size_t i = 0; i + hop <= signal.size(); i += hop)
        {
            if (analyser.push (signal.data() + i, hop) > 0 && i >= skip)
            {
                for (std::size_t k = 0; k < bins; ++k)
                    sum[k] += analyser.frameBinPowers()[k];
                ++frames;
            }
        }

        for (auto& s : sum)
            s /= std::max (frames, 1);

        return sum;
    }

    std::vector<double> bandsAfterGains (const std::vector<double>& binPowers, const std::vector<double>& gainsDb,
                                         double sampleRate)
    {
        BandLayout layout;
        layout.prepare (sampleRate, analysisFft, {});
        std::vector<float> gains (gainsDb.begin(), gainsDb.end()), binGains (layout.numBins()), powers (layout.numBins());
        std::vector<float> densities (layout.numBands());
        layout.bandGainsToBinGains (gains.data(), binGains.data());
        for (std::size_t k = 0; k < powers.size(); ++k)
            powers[k] = static_cast<float> (binPowers[k] * std::pow (10.0, binGains[k] / 10.0));
        layout.binPowersToBandDensities (powers.data(), densities.data());

        std::vector<double> out (densities.size());
        for (std::size_t b = 0; b < out.size(); ++b)
            out[b] = 10.0 * std::log10 (std::max (static_cast<double> (densities[b]), 1.0e-30));
        return out;
    }

    namespace
    {
        /** The applied curve and the band reading as sparse linear maps, worked out once by
            probing BandLayout (both are linear: bin gains in dB from band gains, band
            densities from bin powers), so the search can take exact derivatives. */
        struct CurveModel
        {
            struct Entry { std::size_t index; double weight; };
            std::vector<std::vector<Entry>> binFromBands;  // per bin: band gains it interpolates
            std::vector<std::vector<Entry>> bandFromBins;  // per band: bins it reads

            explicit CurveModel (const BandLayout& layout)
            {
                const auto bands = layout.numBands(), bins = layout.numBins();
                binFromBands.resize (bins);
                bandFromBins.resize (bands);

                std::vector<float> unit (bands, 0.0f), binGains (bins);
                for (std::size_t j = 0; j < bands; ++j)
                {
                    unit[j] = 1.0f;
                    layout.bandGainsToBinGains (unit.data(), binGains.data());
                    unit[j] = 0.0f;
                    for (std::size_t k = 0; k < bins; ++k)
                        if (binGains[k] != 0.0f)
                            binFromBands[k].push_back ({ j, binGains[k] });
                }

                std::vector<float> impulse (bins, 0.0f), densities (bands);
                for (std::size_t k = 0; k < bins; ++k)
                {
                    impulse[k] = 1.0f;
                    layout.binPowersToBandDensities (impulse.data(), densities.data());
                    impulse[k] = 0.0f;
                    for (std::size_t b = 0; b < bands; ++b)
                        if (densities[b] != 0.0f)
                            bandFromBins[b].push_back ({ k, densities[b] });
                }
            }

            /** Band readings in dB after gains, and (if jacobian isn't null) d reading / d gain,
                bands x bands, row by row. */
            void read (const std::vector<double>& powers, const std::vector<double>& gains,
                       std::vector<double>& readings, std::vector<double>* jacobian) const
            {
                const auto bands = bandFromBins.size(), bins = binFromBands.size();
                std::vector<double> after (bins);
                for (std::size_t k = 0; k < bins; ++k)
                {
                    double g = 0.0;
                    for (const auto& e : binFromBands[k])
                        g += e.weight * gains[e.index];
                    after[k] = powers[k] * std::pow (10.0, g / 10.0);
                }

                readings.assign (bands, 0.0);
                if (jacobian != nullptr)
                    jacobian->assign (bands * bands, 0.0);

                for (std::size_t b = 0; b < bands; ++b)
                {
                    double density = 0.0;
                    for (const auto& e : bandFromBins[b])
                        density += e.weight * after[e.index];
                    density = std::max (density, 1.0e-30);
                    readings[b] = 10.0 * std::log10 (density);

                    // d (10 log10 D) / d g_j = sum_k w_bk Q_k dG_k/dg_j / D: the band's power-
                    // weighted mix of how each of its bins follows each band gain.
                    if (jacobian != nullptr)
                        for (const auto& e : bandFromBins[b])
                            for (const auto& f : binFromBands[e.index])
                                (*jacobian)[b * bands + f.index] += e.weight * after[e.index] * f.weight / density;
                }
            }
        };

        /** Solves a x = y for a small dense system (Gaussian elimination, partial pivoting).
            Returns false if a is singular. */
        bool solveDense (std::vector<double> a, std::vector<double>& x, std::size_t n)
        {
            for (std::size_t c = 0; c < n; ++c)
            {
                auto pivot = c;
                for (auto r = c + 1; r < n; ++r)
                    if (std::abs (a[r * n + c]) > std::abs (a[pivot * n + c]))
                        pivot = r;
                if (std::abs (a[pivot * n + c]) < 1.0e-12)
                    return false;
                if (pivot != c)
                {
                    for (std::size_t k = 0; k < n; ++k)
                        std::swap (a[c * n + k], a[pivot * n + k]);
                    std::swap (x[c], x[pivot]);
                }
                for (auto r = c + 1; r < n; ++r)
                {
                    const auto f = a[r * n + c] / a[c * n + c];
                    for (auto k = c; k < n; ++k)
                        a[r * n + k] -= f * a[c * n + k];
                    x[r] -= f * x[c];
                }
            }
            for (auto c = n; c-- > 0;)
            {
                for (auto k = c + 1; k < n; ++k)
                    x[c] -= a[c * n + k] * x[k];
                x[c] /= a[c * n + c];
            }
            return true;
        }
    }

    double curveFloor (const std::vector<double>& dryBinPowers, const std::vector<double>& targetDb,
                       double sampleRate, double maxBoostDb, double maxCutDb)
    {
        BandLayout layout;
        layout.prepare (sampleRate, analysisFft, {});
        const CurveModel model (layout);
        const auto& centres = layout.centresHz();
        const auto bands = layout.numBands();

        std::vector<double> dryBands, readings, jacobian;
        model.read (dryBinPowers, std::vector<double> (bands, 0.0), dryBands, nullptr);
        const auto score = [&] (const std::vector<double>& gains)
        {
            model.read (dryBinPowers, gains, readings, nullptr);
            return targetError (readings, targetDb, centres, &dryBands);
        };

        // The bands targetError() scores, and those whose median sets the level.
        std::vector<std::size_t> inRange, scored;
        std::vector<double> diff;
        for (std::size_t b = 0; b < bands; ++b)
            if (inScoredRange (centres[b]))
            {
                inRange.push_back (b);
                diff.push_back (targetDb[b] - dryBands[b]);
            }
        const auto dryOffset = median (diff);
        for (std::size_t i = 0; i < inRange.size(); ++i)
            if (diff[i] - dryOffset <= 30.0)
                scored.push_back (inRange[i]);
        if (scored.empty())
            return 0.0;

        const auto clampGain = [&] (double g) { return std::clamp (g, -maxCutDb, maxBoostDb); };

        // Bounded Levenberg-Marquardt on the scored bands' deviations, the level offset (the
        // median) held for each step and every step judged by the real score.
        const auto search = [&] (std::vector<double> gains)
        {
            auto current = score (gains);
            double lambda = 1.0e-2;
            for (int iteration = 0; iteration < 400 && lambda < 1.0e8; ++iteration)
            {
                model.read (dryBinPowers, gains, readings, &jacobian);
                std::vector<double> levelDiff;
                for (const auto b : inRange)
                    levelDiff.push_back (targetDb[b] - readings[b]);
                const auto offset = median (levelDiff);

                // Gradient and Gauss-Newton matrix of the sum of squared deviations.
                std::vector<double> gradient (bands, 0.0), normal (bands * bands, 0.0);
                for (const auto b : scored)
                {
                    const auto e = readings[b] - targetDb[b] + offset;
                    const auto* row = jacobian.data() + b * bands;
                    for (std::size_t i = 0; i < bands; ++i)
                    {
                        gradient[i] += row[i] * e;
                        for (std::size_t j = 0; j < bands; ++j)
                            normal[i * bands + j] += row[i] * row[j];
                    }
                }

                // A gain at a limit and pushed past it stays put this step.
                std::vector<std::size_t> movable;
                for (std::size_t i = 0; i < bands; ++i)
                {
                    const auto atCut = gains[i] <= -maxCutDb + 1.0e-9 && gradient[i] > 0.0;
                    const auto atBoost = gains[i] >= maxBoostDb - 1.0e-9 && gradient[i] < 0.0;
                    if (! atCut && ! atBoost)
                        movable.push_back (i);
                }
                if (movable.empty())
                    break;

                const auto n = movable.size();
                std::vector<double> a (n * n), step (n);
                for (std::size_t r = 0; r < n; ++r)
                {
                    for (std::size_t c = 0; c < n; ++c)
                        a[r * n + c] = normal[movable[r] * bands + movable[c]];
                    a[r * n + r] += lambda * (normal[movable[r] * bands + movable[r]] + 1.0e-6);
                    step[r] = -gradient[movable[r]];
                }
                if (! solveDense (a, step, n))
                {
                    lambda *= 4.0;
                    continue;
                }

                auto trial = gains;
                for (std::size_t r = 0; r < n; ++r)
                    trial[movable[r]] = clampGain (trial[movable[r]] + step[r]);
                const auto trialScore = score (trial);
                if (trialScore < current - 1.0e-9)
                {
                    gains = trial;
                    lambda = std::max (lambda / 3.0, 1.0e-7);
                    current = trialScore;
                }
                else
                {
                    lambda *= 4.0;
                }
            }
            return current;
        };

        // Start where reachableFloor() would put each band (its need, the window slid to where
        // the curve scores best), and from no gains at all; keep the better.
        std::vector<double> need (bands);
        for (std::size_t b = 0; b < bands; ++b)
            need[b] = targetDb[b] - dryBands[b] - dryOffset;
        std::vector<double> start (bands), bestStart (bands, 0.0);
        auto bestStartScore = score (bestStart);
        for (double shift = -40.0; shift <= 40.0; shift += 0.5)
        {
            for (std::size_t b = 0; b < bands; ++b)
                start[b] = clampGain (need[b] + shift);
            const auto s = score (start);
            if (s < bestStartScore)
            {
                bestStartScore = s;
                bestStart = start;
            }
        }

        return std::min (search (bestStart), search (std::vector<double> (bands, 0.0)));
    }

    double thdPlusNoiseDb (const Signal& signal, double frequency, double sampleRate)
    {
        // Least squares for a cos + b sin + c: the normal equations, 3x3.
        double m[3][3] {}, v[3] {};
        const auto w = 2.0 * pi * frequency / sampleRate;
        for (std::size_t i = 0; i < signal.size(); ++i)
        {
            const double basis[3] { std::cos (w * static_cast<double> (i)), std::sin (w * static_cast<double> (i)), 1.0 };
            for (int r = 0; r < 3; ++r)
            {
                v[r] += basis[r] * signal[i];
                for (int c = 0; c < 3; ++c)
                    m[r][c] += basis[r] * basis[c];
            }
        }

        // Gaussian elimination.
        double a[3][4];
        for (int r = 0; r < 3; ++r)
        {
            for (int c = 0; c < 3; ++c)
                a[r][c] = m[r][c];
            a[r][3] = v[r];
        }
        for (int p = 0; p < 3; ++p)
            for (int r = p + 1; r < 3; ++r)
            {
                const auto f = a[r][p] / a[p][p];
                for (int c = p; c < 4; ++c)
                    a[r][c] -= f * a[p][c];
            }
        double x[3];
        for (int r = 2; r >= 0; --r)
        {
            auto s = a[r][3];
            for (int c = r + 1; c < 3; ++c)
                s -= a[r][c] * x[c];
            x[r] = s / a[r][r];
        }

        double residual = 0.0, fitted = 0.0;
        for (std::size_t i = 0; i < signal.size(); ++i)
        {
            const auto f = x[0] * std::cos (w * static_cast<double> (i)) + x[1] * std::sin (w * static_cast<double> (i));
            const auto r = signal[i] - f - x[2];
            residual += r * r;
            fitted += f * f;
        }

        return 10.0 * std::log10 (std::max (residual, 1.0e-30) / std::max (fitted, 1.0e-30));
    }

    double inharmonicDb (const Signal& signal, double frequency, double sampleRate)
    {
        constexpr std::size_t size = 65536;
        if (signal.size() < size)
            return 0.0;

        Fft fft (size);
        std::vector<float> frame (size), spectrum (size + 2);
        const auto start = signal.size() - size;
        for (std::size_t i = 0; i < size; ++i)
        {
            const auto t = 2.0 * pi * static_cast<double> (i) / static_cast<double> (size);
            const auto window = 0.35875 - 0.48829 * std::cos (t) + 0.14128 * std::cos (2.0 * t) - 0.01168 * std::cos (3.0 * t);
            frame[i] = static_cast<float> (signal[start + i] * window);
        }
        fft.forward (frame.data(), spectrum.data());

        const auto binHz = sampleRate / static_cast<double> (size);
        constexpr double guardBins = 8.0;
        double fundamental = 0.0, spurs = 0.0;

        for (std::size_t k = 1; k <= size / 2; ++k)
        {
            const auto hz = static_cast<double> (k) * binHz;
            if (hz < 20.0)
                continue;

            const auto power = static_cast<double> (spectrum[2 * k]) * spectrum[2 * k] + static_cast<double> (spectrum[2 * k + 1]) * spectrum[2 * k + 1];
            const auto harmonic = std::round (hz / frequency);
            const auto nearHarmonic = harmonic >= 1.0 && std::abs (hz - harmonic * frequency) <= guardBins * binHz;

            if (nearHarmonic && harmonic == 1.0)
                fundamental += power;
            else if (! nearHarmonic)
                spurs += power;
        }

        return 10.0 * std::log10 (std::max (spurs, 1.0e-30) / std::max (fundamental, 1.0e-30));
    }

    ImpulseFigures impulseFigures (const Signal& h, std::size_t zeroIndex, double sampleRate)
    {
        ImpulseFigures f;
        if (h.empty() || zeroIndex >= h.size())
            return f;

        const auto guard = static_cast<std::size_t> (std::ceil (1.0e-4 * sampleRate));
        double total = 0.0, before = 0.0, peak = 0.0;
        for (std::size_t i = 0; i < h.size(); ++i)
        {
            const auto e = static_cast<double> (h[i]) * h[i];
            total += e;
            if (i + guard < zeroIndex)
                before += e;
            peak = std::max (peak, static_cast<double> (std::abs (h[i])));
        }
        f.preRingEnergyDb = 10.0 * std::log10 (std::max (before, 1.0e-30) / std::max (total, 1.0e-30));

        const auto threshold = peak * 0.01;   // -40 dB
        for (std::size_t i = 0; i < zeroIndex; ++i)
            if (std::abs (h[i]) > threshold)
            {
                f.preRingMs = 1000.0 * static_cast<double> (zeroIndex - i) / sampleRate;
                break;
            }

        // Phase: the response rotated so zeroIndex sits at time zero, then the phase of each
        // bin, unwrapped from 50 Hz upwards.
        constexpr std::size_t size = 16384;
        Fft fft (size);
        std::vector<float> frame (size, 0.0f), spectrum (size + 2);
        for (std::size_t i = 0; i < h.size(); ++i)
        {
            const auto offset = static_cast<long> (i) - static_cast<long> (zeroIndex);
            if (offset >= -static_cast<long> (size / 2) && offset < static_cast<long> (size / 2))
                frame[static_cast<std::size_t> ((offset + static_cast<long> (size)) % static_cast<long> (size))] = h[i];
        }
        fft.forward (frame.data(), spectrum.data());

        // Bins more than 60 dB below the strongest have no meaningful phase; skip them.
        double strongest = 0.0;
        for (std::size_t k = 0; k <= size / 2; ++k)
            strongest = std::max (strongest, std::hypot (static_cast<double> (spectrum[2 * k]), static_cast<double> (spectrum[2 * k + 1])));

        const auto binHz = sampleRate / static_cast<double> (size);
        double previous = 0.0, unwrapped = 0.0, worst = 0.0;
        bool first = true;
        for (std::size_t k = 1; k <= size / 2; ++k)
        {
            const auto hz = static_cast<double> (k) * binHz;
            if (hz < 50.0)
                continue;
            if (hz > 15000.0)
                break;

            if (std::hypot (static_cast<double> (spectrum[2 * k]), static_cast<double> (spectrum[2 * k + 1])) < 1.0e-3 * strongest)
                continue;

            const auto phase = std::atan2 (static_cast<double> (spectrum[2 * k + 1]), static_cast<double> (spectrum[2 * k]));
            if (first)
            {
                unwrapped = phase;
                first = false;
            }
            else
            {
                auto step = phase - previous;
                while (step > pi) step -= 2.0 * pi;
                while (step < -pi) step += 2.0 * pi;
                unwrapped += step;
            }
            previous = phase;
            worst = std::max (worst, std::abs (unwrapped));
        }
        f.maxPhaseDeg = worst * 180.0 / pi;

        return f;
    }

    double residualDb (const Signal& a, const Signal& b, std::size_t skip)
    {
        const auto n = std::min (a.size(), b.size());
        double diff = 0.0, ref = 0.0;
        for (auto i = skip; i < n; ++i)
        {
            const auto d = static_cast<double> (a[i]) - b[i];
            diff += d * d;
            ref += static_cast<double> (b[i]) * b[i];
        }
        return 10.0 * std::log10 (std::max (diff, 1.0e-30) / std::max (ref, 1.0e-30));
    }

    namespace corpus
    {
        Signal vocal (double rate, double seconds) { return testing::programme::vocal (rate, seconds); }
        Signal drums (double rate, double seconds) { return testing::programme::drums (rate, seconds); }
        Signal bass (double rate, double seconds) { return testing::programme::bass (rate, seconds); }
        Signal mix (double rate, double seconds) { return testing::programme::mix (rate, seconds); }

        Signal pinkNoise (double rate, double seconds, float rms, unsigned seed)
        {
            auto s = testing::pinkNoise (static_cast<std::size_t> (rate * seconds), seed);
            const auto r = rmsOf (s);
            return scaled (std::move (s), r > 0.0 ? static_cast<float> (rms / r) : 0.0f);
        }

        Signal bumpedNoise (double rate, double seconds, float rms, unsigned seed)
        {
            auto s = testing::pinkNoise (static_cast<std::size_t> (rate * seconds), seed);
            Biquad bump;
            bump.setCoefficients (Biquad::peak (rate, 1000.0, 1.0, 6.0));
            for (auto& x : s)
                x = bump.process (x);
            const auto r = rmsOf (s);
            return scaled (std::move (s), r > 0.0 ? static_cast<float> (rms / r) : 0.0f);
        }

        Signal noiseAndKick (double rate, double seconds)
        {
            auto s = pinkNoise (rate, seconds, 0.05f, 11);
            const auto beat = static_cast<std::size_t> (rate * 0.5);
            for (std::size_t i = 0; i < s.size(); ++i)
            {
                const auto t = static_cast<double> (i % beat) / rate;
                s[i] += static_cast<float> (0.7 * std::sin (2.0 * pi * 60.0 * t) * std::exp (-t / 0.12));
            }
            return s;
        }

        Signal balanceSwitches (double rate, double sectionSeconds, int sections, bool drums, double drumOffsetSeconds)
        {
            const auto sectionLength = static_cast<std::size_t> (std::llround (std::max (0.0, rate * sectionSeconds)));
            const auto length = sectionLength * static_cast<std::size_t> (std::max (sections, 1));
            const auto offset = drums ? static_cast<std::size_t> (std::llround (std::max (0.0, rate * drumOffsetSeconds))) : std::size_t { 0 };
            auto noise = drums ? corpus::drums (rate, static_cast<double> (length + offset) / rate) : testing::pinkNoise (length, 13);
            noise.erase (noise.begin(), noise.begin() + static_cast<std::ptrdiff_t> (std::min (offset, noise.size())));
            noise.resize (length, 0.0f);

            // The same noise through two opposite tilts, each set to the same RMS, so switching
            // between them changes the balance and nothing else.
            const auto tilted = [&] (double lowDb, double highDb)
            {
                Biquad low, high;
                low.setCoefficients (Biquad::lowShelf (rate, 250.0, lowDb));
                high.setCoefficients (Biquad::highShelf (rate, 4000.0, highDb));
                auto s = noise;
                for (auto& x : s)
                    x = high.process (low.process (x));
                const auto r = rmsOf (s);
                return scaled (std::move (s), r > 0.0 ? static_cast<float> (0.05 / r) : 0.0f);
            };

            const auto dark = tilted (4.0, -4.0);
            const auto bright = tilted (-4.0, 4.0);
            const auto fade = std::max<std::size_t> (1, static_cast<std::size_t> (rate * 0.01));

            Signal s (length);
            for (std::size_t i = 0; i < length; ++i)
            {
                // How bright: 0 in dark sections, 1 in bright ones, a raised cosine across each
                // change (centred on it).
                const auto section = i / sectionLength;
                const auto into = i % sectionLength;
                auto brightness = section % 2 == 1 ? 1.0 : 0.0;

                if (section > 0 && into < fade / 2)
                {
                    const auto t = 0.5 + static_cast<double> (into) / static_cast<double> (fade);
                    const auto w = 0.5 - 0.5 * std::cos (pi * t);
                    brightness = section % 2 == 1 ? w : 1.0 - w;
                }
                else if (section + 1 < static_cast<std::size_t> (sections) && sectionLength - into <= fade / 2)
                {
                    const auto t = 0.5 - static_cast<double> (sectionLength - into) / static_cast<double> (fade);
                    const auto w = 0.5 - 0.5 * std::cos (pi * t);
                    brightness = section % 2 == 1 ? 1.0 - w : w;
                }

                s[i] = static_cast<float> ((1.0 - brightness) * dark[i] + brightness * bright[i]);
            }
            return s;
        }
    } // namespace corpus

    Signal readWavMono (const std::string& path, double& sampleRate)
    {
        std::ifstream file (path, std::ios::binary);
        if (! file)
            return {};

        const std::vector<unsigned char> bytes ((std::istreambuf_iterator<char> (file)), std::istreambuf_iterator<char>());
        const auto u16 = [&] (std::size_t at) { return static_cast<std::uint32_t> (bytes[at] | (bytes[at + 1] << 8)); };
        const auto u32 = [&] (std::size_t at) { return u16 (at) | (u16 (at + 2) << 16); };

        if (bytes.size() < 12 || std::memcmp (bytes.data(), "RIFF", 4) != 0 || std::memcmp (bytes.data() + 8, "WAVE", 4) != 0)
            return {};

        std::uint32_t format = 0, channels = 0, bits = 0;
        for (std::size_t at = 12; at + 8 <= bytes.size();)
        {
            const auto chunkSize = static_cast<std::size_t> (u32 (at + 4));
            const auto body = at + 8;
            if (body + chunkSize > bytes.size())
                return {};

            if (std::memcmp (bytes.data() + at, "fmt ", 4) == 0 && chunkSize >= 16)
            {
                format = u16 (body);
                channels = u16 (body + 2);
                sampleRate = static_cast<double> (u32 (body + 4));
                bits = u16 (body + 14);
                if (format == 0xFFFE && chunkSize >= 26) // WAVE_FORMAT_EXTENSIBLE: the subformat's first two bytes
                    format = u16 (body + 24);
            }
            else if (std::memcmp (bytes.data() + at, "data", 4) == 0)
            {
                const bool pcm16 = format == 1 && bits == 16, float32 = format == 3 && bits == 32;
                if (channels == 0 || ! (pcm16 || float32))
                    return {};

                const auto frameBytes = static_cast<std::size_t> (channels) * bits / 8;
                Signal out (chunkSize / frameBytes, 0.0f);
                for (std::size_t i = 0; i < out.size(); ++i)
                {
                    double sum = 0.0;
                    for (std::size_t c = 0; c < channels; ++c)
                    {
                        const auto p = body + i * frameBytes + c * bits / 8;
                        if (pcm16)
                            sum += static_cast<std::int16_t> (u16 (p)) / 32768.0;
                        else
                        {
                            const auto word = u32 (p);
                            float f;
                            std::memcpy (&f, &word, sizeof f);
                            sum += f;
                        }
                    }
                    out[i] = static_cast<float> (sum / channels);
                }
                return out;
            }

            at = body + chunkSize + (chunkSize & 1);
        }
        return {};
    }

    bool writeWavMono (const std::string& path, const Signal& signal, double sampleRate)
    {
        std::ofstream file (path, std::ios::binary);
        if (! file)
            return false;

        const auto put16 = [&] (std::uint32_t v) { const unsigned char b[2] { static_cast<unsigned char> (v), static_cast<unsigned char> (v >> 8) }; file.write (reinterpret_cast<const char*> (b), 2); };
        const auto put32 = [&] (std::uint32_t v) { put16 (v & 0xFFFF); put16 (v >> 16); };

        const auto dataBytes = static_cast<std::uint32_t> (signal.size() * sizeof (float));
        const auto rate = static_cast<std::uint32_t> (std::lround (sampleRate));
        file.write ("RIFF", 4);
        put32 (36 + dataBytes);
        file.write ("WAVEfmt ", 8);
        put32 (16);
        put16 (3);                  // IEEE float
        put16 (1);                  // mono
        put32 (rate);
        put32 (rate * 4);
        put16 (4);
        put16 (32);
        file.write ("data", 4);
        put32 (dataBytes);
        for (const auto s : signal)
        {
            std::uint32_t word;
            std::memcpy (&word, &s, sizeof word);
            put32 (word);
        }
        return static_cast<bool> (file);
    }

    std::string realCorpusDirectory()
    {
        return UNFURL_REAL_CORPUS_DIR;
    }

    GainRange gainRange (const Signal& input, double sampleRate, const ToneShaperParameters& parameters, double edgeDb,
                         double countFromSeconds, int blockSize)
    {
        GainRange r;
        auto highest = -std::numeric_limits<double>::infinity();
        auto lowest = std::numeric_limits<double>::infinity();
        std::size_t beyond = 0;
        const auto countFrom = static_cast<std::size_t> (std::max (0.0, countFromSeconds) * sampleRate);
        const auto block = static_cast<std::size_t> (blockSize);

        // What publishDisplay() sends as gainDb (a new frame's gains, when a block ends one):
        // reading after every block weighs each frame by how long the display shows it. The
        // share counts the blocks wholly between countFrom and the input's end.
        render ({ input }, sampleRate, parameters, blockSize, true, [&] (const ToneShaper& shaper)
        {
            const auto start = r.blocks * block;
            const auto counted = start >= countFrom && start + block <= input.size();
            bool off = false;
            for (const auto g : shaper.activePath().core (0).bandGainsDb())
            {
                highest = std::max (highest, static_cast<double> (g));
                lowest = std::min (lowest, static_cast<double> (g));
                off = off || std::abs (static_cast<double> (g)) > edgeDb;
            }
            beyond += off && counted ? 1 : 0;
            r.countedBlocks += counted ? 1 : 0;
            ++r.blocks;
        });

        if (r.blocks > 0)
        {
            r.peakBoostDb = highest;
            r.peakCutDb = lowest;
        }
        if (r.countedBlocks > 0)
            r.offPanelShare = static_cast<double> (beyond) / static_cast<double> (r.countedBlocks);
        return r;
    }

    std::vector<double> settledBandGains (const Signal& input, double sampleRate, const ToneShaperParameters& parameters,
                                          double seconds, int blockSize)
    {
        std::vector<double> sum;
        std::size_t blocks = 0, counted = 0;
        const auto block = static_cast<std::size_t> (blockSize);
        const auto window = static_cast<std::size_t> (std::max (0.0, seconds) * sampleRate);
        const auto from = input.size() > window ? input.size() - window : 0;

        // Raw time (no latency appended): the gains after a block are what the analysis made of
        // the input up to its end.
        render ({ input }, sampleRate, parameters, blockSize, false, [&] (const ToneShaper& shaper)
        {
            const auto end = std::min ((++blocks) * block, input.size());
            if (end <= from)
                return;

            const auto& gains = shaper.activePath().core (0).bandGainsDb();
            sum.resize (gains.size(), 0.0);
            for (std::size_t b = 0; b < gains.size(); ++b)
                sum[b] += static_cast<double> (gains[b]);
            ++counted;
        });

        for (auto& s : sum)
            s /= static_cast<double> (std::max<std::size_t> (counted, 1));
        return sum;
    }

    std::vector<double> gainLineTones()
    {
        std::vector<double> hz;
        for (auto f = 21.0; f < 400.0; f += 3.0)
            hz.push_back (f);
        for (auto f = 400.0; f <= 20000.0; f *= std::pow (2.0, 1.0 / 6.0))
            hz.push_back (f);

        // And every band centre, where the display's line is the band's own value (the first
        // is the axis's 20 Hz).
        for (const auto c : bandCentres (48000.0))
            hz.push_back (static_cast<double> (c));
        std::sort (hz.begin(), hz.end());
        return hz;
    }

    GainLine gainLineAgainstHeard (const ToneShaperParameters& parameters, const std::vector<double>& toneHz, double settleSeconds,
                                   double turnSeconds)
    {
        constexpr double rate = 48000.0;
        constexpr std::size_t period = 512;     // Normal's hop at 48 kHz (2048-point frames)
        constexpr double fitSeconds = 0.25, shortestFitSeconds = 0.1;
        constexpr double toneAmplitude = 0.1;
        constexpr int blockSize = 256;

        // The frames that make an output sample (latency removed) reach at most the latency, the
        // FFT size, either side of it: each tone is read only where no frame carrying another
        // tone, or this one's onset or end, reaches. Low latency's filters have no such bound
        // (they ring on after a tone for as long as their responses last), and without the key
        // the gains would follow the tones rather than hold.
        if (! parameters.sidechain || parameters.quality == Quality::lowLatency)
            throw std::invalid_argument ("gainLineAgainstHeard() needs the sidechain on and Normal or High");

        const auto latency = static_cast<std::size_t> (std::max (0, ToneShaper::latencyFor (parameters.quality, rate)));
        const auto shortest = static_cast<std::size_t> (shortestFitSeconds * rate);
        if (! std::isfinite (settleSeconds) || ! std::isfinite (turnSeconds) || turnSeconds <= 0.0
            || static_cast<std::size_t> (turnSeconds * rate) < 2 * latency + shortest)
            throw std::invalid_argument ("gainLineAgainstHeard() needs finite times and turns that leave 0.1 s clear of the tones either side");

        const auto settle = static_cast<std::size_t> (std::max (0.0, settleSeconds) * rate);
        const auto turn = static_cast<std::size_t> (turnSeconds * rate);
        const auto fit = static_cast<std::size_t> (fitSeconds * rate);
        const auto length = settle + turn * toneHz.size();

        // The key: lines every 93.75 Hz to 20 kHz, falling 3 dB an octave, at the golden angle to
        // one another in phase (so they never line up), one period repeated exactly: every
        // analysis frame hears the same.
        std::vector<double> cycle (period, 0.0);
        for (std::size_t h = 1; static_cast<double> (h) * rate / period < 20000.0; ++h)
        {
            const auto f = static_cast<double> (h) * rate / period;
            const auto amplitude = 0.05 / std::sqrt (f / 100.0);
            const auto phase = 2.399963229728653 * static_cast<double> (h);
            for (std::size_t i = 0; i < period; ++i)
                cycle[i] += amplitude * std::cos (2.0 * pi * f * static_cast<double> (i) / rate + phase);
        }
        Channels key (1, Signal (length, 0.0f));
        for (std::size_t i = 0; i < length; ++i)
            key[0][i] = static_cast<float> (cycle[i % period]);

        // The audio: silence while the gains settle, then each tone in turn.
        Signal audio (length, 0.0f);
        for (std::size_t t = 0; t < toneHz.size(); ++t)
            for (std::size_t i = 0; i < turn; ++i)
            {
                const auto n = settle + t * turn + i;
                audio[n] = static_cast<float> (toneAmplitude * std::cos (2.0 * pi * toneHz[t] * static_cast<double> (n) / rate));
            }

        std::vector<std::vector<float>> gains;
        BandLayout layout;
        const auto heard = render ({ audio }, rate, parameters, blockSize, true, [&] (const ToneShaper& shaper)
        {
            const auto& core = shaper.activePath().core (0);
            if (gains.empty())
                layout = core.layout();
            gains.push_back (core.bandGainsDb());
        }, {}, &key)[0];

        const auto bands = layout.numBands();
        GainLine result;
        result.bandGainsDb.assign (bands, 0.0);
        if (bands < 2 || gains.empty())
            return result;

        const auto& centres = layout.centresHz();
        const auto straight = [&] (const std::vector<float>& g, double hz)
        {
            if (hz <= centres.front())
                return static_cast<double> (g.front());
            if (hz >= centres.back())
                return static_cast<double> (g.back());
            const auto upper = static_cast<std::size_t> (std::upper_bound (centres.begin(), centres.end(), static_cast<float> (hz)) - centres.begin());
            const auto lower = upper - 1;
            const auto u = std::log (hz / centres[lower]) / std::log (static_cast<double> (centres[upper]) / centres[lower]);
            return static_cast<double> (g[lower]) + u * static_cast<double> (g[upper] - g[lower]);
        };

        for (std::size_t t = 0; t < toneHz.size(); ++t)
        {
            const auto hz = toneHz[t];

            // The last 0.25 s of the turn clear of the tones either side, in the music's time:
            // ending the latency before the turn does (a Normal or High frame spreads each
            // sample over the whole frame, Clean's filter a quarter of it either side, so a
            // fit up to the turn's end would hear the next tone's onset and this one's end)
            // and starting no sooner than the latency after it began. The turn leaves at least
            // 0.1 s between (checked above).
            const auto start = settle + t * turn;
            const auto to = start + turn - latency;
            const auto from = std::max (start + latency, to > fit ? to - fit : std::size_t { 0 });

            // The tone's component: least squares on cos and sin over the window.
            double cc = 0.0, ss = 0.0, cs = 0.0, yc = 0.0, ys = 0.0;
            for (auto n = from; n < to; ++n)
            {
                const auto w = 2.0 * pi * hz * static_cast<double> (n) / rate;
                const auto c = std::cos (w), s = std::sin (w), y = static_cast<double> (heard[n]);
                cc += c * c;
                ss += s * s;
                cs += c * s;
                yc += y * c;
                ys += y * s;
            }
            const auto det = cc * ss - cs * cs;
            const auto a = (yc * ss - ys * cs) / det, b = (ys * cc - yc * cs) / det;

            // The band gains over the same stretch: the gains applied to output sample n (latency
            // removed) were made by raw time n + latency, so the blocks ending in the stretch
            // moved on by the latency. For the last tone that is still within the key (the render
            // adds the latency's worth of silence after it, which the analysis would hear).
            std::vector<float> mean (bands, 0.0f);
            std::size_t count = 0;
            for (std::size_t k = 0; k < gains.size(); ++k)
            {
                const auto end = (k + 1) * static_cast<std::size_t> (blockSize);
                if (end > from + latency && end <= to + latency)
                {
                    for (std::size_t g = 0; g < bands; ++g)
                        mean[g] += gains[k][g];
                    ++count;
                }
            }
            for (auto& m : mean)
                m /= static_cast<float> (std::max<std::size_t> (count, 1));
            for (std::size_t g = 0; g < bands; ++g)
                result.bandGainsDb[g] += static_cast<double> (mean[g]) / static_cast<double> (toneHz.size());

            result.tones.push_back ({ hz, 20.0 * std::log10 (std::max (std::hypot (a, b), 1.0e-12) / toneAmplitude),
                                      static_cast<double> (layout.interpolate (mean.data(), static_cast<float> (hz))), straight (mean, hz) });
        }

        for (std::size_t g = 0; g + 1 < bands; ++g)
            result.largestStepDb = std::max (result.largestStepDb, std::abs (result.bandGainsDb[g + 1] - result.bandGainsDb[g]));
        return result;
    }

    std::vector<RenderSetting> renderSettings()
    {
        std::vector<RenderSetting> settings;
        settings.push_back ({ "default", "the defaults (Amount 50%, Medium, Normal), as earlier betas and old sessions play", defaults() });
        settings.push_back ({ "newinstance", "a new instance's settings (Steady, the long-term options, Clean), Amount 50%", newInstance (0.5f) });
        settings.push_back ({ "newinstance100", "a new instance's settings at Amount 100%", newInstance (1.0f) });

        auto fast = defaults();
        fast.speed = Speed::fast;
        settings.push_back ({ "fast", "the defaults with Speed Fast", fast });

        // Fast as a new instance plays it, and with Steady alone, to tell whether Fast's
        // score comes from its own times or from the level offset Steady holds still.
        auto fastNew = newInstance (0.5f);
        fastNew.speed = Speed::fast;
        settings.push_back ({ "fastnewinstance", "a new instance's settings with Speed Fast", fastNew });

        // Fast nudged slower with Speed fine at -33% (its times x1.41: 85 ms attack, 255 ms
        // release, still a third of Medium's), the existing control for a gentler Fast.
        auto fastFine = fastNew;
        fastFine.speedFine = -1.0f / 3.0f;
        settings.push_back ({ "fastfine", "a new instance's settings with Speed Fast and Fine -33%", fastFine });

        auto fastSteady = fast;
        fastSteady.steadyLevel = true;
        settings.push_back ({ "faststeady", "the defaults with Speed Fast and Steady", fastSteady });

        settings.push_back ({ "lowlat", "the defaults in Low latency", defaults (Quality::lowLatency) });
        settings.push_back ({ "high", "the defaults in High", defaults (Quality::high) });

        auto minimum = defaults();
        minimum.phase = Phase::minimum;
        settings.push_back ({ "minphase", "the defaults with Phase Minimum", minimum });

        auto squash = defaults();
        squash.squashDb = 6.0f;
        settings.push_back ({ "squash6", "the defaults with Squash 6 dB", squash });

        auto steady = defaults();
        steady.steadyLevel = true;
        settings.push_back ({ "steady", "the defaults with Steady", steady });

        // A new instance's options one group at a time, to tell which one a score comes from.
        auto longTerm = defaults();
        longTerm.longTermMatch = longTerm.fullReach = longTerm.preciseMatch = longTerm.bandFit = true;
        settings.push_back ({ "longterm", "the defaults with Long-term match, Full reach, Precise and Band fit", longTerm });

        auto clean = defaults();
        clean.clean = true;
        settings.push_back ({ "clean", "the defaults with Clean", clean });
        return settings;
    }

    int renderPairs (const std::string& directory, bool quick)
    {
        const double rate = 48000.0;
        const double seconds = quick ? 6.0 : 12.0;

        // Each source is rendered for twice the length written; only the second half is
        // written, dry and processed alike, so slow trims have settled and both line up.
        struct Source { std::string id; Signal twice; };
        std::vector<Source> sources;

        const std::pair<const char*, const char*> reals[] { { "real_vocal", "real_vocal.wav" }, { "real_drums", "real_drums.wav" },
                                                            { "real_bass", "real_bass.wav" }, { "real_mix", "real_mix.wav" } };
        for (const auto& [id, file] : reals)
        {
            double fileRate = 0.0;
            const auto excerpt = readWavMono (realCorpusDirectory() + "/" + file, fileRate);
            if (excerpt.empty() || fileRate != rate)
                continue;
            Signal looped (excerpt);
            looped.insert (looped.end(), excerpt.begin(), excerpt.end());
            sources.push_back ({ id, std::move (looped) });
        }

        sources.push_back ({ "vocal", corpus::vocal (rate, 2.0 * seconds) });
        sources.push_back ({ "drums", corpus::drums (rate, 2.0 * seconds) });
        sources.push_back ({ "bass", corpus::bass (rate, 2.0 * seconds) });
        sources.push_back ({ "mix", corpus::mix (rate, 2.0 * seconds) });

        int written = 0;
        const auto secondHalf = [] (const Signal& s) { return Signal (s.begin() + static_cast<std::ptrdiff_t> (s.size() / 2), s.end()); };
        const auto write = [&] (const std::string& name, const Signal& s)
        {
            if (! writeWavMono (directory + "/" + name, s, rate))
                return false;
            ++written;
            return true;
        };

        for (const auto& source : sources)
        {
            if (! write (source.id + ".dry.wav", secondHalf (source.twice)))
                return -1;
            for (const auto& setting : renderSettings())
                if (! write (source.id + "." + setting.id + ".wav", secondHalf (render ({ source.twice }, rate, setting.parameters)[0])))
                    return -1;
        }
        return written;
    }

    namespace
    {
        // One render of responsiveness(), the drums started drumOffsetSeconds in.
        Responsiveness responsivenessOnce (const ToneShaperParameters& parameters, double sampleRate, double sectionSeconds, int sections,
                                           bool drums, double drumOffsetSeconds, double smoothSeconds)
        {
            constexpr std::size_t blockSize = 256;
            const auto blocksPerSecond = static_cast<std::size_t> (sampleRate / blockSize);

            // Every section is a whole number of blocks, so each change falls on a block boundary.
            // The synthetic drums repeat every second (kick, then snare); on them each section is a
            // further 1/(sections - 1) of a second longer, so the changes fall at evenly spread
            // points of that pattern rather than all on the kick.
            auto blocksPerSection = static_cast<std::size_t> (std::llround (std::max (0.0, sectionSeconds * sampleRate / blockSize)));
            if (drums && sections > 1)
                blocksPerSection += static_cast<std::size_t> (std::llround (sampleRate / blockSize / (sections - 1)));
            const auto sectionLength = static_cast<double> (blocksPerSection * blockSize) / sampleRate;

            const auto material = corpus::balanceSwitches (sampleRate, sectionLength, sections, drums, drumOffsetSeconds);

            std::vector<std::vector<float>> history;
            std::vector<float> hz;
            render ({ material }, sampleRate, parameters, blockSize, true, [&] (const ToneShaper& s)
            {
                const auto& core = s.activePath().core();
                hz = core.layout().centresHz();
                history.emplace_back (core.bandGainsDb().begin(), core.bandGainsDb().end());
            });

            // Each block's mean gain over the scored bands (taken out for the shape figures).
            std::vector<double> blockMean (history.size(), 0.0);
            for (std::size_t i = 0; i < history.size(); ++i)
            {
                int n = 0;
                for (std::size_t b = 0; b < hz.size(); ++b)
                    if (inScoredRange (hz[b]))
                    {
                        blockMean[i] += history[i][b];
                        ++n;
                    }
                blockMean[i] /= std::max (n, 1);
            }

            // What each change is measured against: the gains once settled, at the end of the section
            // after it. On noise, each band's mean over the section's last second. The drums move the
            // gains with the beat as well, the same way every time round, so there it is each band's
            // mean at the same point of the pattern over the section's last four seconds (binned by
            // block over two seconds, a whole number of blocks at 48 kHz): the beat's own movement then
            // cancels instead of counting as part of the change.
            const auto cycle = 2.0 * sampleRate;   // samples
            const auto bins = drums ? static_cast<std::size_t> (std::ceil (cycle / blockSize)) : std::size_t { 1 };
            const auto binOf = [&] (std::size_t i)
            {
                if (! drums)
                    return std::size_t { 0 };
                return std::min (bins - 1, static_cast<std::size_t> (std::fmod (static_cast<double> (i * blockSize), cycle) / blockSize));
            };
            const auto window = drums ? static_cast<std::size_t> (2.0 * cycle / blockSize) : blocksPerSecond;

            Responsiveness result;
            std::vector<double> reference (bins);
            std::vector<int> counts (bins);

            for (const auto shapeOnly : { false, true })
            {
                const auto gain = [&] (std::size_t i, std::size_t b) { return history[i][b] - (shapeOnly ? blockMean[i] : 0.0); };

                std::vector<double> remaining (blocksPerSection, 0.0);
                double norm = 0.0;
                int changes = 0, scoredBands = 0;

                for (int k = 1; k < sections; ++k)
                {
                    const auto start = static_cast<std::size_t> (k) * blocksPerSection;
                    const auto end = start + blocksPerSection;
                    if (end > history.size() || blocksPerSection < window)
                        break;

                    scoredBands = 0;
                    for (std::size_t b = 0; b < hz.size(); ++b)
                    {
                        if (! inScoredRange (hz[b]))
                            continue;

                        double before = 0.0, after = 0.0;
                        std::fill (reference.begin(), reference.end(), 0.0);
                        std::fill (counts.begin(), counts.end(), 0);
                        for (std::size_t i = 0; i < window; ++i)
                        {
                            before += gain (start - 1 - i, b) / static_cast<double> (window);
                            after += gain (end - 1 - i, b) / static_cast<double> (window);
                            reference[binOf (end - 1 - i)] += gain (end - 1 - i, b);
                            ++counts[binOf (end - 1 - i)];
                        }
                        for (std::size_t n = 0; n < bins; ++n)
                            reference[n] = counts[n] > 0 ? reference[n] / counts[n] : after;

                        const auto change = before - after;
                        norm += change * change;
                        ++scoredBands;

                        for (std::size_t j = 0; j < blocksPerSection; ++j)
                            remaining[j] += (gain (start + j, b) - (drums ? reference[binOf (start + j)] : after)) * change;
                    }
                    ++changes;
                }

                auto& times = shapeOnly ? result.shape : result.gains;
                times.t50 = times.t90 = sectionLength;
                bool found50 = false, found90 = false;

                // t90 from r averaged over the smoothing window around each block (cut at the
                // section's ends), t50 from r itself.
                const auto half = static_cast<std::size_t> (std::llround (std::max (0.0, smoothSeconds) * sampleRate / blockSize)) / 2;
                std::vector<double> sums (blocksPerSection + 1, 0.0);
                for (std::size_t j = 0; j < blocksPerSection; ++j)
                    sums[j + 1] = sums[j] + remaining[j];

                for (std::size_t j = 0; norm > 0.0 && j < blocksPerSection; ++j)
                {
                    const auto r = remaining[j] / norm;
                    const auto from = j >= half ? j - half : 0;
                    const auto to = std::min (blocksPerSection, j + half + 1);
                    const auto settling = half == 0 ? r : (sums[to] - sums[from]) / static_cast<double> (to - from) / norm;
                    const auto t = static_cast<double> (j + 1) * blockSize / sampleRate;
                    if (! found50 && r <= 0.5) { times.t50 = t; found50 = true; }
                    if (! found90 && settling <= 0.1) { times.t90 = t; found90 = true; }
                }

                times.changeDb = changes > 0 && scoredBands > 0 ? std::sqrt (norm / (changes * scoredBands)) : 0.0;
            }

            return result;
        }
    } // namespace

    Responsiveness responsiveness (const ToneShaperParameters& parameters, double sampleRate, double sectionSeconds, int sections, bool drums,
                                   int drumPhases, double smoothSeconds, double drumOffsetSeconds)
    {
        // Render k starts the drums a further k (10 + 1/phases) s in: each render meets the
        // changes at a different point of the one-second bar, and with different drum noise
        // after them (a shift of a fraction of a second would leave most of it the same).
        const auto phases = drums ? std::max (drumPhases, 1) : 1;
        std::vector<Responsiveness> runs;
        for (int k = 0; k < phases; ++k)
            runs.push_back (responsivenessOnce (parameters, sampleRate, sectionSeconds, sections, drums,
                                                drumOffsetSeconds + static_cast<double> (k) * (10.0 + 1.0 / phases), smoothSeconds));
        if (runs.size() == 1)
            return runs.front();

        // Each figure the median over the renders.
        const auto median = [&] (auto figure)
        {
            std::vector<double> values;
            for (const auto& run : runs)
                values.push_back (figure (run));
            std::sort (values.begin(), values.end());
            const auto n = values.size();
            return n % 2 == 1 ? values[n / 2] : 0.5 * (values[n / 2 - 1] + values[n / 2]);
        };

        Responsiveness result;
        for (const auto shapeOnly : { false, true })
        {
            const auto of = [shapeOnly] (const Responsiveness& run) -> const ResponseTimes& { return shapeOnly ? run.shape : run.gains; };
            auto& times = shapeOnly ? result.shape : result.gains;
            times.t50 = median ([&] (const Responsiveness& run) { return of (run).t50; });
            times.t90 = median ([&] (const Responsiveness& run) { return of (run).t90; });
            times.changeDb = median ([&] (const Responsiveness& run) { return of (run).changeDb; });
        }
        return result;
    }

    namespace
    {
        /** The EQ a click at tau got (heardGains()): the output from half before it to half
            after (latency taken out) through a 2 * half-point FFT, its bin powers read as the
            analysis reads a band, against a flat response, in dB per band. */
        class ClickReader
        {
        public:
            ClickReader (double sampleRate, std::size_t halfSize)
                : half (halfSize), size (2 * halfSize), fft (size), frame (size), spectrum (size + 2), powers (size / 2 + 1, 1.0f)
            {
                layout.prepare (sampleRate, size, {});
                flat.resize (layout.numBands());
                densities.resize (layout.numBands());
                layout.binPowersToBandDensities (powers.data(), flat.data());
            }

            void read (const Signal& out, std::size_t tau, std::vector<float>& g)
            {
                std::copy_n (out.begin() + static_cast<std::ptrdiff_t> (tau - half), size, frame.begin());
                fft.forward (frame.data(), spectrum.data());
                for (std::size_t k = 0; k < powers.size(); ++k)
                    powers[k] = spectrum[2 * k] * spectrum[2 * k] + spectrum[2 * k + 1] * spectrum[2 * k + 1];
                layout.binPowersToBandDensities (powers.data(), densities.data());

                g.resize (densities.size());
                for (std::size_t b = 0; b < g.size(); ++b)
                    g[b] = static_cast<float> (10.0 * std::log10 (std::max (static_cast<double> (densities[b]), 1.0e-30)
                                                                  / static_cast<double> (flat[b])));
            }

        private:
            std::size_t half, size;
            BandLayout layout;
            Fft fft;
            std::vector<float> frame, spectrum, powers, flat, densities;
        };
    } // namespace

    std::vector<std::vector<float>> heardGains (const ToneShaperParameters& parameters, double sampleRate, const Signal& key,
                                                std::size_t step)
    {
        // The analysis hears the key alone; the clicks on the input only show what it does. The
        // click reads the EQ only while the path from input to output is linear for given gains.
        if (parameters.colour > 0.0f || parameters.autoGain || parameters.delta || parameters.mix < 1.0f)
            throw std::invalid_argument ("heardGains: Colour, auto-gain, Delta and a Mix below 100% would make the clicks read more than the EQ");

        auto p = parameters;
        p.sidechain = true;

        const auto half = ToneShaper::fftSizeFor (Quality::high, sampleRate);
        const auto size = 2 * half;
        if (step == 0 || size % step != 0)
            throw std::invalid_argument ("heardGains: the step must divide twice High's FFT size");

        std::vector<std::size_t> grid;
        for (auto tau = half; tau + half <= key.size(); tau += step)
            grid.push_back (tau);

        // A click's response reaches at most H either side of it in the spectral paths (High's
        // frame), and Low latency's filters ring down long before, so one every 2H samples keeps
        // each read on its own.
        ClickReader reader (sampleRate, half);
        const Channels keyChannels { key };
        const auto trains = size / step;
        std::vector<std::vector<float>> gains (grid.size());

        for (std::size_t o = 0; o < trains && o < grid.size(); ++o)
        {
            Signal clicks (key.size(), 0.0f);
            for (auto m = o; m < grid.size(); m += trains)
                clicks[grid[m]] = 1.0f;

            const auto out = render ({ clicks }, sampleRate, p, 256, true, {}, {}, &keyChannels)[0];

            for (auto m = o; m < grid.size(); m += trains)
                reader.read (out, grid[m], gains[m]);
        }

        return gains;
    }

    HeardResponsiveness heardResponsiveness (const ToneShaperParameters& parameters, double sampleRate, double sectionSeconds,
                                             int sections, std::size_t step)
    {
        // The sections responsiveness() renders on noise: rounded to whole 256-sample blocks, so
        // the lead compares the two on the same material.
        constexpr std::size_t blockSize = 256;
        const auto blocksPerSection = static_cast<std::size_t> (std::llround (std::max (0.0, sectionSeconds * sampleRate / blockSize)));
        const auto sectionLength = blocksPerSection * blockSize;   // samples
        const auto sectionTime = static_cast<double> (sectionLength) / sampleRate;
        const auto half = ToneShaper::fftSizeFor (Quality::high, sampleRate);

        // Checked before anything is rendered.
        if (step == 0 || sectionLength == 0 || sectionLength % step != 0 || half % step != 0)
            throw std::invalid_argument ("heardResponsiveness: the section's length must be a multiple of the step (once rounded to whole "
                                         "256-sample blocks, as responsiveness() rounds it), and High's FFT size a multiple of the step");

        // Grid point m is at sample half + m * step, while one fits with half to spare in the key
        // (as heardGains() lays them out), so a change (a multiple of the step, as is half) falls
        // on one. Change k is scored on the points from it to 0.1 s ahead of the next change,
        // against each band's mean over the points from 1.1 s to 0.1 s ahead of it (before) and
        // of the next change (after).
        const auto margin = static_cast<std::size_t> (std::lround (0.1 * sampleRate));
        const auto span = static_cast<std::size_t> (std::lround (1.1 * sampleRate));
        const auto scored = (sectionLength - std::min (margin, sectionLength) + step - 1) / step;  // points from a change to 0.1 s ahead of the next
        const auto keyLength = sectionLength * static_cast<std::size_t> (std::max (sections, 1));   // as balanceSwitches() has it
        const auto points = keyLength >= 2 * half ? (keyLength - 2 * half) / step + 1 : 0;

        // The points [first, end) from 1.1 s to 0.1 s ahead of a change; none where the grid
        // doesn't hold them all.
        using Range = std::pair<std::size_t, std::size_t>;
        const auto ahead = [&] (std::size_t change)
        {
            if (change < span + half)
                return Range {};
            const auto first = (change - span - half + step - 1) / step;
            const auto end = (change - margin - half + step - 1) / step;
            return end > points || end <= first ? Range {} : Range { first, end };
        };

        // Whether the grid holds change k: the points before it, after it and while it is followed.
        const auto scorable = [&] (int k)
        {
            const auto change = static_cast<std::size_t> (k) * sectionLength;
            const auto before = ahead (change), after = ahead (change + sectionLength);
            return before.first < before.second && after.first < after.second && (change - half) / step + scored <= points;
        };

        // Changes are scored from the first while the grid holds them, so it takes two sections
        // (with one, change 1 is the key's end and nothing follows it), each at least 1.1 s and
        // H long; otherwise nothing would be scored, every time would read the section's length
        // and the lead a computed time less that. Checked here, before any rendering.
        if (! scorable (1))
            throw std::invalid_argument ("heardResponsiveness: these sections leave no change to score (it takes two, each at least 1.1 s and "
                                         "High's FFT size long)");

        const auto key = corpus::balanceSwitches (sampleRate, sectionTime, sections);
        const auto heard = heardGains (parameters, sampleRate, key, step);
        if (heard.size() != points)
            throw std::logic_error ("heardResponsiveness: the grid isn't the one heardGains() lays out");

        const auto hz = bandCentres (sampleRate);
        const auto bands = hz.size();

        // Each grid point's mean over the scored bands (taken out for the shape figures).
        std::vector<double> pointMean (heard.size(), 0.0);
        for (std::size_t m = 0; m < heard.size(); ++m)
        {
            int n = 0;
            for (std::size_t b = 0; b < bands; ++b)
                if (inScoredRange (hz[b]))
                {
                    pointMean[m] += heard[m][b];
                    ++n;
                }
            pointMean[m] /= std::max (n, 1);
        }

        HeardResponsiveness result;

        for (const auto shapeOnly : { false, true })
        {
            const auto gain = [&] (std::size_t m, std::size_t b) { return heard[m][b] - (shapeOnly ? pointMean[m] : 0.0); };

            // Each band's mean over the grid points from 1.1 s to 0.1 s ahead of a change.
            const auto meanAhead = [&] (std::size_t change)
            {
                const auto [first, end] = ahead (change);
                std::vector<double> mean (bands, 0.0);
                for (auto m = first; m < end; ++m)
                    for (std::size_t b = 0; b < bands; ++b)
                        mean[b] += gain (m, b);
                for (auto& v : mean)
                    v /= static_cast<double> (end - first);
                return mean;
            };

            std::vector<double> remaining (scored, 0.0);
            double norm = 0.0;
            int changes = 0, scoredBands = 0;

            for (int k = 1; k < sections && scorable (k); ++k)
            {
                const auto change = static_cast<std::size_t> (k) * sectionLength;
                const auto start = (change - half) / step;
                const auto before = meanAhead (change);
                const auto after = meanAhead (change + sectionLength);

                scoredBands = 0;
                for (std::size_t b = 0; b < bands; ++b)
                {
                    if (! inScoredRange (hz[b]))
                        continue;
                    const auto moved = before[b] - after[b];
                    norm += moved * moved;
                    ++scoredBands;

                    for (std::size_t j = 0; j < scored; ++j)
                        remaining[j] += (gain (start + j, b) - after[b]) * moved;
                }
                ++changes;
            }

            auto& times = shapeOnly ? result.shape : result.gains;
            times.t50 = times.t90 = sectionTime;
            bool found50 = false, found90 = false;

            for (std::size_t j = 0; norm > 0.0 && j < scored; ++j)
            {
                const auto r = remaining[j] / norm;
                const auto t = static_cast<double> (j * step) / sampleRate;
                if (! found50 && r <= 0.5) { times.t50 = t; found50 = true; }
                if (! found90 && r <= 0.1) { times.t90 = t; found90 = true; }
            }

            times.changeDb = changes > 0 && scoredBands > 0 ? std::sqrt (norm / (changes * scoredBands)) : 0.0;
        }

        // The sections taken here (two at least, each 1.1 s + H or longer) are longer than the
        // second of blocks responsiveness() scores each change against, so it has a change to
        // score in them too.
        result.lead = responsiveness (parameters, sampleRate, sectionSeconds, sections).shape.t50 - result.shape.t50;
        return result;
    }

    std::vector<Figure> measureAll (bool quick)
    {
        std::vector<Figure> out;
        const double rate = 48000.0;
        const double seconds = quick ? 8.0 : 20.0;
        const double settle = quick ? 3.0 : 5.0;
        const auto centres = bandCentres (rate);
        const auto target = targetBands (rate);

        auto add = [&] (std::string id, std::string what, double value, std::string unit, int decimals = 2)
        { out.push_back ({ std::move (id), std::move (what), value, std::move (unit), decimals }); };

        // 1. Reaching the target: long-term shape error, dry and processed, per source.
        {
            // Each source's own target profile: Universal where there is none for it.
            struct Source { const char* id; const char* name; Signal signal; TargetProfile profile; };
            std::vector<Source> sources;
            sources.push_back ({ "vocal", "vocal", corpus::vocal (rate, seconds), TargetProfile::vocal });
            sources.push_back ({ "drums", "drums", corpus::drums (rate, seconds), TargetProfile::universal });
            sources.push_back ({ "bass", "bass", corpus::bass (rate, seconds), TargetProfile::bass });
            sources.push_back ({ "mix", "mix", corpus::mix (rate, seconds), TargetProfile::universal });
            sources.push_back ({ "bumped", "pink noise with a 1 kHz bump", corpus::bumpedNoise (rate, seconds, 0.1f), TargetProfile::universal });

            double dryMean = 0.0, halfMean = 0.0, fullMean = 0.0, steadyHalfMean = 0.0, steadyFullMean = 0.0;
            double longHalfMean = 0.0, longFullMean = 0.0, bothFullMean = 0.0;
            double profileDryMean = 0.0, profileHalfMean = 0.0, profileFullMean = 0.0, profileLongFullMean = 0.0;
            double floorMean = 0.0, curveFloorMean = 0.0;
            double reachBothFullMean = 0.0, reachLongHalfMean = 0.0, reachLongFullMean = 0.0, profileReachLongFullMean = 0.0;
            double fitHalfMean = 0.0, fitFullMean = 0.0, profileFitFullMean = 0.0;
            double cleanHalfMean = 0.0, cleanFullMean = 0.0, cleanFitFullMean = 0.0;
            double fineLongFullMean = 0.0, fineReachHalfMean = 0.0, fineReachFullMean = 0.0, profileFineReachFullMean = 0.0;
            const auto floorOf = [&] (const std::vector<double>& dry, const std::vector<double>& aim)
            { return reachableFloor (dry, aim, centres, GainComputer::maxBoostDb, GainComputer::maxCutDb); };
            for (auto& s : sources)
            {
                // Every render of a source is scored on the bands its unprocessed spectrum has.
                const auto dryBands = longTermBands (s.signal, rate, settle);
                const auto score = [&] (const ToneShaperParameters& q)
                { return targetError (longTermBands (render ({ s.signal }, rate, q)[0], rate, settle), target, centres, &dryBands); };
                const auto dry = targetError (dryBands, target, centres, &dryBands);
                auto p = defaults();
                const auto half = score (p);
                p.amount = 1.0f;
                const auto full = score (p);

                // The same with Clean (it changes how the gains are applied, not what they are).
                p.clean = true;
                const auto cleanFull = score (p);
                p.amount = 0.5f;
                const auto cleanHalf = score (p);
                p.amount = 1.0f;
                p.clean = false;
                cleanHalfMean += cleanHalf; cleanFullMean += cleanFull;
                add (std::string ("target.") + s.id + ".amount100.clean", std::string ("Target error, ") + s.name + ", Amount 100%, Clean", cleanFull, "dB RMS");

                // The same with Steady level on.
                p.steadyLevel = true;
                const auto steadyFull = score (p);
                p.amount = 0.5f;
                const auto steadyHalf = score (p);
                steadyHalfMean += steadyHalf;
                steadyFullMean += steadyFull;

                // With Long-term match on, with and without Steady level.
                p.longTermMatch = true;
                p.amount = 1.0f;
                const auto bothFull = score (p);
                p.steadyLevel = false;
                const auto longFull = score (p);
                p.amount = 0.5f;
                const auto longHalf = score (p);
                longHalfMean += longHalf;
                longFullMean += longFull;
                bothFullMean += bothFull;

                // With Long-term match and Full reach (which refines Long-term match and does
                // nothing without it).
                p.longTermMatch = true;
                p.fullReach = true;
                const auto reachLongHalf = score (p);
                p.amount = 1.0f;
                const auto reachLongFull = score (p);
                p.steadyLevel = true;
                const auto reachBothFull = score (p);
                p.steadyLevel = false;

                // With Precise as well (it refines Long-term match: the long-term aim isn't
                // smoothed across bands), and with Precise but not Full reach.
                p.preciseMatch = true;
                const auto fineReachFull = score (p);
                p.amount = 0.5f;
                const auto fineReachHalf = score (p);
                // And with Band fit on top (it refines Long-term match: the trim lands in the
                // long-term spectrum as meant, through the curve drawn between band centres).
                p.bandFit = true;
                const auto fitHalf = score (p);
                p.amount = 1.0f;
                const auto fitFull = score (p);
                p.clean = true;
                const auto cleanFitFull = score (p);
                p.clean = false;
                cleanFitFullMean += cleanFitFull;
                add (std::string ("target.") + s.id + ".amount100.longterm.fullreach.precise.bandfit.clean", std::string ("Target error, ") + s.name + ", Amount 100%, Long-term match, Full reach, Precise, Band fit and Clean", cleanFitFull, "dB RMS");
                p.bandFit = false;
                fitHalfMean += fitHalf; fitFullMean += fitFull;
                add (std::string ("target.") + s.id + ".amount50.longterm.fullreach.precise.bandfit", std::string ("Target error, ") + s.name + ", Amount 50%, Long-term match, Full reach, Precise and Band fit", fitHalf, "dB RMS");
                add (std::string ("target.") + s.id + ".amount100.longterm.fullreach.precise.bandfit", std::string ("Target error, ") + s.name + ", Amount 100%, Long-term match, Full reach, Precise and Band fit", fitFull, "dB RMS");
                p.fullReach = false;
                const auto fineLongFull = score (p);
                p.preciseMatch = false;
                p.longTermMatch = false;
                fineLongFullMean += fineLongFull; fineReachHalfMean += fineReachHalf; fineReachFullMean += fineReachFull;
                add (std::string ("target.") + s.id + ".amount100.longterm.precise", std::string ("Target error, ") + s.name + ", Amount 100%, Long-term match and Precise", fineLongFull, "dB RMS");
                add (std::string ("target.") + s.id + ".amount50.longterm.fullreach.precise", std::string ("Target error, ") + s.name + ", Amount 50%, Long-term match, Full reach and Precise", fineReachHalf, "dB RMS");
                add (std::string ("target.") + s.id + ".amount100.longterm.fullreach.precise", std::string ("Target error, ") + s.name + ", Amount 100%, Long-term match, Full reach and Precise", fineReachFull, "dB RMS");
                reachLongHalfMean += reachLongHalf; reachLongFullMean += reachLongFull; reachBothFullMean += reachBothFull;
                add (std::string ("target.") + s.id + ".amount50.longterm.fullreach", std::string ("Target error, ") + s.name + ", Amount 50%, Long-term match and Full reach", reachLongHalf, "dB RMS");
                add (std::string ("target.") + s.id + ".amount100.longterm.fullreach", std::string ("Target error, ") + s.name + ", Amount 100%, Long-term match and Full reach", reachLongFull, "dB RMS");

                add (std::string ("target.") + s.id + ".dry", std::string ("Target error, ") + s.name + ", unprocessed", dry, "dB RMS");
                add (std::string ("target.") + s.id + ".amount50", std::string ("Target error, ") + s.name + ", Amount 50%", half, "dB RMS");
                add (std::string ("target.") + s.id + ".amount100", std::string ("Target error, ") + s.name + ", Amount 100%", full, "dB RMS");
                add (std::string ("target.") + s.id + ".amount50.longterm", std::string ("Target error, ") + s.name + ", Amount 50%, Long-term match", longHalf, "dB RMS");
                add (std::string ("target.") + s.id + ".amount100.longterm", std::string ("Target error, ") + s.name + ", Amount 100%, Long-term match", longFull, "dB RMS");
                dryMean += dry; halfMean += half; fullMean += full;
                const auto floor = floorOf (dryBands, target);
                floorMean += floor;
                add (std::string ("target.") + s.id + ".floor", std::string ("Least target error any band gains within Unfurl's limits could leave, ") + s.name, floor, "dB RMS");
                const auto curve = curveFloor (longTermBinPowers (s.signal, rate, settle), target, rate, GainComputer::maxBoostDb, GainComputer::maxCutDb);
                curveFloorMean += curve;
                add (std::string ("target.") + s.id + ".curvefloor", std::string ("Least target error found for fixed band gains applied as Unfurl's curve between band centres, within its limits, ") + s.name, curve, "dB RMS");

                // With the source's own profile chosen, scored against that profile (sources
                // without one repeat the Universal figures).
                if (s.profile == TargetProfile::universal)
                {
                    profileDryMean += dry; profileHalfMean += half; profileFullMean += full; profileLongFullMean += longFull;
                    profileReachLongFullMean += reachLongFull;
                    profileFineReachFullMean += fineReachFull;
                    profileFitFullMean += fitFull;
                    continue;
                }

                const auto own = targetBands (rate, {}, s.profile);
                const auto scoreOwn = [&] (const ToneShaperParameters& q)
                { return targetError (longTermBands (render ({ s.signal }, rate, q)[0], rate, settle), own, centres, &dryBands); };
                auto q = defaults();
                q.profile = s.profile;
                const auto ownDry = targetError (dryBands, own, centres, &dryBands);
                const auto ownHalf = scoreOwn (q);
                q.amount = 1.0f;
                const auto ownFull = scoreOwn (q);
                q.longTermMatch = true;
                const auto ownLongFull = scoreOwn (q);
                q.fullReach = true;
                const auto ownReachLongFull = scoreOwn (q);
                profileReachLongFullMean += ownReachLongFull;
                q.preciseMatch = true;
                const auto ownFineReachFull = scoreOwn (q);
                profileFineReachFullMean += ownFineReachFull;
                q.bandFit = true;
                const auto ownFitFull = scoreOwn (q);
                profileFitFullMean += ownFitFull;
                add (std::string ("target.") + s.id + ".profile.amount100.longterm.fullreach.precise.bandfit", std::string ("Target error against its own profile, ") + s.name + ", Amount 100%, Long-term match, Full reach, Precise and Band fit", ownFitFull, "dB RMS");
                add (std::string ("target.") + s.id + ".profile.amount100.longterm.fullreach.precise", std::string ("Target error against its own profile, ") + s.name + ", Amount 100%, Long-term match, Full reach and Precise", ownFineReachFull, "dB RMS");
                profileDryMean += ownDry; profileHalfMean += ownHalf; profileFullMean += ownFull; profileLongFullMean += ownLongFull;

                add (std::string ("target.") + s.id + ".profile.floor", std::string ("Least error against its own profile any band gains within Unfurl's limits could leave, ") + s.name, floorOf (dryBands, own), "dB RMS");
                add (std::string ("target.") + s.id + ".profile.dry", std::string ("Target error against its own profile, ") + s.name + ", unprocessed", ownDry, "dB RMS");
                add (std::string ("target.") + s.id + ".profile.amount50", std::string ("Target error against its own profile, ") + s.name + ", Amount 50%", ownHalf, "dB RMS");
                add (std::string ("target.") + s.id + ".profile.amount100", std::string ("Target error against its own profile, ") + s.name + ", Amount 100%", ownFull, "dB RMS");
                add (std::string ("target.") + s.id + ".profile.amount100.longterm", std::string ("Target error against its own profile, ") + s.name + ", Amount 100%, Long-term match", ownLongFull, "dB RMS");
                add (std::string ("target.") + s.id + ".profile.amount100.longterm.fullreach", std::string ("Target error against its own profile, ") + s.name + ", Amount 100%, Long-term match and Full reach", ownReachLongFull, "dB RMS");

                // Row 16 at a new instance's settings: through Universal and through its own
                // profile, both scored against its own profile.
                for (const auto amount : { 1.0f, 0.5f })
                {
                    const std::string tag = amount > 0.75f ? "100" : "50";
                    const std::string label = amount > 0.75f ? "Amount 100%" : "Amount 50%";
                    add (std::string ("target.") + s.id + ".profile.viauniversal" + tag + ".newinstance", std::string ("Target error against its own profile, ") + s.name + " through Universal, " + label + ", a new instance's settings", scoreOwn (newInstance (amount)), "dB RMS");
                    add (std::string ("target.") + s.id + ".profile.amount" + tag + ".newinstance", std::string ("Target error against its own profile, ") + s.name + " through its profile, " + label + ", a new instance's settings", scoreOwn (newInstance (amount, s.profile)), "dB RMS");
                }
            }

            // The Drums target (its own switch, so it stays out of the corpus means above,
            // which keep Universal for the drums as before): the drums scored against the
            // Drums curve, through Universal and through Drums.
            for (const auto& s : sources)
            {
                if (std::string (s.id) != "drums")
                    continue;

                const auto dryBands = longTermBands (s.signal, rate, settle);
                const auto own = targetBands (rate, {}, TargetProfile::drums);
                const auto scoreOwn = [&] (const ToneShaperParameters& q)
                { return targetError (longTermBands (render ({ s.signal }, rate, q)[0], rate, settle), own, centres, &dryBands); };
                auto q = defaults();
                q.amount = 1.0f;
                const auto viaUniversal = scoreOwn (q);
                q.profile = TargetProfile::drums;
                q.amount = 0.5f;
                const auto ownHalf = scoreOwn (q);
                q.amount = 1.0f;
                const auto ownFull = scoreOwn (q);
                q.longTermMatch = q.fullReach = q.preciseMatch = q.bandFit = true;
                const auto ownFitFull = scoreOwn (q);
                add ("target.drums.drumsprofile.dry", "Target error against the Drums profile, drums, unprocessed", targetError (dryBands, own, centres, &dryBands), "dB RMS");
                add ("target.drums.drumsprofile.viauniversal100", "Target error against the Drums profile, drums through Universal, Amount 100%", viaUniversal, "dB RMS");
                add ("target.drums.drumsprofile.amount50", "Target error against the Drums profile, drums through Drums, Amount 50%", ownHalf, "dB RMS");
                add ("target.drums.drumsprofile.amount100", "Target error against the Drums profile, drums through Drums, Amount 100%", ownFull, "dB RMS");
                add ("target.drums.drumsprofile.amount100.longterm.fullreach.precise.bandfit", "Target error against the Drums profile, drums through Drums, Amount 100%, Long-term match, Full reach, Precise and Band fit", ownFitFull, "dB RMS");
                add ("target.drums.drumsprofile.floor", "Least error against the Drums profile any band gains within Unfurl's limits could leave, drums", floorOf (dryBands, own), "dB RMS");
                for (const auto amount : { 1.0f, 0.5f })
                {
                    const std::string tag = amount > 0.75f ? "100" : "50";
                    const std::string label = amount > 0.75f ? "Amount 100%" : "Amount 50%";
                    add ("target.drums.drumsprofile.viauniversal" + tag + ".newinstance", "Target error against the Drums profile, drums through Universal, " + label + ", a new instance's settings", scoreOwn (newInstance (amount)), "dB RMS");
                    add ("target.drums.drumsprofile.amount" + tag + ".newinstance", "Target error against the Drums profile, drums through Drums, " + label + ", a new instance's settings", scoreOwn (newInstance (amount, TargetProfile::drums)), "dB RMS");
                }
            }

            // The Full mix target (its own switch, like Drums, so it stays out of the corpus
            // means above, which keep Universal for the mix as before): the mix scored against
            // the Full mix curve, through Universal and through Full mix.
            for (const auto& s : sources)
            {
                if (std::string (s.id) != "mix")
                    continue;

                const auto dryBands = longTermBands (s.signal, rate, settle);
                const auto own = targetBands (rate, {}, TargetProfile::mix);
                const auto scoreOwn = [&] (const ToneShaperParameters& q)
                { return targetError (longTermBands (render ({ s.signal }, rate, q)[0], rate, settle), own, centres, &dryBands); };
                auto q = defaults();
                q.amount = 1.0f;
                const auto viaUniversal = scoreOwn (q);
                q.profile = TargetProfile::mix;
                q.amount = 0.5f;
                const auto ownHalf = scoreOwn (q);
                q.amount = 1.0f;
                const auto ownFull = scoreOwn (q);
                q.longTermMatch = q.fullReach = q.preciseMatch = q.bandFit = true;
                const auto ownFitFull = scoreOwn (q);
                add ("target.mix.mixprofile.dry", "Target error against the Full mix profile, mix, unprocessed", targetError (dryBands, own, centres, &dryBands), "dB RMS");
                add ("target.mix.mixprofile.viauniversal100", "Target error against the Full mix profile, mix through Universal, Amount 100%", viaUniversal, "dB RMS");
                add ("target.mix.mixprofile.amount50", "Target error against the Full mix profile, mix through Full mix, Amount 50%", ownHalf, "dB RMS");
                add ("target.mix.mixprofile.amount100", "Target error against the Full mix profile, mix through Full mix, Amount 100%", ownFull, "dB RMS");
                add ("target.mix.mixprofile.amount100.longterm.fullreach.precise.bandfit", "Target error against the Full mix profile, mix through Full mix, Amount 100%, Long-term match, Full reach, Precise and Band fit", ownFitFull, "dB RMS");
                add ("target.mix.mixprofile.floor", "Least error against the Full mix profile any band gains within Unfurl's limits could leave, mix", floorOf (dryBands, own), "dB RMS");
                for (const auto amount : { 1.0f, 0.5f })
                {
                    const std::string tag = amount > 0.75f ? "100" : "50";
                    const std::string label = amount > 0.75f ? "Amount 100%" : "Amount 50%";
                    add ("target.mix.mixprofile.viauniversal" + tag + ".newinstance", "Target error against the Full mix profile, mix through Universal, " + label + ", a new instance's settings", scoreOwn (newInstance (amount)), "dB RMS");
                    add ("target.mix.mixprofile.amount" + tag + ".newinstance", "Target error against the Full mix profile, mix through Full mix, " + label + ", a new instance's settings", scoreOwn (newInstance (amount, TargetProfile::mix)), "dB RMS");
                }
            }

            const auto n = static_cast<double> (sources.size());
            add ("target.mean.dry", "Target error, corpus mean, unprocessed", dryMean / n, "dB RMS");
            add ("target.mean.amount100", "Target error, corpus mean, Amount 100%", fullMean / n, "dB RMS");
            add ("target.mean.floor", "Least target error any band gains within Unfurl's limits could leave, corpus mean", floorMean / n, "dB RMS");
            add ("target.mean.reachable100", "Share of the reachable target error (unprocessed less floor) removed at Amount 100% (corpus mean)", 100.0 * (dryMean - fullMean) / (dryMean - floorMean), "%");
            add ("target.mean.reachable100.longterm", "Share of the reachable target error removed at Amount 100%, Long-term match (corpus mean)", 100.0 * (dryMean - longFullMean) / (dryMean - floorMean), "%");
            add ("target.mean.reduction100", "Share of the target error removed at Amount 100% (corpus mean)", 100.0 * (1.0 - fullMean / dryMean), "%");
            add ("target.mean.reduction50", "Share of the target error removed at Amount 50% (corpus mean)", 100.0 * (1.0 - halfMean / dryMean), "%");
            add ("target.mean.reduction100.clean", "Share of the target error removed at Amount 100%, Clean (corpus mean)", 100.0 * (1.0 - cleanFullMean / dryMean), "%");
            add ("target.mean.reduction50.clean", "Share of the target error removed at Amount 50%, Clean (corpus mean)", 100.0 * (1.0 - cleanHalfMean / dryMean), "%");
            add ("target.mean.reduction100.longterm.fullreach.precise.bandfit.clean", "Share of the target error removed at Amount 100%, Long-term match, Full reach, Precise, Band fit and Clean (corpus mean)", 100.0 * (1.0 - cleanFitFullMean / dryMean), "%");
            add ("target.mean.reachable100.longterm.fullreach.precise.bandfit.clean", "Share of the reachable target error removed at Amount 100%, Long-term match, Full reach, Precise, Band fit and Clean (corpus mean)", 100.0 * (dryMean - cleanFitFullMean) / (dryMean - floorMean), "%");
            add ("target.mean.reduction100.steady", "Share of the target error removed at Amount 100%, Steady level (corpus mean)", 100.0 * (1.0 - steadyFullMean / dryMean), "%");
            add ("target.mean.reduction50.steady", "Share of the target error removed at Amount 50%, Steady level (corpus mean)", 100.0 * (1.0 - steadyHalfMean / dryMean), "%");
            add ("target.mean.reduction100.longterm", "Share of the target error removed at Amount 100%, Long-term match (corpus mean)", 100.0 * (1.0 - longFullMean / dryMean), "%");
            add ("target.mean.reduction50.longterm", "Share of the target error removed at Amount 50%, Long-term match (corpus mean)", 100.0 * (1.0 - longHalfMean / dryMean), "%");
            add ("target.mean.profile.dry", "Target error, corpus mean, each source against its own profile, unprocessed", profileDryMean / n, "dB RMS");
            add ("target.mean.profile.amount100", "Target error, corpus mean, each source against its own profile, Amount 100%", profileFullMean / n, "dB RMS");
            add ("target.mean.reduction100.profile", "Share of the target error removed at Amount 100%, each source with its own profile (corpus mean)", 100.0 * (1.0 - profileFullMean / profileDryMean), "%");
            add ("target.mean.reduction50.profile", "Share of the target error removed at Amount 50%, each source with its own profile (corpus mean)", 100.0 * (1.0 - profileHalfMean / profileDryMean), "%");
            add ("target.mean.reduction100.profile.longterm", "Share of the target error removed at Amount 100%, each source with its own profile, Long-term match (corpus mean)", 100.0 * (1.0 - profileLongFullMean / profileDryMean), "%");
            add ("target.mean.reduction50.longterm.fullreach", "Share of the target error removed at Amount 50%, Long-term match and Full reach (corpus mean)", 100.0 * (1.0 - reachLongHalfMean / dryMean), "%");
            add ("target.mean.reduction100.longterm.fullreach", "Share of the target error removed at Amount 100%, Long-term match and Full reach (corpus mean)", 100.0 * (1.0 - reachLongFullMean / dryMean), "%");
            add ("target.mean.reduction100.steady.longterm.fullreach", "Share of the target error removed at Amount 100%, Steady level, Long-term match and Full reach (corpus mean)", 100.0 * (1.0 - reachBothFullMean / dryMean), "%");
            add ("target.mean.reachable100.longterm.fullreach", "Share of the reachable target error removed at Amount 100%, Long-term match and Full reach (corpus mean)", 100.0 * (dryMean - reachLongFullMean) / (dryMean - floorMean), "%");
            add ("target.mean.reduction100.profile.longterm.fullreach", "Share of the target error removed at Amount 100%, each source with its own profile, Long-term match and Full reach (corpus mean)", 100.0 * (1.0 - profileReachLongFullMean / profileDryMean), "%");
            add ("target.mean.reduction100.longterm.precise", "Share of the target error removed at Amount 100%, Long-term match and Precise (corpus mean)", 100.0 * (1.0 - fineLongFullMean / dryMean), "%");
            add ("target.mean.reduction50.longterm.fullreach.precise", "Share of the target error removed at Amount 50%, Long-term match, Full reach and Precise (corpus mean)", 100.0 * (1.0 - fineReachHalfMean / dryMean), "%");
            add ("target.mean.reduction100.longterm.fullreach.precise", "Share of the target error removed at Amount 100%, Long-term match, Full reach and Precise (corpus mean)", 100.0 * (1.0 - fineReachFullMean / dryMean), "%");
            add ("target.mean.reachable100.longterm.fullreach.precise", "Share of the reachable target error removed at Amount 100%, Long-term match, Full reach and Precise (corpus mean)", 100.0 * (dryMean - fineReachFullMean) / (dryMean - floorMean), "%");
            add ("target.mean.reduction100.profile.longterm.fullreach.precise", "Share of the target error removed at Amount 100%, each source with its own profile, Long-term match, Full reach and Precise (corpus mean)", 100.0 * (1.0 - profileFineReachFullMean / profileDryMean), "%");
            add ("target.mean.reduction50.longterm.fullreach.precise.bandfit", "Share of the target error removed at Amount 50%, Long-term match, Full reach, Precise and Band fit (corpus mean)", 100.0 * (1.0 - fitHalfMean / dryMean), "%");
            add ("target.mean.reduction100.longterm.fullreach.precise.bandfit", "Share of the target error removed at Amount 100%, Long-term match, Full reach, Precise and Band fit (corpus mean)", 100.0 * (1.0 - fitFullMean / dryMean), "%");
            add ("target.mean.reachable100.longterm.fullreach.precise.bandfit", "Share of the reachable target error removed at Amount 100%, Long-term match, Full reach, Precise and Band fit (corpus mean)", 100.0 * (dryMean - fitFullMean) / (dryMean - floorMean), "%");
            add ("target.mean.curvefloor", "Least target error found for fixed band gains applied as Unfurl's curve, within its limits, corpus mean", curveFloorMean / n, "dB RMS");
            add ("target.mean.curvereachable100", "Share of the target error the curve can reach (unprocessed less curve floor) removed at Amount 100% (corpus mean)", 100.0 * (dryMean - fullMean) / (dryMean - curveFloorMean), "%");
            add ("target.mean.curvereachable100.longterm.fullreach.precise.bandfit", "Share of the target error the curve can reach removed at Amount 100%, Long-term match, Full reach, Precise and Band fit (corpus mean)", 100.0 * (dryMean - fitFullMean) / (dryMean - curveFloorMean), "%");
            add ("target.mean.curvereachable100.longterm.fullreach.precise.bandfit.clean", "Share of the target error the curve can reach removed at Amount 100%, Long-term match, Full reach, Precise, Band fit and Clean (corpus mean)", 100.0 * (dryMean - cleanFitFullMean) / (dryMean - curveFloorMean), "%");
            add ("target.mean.reduction100.profile.longterm.fullreach.precise.bandfit", "Share of the target error removed at Amount 100%, each source with its own profile, Long-term match, Full reach, Precise and Band fit (corpus mean)", 100.0 * (1.0 - profileFitFullMean / profileDryMean), "%");
            add ("target.mean.reduction100.steady.longterm", "Share of the target error removed at Amount 100%, Steady level and Long-term match (corpus mean)", 100.0 * (1.0 - bothFullMean / dryMean), "%");
        }

        // 1b. Matching a captured reference: the reference's curve learned by Capture, then
        // another source processed with the Captured target, scored against the reference's
        // own long-term spectrum (not the captured curve, so the capture's fidelity counts).
        {
            struct Pair { const char* id; const char* name; Signal source; Signal reference; };
            std::vector<Pair> pairs;
            const auto mixReference = corpus::mix (rate, seconds);
            pairs.push_back ({ "vocal", "vocal to the mix", corpus::vocal (rate, seconds), mixReference });
            pairs.push_back ({ "drums", "drums to the mix", corpus::drums (rate, seconds), mixReference });
            pairs.push_back ({ "bass", "bass to the mix", corpus::bass (rate, seconds), mixReference });
            pairs.push_back ({ "mix", "mix to the vocal", corpus::mix (rate, seconds), corpus::vocal (rate, seconds) });

            double dryMean = 0.0, fullMean = 0.0, reachMean = 0.0, floorMean = 0.0, fineMean = 0.0, fitMean = 0.0, curveFloorMean = 0.0;
            for (auto& pr : pairs)
            {
                const auto curve = captureCurve (pr.reference, rate);
                const auto referenceBands = longTermBands (pr.reference, rate, settle);
                const auto dryBands = longTermBands (pr.source, rate, settle);

                const auto score = [&] (ToneShaperParameters q)
                {
                    q.profile = TargetProfile::captured;
                    const auto wet = render ({ pr.source }, rate, q, 256, true, {}, curve)[0];
                    return targetError (longTermBands (wet, rate, settle), referenceBands, centres, &dryBands);
                };

                const auto dry = targetError (dryBands, referenceBands, centres, &dryBands);
                auto p = defaults();
                p.amount = 1.0f;
                const auto full = score (p);
                p.longTermMatch = true;
                p.fullReach = true;
                const auto reach = score (p);
                p.preciseMatch = true;
                const auto fine = score (p);
                fineMean += fine;
                p.bandFit = true;
                const auto fit = score (p);
                fitMean += fit;
                add (std::string ("capture.") + pr.id + ".amount100.longterm.fullreach.precise.bandfit", std::string ("Error against the captured reference, ") + pr.name + ", Captured target, Amount 100%, Long-term match, Full reach, Precise and Band fit", fit, "dB RMS");
                add (std::string ("capture.") + pr.id + ".amount100.longterm.fullreach.precise", std::string ("Error against the captured reference, ") + pr.name + ", Captured target, Amount 100%, Long-term match, Full reach and Precise", fine, "dB RMS");
                const auto floor = reachableFloor (dryBands, referenceBands, centres, GainComputer::maxBoostDb, GainComputer::maxCutDb);
                dryMean += dry; fullMean += full; reachMean += reach; floorMean += floor;

                add (std::string ("capture.") + pr.id + ".points", std::string ("Points in the captured curve, ") + pr.name, static_cast<double> (curve.size()), "");
                add (std::string ("capture.") + pr.id + ".dry", std::string ("Error against the captured reference, ") + pr.name + ", unprocessed", dry, "dB RMS");
                add (std::string ("capture.") + pr.id + ".amount100", std::string ("Error against the captured reference, ") + pr.name + ", Captured target, Amount 100%", full, "dB RMS");
                add (std::string ("capture.") + pr.id + ".amount100.longterm.fullreach", std::string ("Error against the captured reference, ") + pr.name + ", Captured target, Amount 100%, Long-term match and Full reach", reach, "dB RMS");
                add (std::string ("capture.") + pr.id + ".floor", std::string ("Least error against the reference any band gains within Unfurl's limits could leave, ") + pr.name, floor, "dB RMS");
                const auto curveLeft = curveFloor (longTermBinPowers (pr.source, rate, settle), referenceBands, rate, GainComputer::maxBoostDb, GainComputer::maxCutDb);
                curveFloorMean += curveLeft;
                add (std::string ("capture.") + pr.id + ".curvefloor", std::string ("Least error against the reference found for fixed band gains applied as Unfurl's curve, within its limits, ") + pr.name, curveLeft, "dB RMS");
            }

            const auto n = static_cast<double> (pairs.size());
            add ("capture.mean.dry", "Error against the captured reference, mean of the pairs, unprocessed", dryMean / n, "dB RMS");
            add ("capture.mean.floor", "Least error against the reference within Unfurl's limits, mean of the pairs", floorMean / n, "dB RMS");
            add ("capture.mean.reduction100", "Share of the error against the reference removed by the Captured target at Amount 100% (mean of the pairs)", 100.0 * (1.0 - fullMean / dryMean), "%");
            add ("capture.mean.reduction100.longterm.fullreach", "Share of the error against the reference removed at Amount 100%, Long-term match and Full reach (mean of the pairs)", 100.0 * (1.0 - reachMean / dryMean), "%");
            add ("capture.mean.reachable100.longterm.fullreach", "Share of the reachable error against the reference removed at Amount 100%, Long-term match and Full reach (mean of the pairs)", 100.0 * (dryMean - reachMean) / (dryMean - floorMean), "%");
            add ("capture.mean.reduction100.longterm.fullreach.precise", "Share of the error against the reference removed at Amount 100%, Long-term match, Full reach and Precise (mean of the pairs)", 100.0 * (1.0 - fineMean / dryMean), "%");
            add ("capture.mean.reduction100.longterm.fullreach.precise.bandfit", "Share of the error against the reference removed at Amount 100%, Long-term match, Full reach, Precise and Band fit (mean of the pairs)", 100.0 * (1.0 - fitMean / dryMean), "%");
            add ("capture.mean.reachable100.longterm.fullreach.precise.bandfit", "Share of the reachable error against the reference removed at Amount 100%, Long-term match, Full reach, Precise and Band fit (mean of the pairs)", 100.0 * (dryMean - fitMean) / (dryMean - floorMean), "%");
            add ("capture.mean.curvefloor", "Least error against the reference found for fixed band gains applied as Unfurl's curve, within its limits, mean of the pairs", curveFloorMean / n, "dB RMS");
            add ("capture.mean.curvereachable100.longterm.fullreach.precise.bandfit", "Share of the error against the reference the curve can reach removed at Amount 100%, Long-term match, Full reach, Precise and Band fit (mean of the pairs)", 100.0 * (dryMean - fitMean) / (dryMean - curveFloorMean), "%");
            add ("capture.mean.reachable100.longterm.fullreach.precise", "Share of the reachable error against the reference removed at Amount 100%, Long-term match, Full reach and Precise (mean of the pairs)", 100.0 * (dryMean - fineMean) / (dryMean - floorMean), "%");

            // The same, the reference captured from the sidechain while the source plays
            // (no routing the reference through Unfurl's input).
            double keyedFullMean = 0.0, keyedReachMean = 0.0, curveDiff = 0.0;
            for (auto& pr : pairs)
            {
                const auto inlineCurve = captureCurve (pr.reference, rate);
                const auto curve = captureCurve (pr.reference, rate, &pr.source);
                for (std::size_t i = 0; i < std::min (curve.size(), inlineCurve.size()); ++i)
                    curveDiff = std::max (curveDiff, static_cast<double> (std::abs (curve[i].db - inlineCurve[i].db)));
                if (curve.size() != inlineCurve.size())
                    curveDiff = 999.0;

                const auto referenceBands = longTermBands (pr.reference, rate, settle);
                const auto dryBands = longTermBands (pr.source, rate, settle);
                auto p = defaults();
                p.amount = 1.0f;
                p.profile = TargetProfile::captured;
                keyedFullMean += targetError (longTermBands (render ({ pr.source }, rate, p, 256, true, {}, curve)[0], rate, settle), referenceBands, centres, &dryBands);
                p.longTermMatch = true;
                p.fullReach = true;
                keyedReachMean += targetError (longTermBands (render ({ pr.source }, rate, p, 256, true, {}, curve)[0], rate, settle), referenceBands, centres, &dryBands);
            }

            add ("capture.mean.reduction100.sidechain", "Share of the error against the reference removed at Amount 100%, reference captured from the sidechain while the source plays (mean of the pairs)", 100.0 * (1.0 - keyedFullMean / dryMean), "%");
            add ("capture.mean.reduction100.longterm.fullreach.sidechain", "Share of the error against the reference removed at Amount 100%, Long-term match and Full reach, reference captured from the sidechain (mean of the pairs)", 100.0 * (1.0 - keyedReachMean / dryMean), "%");
            add ("capture.sidechain.curvediff", "Largest difference between a curve captured from the sidechain and the same reference captured as the input", curveDiff, "dB");

            // Capture from a file: each reference learned as the plug-in learns a file
            // (ReferenceCapture, in the pieces it reads), against the same reference played
            // through Capture.
            double fileDiff = 0.0;
            for (auto& pr : pairs)
            {
                const auto played = captureCurve (pr.reference, rate);
                const auto fromFile = captureFileCurve (pr.reference, rate);
                for (std::size_t i = 0; i < std::min (played.size(), fromFile.size()); ++i)
                    fileDiff = std::max (fileDiff, static_cast<double> (std::abs (played[i].db - fromFile[i].db)));
                if (played.size() != fromFile.size() || played.empty())
                    fileDiff = 999.0;
            }

            add ("capture.file.curvediff", "Largest difference between a curve captured from a file and the same reference played through Capture (every pair's reference)", fileDiff, "dB");

            // Several references averaged into one target (averageCapturedCurves(), as the
            // plug-in does for several files): the vocal matched to the mix and the drums
            // together, scored against the mean of the two references' long-term spectra
            // (each with its median taken out, so both count the same).
            {
                const auto refA = corpus::mix (rate, seconds);
                const auto refB = corpus::drums (rate, seconds);
                const auto source = corpus::vocal (rate, seconds);
                const auto curveA = captureFileCurve (refA, rate);
                std::vector<TargetCurve::Point> averaged (TargetCurve::maxCapturedPoints);
                averaged.resize (averageCapturedCurves ({ curveA, captureFileCurve (refB, rate) }, averaged.data(), averaged.size()));

                const auto bandsA = longTermBands (refA, rate, settle);
                const auto bandsB = longTermBands (refB, rate, settle);
                const auto medianA = median (bandsA), medianB = median (bandsB);
                std::vector<double> meanBands (bandsA.size());
                for (std::size_t b = 0; b < meanBands.size(); ++b)
                    meanBands[b] = 0.5 * ((bandsA[b] - medianA) + (bandsB[b] - medianB));

                const auto dryBands = longTermBands (source, rate, settle);
                const auto scoreWith = [&] (ToneShaperParameters q, const std::vector<TargetCurve::Point>& curve)
                {
                    q.profile = TargetProfile::captured;
                    const auto wet = render ({ source }, rate, q, 256, true, {}, curve)[0];
                    return targetError (longTermBands (wet, rate, settle), meanBands, centres, &dryBands);
                };

                const auto dry = targetError (dryBands, meanBands, centres, &dryBands);
                const auto plain = scoreWith ([] { auto d = defaults(); d.amount = 1.0f; return d; }(), averaged);
                const auto fresh = scoreWith (newInstance (1.0f), averaged);
                const auto oneOnly = scoreWith (newInstance (1.0f), curveA);
                add ("capture.multi.dry", "Error against the mean of two references (the mix and the drums), vocal, unprocessed", dry, "dB RMS");
                add ("capture.multi.amount100", "Error against the mean of two references, vocal, Captured target averaged from both, Amount 100%", plain, "dB RMS");
                add ("capture.multi.amount100.newinstance", "Error against the mean of two references, vocal, Captured target averaged from both, Amount 100%, a new instance's settings", fresh, "dB RMS");
                add ("capture.multi.reduction100.newinstance", "Share of the error against the mean of two references removed, averaged target, Amount 100%, a new instance's settings", 100.0 * (1.0 - fresh / dry), "%");
                add ("capture.multi.oneref.newinstance", "Error against the mean of two references, vocal, Captured target from the mix alone, Amount 100%, a new instance's settings", oneOnly, "dB RMS");
            }
        }

        // 1d. Stereo link: a vocal panned hard left over a centred mix, through Left/Right and
        //     Mid/Side at Amount 100%. Unlinked, each channel gets its own EQ; the RMS over
        //     40 Hz to 16 kHz of the difference between the two channels' long-term EQ (output
        //     less input per band, left against right, or mid against side) is how far the
        //     image leans (L/R) or the width changes with frequency (M/S). Link pulls it to 0.
        {
            const auto length = quick ? 6.0 : 12.0;
            const auto mixSignal = corpus::mix (rate, length);
            const auto vocalSignal = corpus::vocal (rate, length);
            Channels input { mixSignal, mixSignal };
            for (std::size_t i = 0; i < mixSignal.size(); ++i)
                input[0][i] += vocalSignal[i];

            const auto centres = bandCentres (rate);
            const auto settle = length / 3.0;
            const auto encode = [] (const Channels& c, bool midSide)
            {
                if (! midSide)
                    return c;
                Channels ms { c[0], c[1] };
                for (std::size_t i = 0; i < c[0].size(); ++i)
                {
                    ms[0][i] = 0.5f * (c[0][i] + c[1][i]);
                    ms[1][i] = 0.5f * (c[0][i] - c[1][i]);
                }
                return ms;
            };

            for (const auto midSide : { false, true })
            {
                const auto dry = encode (input, midSide);
                const auto dryA = longTermBands (dry[0], rate, settle), dryB = longTermBands (dry[1], rate, settle);

                for (const auto link : { 0.0f, 0.5f, 1.0f })
                {
                    auto p = defaults();
                    p.amount = 1.0f;
                    p.stereo = midSide ? StereoMode::midSide : StereoMode::leftRight;
                    p.stereoLink = link;
                    const auto wet = encode (render (input, rate, p), midSide);
                    const auto wetA = longTermBands (wet[0], rate, settle), wetB = longTermBands (wet[1], rate, settle);

                    double sum = 0.0;
                    std::size_t n = 0;
                    for (std::size_t b = 0; b < centres.size(); ++b)
                    {
                        if (centres[b] < 40.0f || centres[b] > 16000.0f)
                            continue;
                        const auto d = (wetA[b] - dryA[b]) - (wetB[b] - dryB[b]);
                        sum += d * d;
                        ++n;
                    }

                    const auto pct = std::to_string (std::lround (link * 100.0f));
                    add (std::string ("stereo.eqdiff.") + (midSide ? "ms" : "lr") + ".link" + pct,
                         std::string ("Difference between the two channels' long-term EQ, vocal panned left over a mix, ")
                             + (midSide ? "Mid/Side" : "Left/Right") + ", Amount 100%, Link " + pct + "%",
                         n > 0 ? std::sqrt (sum / static_cast<double> (n)) : 0.0, "dB RMS");
                }
            }
        }

        // 1c. Sidechain: with a key, the gains are the key's (as if it were the input), the
        // audio shaped is the input, and a key with the switch off changes nothing.
        {
            const auto mainSignal = corpus::mix (rate, quick ? 4.0 : 8.0);
            const Channels key { corpus::vocal (rate, quick ? 4.0 : 8.0) };

            for (const auto q : { Quality::lowLatency, Quality::normal, Quality::high })
            {
                const std::string name = q == Quality::lowLatency ? "lowlat" : q == Quality::normal ? "normal" : "high";
                const std::string label = q == Quality::lowLatency ? "Low latency" : q == Quality::normal ? "Normal" : "High";
                auto p = defaults (q);
                p.amount = 1.0f;

                std::vector<std::vector<float>> asInput, keyed;
                render (key, rate, p, 256, true, [&] (const ToneShaper& s) { asInput.push_back (s.activePath().core (0).bandGainsDb()); });
                p.sidechain = true;
                render ({ mainSignal }, rate, p, 256, true, [&] (const ToneShaper& s) { keyed.push_back (s.activePath().core (0).bandGainsDb()); }, {}, &key);

                double worst = asInput.size() == keyed.size() ? 0.0 : 999.0;
                for (std::size_t f = 0; f < std::min (asInput.size(), keyed.size()); ++f)
                    for (std::size_t b = 0; b < asInput[f].size(); ++b)
                        worst = std::max (worst, static_cast<double> (std::abs (asInput[f][b] - keyed[f][b])));
                add ("sidechain.gains.maxdiff." + name, "Largest band-gain difference between a keyed engine and the key heard as the input, " + label, worst, "dB");

                p.sidechain = false;
                const auto plain = render ({ mainSignal }, rate, p)[0];
                add ("sidechain.null.off." + name, "Null of a key routed with Sidechain off against no key, " + label,
                     residualDb (render ({ mainSignal }, rate, p, 256, true, {}, {}, &key)[0], plain), "dB");
            }
        }

        // 1b. Reaching the target on real recordings (corpus/README.md): raw stems and the
        //     released master of one song, each 12 s excerpt played twice and scored on the
        //     second pass, so the slow options have settled. Universal target throughout.
        {
            struct Real { const char* id; const char* name; const char* file; };
            const Real reals[] { { "vocal", "real vocal", "real_vocal.wav" }, { "drums", "real drums", "real_drums.wav" },
                                 { "bass", "real bass", "real_bass.wav" }, { "mix", "real mix", "real_mix.wav" } };

            double dryMean = 0.0, halfMean = 0.0, fullMean = 0.0, longFullMean = 0.0, allFullMean = 0.0, allHalfMean = 0.0, floorMean = 0.0, curveFloorMean = 0.0;
            std::size_t found = 0;

            for (const auto& r : reals)
            {
                double fileRate = 0.0;
                const auto excerpt = readWavMono (realCorpusDirectory() + "/" + r.file, fileRate);
                if (excerpt.empty() || fileRate != rate)
                    continue;
                ++found;

                Signal looped (excerpt);
                looped.insert (looped.end(), excerpt.begin(), excerpt.end());
                const auto skip = static_cast<double> (excerpt.size()) / rate;

                const auto dryBands = longTermBands (looped, rate, skip);
                const auto score = [&] (const ToneShaperParameters& q)
                { return targetError (longTermBands (render ({ looped }, rate, q)[0], rate, skip), target, centres, &dryBands); };

                auto p = defaults();
                const auto dry = targetError (dryBands, target, centres, &dryBands);
                const auto half = score (p);
                p.amount = 1.0f;
                const auto full = score (p);
                p.longTermMatch = true;
                const auto longFull = score (p);
                p.fullReach = p.preciseMatch = p.bandFit = true;
                const auto allFull = score (p);
                p.amount = 0.5f;
                const auto allHalf = score (p);
                const auto floor = reachableFloor (dryBands, target, centres, GainComputer::maxBoostDb, GainComputer::maxCutDb);

                const std::string id = std::string ("target.real.") + r.id, name = std::string ("Target error, ") + r.name;
                add (id + ".dry", name + ", unprocessed", dry, "dB RMS");
                add (id + ".amount50", name + ", Amount 50%", half, "dB RMS");
                add (id + ".amount100", name + ", Amount 100%", full, "dB RMS");
                add (id + ".amount100.longterm", name + ", Amount 100%, Long-term match", longFull, "dB RMS");
                add (id + ".amount50.longterm.fullreach.precise.bandfit", name + ", Amount 50%, Long-term match, Full reach, Precise and Band fit", allHalf, "dB RMS");
                add (id + ".amount100.longterm.fullreach.precise.bandfit", name + ", Amount 100%, Long-term match, Full reach, Precise and Band fit", allFull, "dB RMS");
                add (id + ".floor", std::string ("Least target error any band gains within Unfurl's limits could leave, ") + r.name, floor, "dB RMS");
                const auto curve = curveFloor (longTermBinPowers (looped, rate, skip), target, rate, GainComputer::maxBoostDb, GainComputer::maxCutDb);
                curveFloorMean += curve;
                add (id + ".curvefloor", std::string ("Least target error found for fixed band gains applied as Unfurl's curve, within its limits, ") + r.name, curve, "dB RMS");

                dryMean += dry; halfMean += half; fullMean += full; longFullMean += longFull;
                allFullMean += allFull; allHalfMean += allHalf; floorMean += floor;

                // The real drums against the Drums target, through Universal and through Drums.
                if (std::string (r.id) == "drums")
                {
                    const auto own = targetBands (rate, {}, TargetProfile::drums);
                    const auto scoreOwn = [&] (const ToneShaperParameters& q)
                    { return targetError (longTermBands (render ({ looped }, rate, q)[0], rate, skip), own, centres, &dryBands); };
                    auto q = defaults();
                    q.amount = 1.0f;
                    const auto viaUniversal = scoreOwn (q);
                    q.profile = TargetProfile::drums;
                    const auto ownFull = scoreOwn (q);
                    q.longTermMatch = q.fullReach = q.preciseMatch = q.bandFit = true;
                    const auto ownFitFull = scoreOwn (q);
                    add ("target.real.drums.drumsprofile.dry", "Target error against the Drums profile, real drums, unprocessed", targetError (dryBands, own, centres, &dryBands), "dB RMS");
                    add ("target.real.drums.drumsprofile.viauniversal100", "Target error against the Drums profile, real drums through Universal, Amount 100%", viaUniversal, "dB RMS");
                    add ("target.real.drums.drumsprofile.amount100", "Target error against the Drums profile, real drums through Drums, Amount 100%", ownFull, "dB RMS");
                    add ("target.real.drums.drumsprofile.amount100.longterm.fullreach.precise.bandfit", "Target error against the Drums profile, real drums through Drums, Amount 100%, Long-term match, Full reach, Precise and Band fit", ownFitFull, "dB RMS");
                    add ("target.real.drums.drumsprofile.floor", "Least error against the Drums profile any band gains within Unfurl's limits could leave, real drums", reachableFloor (dryBands, own, centres, GainComputer::maxBoostDb, GainComputer::maxCutDb), "dB RMS");
                    for (const auto amount : { 1.0f, 0.5f })
                    {
                        const std::string tag = amount > 0.75f ? "100" : "50";
                        const std::string label = amount > 0.75f ? "Amount 100%" : "Amount 50%";
                        add ("target.real.drums.drumsprofile.viauniversal" + tag + ".newinstance", "Target error against the Drums profile, real drums through Universal, " + label + ", a new instance's settings", scoreOwn (newInstance (amount)), "dB RMS");
                        add ("target.real.drums.drumsprofile.amount" + tag + ".newinstance", "Target error against the Drums profile, real drums through Drums, " + label + ", a new instance's settings", scoreOwn (newInstance (amount, TargetProfile::drums)), "dB RMS");
                    }
                }

                // The released master against the Full mix target, through Universal and
                // through Full mix; and how much each changes it: the long-term EQ applied
                // (output less input per band, second pass), its median taken out, RMS over
                // 40 Hz to 16 kHz.
                if (std::string (r.id) == "mix")
                {
                    const auto own = targetBands (rate, {}, TargetProfile::mix);
                    const auto wetBands = [&] (const ToneShaperParameters& q) { return longTermBands (render ({ looped }, rate, q)[0], rate, skip); };
                    const auto scoreOwn = [&] (const ToneShaperParameters& q) { return targetError (wetBands (q), own, centres, &dryBands); };
                    const auto eqChange = [&] (const std::vector<double>& wet)
                    {
                        std::vector<double> change;
                        for (std::size_t b = 0; b < centres.size(); ++b)
                            if (inScoredRange (centres[b]))
                                change.push_back (wet[b] - dryBands[b]);
                        const auto m = median (change);
                        double sum = 0.0;
                        for (const auto c : change)
                            sum += (c - m) * (c - m);
                        return change.empty() ? 0.0 : std::sqrt (sum / static_cast<double> (change.size()));
                    };

                    auto q = defaults();
                    q.amount = 1.0f;
                    const auto viaUniversal = scoreOwn (q);
                    q.profile = TargetProfile::mix;
                    q.amount = 0.5f;
                    const auto ownHalf = scoreOwn (q);
                    q.amount = 1.0f;
                    const auto ownFull = scoreOwn (q);
                    q.longTermMatch = q.fullReach = q.preciseMatch = q.bandFit = true;
                    const auto ownFitFull = scoreOwn (q);
                    add ("target.real.mix.mixprofile.dry", "Target error against the Full mix profile, real mix, unprocessed", targetError (dryBands, own, centres, &dryBands), "dB RMS");
                    add ("target.real.mix.mixprofile.viauniversal100", "Target error against the Full mix profile, real mix through Universal, Amount 100%", viaUniversal, "dB RMS");
                    add ("target.real.mix.mixprofile.amount50", "Target error against the Full mix profile, real mix through Full mix, Amount 50%", ownHalf, "dB RMS");
                    add ("target.real.mix.mixprofile.amount100", "Target error against the Full mix profile, real mix through Full mix, Amount 100%", ownFull, "dB RMS");
                    add ("target.real.mix.mixprofile.amount100.longterm.fullreach.precise.bandfit", "Target error against the Full mix profile, real mix through Full mix, Amount 100%, Long-term match, Full reach, Precise and Band fit", ownFitFull, "dB RMS");
                    add ("target.real.mix.mixprofile.floor", "Least error against the Full mix profile any band gains within Unfurl's limits could leave, real mix", reachableFloor (dryBands, own, centres, GainComputer::maxBoostDb, GainComputer::maxCutDb), "dB RMS");
                    for (const auto amount : { 1.0f, 0.5f })
                    {
                        const std::string tag = amount > 0.75f ? "100" : "50";
                        const std::string label = amount > 0.75f ? "Amount 100%" : "Amount 50%";
                        const auto throughUniversal = wetBands (newInstance (amount));
                        const auto throughMix = wetBands (newInstance (amount, TargetProfile::mix));
                        add ("target.real.mix.mixprofile.viauniversal" + tag + ".newinstance", "Target error against the Full mix profile, real mix through Universal, " + label + ", a new instance's settings", targetError (throughUniversal, own, centres, &dryBands), "dB RMS");
                        add ("target.real.mix.mixprofile.amount" + tag + ".newinstance", "Target error against the Full mix profile, real mix through Full mix, " + label + ", a new instance's settings", targetError (throughMix, own, centres, &dryBands), "dB RMS");
                        add ("eqchange.real.mix.viauniversal" + tag + ".newinstance", "Long-term EQ applied to the real mix (median out, RMS over 40 Hz-16 kHz), through Universal, " + label + ", a new instance's settings", eqChange (throughUniversal), "dB RMS");
                        add ("eqchange.real.mix.viamix" + tag + ".newinstance", "Long-term EQ applied to the real mix (median out, RMS over 40 Hz-16 kHz), through Full mix, " + label + ", a new instance's settings", eqChange (throughMix), "dB RMS");
                    }
                }

                // Loudness independence and gain movement on the real mix and drums.
                if (std::string (r.id) == "mix" || std::string (r.id) == "drums")
                {
                    for (const bool all : { false, true })
                    {
                        auto q = defaults();
                        q.longTermMatch = q.fullReach = q.preciseMatch = q.bandFit = all;
                        const std::string suffix = all ? ".longterm.fullreach.precise.bandfit" : "";
                        const std::string label = all ? ", Long-term match, Full reach, Precise and Band fit" : "";

                        if (std::string (r.id) == "mix")
                        {
                            std::vector<std::vector<double>> changes;
                            for (const auto levelDb : { 0.0f, -18.0f, -36.0f })
                            {
                                const auto in = scaled (looped, std::pow (10.0f, levelDb / 20.0f));
                                const auto before = longTermBands (in, rate, skip);
                                const auto after = longTermBands (render ({ in }, rate, q)[0], rate, skip);
                                std::vector<double> change (before.size());
                                for (std::size_t b = 0; b < change.size(); ++b)
                                    change[b] = after[b] - before[b];
                                changes.push_back (change);
                            }
                            double worst = 0.0;
                            for (std::size_t l = 1; l < changes.size(); ++l)
                                for (std::size_t b = 0; b < centres.size(); ++b)
                                    if (inScoredRange (centres[b]))
                                        worst = std::max (worst, std::abs (changes[l][b] - changes[0][b]));
                            add ("level.real.mix" + suffix, "Loudness independence on the real mix: largest change in the EQ curve across 0/-18/-36 dB input" + label, worst, "dB");
                        }
                        else
                        {
                            std::vector<std::vector<double>> history;
                            std::vector<float> hz;
                            std::size_t blocks = 0;
                            const auto settleBlocks = static_cast<std::size_t> (skip * rate / 256.0);
                            render ({ looped }, rate, q, 256, true, [&] (const ToneShaper& s)
                            {
                                if (++blocks < settleBlocks)
                                    return;
                                const auto& core = s.activePath().core();
                                hz = core.layout().centresHz();
                                history.emplace_back (core.bandGainsDb().begin(), core.bandGainsDb().end());
                            });
                            double sumStd = 0.0;
                            int n = 0;
                            for (std::size_t b = 0; ! history.empty() && b < history[0].size(); ++b)
                            {
                                if (! inScoredRange (hz[b]))
                                    continue;
                                double mean = 0.0, sq = 0.0;
                                for (const auto& h : history) mean += h[b];
                                mean /= static_cast<double> (history.size());
                                for (const auto& h : history) sq += (h[b] - mean) * (h[b] - mean);
                                sumStd += std::sqrt (sq / static_cast<double> (history.size()));
                                ++n;
                            }
                            add ("movement.real.drums.medium" + suffix, "Gain movement on real drums, mean per-band standard deviation (Medium" + label + ")", n > 0 ? sumStd / n : 0.0, "dB");
                        }
                    }
                }
            }

            add ("target.real.count", "Real recordings found and measured", static_cast<double> (found), "");
            if (found > 0)
            {
                const auto n = static_cast<double> (found);
                add ("target.real.mean.dry", "Target error, real recordings mean, unprocessed", dryMean / n, "dB RMS");
                add ("target.real.mean.amount100", "Target error, real recordings mean, Amount 100%", fullMean / n, "dB RMS");
                add ("target.real.mean.floor", "Least target error any band gains within Unfurl's limits could leave, real recordings mean", floorMean / n, "dB RMS");
                add ("target.real.mean.reduction50", "Share of the target error removed at Amount 50% (real recordings mean)", 100.0 * (1.0 - halfMean / dryMean), "%");
                add ("target.real.mean.reduction100", "Share of the target error removed at Amount 100% (real recordings mean)", 100.0 * (1.0 - fullMean / dryMean), "%");
                add ("target.real.mean.reduction100.longterm", "Share of the target error removed at Amount 100%, Long-term match (real recordings mean)", 100.0 * (1.0 - longFullMean / dryMean), "%");
                add ("target.real.mean.reduction50.longterm.fullreach.precise.bandfit", "Share of the target error removed at Amount 50%, Long-term match, Full reach, Precise and Band fit (real recordings mean)", 100.0 * (1.0 - allHalfMean / dryMean), "%");
                add ("target.real.mean.reduction100.longterm.fullreach.precise.bandfit", "Share of the target error removed at Amount 100%, Long-term match, Full reach, Precise and Band fit (real recordings mean)", 100.0 * (1.0 - allFullMean / dryMean), "%");
                add ("target.real.mean.reachable100", "Share of the reachable target error removed at Amount 100% (real recordings mean)", 100.0 * (dryMean - fullMean) / (dryMean - floorMean), "%");
                add ("target.real.mean.reachable100.longterm.fullreach.precise.bandfit", "Share of the reachable target error removed at Amount 100%, Long-term match, Full reach, Precise and Band fit (real recordings mean)", 100.0 * (dryMean - allFullMean) / (dryMean - floorMean), "%");
                add ("target.real.mean.curvefloor", "Least target error found for fixed band gains applied as Unfurl's curve, within its limits, real recordings mean", curveFloorMean / n, "dB RMS");
                add ("target.real.mean.curvereachable100.longterm.fullreach.precise.bandfit", "Share of the target error the curve can reach removed at Amount 100%, Long-term match, Full reach, Precise and Band fit (real recordings mean)", 100.0 * (dryMean - allFullMean) / (dryMean - curveFloorMean), "%");
            }
        }

        // 2. Loudness independence: the long-term change at three input levels.
        {
            const auto mix = corpus::mix (rate, seconds);
            struct LevelCase { const char* id; const char* suffix; float squash; bool steady; bool longTerm; bool reach = false; bool precise = false; bool fit = false; };
            const LevelCase levelCases[] {
                { "level.default", "", 0.0f, false, false },
                { "level.squash6", ", Squash 6 dB", 6.0f, false, false },
                { "level.steady", ", Steady level", 0.0f, true, false },
                { "level.longterm", ", Long-term match", 0.0f, false, true },
                { "level.longterm.fullreach", ", Long-term match and Full reach", 0.0f, false, true, true },
                { "level.longterm.fullreach.precise", ", Long-term match, Full reach and Precise", 0.0f, false, true, true, true },
                { "level.longterm.fullreach.precise.bandfit", ", Long-term match, Full reach, Precise and Band fit", 0.0f, false, true, true, true, true },
            };
            for (const auto& lc : levelCases)
            {
                const auto squash = lc.squash;
                auto p = defaults();
                p.squashDb = squash;
                p.steadyLevel = lc.steady;
                p.longTermMatch = lc.longTerm;
                p.fullReach = lc.reach;
                p.preciseMatch = lc.precise;
                p.bandFit = lc.fit;
                std::vector<std::vector<double>> changes;
                for (const auto levelDb : { 0.0f, -18.0f, -36.0f })
                {
                    const auto gain = std::pow (10.0f, levelDb / 20.0f);
                    const auto in = scaled (mix, gain);
                    const auto before = longTermBands (in, rate, settle);
                    const auto after = longTermBands (render ({ in }, rate, p)[0], rate, settle);
                    std::vector<double> change (before.size());
                    for (std::size_t b = 0; b < change.size(); ++b)
                        change[b] = after[b] - before[b];
                    changes.push_back (change);
                }

                double worst = 0.0;
                for (std::size_t l = 1; l < changes.size(); ++l)
                    for (std::size_t b = 0; b < centres.size(); ++b)
                        if (inScoredRange (centres[b]))
                            worst = std::max (worst, std::abs (changes[l][b] - changes[0][b]));

                add (lc.id, std::string ("Loudness independence: largest change in the EQ curve across 0/-18/-36 dB input") + lc.suffix,
                     worst, "dB");
            }
        }

        // 3. Reaction to transients: gain movement above 1 kHz when a kick plays under steady
        //    noise (pumping), and gain movement on drums.
        {
            const auto kickNoise = corpus::noiseAndKick (rate, seconds);
            struct Case { const char* id; const char* what; Speed speed; float squash; bool steady; bool longTerm = false; bool reach = false; bool precise = false; bool fit = false; };
            const Case cases[] {
                { "pump.medium", "Pumping: gain swing above 1 kHz from a kick under steady noise (Medium)", Speed::medium, 0.0f, false },
                { "pump.fast", "Pumping: gain swing above 1 kHz from a kick under steady noise (Fast)", Speed::fast, 0.0f, false },
                { "pump.squash6", "Pumping: gain swing above 1 kHz from a kick under steady noise (Medium, Squash 6 dB)", Speed::medium, 6.0f, false },
                { "pump.medium.steady", "Pumping: gain swing above 1 kHz from a kick under steady noise (Medium, Steady level)", Speed::medium, 0.0f, true },
                { "pump.fast.steady", "Pumping: gain swing above 1 kHz from a kick under steady noise (Fast, Steady level)", Speed::fast, 0.0f, true },
                { "pump.squash6.steady", "Pumping: gain swing above 1 kHz from a kick under steady noise (Medium, Squash 6 dB, Steady level)", Speed::medium, 6.0f, true },
                { "pump.medium.longterm", "Pumping: gain swing above 1 kHz from a kick under steady noise (Medium, Long-term match)", Speed::medium, 0.0f, false, true },
                { "pump.fast.longterm", "Pumping: gain swing above 1 kHz from a kick under steady noise (Fast, Long-term match)", Speed::fast, 0.0f, false, true },
                { "pump.medium.steady.longterm", "Pumping: gain swing above 1 kHz from a kick under steady noise (Medium, Steady level and Long-term match)", Speed::medium, 0.0f, true, true },
                { "pump.medium.longterm.fullreach", "Pumping: gain swing above 1 kHz from a kick under steady noise (Medium, Long-term match and Full reach)", Speed::medium, 0.0f, false, true, true },
                { "pump.fast.longterm.fullreach", "Pumping: gain swing above 1 kHz from a kick under steady noise (Fast, Long-term match and Full reach)", Speed::fast, 0.0f, false, true, true },
                { "pump.medium.steady.longterm.fullreach", "Pumping: gain swing above 1 kHz from a kick under steady noise (Medium, Steady level, Long-term match and Full reach)", Speed::medium, 0.0f, true, true, true },
                { "pump.medium.longterm.fullreach.precise", "Pumping: gain swing above 1 kHz from a kick under steady noise (Medium, Long-term match, Full reach and Precise)", Speed::medium, 0.0f, false, true, true, true },
                { "pump.fast.longterm.fullreach.precise", "Pumping: gain swing above 1 kHz from a kick under steady noise (Fast, Long-term match, Full reach and Precise)", Speed::fast, 0.0f, false, true, true, true },
                { "pump.medium.steady.longterm.fullreach.precise", "Pumping: gain swing above 1 kHz from a kick under steady noise (Medium, Steady level, Long-term match, Full reach and Precise)", Speed::medium, 0.0f, true, true, true, true },
                { "pump.medium.longterm.fullreach.precise.bandfit", "Pumping: gain swing above 1 kHz from a kick under steady noise (Medium, Long-term match, Full reach, Precise and Band fit)", Speed::medium, 0.0f, false, true, true, true, true },
                { "pump.fast.longterm.fullreach.precise.bandfit", "Pumping: gain swing above 1 kHz from a kick under steady noise (Fast, Long-term match, Full reach, Precise and Band fit)", Speed::fast, 0.0f, false, true, true, true, true },
                { "pump.medium.steady.longterm.fullreach.precise.bandfit", "Pumping: gain swing above 1 kHz from a kick under steady noise (Medium, Steady level, Long-term match, Full reach, Precise and Band fit)", Speed::medium, 0.0f, true, true, true, true, true },
            };

            for (const auto& c : cases)
            {
                auto p = defaults();
                p.speed = c.speed;
                p.squashDb = c.squash;
                p.steadyLevel = c.steady;
                p.longTermMatch = c.longTerm;
                p.fullReach = c.reach;
                p.preciseMatch = c.precise;
                p.bandFit = c.fit;
                std::vector<double> track;
                std::size_t blocks = 0;
                const auto settleBlocks = static_cast<std::size_t> (settle * rate / 256.0);
                render ({ kickNoise }, rate, p, 256, true, [&] (const ToneShaper& s)
                {
                    if (++blocks < settleBlocks)
                        return;
                    const auto& core = s.activePath().core();
                    const auto& gains = core.bandGainsDb();
                    const auto& hz = core.layout().centresHz();
                    double sum = 0.0;
                    int n = 0;
                    for (std::size_t b = 0; b < gains.size(); ++b)
                        if (hz[b] >= 1000.0f && hz[b] <= 16000.0f)
                        {
                            sum += gains[b];
                            ++n;
                        }
                    track.push_back (n > 0 ? sum / n : 0.0);
                });

                const auto [lo, hi] = std::minmax_element (track.begin(), track.end());
                add (c.id, c.what, track.empty() ? 0.0 : *hi - *lo, "dB p-p");
            }

            const auto drums = corpus::drums (rate, seconds);
            // Default, Steady level, Long-term match.
            struct Option { const char* suffix; const char* label; bool steady; bool longTerm; bool reach = false; bool precise = false; bool fit = false; };
            const Option options[] { { "", "", false, false }, { ".steady", ", Steady level", true, false }, { ".longterm", ", Long-term match", false, true },
                                     { ".longterm.fullreach", ", Long-term match and Full reach", false, true, true },
                                     { ".longterm.fullreach.precise", ", Long-term match, Full reach and Precise", false, true, true, true },
                                     { ".longterm.fullreach.precise.bandfit", ", Long-term match, Full reach, Precise and Band fit", false, true, true, true, true } };

            for (const auto& option : options)
            for (const auto speed : { Speed::fast, Speed::medium })
            {
                auto p = defaults();
                p.speed = speed;
                p.steadyLevel = option.steady;
                p.longTermMatch = option.longTerm;
                p.fullReach = option.reach;
                p.preciseMatch = option.precise;
                p.bandFit = option.fit;
                std::vector<std::vector<double>> history;
                std::size_t blocks = 0;
                const auto settleBlocks = static_cast<std::size_t> (settle * rate / 256.0);
                std::vector<float> hz;
                render ({ drums }, rate, p, 256, true, [&] (const ToneShaper& s)
                {
                    if (++blocks < settleBlocks)
                        return;
                    const auto& core = s.activePath().core();
                    hz = core.layout().centresHz();
                    history.emplace_back (core.bandGainsDb().begin(), core.bandGainsDb().end());
                });

                double sumStd = 0.0;
                int n = 0;
                for (std::size_t b = 0; ! history.empty() && b < history[0].size(); ++b)
                {
                    if (! inScoredRange (hz[b]))
                        continue;
                    double mean = 0.0, sq = 0.0;
                    for (const auto& h : history) mean += h[b];
                    mean /= static_cast<double> (history.size());
                    for (const auto& h : history) sq += (h[b] - mean) * (h[b] - mean);
                    sumStd += std::sqrt (sq / static_cast<double> (history.size()));
                    ++n;
                }
                add (std::string (speed == Speed::fast ? "movement.drums.fast" : "movement.drums.medium") + option.suffix,
                     std::string ("Gain movement on drums, mean per-band standard deviation (") + (speed == Speed::fast ? "Fast" : "Medium")
                         + option.label + ")",
                     n > 0 ? sumStd / n : 0.0, "dB");
            }
        }

        // 3a. Responsiveness (responsiveness()): how fast the band gains follow a real change in
        //     balance, the other side of gain movement (following fast is what makes gains move).
        //     Pink noise whose balance switches between dark and bright at the same level; t50 and
        //     t90 are when half and nine tenths of each change are covered. The shape figures take
        //     each set of gains' mean out first, so only the balance counts, not the level offset
        //     (which Steady level moves slowly on purpose).
        {
            struct Case { std::string suffix; std::string label; ToneShaperParameters p; bool longTerm; bool drums = false; };
            std::vector<Case> cases;
            for (const auto speed : { Speed::fast, Speed::medium, Speed::slow })
            {
                auto p = defaults();
                p.speed = speed;
                const std::string name = speed == Speed::fast ? "fast" : speed == Speed::medium ? "medium" : "slow";
                const std::string label = speed == Speed::fast ? "Fast" : speed == Speed::medium ? "Medium" : "Slow";
                cases.push_back ({ "." + name, label, p, false });

                if (speed != Speed::slow)
                {
                    auto steady = p;
                    steady.steadyLevel = true;
                    cases.push_back ({ "." + name + ".steady", label + ", Steady level", steady, false });

                    auto fresh = newInstance (0.5f);
                    fresh.speed = speed;
                    cases.push_back ({ "." + name + ".newinstance", label + ", a new instance's settings", fresh, true });
                }
            }

            // The same on the synthetic drums, the material gain movement is measured on (row 3):
            // a follower that slows down on busy material would look quick on noise alone.
            for (const auto speed : { Speed::fast, Speed::medium })
            {
                const std::string name = speed == Speed::fast ? "fast" : "medium";
                const std::string label = speed == Speed::fast ? "Fast" : "Medium";
                auto steady = defaults();
                steady.speed = speed;
                steady.steadyLevel = true;
                cases.push_back ({ ".drums." + name + ".steady", label + ", Steady level, drums", steady, false, true });

                auto fresh = newInstance (0.5f);
                fresh.speed = speed;
                cases.push_back ({ ".drums." + name + ".newinstance", label + ", a new instance's settings, drums", fresh, true, true });
            }

            for (const auto& c : cases)
            {
                // The sections must be several times the slowest t90, or the times come out cut
                // short (responsiveness()): 12 s covers Slow (t90 about 4 s) and 24 s a new
                // instance's settings on noise (Long-term match averages over 6 s); on the drums
                // the gains take about 13 s to cover nine tenths of a change at Fast there, so
                // they get 48 s (longer sections give the same times within their scatter;
                // --quick's are shorter). The drums fluctuate far more than noise, so they get
                // twice as many sections, their changes spread through the bar. At a new
                // instance's settings the balance's last tenth crawls on them, so its first
                // crossing would depend on where the beats fall and on the drum noise after each
                // change: each figure there is the median over five renders, the drums started
                // 0, 10.2, 20.4, 30.6 and 40.8 s in (0, 0.2 ... 0.8 s into their bar), and t90 is
                // read off r averaged over 0.5 s. Even so the balance's t90 at Fast is a draw of
                // about 4.8 s (4.3 to 5.3 s, sd 0.17 s, over 33 sets of five scratch renders, the
                // drums' seed and starts varied; 4.67 s here): r falls about 0.02 a second there,
                // so treat a move of under about 0.5 s in it as noise, not a change in behaviour.
                const auto sectionSeconds = c.longTerm ? (quick ? 16.0 : (c.drums ? 48.0 : 24.0)) : (quick ? 8.0 : 12.0);
                const auto sections = (quick ? 4 : 6) * (c.drums ? 2 : 1);
                const auto steadied = c.longTerm && c.drums;
                const auto r = responsiveness (c.p, rate, sectionSeconds, sections, c.drums, steadied ? 5 : 1, steadied ? 0.5 : 0.0);

                // Their descriptions name that reading, so they are not taken for one render read
                // off r itself, as the drums with Steady level alone are.
                const std::string how = steadied ? "; the median of five renders" : "";
                const std::string how90 = steadied ? "; the median of five renders, read off r averaged over 0.5 s" : "";

                for (const auto shapeOnly : { false, true })
                {
                    const auto& t = shapeOnly ? r.shape : r.gains;
                    const std::string kind = shapeOnly ? ".shape" : "";
                    const std::string what = shapeOnly ? "the balance (level offset taken out)" : "the band gains";
                    const std::string covers = shapeOnly ? " covers " : " cover ";
                    add ("respond.t50" + kind + c.suffix, "Responsiveness: seconds until " + what + covers + "half of a change in balance (" + c.label + how + ")", t.t50, "s");
                    add ("respond.t90" + kind + c.suffix, "Responsiveness: seconds until " + what + covers + "nine tenths of a change in balance (" + c.label + how90 + ")", t.t90, "s");
                    add ("respond.change" + kind + c.suffix, "Responsiveness: RMS change of " + what + " between the dark and bright sections (" + c.label + how + ")", t.changeDb, "dB");
                }
            }
        }

        // 3a, as heard (heardResponsiveness()): the same switches, read from the EQ the music
        //     actually gets (clicks on the input, the noise on the sidechain), so look-ahead and
        //     each Quality's apply path count: Normal and High apply a frame's gains to that
        //     frame, about half a frame ahead of when the analysis has heard it all; Low latency
        //     computes Normal's gains and glides its filters to them after the frame. The lead
        //     is how far ahead of the computed gains the music gets the balance (at t50).
        {
            struct Path { const char* name; const char* label; Quality quality; bool clean; };
            const Path paths[] { { "lowlat", "Low latency", Quality::lowLatency, false },
                                 { "normal", "Normal", Quality::normal, false },
                                 { "normal.clean", "Normal, Clean", Quality::normal, true },
                                 { "high", "High", Quality::high, false } };

            for (const auto speed : { Speed::fast, Speed::medium })
            for (const auto& path : paths)
            {
                auto p = defaults (path.quality);
                p.speed = speed;
                p.clean = path.clean;
                const auto r = heardResponsiveness (p, rate, quick ? 4.0 : 6.0, quick ? 4 : 6, static_cast<std::size_t> (quick ? 512 : 256));

                const std::string suffix = std::string (speed == Speed::fast ? ".fast." : ".medium.") + path.name;
                const std::string label = std::string (speed == Speed::fast ? "Fast, " : "Medium, ") + path.label;
                add ("respond.heard.t50.shape" + suffix, "Responsiveness as heard: seconds until the balance the music gets (level offset taken out) covers half of a change in balance (" + label + ")", r.shape.t50, "s", 3);
                add ("respond.heard.t90.shape" + suffix, "Responsiveness as heard: seconds until the balance the music gets (level offset taken out) covers nine tenths of a change in balance (" + label + ")", r.shape.t90, "s", 3);
                add ("respond.heard.t50" + suffix, "Responsiveness as heard: seconds until the EQ the music gets covers half of a change in balance (" + label + ")", r.gains.t50, "s", 3);
                add ("respond.heard.t90" + suffix, "Responsiveness as heard: seconds until the EQ the music gets covers nine tenths of a change in balance (" + label + ")", r.gains.t90, "s", 3);
                add ("respond.heard.change.shape" + suffix, "Responsiveness as heard: RMS change of the balance the music gets between the dark and bright sections (" + label + ")", r.shape.changeDb, "dB");
                add ("respond.heard.lead" + suffix, "Responsiveness as heard: seconds the balance reaches the music ahead of the computed gains (their t50 less its t50; " + label + ")", r.lead, "s", 3);
            }
        }

        // 3b. The settings a new instance has (Steady, and Long-term with Full reach, Precise
        //     and Band fit): pumping once Long-term match has settled, and how long it takes
        //     to settle after a reset (as when the plug-in is prepared, which hosts usually do before an offline bounce).
        {
            const auto allLongTerm = [&] (Speed speed, bool longTerm)
            {
                auto p = defaults();
                p.speed = speed;
                p.steadyLevel = true;
                p.longTermMatch = longTerm;
                p.fullReach = longTerm;
                p.preciseMatch = longTerm;
                p.bandFit = longTerm;
                return p;
            };

            // The noise and kick for twice as long, scored on the second half only. The pump.*
            // figures above start 5 s in, while Long-term match is still settling, so with it
            // on they count its settling as well as what the kick does.
            const auto kickNoise = corpus::noiseAndKick (rate, 2.0 * seconds);
            struct Case { const char* id; const char* what; Speed speed; bool longTerm; };
            const Case cases[] {
                { "pump.medium.steady.settled", "Pumping once settled: second half of a noise and kick twice as long (Medium, Steady level)", Speed::medium, false },
                { "pump.fast.steady.settled", "Pumping once settled: second half of a noise and kick twice as long (Fast, Steady level)", Speed::fast, false },
                { "pump.medium.steady.longterm.fullreach.precise.bandfit.settled", "Pumping once settled: second half of a noise and kick twice as long (Medium, Steady level, Long-term match, Full reach, Precise and Band fit)", Speed::medium, true },
                { "pump.fast.steady.longterm.fullreach.precise.bandfit.settled", "Pumping once settled: second half of a noise and kick twice as long (Fast, Steady level, Long-term match, Full reach, Precise and Band fit)", Speed::fast, true },
            };

            for (const auto& c : cases)
            {
                std::vector<double> track;
                std::size_t blocks = 0;
                const auto skipBlocks = static_cast<std::size_t> (seconds * rate / 256.0);
                render ({ kickNoise }, rate, allLongTerm (c.speed, c.longTerm), 256, true, [&] (const ToneShaper& s)
                {
                    if (++blocks < skipBlocks)
                        return;
                    const auto& core = s.activePath().core();
                    const auto& gains = core.bandGainsDb();
                    const auto& hz = core.layout().centresHz();
                    double sum = 0.0;
                    int n = 0;
                    for (std::size_t b = 0; b < gains.size(); ++b)
                        if (hz[b] >= 1000.0f && hz[b] <= 16000.0f)
                        {
                            sum += gains[b];
                            ++n;
                        }
                    track.push_back (n > 0 ? sum / n : 0.0);
                });

                const auto [lo, hi] = std::minmax_element (track.begin(), track.end());
                add (c.id, c.what, track.empty() ? 0.0 : *hi - *lo, "dB p-p");
            }

            // Settling: drums from a reset, each band's gain averaged over each second. The
            // settled balance is the mean of the last quarter; the figure is when the last
            // second with any scored band more than 1 dB from it ends (0 if none).
            const auto drumsSeconds = quick ? 24.0 : 40.0;
            const auto drums = corpus::drums (rate, drumsSeconds);
            for (const auto longTerm : { false, true })
            for (const auto speed : { Speed::medium, Speed::fast })
            {
                const auto blocksPerSecond = static_cast<std::size_t> (rate / 256.0);
                std::vector<std::vector<double>> seconds1;
                std::vector<double> sum;
                std::vector<float> hz;
                std::size_t blocks = 0;
                render ({ drums }, rate, allLongTerm (speed, longTerm), 256, true, [&] (const ToneShaper& s)
                {
                    const auto& core = s.activePath().core();
                    const auto& gains = core.bandGainsDb();
                    hz = core.layout().centresHz();
                    sum.resize (gains.size(), 0.0);
                    for (std::size_t b = 0; b < gains.size(); ++b)
                        sum[b] += gains[b];
                    if (++blocks % blocksPerSecond == 0)
                    {
                        for (auto& v : sum)
                            v /= static_cast<double> (blocksPerSecond);
                        seconds1.push_back (sum);
                        std::fill (sum.begin(), sum.end(), 0.0);
                    }
                });

                const auto lastQuarter = seconds1.size() - seconds1.size() / 4;
                std::vector<double> settled (hz.size(), 0.0);
                for (std::size_t t = lastQuarter; t < seconds1.size(); ++t)
                    for (std::size_t b = 0; b < settled.size(); ++b)
                        settled[b] += seconds1[t][b] / static_cast<double> (seconds1.size() - lastQuarter);

                std::size_t settledAfter = 0;
                for (std::size_t t = 0; t < lastQuarter; ++t)
                    for (std::size_t b = 0; b < settled.size(); ++b)
                        if (inScoredRange (hz[b]) && std::abs (seconds1[t][b] - settled[b]) > 1.0)
                            settledAfter = t + 1;

                const auto* speedName = speed == Speed::fast ? "Fast" : "Medium";
                add (std::string ("settle.drums.") + (speed == Speed::fast ? "fast" : "medium") + ".steady" + (longTerm ? ".longterm.fullreach.precise.bandfit" : ""),
                     std::string ("Settling after a reset: seconds until every band's 1 s mean gain stays within 1 dB of its settled value, drums (")
                         + speedName + ", Steady level" + (longTerm ? ", Long-term match, Full reach, Precise and Band fit" : "") + ")",
                     static_cast<double> (settledAfter), "s");
            }
        }

        // 3c. The gain range the display has to show (gain.*): the band gains publishDisplay()
        //     sends as gainDb, read after every 256-sample block of each source rendered once
        //     from a reset (the synthetic sources at the harness's length, the real excerpts
        //     once). Until scorecard row 22 the display mapped +/-15 dB to 0.42 of its height
        //     either side of the middle, so its panel ended at +/-17.86 dB; gain.offpanel.before.*
        //     is the share of blocks with any band beyond that, counted from Long-term match's
        //     2 s warm-up to the input's end (gainRange()), leaving out the warm-up and the
        //     silence a render appends, which would weigh more in a short source than a long
        //     one (the synthetic sources' shares still differ between the full run and
        //     --quick: their gains keep changing after the first 2 s).
        {
            const auto oldPanelEdgeDb = 15.0 / 0.42 * 0.5;
            struct Source { std::string id; std::string name; Signal signal; };
            std::vector<Source> sources;
            sources.push_back ({ "vocal", "vocal", corpus::vocal (rate, seconds) });
            sources.push_back ({ "drums", "drums", corpus::drums (rate, seconds) });
            sources.push_back ({ "bass", "bass", corpus::bass (rate, seconds) });
            sources.push_back ({ "mix", "mix", corpus::mix (rate, seconds) });
            for (const char* id : { "vocal", "drums", "bass", "mix" })
            {
                double fileRate = 0.0;
                auto excerpt = readWavMono (realCorpusDirectory() + "/real_" + id + ".wav", fileRate);
                if (! excerpt.empty() && fileRate == rate)
                    sources.push_back ({ std::string ("real.") + id, std::string ("real ") + id, std::move (excerpt) });
            }

            auto defaults100 = defaults();
            defaults100.amount = 1.0f;
            auto squash12 = newInstance (1.0f);
            squash12.squashDb = Squash::maxRangeDb;
            struct Setting { std::string id; std::string label; ToneShaperParameters p; };
            const Setting settings[] { { "defaults100", "the defaults old sessions play with, Amount 100%", defaults100 },
                                       { "newinstance", "a new instance's settings (Amount 50%)", newInstance (0.5f) },
                                       { "newinstance100", "a new instance's settings at Amount 100%", newInstance (1.0f) },
                                       { "newinstance100.squash12", "a new instance's settings at Amount 100%, Squash 12 dB", squash12 } };

            // The engine's own limits: the balance within Full reach's guard, Squash below it.
            add ("gain.limit.boost", "Highest gain the engine can apply (Full reach's guard)", GainComputer::fullReachGuardDb, "dB");
            add ("gain.limit.cut", "Lowest gain the engine can apply (Full reach's guard less Squash's whole range)",
                 -(GainComputer::fullReachGuardDb + Squash::maxRangeDb), "dB");

            for (const auto& setting : settings)
            {
                auto boostMax = -std::numeric_limits<double>::infinity(), boostMin = std::numeric_limits<double>::infinity();
                auto cutMin = std::numeric_limits<double>::infinity(), cutMax = -std::numeric_limits<double>::infinity();
                double offMax = 0.0;

                for (const auto& source : sources)
                {
                    const auto r = gainRange (source.signal, rate, setting.p, oldPanelEdgeDb);
                    boostMax = std::max (boostMax, r.peakBoostDb);
                    boostMin = std::min (boostMin, r.peakBoostDb);
                    cutMin = std::min (cutMin, r.peakCutDb);
                    cutMax = std::max (cutMax, r.peakCutDb);
                    offMax = std::max (offMax, r.offPanelShare);

                    if (setting.id == "newinstance")
                    {
                        add ("gain.peak.boost." + source.id + ".newinstance", "Highest band gain in any block, " + source.name + ", " + setting.label, r.peakBoostDb, "dB");
                        add ("gain.peak.cut." + source.id + ".newinstance", "Lowest band gain in any block, " + source.name + ", " + setting.label, r.peakCutDb, "dB");
                    }
                    if (setting.id == "newinstance" || setting.id == "newinstance100")
                        add ("gain.offpanel.before." + source.id + "." + setting.id, "Share of blocks after the first 2 s with a band beyond the old display's +/-17.86 dB, " + source.name + ", " + setting.label,
                             100.0 * r.offPanelShare, "%");
                }

                if (sources.empty())
                    continue;
                add ("gain.peak.boost.max." + setting.id, "Highest band gain over the corpus (the most any source reached), " + setting.label, boostMax, "dB");
                add ("gain.peak.boost.min." + setting.id, "Lowest of the sources' highest band gains, " + setting.label, boostMin, "dB");
                add ("gain.peak.cut.min." + setting.id, "Lowest band gain over the corpus (the deepest cut any source reached), " + setting.label, cutMin, "dB");
                add ("gain.peak.cut.max." + setting.id, "Highest of the sources' lowest band gains (the shallowest deepest cut), " + setting.label, cutMax, "dB");
                add ("gain.offpanel.before.max." + setting.id, "Largest share of blocks after the first 2 s, over the corpus, with a band beyond the old display's +/-17.86 dB, " + setting.label,
                     100.0 * offMax, "%");
            }

            // Where the gains settle (each band's gain averaged over the last 4 s of the excerpt,
            // rendered once from a reset) at a new instance's settings, Amount 50%: Long-term
            // match with Full reach lifting the nearly empty top of the raw DI bass (Universal)
            // and the nearly empty bottom of the raw vocal through Vocal (scorecard, Simon's calls).
            const auto settledRange = [&] (const std::string& id, const std::string& label, const Signal& signal, const ToneShaperParameters& p,
                                            const std::vector<std::tuple<std::string, std::string, double, double>>& ranges)
            {
                const auto gains = settledBandGains (signal, rate, p, 4.0);
                const auto centres = bandCentres (rate);
                for (const auto& [rangeId, rangeLabel, low, high] : ranges)
                {
                    auto lowest = std::numeric_limits<double>::infinity(), highest = -std::numeric_limits<double>::infinity();
                    for (std::size_t b = 0; b < std::min (gains.size(), centres.size()); ++b)
                        if (centres[b] >= low && centres[b] <= high)
                        {
                            lowest = std::min (lowest, gains[b]);
                            highest = std::max (highest, gains[b]);
                        }
                    if (! std::isfinite (lowest))
                        continue;
                    add ("gain.settled." + id + "." + rangeId + ".min", "Least settled gain of the bands centred " + rangeLabel + ", " + label, lowest, "dB");
                    add ("gain.settled." + id + "." + rangeId + ".max", "Most settled gain of the bands centred " + rangeLabel + ", " + label, highest, "dB");
                }
            };
            for (const auto& source : sources)
            {
                if (source.id == "real.bass")
                    settledRange ("real.bass.newinstance", "real bass, a new instance's settings (Amount 50%, Universal), the last 4 s",
                                  source.signal, newInstance (0.5f),
                                  { { "2to8k", "from 2 to 8 kHz", 2000.0, 8000.0 }, { "8to20k", "from 8 to 20 kHz", 8000.0, 20500.0 } });
                if (source.id == "real.vocal")
                    settledRange ("real.vocal.vocalprofile.newinstance", "real vocal through Vocal, a new instance's settings (Amount 50%), the last 4 s",
                                  source.signal, newInstance (0.5f, TargetProfile::vocal),
                                  { { "55to155", "from 55 to 155 Hz (the second to fourth)", 55.0, 155.0 } });
            }
        }

        // 3d. The display's Gain line against what a steady tone hears (display.gainline.*): a
        //     key the engine analyses holds the band gains still while tones play through
        //     (gainLineAgainstHeard()), at the defaults (Normal) and at a new instance's settings
        //     (Clean), Amount 50%. How far the gain heard is from the line drawn now (the
        //     engine's band-to-bin rule) and from the straight lines earlier betas drew: the
        //     largest difference over every tone and above 300 Hz, and the RMS difference over
        //     the tones up to 300 Hz, where the band centres are only a few bins apart; and the
        //     largest step between neighbouring bands in the frame held.
        {
            auto plain = defaults();
            plain.sidechain = true;
            auto fresh = newInstance (0.5f);
            fresh.sidechain = true;
            struct Setting { std::string id; std::string label; ToneShaperParameters p; };
            const auto tones = gainLineTones();
            for (const auto& setting : { Setting { "default", "the defaults (Normal, Amount 50%)", plain },
                                         Setting { "newinstance", "a new instance's settings (Clean, Amount 50%)", fresh } })
            {
                const auto line = gainLineAgainstHeard (setting.p, tones);
                double now = 0.0, before = 0.0, nowAbove = 0.0, beforeAbove = 0.0, nowLow = 0.0, beforeLow = 0.0;
                std::size_t low = 0;
                for (const auto& t : line.tones)
                {
                    const auto drawn = std::abs (t.drawnDb - t.heardDb), straight = std::abs (t.beforeDb - t.heardDb);
                    now = std::max (now, drawn);
                    before = std::max (before, straight);
                    if (t.hz > 300.0)
                    {
                        nowAbove = std::max (nowAbove, drawn);
                        beforeAbove = std::max (beforeAbove, straight);
                    }
                    else
                    {
                        nowLow += drawn * drawn;
                        beforeLow += straight * straight;
                        ++low;
                    }
                }
                const auto rms = [low] (double sum) { return low > 0 ? std::sqrt (sum / static_cast<double> (low)) : 0.0; };
                add ("display.gainline.error.max." + setting.id, "Gain line drawn against the gain a steady tone hears, largest difference, 20 Hz-20 kHz, " + setting.label, now, "dB");
                add ("display.gainline.error.max." + setting.id + ".before", "The same for the straight lines earlier betas drew, " + setting.label, before, "dB");
                add ("display.gainline.error.rms.below300." + setting.id, "Gain line drawn against the gain heard, RMS difference over the tones up to 300 Hz, " + setting.label, rms (nowLow), "dB");
                add ("display.gainline.error.rms.below300." + setting.id + ".before", "The same for the straight lines earlier betas drew, " + setting.label, rms (beforeLow), "dB");
                add ("display.gainline.error.max.above300." + setting.id, "Gain line drawn against the gain heard, largest difference above 300 Hz, " + setting.label, nowAbove, "dB");
                add ("display.gainline.error.max.above300." + setting.id + ".before", "The same for the straight lines earlier betas drew, " + setting.label, beforeAbove, "dB");
                add ("display.gainline.frame.maxstep." + setting.id, "Largest step between neighbouring bands in the frame held, " + setting.label, line.largestStepDb, "dB");
            }
        }

        // 4. Artefacts per Quality mode: THD+N, inharmonic spurs (aliasing) with Colour, pre-ringing
        //    and phase, null at Amount 0, latency.
        {
            const auto sineSeconds = quick ? 4.0 : 6.0;
            const auto sine1k = testing::sine (static_cast<std::size_t> (rate * sineSeconds), 1000.0, rate, 0.25f);
            const auto sineHigh = testing::sine (static_cast<std::size_t> (rate * sineSeconds), 6997.0, rate, 0.5f);
            // The steady part: 2 s ending 0.5 s before the end, clear of the start and of the end
            // (a linear-phase path's output there already hears the input stopping).
            const auto lastPart = [&] (const Signal& s)
            {
                const auto end = s.end() - static_cast<std::ptrdiff_t> (rate * 0.5);
                return Signal (end - static_cast<std::ptrdiff_t> (rate * 2.0), end);
            };

            const auto noise = corpus::bumpedNoise (rate, 8.0, 0.1f);
            auto clicked = noise;
            const auto clickAt = static_cast<std::size_t> (6.0 * rate);
            clicked[clickAt] += 1.0f;
            // A click 20 dB down barely moves the analysis, so what arrives before it is the
            // filter's own ringing rather than the gains reacting to the click (a frame's
            // gains reach back over the whole frame, which is look-ahead in any mode that
            // waits for the frame).
            auto clickedSmall = noise;
            clickedSmall[clickAt] += 0.1f;

            const auto mixDry = corpus::mix (rate, seconds);

            for (const auto& variant : allVariants)
            {
                const auto q = variant.quality;
                const auto defaults = [&] (Quality) { auto d = measure::defaults (q); d.phase = variant.phase; d.clean = variant.clean; return d; };
                const std::string name = variantName (variant);
                const std::string label = variantLabel (variant);

                auto p = defaults (q);
                add ("thdn." + name, "THD+N, 1 kHz at -12 dBFS, " + label, thdPlusNoiseDb (lastPart (render ({ sine1k }, rate, p)[0]), 1000.0, rate), "dB");
                p.colour = 0.5f;
                add ("thdn.colour50." + name, "THD+N, 1 kHz at -12 dBFS, Colour 50%, " + label, thdPlusNoiseDb (lastPart (render ({ sine1k }, rate, p)[0]), 1000.0, rate), "dB");
                p.colour = 1.0f;
                add ("alias.colour100." + name, "Inharmonic spurs (aliasing), 7 kHz at -6 dBFS, Colour 100%, " + label, inharmonicDb (lastPart (render ({ sineHigh }, rate, p)[0]), 6997.0, rate), "dB");

                auto slow = defaults (q);
                slow.speed = Speed::slow;
                const auto a = render ({ noise }, rate, slow)[0];
                const auto b = render ({ clicked }, rate, slow)[0];
                const auto from = clickAt - static_cast<std::size_t> (0.2 * rate);
                const auto to = std::min (b.size(), clickAt + static_cast<std::size_t> (0.2 * rate));
                Signal h (to - from);
                for (std::size_t i = from; i < to; ++i)
                    h[i - from] = b[i] - a[i];
                const auto imp = impulseFigures (h, clickAt - from, rate);
                add ("prering.energy." + name, "Pre-ringing energy (share arriving before the click), " + label, imp.preRingEnergyDb, "dB");
                add ("prering.ms." + name, "Pre-ringing length above -40 dB, " + label, imp.preRingMs, "ms");
                add ("phase.max." + name, "Largest phase shift from a pure delay, 50 Hz-15 kHz, correcting a +6 dB bump, " + label, imp.maxPhaseDeg, "deg");

                const auto c = render ({ clickedSmall }, rate, slow)[0];
                for (std::size_t i = from; i < to; ++i)
                    h[i - from] = c[i] - a[i];
                add ("prering.filter." + name, "Pre-ringing energy of the filter alone (a click 20 dB down, which barely moves the gains), " + label,
                     impulseFigures (h, clickAt - from, rate).preRingEnergyDb, "dB");

                auto zero = defaults (q);
                zero.amount = 0.0f;
                add ("null.amount0." + name, "Null against the input at Amount 0, " + label, residualDb (render ({ mixDry }, rate, zero)[0], mixDry), "dB");
                zero.longTermMatch = true;
                add ("null.amount0.longterm." + name, "Null against the input at Amount 0, Long-term match, " + label, residualDb (render ({ mixDry }, rate, zero)[0], mixDry), "dB");
                zero.fullReach = true;
                add ("null.amount0.longterm.fullreach." + name, "Null against the input at Amount 0, Long-term match and Full reach, " + label, residualDb (render ({ mixDry }, rate, zero)[0], mixDry), "dB");
                zero.preciseMatch = true;
                add ("null.amount0.longterm.fullreach.precise." + name, "Null against the input at Amount 0, Long-term match, Full reach and Precise, " + label, residualDb (render ({ mixDry }, rate, zero)[0], mixDry), "dB");
                zero.bandFit = true;
                add ("null.amount0.longterm.fullreach.precise.bandfit." + name, "Null against the input at Amount 0, Long-term match, Full reach, Precise and Band fit, " + label, residualDb (render ({ mixDry }, rate, zero)[0], mixDry), "dB");

                // The artefacts again with the long-term options, whose curves are sharper: a
                // sharper curve has a longer impulse response, so it could ring (or alias in the
                // STFT) more.
                for (const auto level : { 0, 1, 2 })
                {
                    const auto fine = level >= 1;
                    const std::string suffix = level == 2 ? ".longterm.fullreach.precise.bandfit." : fine ? ".longterm.fullreach.precise." : ".longterm.fullreach.";
                    const std::string what = level == 2 ? ", Long-term match, Full reach, Precise and Band fit, " : fine ? ", Long-term match, Full reach and Precise, " : ", Long-term match and Full reach, ";
                    auto lt = defaults (q);
                    lt.longTermMatch = lt.fullReach = true;
                    lt.preciseMatch = fine;
                    lt.bandFit = level == 2;
                    add ("thdn" + suffix + name, "THD+N, 1 kHz at -12 dBFS" + what + label, thdPlusNoiseDb (lastPart (render ({ sine1k }, rate, lt)[0]), 1000.0, rate), "dB");
                    lt.speed = Speed::slow;
                    const auto la = render ({ noise }, rate, lt)[0];
                    const auto lb = render ({ clicked }, rate, lt)[0];
                    const auto lc = render ({ clickedSmall }, rate, lt)[0];
                    for (std::size_t i = from; i < to; ++i)
                        h[i - from] = lb[i] - la[i];
                    const auto ltImp = impulseFigures (h, clickAt - from, rate);
                    add ("prering.energy" + suffix + name, "Pre-ringing energy (share arriving before the click)" + what + label, ltImp.preRingEnergyDb, "dB");
                    add ("phase.max" + suffix + name, "Largest phase shift from a pure delay, 50 Hz-15 kHz, correcting a +6 dB bump" + what + label, ltImp.maxPhaseDeg, "deg");
                    for (std::size_t i = from; i < to; ++i)
                        h[i - from] = lc[i] - la[i];
                    add ("prering.filter" + suffix + name, "Pre-ringing energy of the filter alone (a click 20 dB down)" + what + label,
                         impulseFigures (h, clickAt - from, rate).preRingEnergyDb, "dB");
                }

                // Pre-ringing with a new instance's settings (Steady, the four long-term
                // options and Clean), and with Steady alone, in each phase: Steady changes how
                // far a click's frame moves the gains, which is most of what arrives early in
                // Minimum phase.
                if (variant.clean && q != Quality::lowLatency)
                {
                    for (const auto all : { false, true })
                    {
                        auto ni = all ? newInstance (0.5f) : defaults (q);
                        ni.quality = q;
                        ni.phase = variant.phase;
                        ni.clean = true;
                        ni.steadyLevel = true;
                        ni.speed = Speed::slow;
                        const auto na = render ({ noise }, rate, ni)[0];
                        const auto nb = render ({ clicked }, rate, ni)[0];
                        for (std::size_t i = from; i < to; ++i)
                            h[i - from] = nb[i] - na[i];
                        const std::string tag = all ? ".newinstance." : ".steady.";
                        const std::string what = all ? ", a new instance's settings, " : ", Steady level, ";
                        add ("prering.energy" + tag + name, "Pre-ringing energy (share arriving before the click)" + what + label,
                             impulseFigures (h, clickAt - from, rate).preRingEnergyDb, "dB");
                    }
                }

                // Latency: the measured delay of the raw output against the input, less the
                // reported latency, at three rates (the worst error).
                long worst = 0;
                for (const auto r : { 44100.0, 48000.0, 96000.0 })
                {
                    const auto in = corpus::mix (r, 4.0);
                    const auto raw = render ({ in }, r, defaults (q), 256, false)[0];
                    const auto lag = compare::findLag (in, raw, static_cast<long> (r / 2));
                    const auto error = lag - ToneShaper::latencyFor (q, r);
                    if (std::abs (error) > std::abs (worst))
                        worst = error;
                }
                add ("latency.error." + name, "Measured minus reported latency (worst of 44.1/48/96 kHz), " + label, static_cast<double> (worst), "samples");
                add ("latency.ms48." + name, "Latency at 48 kHz, " + label, 1000.0 * ToneShaper::latencyFor (q, 48000.0) / 48000.0, "ms");
            }
        }

        // 4b. Look-ahead off (.nolookahead): Normal and High apply to each frame the gains worked
        //     out four hops earlier, from audio that ends where the frame begins, so the EQ never
        //     moves ahead of what it reacts to. Section 4's figures look-ahead can move, on the same
        //     material and settings; section 3a's as heard; how far the EQ the music gets moves
        //     before a change reaches it, with Look-ahead on and off; and the target reached.
        {
            const auto noise = corpus::bumpedNoise (rate, 8.0, 0.1f);
            auto clicked = noise;
            const auto clickAt = static_cast<std::size_t> (6.0 * rate);
            clicked[clickAt] += 1.0f;
            auto clickedSmall = noise;
            clickedSmall[clickAt] += 0.1f;
            const auto mixDry = corpus::mix (rate, seconds);
            const auto from = clickAt - static_cast<std::size_t> (0.2 * rate);

            // A click's response: the render with it less the render without, around the click.
            const auto response = [&] (const Signal& without, const Signal& with)
            {
                const auto to = std::min (with.size(), clickAt + static_cast<std::size_t> (0.2 * rate));
                Signal h (to - from);
                for (std::size_t i = from; i < to; ++i)
                    h[i - from] = with[i] - without[i];
                return impulseFigures (h, clickAt - from, rate);
            };

            for (const auto& variant : allVariants)
            {
                const auto q = variant.quality;
                if (q == Quality::lowLatency)
                    continue;

                const auto off = [&]
                {
                    auto d = measure::defaults (q);
                    d.phase = variant.phase;
                    d.clean = variant.clean;
                    d.lookAhead = false;
                    return d;
                };
                const std::string name = variantName (variant) + ".nolookahead";
                const std::string label = variantLabel (variant) + ", Look-ahead off";

                auto slow = off();
                slow.speed = Speed::slow;
                const auto a = render ({ noise }, rate, slow)[0];
                const auto imp = response (a, render ({ clicked }, rate, slow)[0]);
                add ("prering.energy." + name, "Pre-ringing energy (share arriving before the click), " + label, imp.preRingEnergyDb, "dB");
                add ("prering.ms." + name, "Pre-ringing length above -40 dB, " + label, imp.preRingMs, "ms");
                add ("prering.filter." + name, "Pre-ringing energy of the filter alone (a click 20 dB down, which barely moves the gains), " + label,
                     response (a, render ({ clickedSmall }, rate, slow)[0]).preRingEnergyDb, "dB");

                if (variant.phase == Phase::minimum)
                {
                    auto lt = slow;
                    lt.longTermMatch = lt.fullReach = lt.preciseMatch = lt.bandFit = true;
                    const auto ltImp = response (render ({ noise }, rate, lt)[0], render ({ clicked }, rate, lt)[0]);
                    add ("prering.energy.longterm.fullreach.precise.bandfit." + name,
                         "Pre-ringing energy (share arriving before the click), Long-term match, Full reach, Precise and Band fit, " + label,
                         ltImp.preRingEnergyDb, "dB");
                    add ("prering.ms.longterm.fullreach.precise.bandfit." + name,
                         "Pre-ringing length above -40 dB, Long-term match, Full reach, Precise and Band fit, " + label, ltImp.preRingMs, "ms");
                }

                // As section 4 builds a new instance's settings for its Clean variants.
                if (variant.clean)
                {
                    auto ni = newInstance (0.5f);
                    ni.quality = q;
                    ni.phase = variant.phase;
                    ni.clean = true;
                    ni.steadyLevel = true;
                    ni.speed = Speed::slow;
                    ni.lookAhead = false;
                    const auto niImp = response (render ({ noise }, rate, ni)[0], render ({ clicked }, rate, ni)[0]);
                    add ("prering.energy.newinstance." + name, "Pre-ringing energy (share arriving before the click), a new instance's settings, " + label,
                         niImp.preRingEnergyDb, "dB");
                    add ("prering.ms.newinstance." + name, "Pre-ringing length above -40 dB, a new instance's settings, " + label, niImp.preRingMs, "ms");
                }

                auto zero = off();
                zero.amount = 0.0f;
                add ("null.amount0." + name, "Null against the input at Amount 0, " + label, residualDb (render ({ mixDry }, rate, zero)[0], mixDry), "dB");

                long worst = 0;
                for (const auto r : { 44100.0, 48000.0, 96000.0 })
                {
                    const auto in = corpus::mix (r, 4.0);
                    const auto raw = render ({ in }, r, off(), 256, false)[0];
                    const auto lag = compare::findLag (in, raw, static_cast<long> (r / 2));
                    const auto error = lag - ToneShaper::latencyFor (q, r);
                    if (std::abs (error) > std::abs (worst))
                        worst = error;
                }
                add ("latency.error." + name, "Measured minus reported latency (worst of 44.1/48/96 kHz), " + label, static_cast<double> (worst), "samples");
            }

            // Section 3a's EQ as heard, with Look-ahead off: the same material, grid and paths.
            struct Path { const char* name; const char* label; Quality quality; bool clean; };
            const Path paths[] { { "normal", "Normal", Quality::normal, false },
                                 { "normal.clean", "Normal, Clean", Quality::normal, true },
                                 { "high", "High", Quality::high, false },
                                 { "high.clean", "High, Clean", Quality::high, true } };

            for (const auto speed : { Speed::fast, Speed::medium })
            for (const auto& path : paths)
            {
                if (path.quality == Quality::high && path.clean)
                    continue;

                auto p = defaults (path.quality);
                p.speed = speed;
                p.clean = path.clean;
                p.lookAhead = false;
                const auto r = heardResponsiveness (p, rate, quick ? 4.0 : 6.0, quick ? 4 : 6, static_cast<std::size_t> (quick ? 512 : 256));

                const std::string suffix = std::string (speed == Speed::fast ? ".fast." : ".medium.") + path.name + ".nolookahead";
                const std::string label = std::string (speed == Speed::fast ? "Fast, " : "Medium, ") + path.label + ", Look-ahead off";
                add ("respond.heard.t50.shape" + suffix, "Responsiveness as heard: seconds until the balance the music gets (level offset taken out) covers half of a change in balance (" + label + ")", r.shape.t50, "s", 3);
                add ("respond.heard.t90.shape" + suffix, "Responsiveness as heard: seconds until the balance the music gets (level offset taken out) covers nine tenths of a change in balance (" + label + ")", r.shape.t90, "s", 3);
                add ("respond.heard.t50" + suffix, "Responsiveness as heard: seconds until the EQ the music gets covers half of a change in balance (" + label + ")", r.gains.t50, "s", 3);
                add ("respond.heard.t90" + suffix, "Responsiveness as heard: seconds until the EQ the music gets covers nine tenths of a change in balance (" + label + ")", r.gains.t90, "s", 3);
                add ("respond.heard.change.shape" + suffix, "Responsiveness as heard: RMS change of the balance the music gets between the dark and bright sections (" + label + ")", r.shape.changeDb, "dB");
                add ("respond.heard.lead" + suffix, "Responsiveness as heard: seconds the balance reaches the music ahead of the computed gains (their t50 less its t50; " + label + ")", r.lead, "s", 3);
            }

            // How far the EQ the music gets moves before a change in balance reaches it
            // (heardEarlyChangeDb(): the grid's clicks, and clicks 1 to 128 samples before the
            // change): with Look-ahead on, a frame's gains reach back over the frame; off, not
            // at all.
            for (const auto& path : paths)
            for (const auto ahead : { true, false })
            {
                auto p = defaults (path.quality);
                p.speed = Speed::fast;
                p.clean = path.clean;
                p.lookAhead = ahead;
                add (std::string ("respond.heard.early.fast.") + path.name + (ahead ? "" : ".nolookahead"),
                     std::string ("Largest change in the EQ the music gets ahead of a change in balance, at clicks up to a sample before it (as heard, in any band; Fast, ") + path.label + (ahead ? "" : ", Look-ahead off") + ")",
                     heardEarlyChangeDb (p, rate, static_cast<std::size_t> (quick ? 512 : 256)), "dB", 3);
            }

            // Section 1's target error at Amount 100%, by default and with the long-term options
            // and Clean, with Look-ahead off: the same sources and scoring.
            {
                const Signal sources[] { corpus::vocal (rate, seconds), corpus::drums (rate, seconds), corpus::bass (rate, seconds),
                                         corpus::mix (rate, seconds), corpus::bumpedNoise (rate, seconds, 0.1f) };
                double dryMean = 0.0, fullMean = 0.0, cleanFitFullMean = 0.0;
                for (const auto& s : sources)
                {
                    const auto dryBands = longTermBands (s, rate, settle);
                    const auto score = [&] (const ToneShaperParameters& q)
                    { return targetError (longTermBands (render ({ s }, rate, q)[0], rate, settle), target, centres, &dryBands); };
                    dryMean += targetError (dryBands, target, centres, &dryBands);

                    auto p = defaults();
                    p.amount = 1.0f;
                    p.lookAhead = false;
                    fullMean += score (p);
                    p.longTermMatch = p.fullReach = p.preciseMatch = p.bandFit = p.clean = true;
                    cleanFitFullMean += score (p);
                }
                add ("target.mean.reduction100.nolookahead", "Share of the target error removed at Amount 100%, Look-ahead off (corpus mean)", 100.0 * (1.0 - fullMean / dryMean), "%");
                add ("target.mean.reduction100.longterm.fullreach.precise.bandfit.clean.nolookahead",
                     "Share of the target error removed at Amount 100%, Long-term match, Full reach, Precise, Band fit and Clean, Look-ahead off (corpus mean)",
                     100.0 * (1.0 - cleanFitFullMean / dryMean), "%");
            }
        }

        // 5. CPU: stereo mix, typical settings, per mode, as a share of real time on one core.
        // Each figure is the fastest of three renders: the slower ones measure whatever else the
        // machine was doing (single runs moved by up to a point between runs).
        {
            const auto cpuSeconds = quick ? 5.0 : 20.0;
            const Channels stereo { corpus::mix (rate, cpuSeconds), corpus::mix (rate, cpuSeconds) };

            const auto cpuShare = [&] (const ToneShaperParameters& p, const Channels* key)
            {
                auto fastest = 1.0e30;
                for (int run = 0; run < 3; ++run)
                {
                    const auto start = std::chrono::steady_clock::now();
                    if (key != nullptr)
                        render (stereo, rate, p, 512, true, {}, {}, key);
                    else
                        render (stereo, rate, p, 512);
                    fastest = std::min (fastest, std::chrono::duration<double> (std::chrono::steady_clock::now() - start).count());
                }
                return 100.0 * fastest / cpuSeconds;
            };

            for (const auto& variant : allVariants)
            {
                auto p = defaults (variant.quality);
                p.phase = variant.phase;
                p.clean = variant.clean;
                p.squashDb = 6.0f;
                p.colour = 0.3f;
                add (std::string ("cpu.") + variantName (variant), std::string ("CPU, stereo 48 kHz, Squash and Colour on, share of one core (this machine), ") + variantLabel (variant),
                     cpuShare (p, nullptr), "%");
            }

            // The apply paths alone: Squash and Colour off (Colour's oversampled saturation is
            // the same in every mode and costs more than any path).
            for (const auto& variant : allVariants)
            {
                if (variant.phase != Phase::linear)
                    continue;
                auto plain = defaults (variant.quality);
                plain.clean = variant.clean;
                add (std::string ("cpu.") + variantName (variant) + ".plain", std::string ("CPU, stereo 48 kHz, Squash and Colour off, share of one core (this machine), ") + variantLabel (variant),
                     cpuShare (plain, nullptr), "%");
            }

            // Low latency's path on one channel (a mono track; L/R and M/S run each channel
            // this way too), Squash and Colour off.
            {
                const Channels mono { stereo[0] };
                auto fastest = 1.0e30;
                for (int run = 0; run < 3; ++run)
                {
                    const auto start = std::chrono::steady_clock::now();
                    render (mono, rate, defaults (Quality::lowLatency), 512);
                    fastest = std::min (fastest, std::chrono::duration<double> (std::chrono::steady_clock::now() - start).count());
                }
                add ("cpu.lowlat.mono.plain", "CPU, mono 48 kHz, Squash and Colour off, share of one core (this machine), Low latency", 100.0 * fastest / cpuSeconds, "%");
            }

            // While Capture listens (one more analysis), Normal.
            auto p = defaults (Quality::normal);
            p.squashDb = 6.0f;
            p.colour = 0.3f;
            p.capturing = true;
            add ("cpu.normal.capturing", "CPU, stereo 48 kHz, Squash and Colour on, share of one core (this machine), Normal, while Capture listens", cpuShare (p, nullptr), "%");

            // With a stereo key on the sidechain, Normal.
            p.capturing = false;
            p.sidechain = true;
            add ("cpu.normal.sidechain", "CPU, stereo 48 kHz, Squash and Colour on, share of one core (this machine), Normal, with a stereo sidechain", cpuShare (p, &stereo), "%");

            // With Long-term match, Full reach and Precise, without and with Band fit, Normal.
            p.sidechain = false;
            p.longTermMatch = p.fullReach = p.preciseMatch = true;
            for (const auto fit : { false, true })
            {
                p.bandFit = fit;
                add (fit ? "cpu.normal.longterm.fullreach.precise.bandfit" : "cpu.normal.longterm.fullreach.precise",
                     std::string ("CPU, stereo 48 kHz, Squash and Colour on, share of one core (this machine), Normal, Long-term match, Full reach and Precise") + (fit ? " and Band fit" : ""),
                     cpuShare (p, nullptr), "%");
            }
        }

        return out;
    }

    std::string toMarkdown (const std::vector<Figure>& figures)
    {
        std::ostringstream s;
        s << "| ID | Measure | Value | Unit |\n|---|---|---:|---|\n";
        for (const auto& f : figures)
            s << "| `" << f.id << "` | " << f.what << " | " << std::fixed << std::setprecision (f.decimals) << f.value << " | " << f.unit << " |\n";
        return s.str();
    }

    double heardEarlyChangeDb (const ToneShaperParameters& parameters, double sampleRate, std::size_t step)
    {
        // heardGains()'s own checks, made here so nothing is rendered before a refusal.
        if (parameters.colour > 0.0f || parameters.autoGain || parameters.delta || parameters.mix < 1.0f)
            throw std::invalid_argument ("heardEarlyChangeDb: Colour, auto-gain, Delta and a Mix below 100% would make the clicks read more than the EQ");

        const auto half = ToneShaper::fftSizeFor (Quality::high, sampleRate);
        const auto size = 2 * half;
        if (step == 0 || size % step != 0)
            throw std::invalid_argument ("heardEarlyChangeDb: the step must divide twice High's FFT size");

        // The change falls on a multiple of 2H, so on a hop of every path at this rate; the key
        // runs on for 2H past it, so every frame that holds a click before it has heard the
        // second key's change (a frame reaches at most H, High's, either side of a click).
        const auto earliest = static_cast<std::size_t> (std::ceil (1.5 * sampleRate));
        const auto change = (earliest + size - 1) / size * size;
        const auto length = change + size;

        // The first key: the dark noise throughout. The second: the same until the change, then
        // brightened (the filters run from the start, so nothing but the balance changes there),
        // at the first one's RMS over the same stretch.
        const auto first = corpus::balanceSwitches (sampleRate, static_cast<double> (length) / sampleRate, 1);
        if (first.size() != length)
            throw std::logic_error ("heardEarlyChangeDb: the key came out the wrong length");

        Biquad low, high;
        low.setCoefficients (Biquad::lowShelf (sampleRate, 250.0, -8.0));
        high.setCoefficients (Biquad::highShelf (sampleRate, 4000.0, 8.0));
        auto brightened = first;
        for (auto& x : brightened)
            x = high.process (low.process (x));

        const auto brightRms = rmsOf (brightened, change);
        const auto level = brightRms > 0.0 ? rmsOf (first, change) / brightRms : 0.0;
        auto second = first;
        for (auto i = change; i < length; ++i)
            second[i] = static_cast<float> (level * brightened[i]);

        const auto heardFirst = heardGains (parameters, sampleRate, first, step);
        const auto heardSecond = heardGains (parameters, sampleRate, second, step);

        // heardGains()'s grid: tau_m = H + m * step.
        double largest = 0.0;
        for (std::size_t m = 0; m < heardFirst.size() && half + m * step < change; ++m)
            for (std::size_t b = 0; b < heardFirst[m].size(); ++b)
                largest = std::max (largest, std::abs (static_cast<double> (heardFirst[m][b]) - static_cast<double> (heardSecond[m][b])));

        // The grid's last click before the change is a whole step before it, and with
        // Look-ahead on the EQ moves most just before the change (the frames reaching a click
        // there hold the most of what follows it), so clicks closer in too: 1, 2, 4, ... 128
        // samples before it, whatever the step, each rendered alone with each key and read as
        // the grid's are.
        auto p = parameters;
        p.sidechain = true;
        const Channels firstKey { first }, secondKey { second };
        ClickReader reader (sampleRate, half);
        std::vector<float> readFirst, readSecond;
        for (std::size_t ahead = 1; ahead <= 128; ahead *= 2)
        {
            const auto tau = change - ahead;
            Signal click (length, 0.0f);
            click[tau] = 1.0f;
            reader.read (render ({ click }, sampleRate, p, 256, true, {}, {}, &firstKey)[0], tau, readFirst);
            reader.read (render ({ click }, sampleRate, p, 256, true, {}, {}, &secondKey)[0], tau, readSecond);
            for (std::size_t b = 0; b < readFirst.size(); ++b)
                largest = std::max (largest, std::abs (static_cast<double> (readFirst[b]) - static_cast<double> (readSecond[b])));
        }

        return largest;
    }
} // namespace unfurl::measure
