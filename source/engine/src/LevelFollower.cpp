#include <unfurl/LevelFollower.h>

#include <unfurl/Decibels.h>

#include <algorithm>

namespace unfurl
{
    void LevelFollower::prepare (std::size_t numBands, double framesPerSecond)
    {
        smoothed.assign (numBands, -150.0f);
        frameRate = framesPerSecond;
        primed = false;
    }

    void LevelFollower::reset() noexcept
    {
        std::fill (smoothed.begin(), smoothed.end(), -150.0f);
        primed = false;
    }

    void LevelFollower::setTimes (float attackSeconds, float releaseSeconds) noexcept
    {
        attackCoeff = onePoleCoefficient (attackSeconds, frameRate);
        releaseCoeff = onePoleCoefficient (releaseSeconds, frameRate);
    }

    float LevelFollower::meanDb (const float* db, std::size_t count) noexcept
    {
        if (count == 0)
            return -150.0f;

        double sum = 0.0;
        for (std::size_t i = 0; i < count; ++i)
            sum += db[i];
        return static_cast<float> (sum / static_cast<double> (count));
    }

    bool LevelFollower::process (const float* frameDb) noexcept
    {
        if (meanDb (frameDb, smoothed.size()) < gate)
            return false;

        if (! primed)
        {
            std::copy (frameDb, frameDb + smoothed.size(), smoothed.begin());
            primed = true;
            return true;
        }

        for (std::size_t b = 0; b < smoothed.size(); ++b)
        {
            const auto c = frameDb[b] > smoothed[b] ? attackCoeff : releaseCoeff;
            smoothed[b] = frameDb[b] + c * (smoothed[b] - frameDb[b]);
        }

        return true;
    }
} // namespace unfurl
