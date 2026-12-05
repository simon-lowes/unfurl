#include "TestHelpers.h"

#include <unfurl/ToneShaper.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cmath>
#include <limits>
#include <vector>

namespace
{
    constexpr double rate = 48000.0;
    constexpr int blockSize = 256;

    struct Stereo
    {
        std::vector<float> left, right;
    };

    Stereo noisePair (std::size_t length, unsigned seed, bool white)
    {
        if (white)
            return { testing::whiteNoise (length, seed, 0.2f), testing::whiteNoise (length, seed + 100, 0.2f) };
        return { testing::pinkNoise (length, seed, 0.3f), testing::pinkNoise (length, seed + 100, 0.3f) };
    }

    struct Run
    {
        Stereo out;
        std::vector<std::vector<float>> gains; // band gains of core 0 after every block
    };

    /** Processes main through a fresh engine, with key (keyChannels of it) as the sidechain. */
    Run run (const unfurl::ToneShaperParameters& p, Stereo main, const Stereo* key, int keyChannels, unfurl::ToneShaper* engine = nullptr)
    {
        unfurl::ToneShaper local;
        auto& shaper = engine != nullptr ? *engine : local;
        shaper.prepare (rate, blockSize, 2);
        shaper.setParameters (p);

        Run r;
        const auto length = main.left.size();
        for (std::size_t i = 0; i < length; i += blockSize)
        {
            const auto n = static_cast<int> (std::min<std::size_t> (blockSize, length - i));
            float* block[] { main.left.data() + i, main.right.data() + i };
            const float* keyBlock[] { key != nullptr ? key->left.data() + i : nullptr, key != nullptr ? key->right.data() + i : nullptr };
            shaper.process (block, 2, n, key != nullptr ? keyBlock : nullptr, keyChannels);
            r.gains.push_back (shaper.activePath().core (0).bandGainsDb());
        }

        r.out = std::move (main);
        return r;
    }

    unfurl::ToneShaperParameters params (unfurl::Quality q, unfurl::StereoMode s, bool sidechain)
    {
        unfurl::ToneShaperParameters p;
        p.amount = 1.0f;
        p.squashDb = 6.0f;
        p.quality = q;
        p.stereo = s;
        p.sidechain = sidechain;
        return p;
    }
} // namespace

TEST_CASE ("Without the switch or a key, a sidechain changes nothing", "[sidechain]")
{
    const auto q = GENERATE (unfurl::Quality::lowLatency, unfurl::Quality::normal, unfurl::Quality::high);
    const auto length = static_cast<std::size_t> (rate * 1.5);
    const auto main = noisePair (length, 1, false);
    const auto key = noisePair (length, 2, true);

    const auto plain = run (params (q, unfurl::StereoMode::linked, false), main, nullptr, 0);

    // A key given with the switch off: ignored.
    const auto ignored = run (params (q, unfurl::StereoMode::linked, false), main, &key, 2);
    REQUIRE (ignored.out.left == plain.out.left);
    REQUIRE (ignored.out.right == plain.out.right);

    // The switch on with no key (the host sends none): the input is analysed, as before.
    const auto noKey = run (params (q, unfurl::StereoMode::linked, true), main, nullptr, 0);
    REQUIRE (noKey.out.left == plain.out.left);
    REQUIRE (noKey.out.right == plain.out.right);

    const auto zeroChannels = run (params (q, unfurl::StereoMode::linked, true), main, &key, 0);
    REQUIRE (zeroChannels.out.left == plain.out.left);
}

TEST_CASE ("A key identical to the input gives exactly the output without one", "[sidechain]")
{
    // The key is heard over the same stretch of time as the audio it shapes: a key that is
    // the input itself can't be told from no key at all, in any mode.
    const auto q = GENERATE (unfurl::Quality::lowLatency, unfurl::Quality::normal, unfurl::Quality::high);
    const auto s = GENERATE (unfurl::StereoMode::linked, unfurl::StereoMode::leftRight, unfurl::StereoMode::midSide,
                             unfurl::StereoMode::midOnly, unfurl::StereoMode::sideOnly);
    const auto main = noisePair (static_cast<std::size_t> (rate * 1.5), 3, false);

    const auto plain = run (params (q, s, false), main, nullptr, 0);
    const auto keyed = run (params (q, s, true), main, &main, 2);

    REQUIRE (keyed.out.left == plain.out.left);
    REQUIRE (keyed.out.right == plain.out.right);
}

TEST_CASE ("With a key, the gains are the ones the key would get as the input", "[sidechain]")
{
    const auto q = GENERATE (unfurl::Quality::lowLatency, unfurl::Quality::normal, unfurl::Quality::high);
    const auto s = GENERATE (unfurl::StereoMode::linked, unfurl::StereoMode::leftRight, unfurl::StereoMode::midSide);
    const auto length = static_cast<std::size_t> (rate * 2.0);
    const auto main = noisePair (length, 4, false);  // pink: darker than the target
    const auto key = noisePair (length, 5, true);    // white: brighter

    const auto keyAsInput = run (params (q, s, false), key, nullptr, 0);
    const auto keyed = run (params (q, s, true), main, &key, 2);
    const auto unkeyed = run (params (q, s, false), main, nullptr, 0);

    REQUIRE (keyed.gains == keyAsInput.gains);

    // And they really are the key's: the pink input alone wants other gains (more top end).
    const auto& a = keyed.gains.back();
    const auto& b = unkeyed.gains.back();
    auto largest = 0.0f;
    for (std::size_t k = 0; k < a.size(); ++k)
        largest = std::max (largest, std::abs (a[k] - b[k]));
    REQUIRE (largest > 3.0f);

    // Those gains shape the input: the output isn't what the input alone would give.
    REQUIRE (keyed.out.left != unkeyed.out.left);
}

TEST_CASE ("A mono key feeds both channels; a stereo key is averaged for a mono input", "[sidechain]")
{
    const auto q = GENERATE (unfurl::Quality::lowLatency, unfurl::Quality::normal);
    const auto length = static_cast<std::size_t> (rate * 1.5);
    const auto main = noisePair (length, 6, false);
    const auto key = noisePair (length, 7, true);
    const Stereo doubled { key.left, key.left };

    const auto mono = run (params (q, unfurl::StereoMode::leftRight, true), main, &key, 1);
    const auto both = run (params (q, unfurl::StereoMode::leftRight, true), main, &doubled, 2);
    REQUIRE (mono.out.left == both.out.left);
    REQUIRE (mono.out.right == both.out.right);

    // Mono input, stereo key: the analysis hears (L + R) / 2.
    std::vector<float> average (length);
    for (std::size_t i = 0; i < length; ++i)
        average[i] = 0.5f * (key.left[i] + key.right[i]);

    const auto runMono = [&] (const std::vector<float>* k, int keyChannels, const std::vector<float>* k2)
    {
        unfurl::ToneShaper shaper;
        shaper.prepare (rate, blockSize, 1);
        shaper.setParameters (params (q, unfurl::StereoMode::linked, true));
        auto io = main.left;
        for (std::size_t i = 0; i < length; i += blockSize)
        {
            const auto n = static_cast<int> (std::min<std::size_t> (blockSize, length - i));
            float* block[] { io.data() + i };
            const float* keyBlock[] { k->data() + i, k2 != nullptr ? k2->data() + i : nullptr };
            shaper.process (block, 1, n, keyBlock, keyChannels);
        }
        return io;
    };

    REQUIRE (runMono (&key.left, 2, &key.right) == runMono (&average, 1, nullptr));
}

TEST_CASE ("Capture learns the key, not the input, when the sidechain is on", "[sidechain][capture]")
{
    const auto length = static_cast<std::size_t> (rate * 3.0);
    const auto main = noisePair (length, 8, false);
    const auto key = noisePair (length, 9, true);

    const auto learn = [&] (const Stereo& input, const Stereo* sidechain)
    {
        auto p = params (unfurl::Quality::normal, unfurl::StereoMode::linked, sidechain != nullptr);
        p.capturing = true;

        unfurl::ToneShaper shaper;
        run (p, input, sidechain, 2, &shaper);

        // Capturing stops on the next block.
        p.capturing = false;
        shaper.setParameters (p);
        float silence[blockSize] {};
        float* block[] { silence, silence };
        shaper.process (block, 2, blockSize);

        std::vector<unfurl::TargetCurve::Point> curve (unfurl::TargetCurve::maxCapturedPoints);
        curve.resize (shaper.capturedTarget (curve.data(), curve.size()));
        return curve;
    };

    const auto fromKey = learn (main, &key);
    const auto inline_ = learn (key, nullptr);
    const auto fromInput = learn (main, nullptr);

    REQUIRE (fromKey.size() == 32);
    REQUIRE (fromKey.size() == inline_.size());
    for (std::size_t i = 0; i < fromKey.size(); ++i)
    {
        REQUIRE (fromKey[i].hz == inline_[i].hz);
        REQUIRE (fromKey[i].db == inline_[i].db);
    }

    // White against pink: the top end differs by many dB.
    REQUIRE (std::abs ((fromKey.back().db - fromKey.front().db) - (fromInput.back().db - fromInput.front().db)) > 10.0f);
}

TEST_CASE ("A keyed engine allocates nothing and survives a non-finite key", "[sidechain][realtime]")
{
    unfurl::ToneShaper shaper;
    shaper.prepare (rate, blockSize, 2);
    shaper.setParameters (params (unfurl::Quality::normal, unfurl::StereoMode::midSide, true));

    auto main = noisePair (static_cast<std::size_t> (rate), 10, false);
    auto key = noisePair (static_cast<std::size_t> (rate), 11, true);
    key.left[5000] = std::numeric_limits<float>::quiet_NaN();
    key.right[9000] = std::numeric_limits<float>::infinity();

    std::size_t allocations = 0;
    {
        testing::AllocationCounter counter;
        for (std::size_t i = 0; i < main.left.size(); i += blockSize)
        {
            float* block[] { main.left.data() + i, main.right.data() + i };
            const float* keyBlock[] { key.left.data() + i, key.right.data() + i };
            shaper.process (block, 2, static_cast<int> (std::min<std::size_t> (blockSize, main.left.size() - i)), keyBlock, 2);
        }
        allocations = counter.count();
    }

    REQUIRE (allocations == 0);
    REQUIRE (shaper.isKeyed());
    for (const auto x : main.left)
        REQUIRE (std::isfinite (x));
}
