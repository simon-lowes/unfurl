#include "TestHelpers.h"

#include <CompareCore.h>
#include <unfurl/Biquad.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cmath>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
namespace cmp = unfurl::compare;

namespace
{
    constexpr double rate = 48000.0;

    cmp::Audio stereo (const std::vector<float>& left, const std::vector<float>& right)
    {
        cmp::Audio a;
        a.sampleRate = rate;
        a.channels = { left, right };
        return a;
    }

    cmp::Audio dryAudio()
    {
        return stereo (testing::pinkNoise (48000 * 8, 1, 0.2f), testing::pinkNoise (48000 * 8, 2, 0.2f));
    }

    cmp::Audio eq (cmp::Audio a, double hz, double gainDb)
    {
        for (auto& ch : a.channels)
        {
            unfurl::Biquad bq;
            bq.setCoefficients (unfurl::Biquad::peak (rate, hz, 0.7, gainDb));
            bq.process (ch.data(), ch.size());
        }
        return a;
    }

    const cmp::Region& region (const char* startsWith)
    {
        for (const auto& r : cmp::regions())
            if (std::string (r.name).rfind (startsWith, 0) == 0)
                return r;
        return cmp::regions().front();
    }
}

TEST_CASE ("Comparing a file with itself finds no change", "[compare]")
{
    const auto dry = dryAudio();
    const auto a = cmp::analyse (dry, dry, "same");

    REQUIRE (a.lagSamples == 0);
    REQUIRE_THAT (a.loudnessChangeDb, WithinAbs (0.0, 1.0e-6));
    REQUIRE (a.nullDepthDb < -200.0);
    for (std::size_t b = 0; b < a.balanceChangeDb.size(); ++b)
    {
        REQUIRE_THAT (a.balanceChangeDb[b], WithinAbs (0.0, 1.0e-6));
        REQUIRE_THAT (a.movementDb[b], WithinAbs (0.0, 1.0e-6));
    }
}

TEST_CASE ("An EQ boost shows in its region, and nowhere else much", "[compare]")
{
    const auto dry = dryAudio();
    const auto a = cmp::analyse (dry, eq (dry, 3500.0, 6.0), "boosted");

    REQUIRE (cmp::regionMean (a, a.balanceChangeDb, region ("upper mids")) > 2.0);
    REQUIRE (std::abs (cmp::regionMean (a, a.balanceChangeDb, region ("lows"))) < 1.0);
    REQUIRE (a.loudnessChangeDb > 0.5);
}

TEST_CASE ("A plain level change reads as loudness, not balance", "[compare]")
{
    auto dry = dryAudio();
    auto louder = dry;
    for (auto& ch : louder.channels)
        for (auto& s : ch)
            s *= 2.0f;

    const auto a = cmp::analyse (dry, louder, "louder");
    REQUIRE_THAT (a.loudnessChangeDb, WithinAbs (6.02, 0.05));
    REQUIRE_THAT (a.peakChangeDb, WithinAbs (6.02, 0.05));
    for (auto v : a.balanceChangeDb)
        REQUIRE_THAT (v, WithinAbs (0.0, 0.05));
}

TEST_CASE ("Latency is found and taken out before measuring", "[compare]")
{
    const auto dry = dryAudio();
    auto late = dry;
    for (auto& ch : late.channels)
        ch.insert (ch.begin(), 1234, 0.0f);

    const auto a = cmp::analyse (dry, late, "late");
    REQUIRE (a.lagSamples == 1234);
    REQUIRE (a.nullDepthDb < -100.0);

    REQUIRE (cmp::findLag (late.channels[0], dry.channels[0], 5000) == -1234);
}

TEST_CASE ("Changes that come and go read as movement", "[compare]")
{
    const auto dry = dryAudio();
    auto pumping = dry;
    // The top half a second up 6 dB, half a second as it was, over and over.
    for (auto& ch : pumping.channels)
    {
        unfurl::Biquad hp;
        hp.setCoefficients (unfurl::Biquad::highPass (rate, 6000.0));
        for (std::size_t i = 0; i < ch.size(); ++i)
        {
            const auto top = hp.process (ch[i]);
            if ((i / 48000) % 2 == 0)
                ch[i] += top;
        }
    }

    const auto a = cmp::analyse (dry, pumping, "pumping");
    REQUIRE (cmp::regionMean (a, a.movementDb, region ("top")) > 1.5);
    REQUIRE (cmp::regionMean (a, a.movementDb, region ("lows")) < 0.3);
}

TEST_CASE ("Width changes are measured in stereo", "[compare]")
{
    const auto dry = dryAudio();
    auto narrow = dry;
    for (std::size_t i = 0; i < narrow.length(); ++i)
    {
        const auto m = 0.5f * (dry.channels[0][i] + dry.channels[1][i]);
        const auto s = 0.5f * (dry.channels[0][i] - dry.channels[1][i]) * 0.5f;
        narrow.channels[0][i] = m + s;
        narrow.channels[1][i] = m - s;
    }

    const auto a = cmp::analyse (dry, narrow, "narrow");
    REQUIRE_THAT (a.widthChangeDb, WithinAbs (-6.02, 0.1));
}

TEST_CASE ("The report says in words how two files differ", "[compare]")
{
    const auto dry = dryAudio();
    const auto a = cmp::analyse (dry, eq (dry, 250.0, 6.0), "A");
    const auto b = cmp::analyse (dry, eq (dry, 10000.0, 8.0), "B");
    const auto text = cmp::report ("dry.wav", { a, b });

    REQUIRE_THAT (text, ContainsSubstring ("A lifts the low mids"));
    REQUIRE_THAT (text, ContainsSubstring ("B lifts the top"));
    REQUIRE_THAT (text, ContainsSubstring ("Compared with B, A leaves the low mids"));
    REQUIRE_THAT (text, ContainsSubstring ("never copy"));

    const auto table = cmp::csv ({ a, b });
    REQUIRE_THAT (table, ContainsSubstring ("file,band_hz,balance_change_db,movement_db"));
}
