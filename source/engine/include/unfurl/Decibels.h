#pragma once

#include <algorithm>
#include <cmath>

namespace unfurl
{
    inline constexpr double pi = 3.14159265358979323846;

    /** Gain in decibels to a linear amplitude factor. */
    inline float dbToGain (float db) noexcept { return std::pow (10.0f, db * 0.05f); }

    /** Linear amplitude to decibels, floored so silence gives a finite number. */
    inline float gainToDb (float gain, float floorDb = -150.0f) noexcept
    {
        return gain > 0.0f ? std::max (floorDb, 20.0f * std::log10 (gain)) : floorDb;
    }

    /** Power (amplitude squared) to decibels, floored so silence gives a finite number. */
    inline float powerToDb (float power, float floorDb = -150.0f) noexcept
    {
        return power > 0.0f ? std::max (floorDb, 10.0f * std::log10 (power)) : floorDb;
    }

    inline float dbToPower (float db) noexcept { return std::pow (10.0f, db * 0.1f); }

    /** The coefficient of a one-pole smoother that covers 1 - 1/e of a step in timeSeconds
        when it is updated rate times a second. Zero time gives 0 (no smoothing). */
    inline float onePoleCoefficient (double timeSeconds, double rate) noexcept
    {
        if (timeSeconds <= 0.0 || rate <= 0.0)
            return 0.0f;

        return static_cast<float> (std::exp (-1.0 / (timeSeconds * rate)));
    }
} // namespace unfurl
