// Golden renders: short synthetic programme through a handful of settings, reduced to a
// fingerprint (each one-second chunk's band levels), compared with tests/golden/*.txt
// within a tolerance. Tuning that changes the sound fails here until the goldens are
// regenerated on purpose:
//
//     UNFURL_UPDATE_GOLDEN=1 ./build/tests/unfurl_tests "[golden]"
//
// then commit the changed files with a note on why the sound changed.

#include "ProgrammeMaterial.h"
#include "SpectrumHelpers.h"

#include <algorithm>

#include <unfurl/ToneShaper.h>

#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

namespace
{
    constexpr double rate = 48000.0;
    constexpr double seconds = 6.0;

    struct Golden
    {
        const char* name;
        int source;   // 0 drums, 1 bass, 2 vocal, 3 mix
        unfurl::ToneShaperParameters params;
    };

    std::vector<Golden> goldens()
    {
        std::vector<Golden> list;
        unfurl::ToneShaperParameters p;

        p.amount = 0.5f;
        list.push_back ({ "mix-default", 3, p });

        p = {};
        p.amount = 0.8f;
        p.handles = { 2.0f, -1.5f, 2.5f, 1.0f };
        list.push_back ({ "vocal-handles", 2, p });

        p = {};
        p.amount = 0.4f;
        p.squashDb = 8.0f;
        p.squashCharacter = 0.8f;
        list.push_back ({ "drums-squash", 0, p });

        p = {};
        p.amount = 0.5f;
        p.colour = 0.6f;
        p.speed = unfurl::Speed::slow;
        list.push_back ({ "bass-colour", 1, p });

        p = {};
        p.amount = 0.6f;
        p.quality = unfurl::Quality::lowLatency;
        p.focusLowHz = 80.0f;
        p.focusHighHz = 12000.0f;
        list.push_back ({ "mix-lowlatency-focus", 3, p });

        return list;
    }

    std::vector<float> source (int which)
    {
        switch (which)
        {
            case 0: return testing::programme::drums (rate, seconds);
            case 1: return testing::programme::bass (rate, seconds);
            case 2: return testing::programme::vocal (rate, seconds);
            default: return testing::programme::mix (rate, seconds);
        }
    }

    /** Band levels (dB, 0.1 dB resolution) of each whole second after the first. */
    std::vector<std::vector<double>> fingerprint (const Golden& g)
    {
        unfurl::ToneShaper shaper;
        shaper.prepare (rate, 512, 1);
        shaper.setParameters (g.params);
        shaper.reset();

        auto x = source (g.source);
        for (std::size_t i = 0; i < x.size(); i += 512)
        {
            float* ch[] = { x.data() + i };
            shaper.process (ch, 1, static_cast<int> (std::min<std::size_t> (512, x.size() - i)));
        }

        const auto latency = static_cast<std::size_t> (shaper.latencySamples());
        std::vector<std::vector<double>> chunks;
        const auto chunk = static_cast<std::size_t> (rate);

        for (std::size_t start = chunk; start + chunk + latency <= x.size(); start += chunk)
        {
            const std::vector<float> piece (x.begin() + static_cast<std::ptrdiff_t> (start + latency),
                                            x.begin() + static_cast<std::ptrdiff_t> (start + latency + chunk));
            chunks.push_back (testing::bandLevels (piece, rate));
        }

        return chunks;
    }

    std::string pathFor (const Golden& g)
    {
        return std::string (UNFURL_GOLDEN_DIR) + "/" + g.name + ".txt";
    }
}

TEST_CASE ("Golden renders sound as they did", "[golden]")
{
    const auto update = std::getenv ("UNFURL_UPDATE_GOLDEN") != nullptr;

    for (const auto& g : goldens())
    {
        const auto print = fingerprint (g);

        if (update)
        {
            std::ofstream out (pathFor (g));
            out << "# " << g.name << ": band levels in dB (32 bands) of each second; regenerate with UNFURL_UPDATE_GOLDEN=1\n";
            out.setf (std::ios::fixed);
            out.precision (1);
            for (const auto& row : print)
            {
                for (std::size_t b = 0; b < row.size(); ++b)
                    out << (b > 0 ? " " : "") << row[b];
                out << "\n";
            }
            continue;
        }

        std::ifstream in (pathFor (g));
        INFO ("golden " << g.name << " (" << pathFor (g) << ")");
        REQUIRE (in.good());

        std::vector<std::vector<double>> expected;
        std::string line;
        while (std::getline (in, line))
        {
            if (line.empty() || line[0] == '#')
                continue;
            std::istringstream row (line);
            row.imbue (std::locale::classic());
            std::vector<double> values;
            double v = 0.0;
            while (row >> v)
                values.push_back (v);
            expected.push_back (values);
        }

        REQUIRE (expected.size() == print.size());

        // 0.25 dB: room for different compilers and SIMD, nowhere near a tuning change. Bands
        // more than 60 dB below the loudest in their second are rounding noise (down there a
        // compiler's choice of fused multiply-add moves them), so only the audible ones count.
        for (std::size_t c = 0; c < print.size(); ++c)
        {
            REQUIRE (expected[c].size() == print[c].size());
            const auto loudest = std::max (*std::max_element (expected[c].begin(), expected[c].end()),
                                           *std::max_element (print[c].begin(), print[c].end()));

            for (std::size_t b = 0; b < print[c].size(); ++b)
            {
                if (expected[c][b] < loudest - 60.0 && print[c][b] < loudest - 60.0)
                    continue;

                INFO ("second " << c + 1 << ", band " << b << ": was " << expected[c][b] << " dB, now " << print[c][b] << " dB");
                REQUIRE (std::abs (expected[c][b] - print[c][b]) < 0.25);
            }
        }
    }
}
