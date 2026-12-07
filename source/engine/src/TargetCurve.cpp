#include <unfurl/TargetCurve.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace unfurl
{
    namespace targets
    {
        // Generated from source/engine/targets/*.target (source/engine/CMakeLists.txt).
        extern const char* const defaultTarget;
        extern const char* const vocalTarget;
        extern const char* const bassTarget;
        extern const char* const drumsTarget;
    }

    namespace
    {
        /** Reads a plain decimal number ("-12", "31.5", "1e3") whatever the C locale, which
            in a host may use commas. Returns false if there is none at p. */
        bool readNumber (const char*& p, const char* end, float& out) noexcept
        {
            const auto* q = p;
            double sign = 1.0;

            if (q < end && (*q == '-' || *q == '+'))
                sign = (*q++ == '-') ? -1.0 : 1.0;

            double value = 0.0;
            bool digits = false;

            while (q < end && *q >= '0' && *q <= '9')
            {
                value = value * 10.0 + (*q++ - '0');
                digits = true;
            }

            if (q < end && *q == '.')
            {
                ++q;
                double scale = 0.1;
                while (q < end && *q >= '0' && *q <= '9')
                {
                    value += (*q++ - '0') * scale;
                    scale *= 0.1;
                    digits = true;
                }
            }

            if (! digits)
                return false;

            if (q < end && (*q == 'e' || *q == 'E'))
            {
                ++q;
                int expSign = 1, exponent = 0;
                if (q < end && (*q == '-' || *q == '+'))
                    expSign = (*q++ == '-') ? -1 : 1;
                if (q >= end || *q < '0' || *q > '9')
                    return false;
                while (q < end && *q >= '0' && *q <= '9')
                    exponent = std::min (exponent * 10 + (*q++ - '0'), 300);
                value *= std::pow (10.0, expSign * exponent);
            }

            if (q < end && *q != ' ')
                return false;

            out = static_cast<float> (sign * value);
            p = q;
            return true;
        }
    }

    float TargetCurve::handleShape (int handle, float hz) noexcept
    {
        const auto octaves = std::log2 (std::max (hz, 1.0f) / handleHz[static_cast<std::size_t> (handle)]);

        switch (handle)
        {
            // Shelves: a logistic step about an octave and a half wide.
            case 0: return 1.0f / (1.0f + std::exp (2.5f * octaves));
            case 3: return 1.0f / (1.0f + std::exp (-2.5f * octaves));
            // Bells: Gaussian on a log-frequency axis, about an octave and a half wide at half height.
            case 1:
            case 2: return std::exp (-0.5f * (octaves / 0.75f) * (octaves / 0.75f));
            default: return 0.0f;
        }
    }

    std::vector<TargetCurve::Point> TargetCurve::parse (std::string_view text)
    {
        std::vector<Point> points;
        std::size_t lineStart = 0;

        while (lineStart < text.size())
        {
            auto lineEnd = text.find ('\n', lineStart);
            if (lineEnd == std::string_view::npos)
                lineEnd = text.size();

            auto line = text.substr (lineStart, lineEnd - lineStart);
            lineStart = lineEnd + 1;

            if (const auto hash = line.find ('#'); hash != std::string_view::npos)
                line = line.substr (0, hash);

            std::string clean (line);
            std::replace_if (clean.begin(), clean.end(), [] (char c) { return c == '\t' || c == '\r'; }, ' ');

            const auto first = clean.find_first_not_of (' ');
            if (first == std::string::npos)
                continue;

            float values[2] {};
            const auto* p = clean.data() + first;
            const auto* end = clean.data() + clean.size();

            for (auto& v : values)
            {
                while (p < end && *p == ' ')
                    ++p;

                if (! readNumber (p, end, v))
                    throw std::invalid_argument ("Target line is not two numbers: " + clean);
            }

            while (p < end && *p == ' ')
                ++p;

            if (p != end)
                throw std::invalid_argument ("Target line has more than two numbers: " + clean);

            if (values[0] <= 0.0f || (! points.empty() && values[0] <= points.back().hz))
                throw std::invalid_argument ("Target frequencies must be positive and rising");

            points.push_back ({ values[0], values[1] });
        }

        if (points.size() < 2)
            throw std::invalid_argument ("A target needs at least two points");

        return points;
    }

    const std::vector<TargetCurve::Point>& TargetCurve::defaultBase()
    {
        static const auto base = parse (targets::defaultTarget);
        return base;
    }

    const std::vector<TargetCurve::Point>& TargetCurve::profileBase (TargetProfile profile)
    {
        static const auto vocal = parse (targets::vocalTarget);
        static const auto bass = parse (targets::bassTarget);
        static const auto drums = parse (targets::drumsTarget);

        switch (profile)
        {
            case TargetProfile::vocal: return vocal;
            case TargetProfile::bass: return bass;
            case TargetProfile::drums: return drums;
            case TargetProfile::universal:
            case TargetProfile::captured: break;
        }

        return defaultBase();
    }

    float TargetCurve::readBase (const std::vector<Point>& base, float hz) noexcept
    {
        if (hz <= base.front().hz)
            return base.front().db;

        if (hz >= base.back().hz)
            return base.back().db;

        const auto upper = std::upper_bound (base.begin(), base.end(), hz, [] (float f, const Point& p) { return f < p.hz; });
        const auto lower = upper - 1;
        const auto t = std::log (hz / lower->hz) / std::log (upper->hz / lower->hz);
        return lower->db + t * (upper->db - lower->db);
    }

    void TargetCurve::prepare (const BandLayout& layout, std::vector<Point> base)
    {
        centres = layout.centresHz();
        const auto bands = centres.size();
        target.resize (bands);

        for (std::size_t p = 0; p < numTargetProfiles; ++p)
        {
            profileBands[p].resize (bands);

            if (p == capturedIndex)
            {
                // Room for any captured curve, so setting one never allocates; one already
                // set is kept.
                profilePoints[p].reserve (maxCapturedPoints);
                if (! capturedSet)
                    profilePoints[p].assign (defaultBase().begin(), defaultBase().end());
            }
            else
            {
                profilePoints[p] = p == 0 ? std::move (base) : profileBase (static_cast<TargetProfile> (p));
            }

            for (std::size_t b = 0; b < bands; ++b)
                profileBands[p][b] = readBase (profilePoints[p], centres[b]);
        }

        for (int h = 0; h < 4; ++h)
        {
            auto& s = shapes[static_cast<std::size_t> (h)];
            s.resize (bands);
            for (std::size_t b = 0; b < bands; ++b)
                s[b] = handleShape (h, centres[b]);
        }

        setHandles (current);
    }

    void TargetCurve::setHandles (const TargetHandles& handles) noexcept
    {
        current = handles;
        const float amounts[] = {
            std::clamp (handles.weight, -handleRangeDb, handleRangeDb),
            std::clamp (handles.body, -handleRangeDb, handleRangeDb),
            std::clamp (handles.presence, -handleRangeDb, handleRangeDb),
            std::clamp (handles.air, -handleRangeDb, handleRangeDb)
        };

        const auto& baseBands = baseBandsDb();
        for (std::size_t b = 0; b < target.size(); ++b)
        {
            auto t = baseBands[b];
            for (std::size_t h = 0; h < 4; ++h)
                t += amounts[h] * shapes[h][b];
            target[b] = t;
        }
    }

    void TargetCurve::setCapturedBase (const Point* points, std::size_t count) noexcept
    {
        auto valid = points != nullptr && count >= 2 && count <= maxCapturedPoints;
        for (std::size_t i = 0; valid && i < count; ++i)
            valid = std::isfinite (points[i].hz) && std::isfinite (points[i].db) && points[i].hz > 0.0f
                    && (i == 0 || points[i].hz > points[i - 1].hz);

        auto& captured = profilePoints[capturedIndex];

        if (valid)
        {
            captured.resize (count);   // within the capacity reserved in prepare()
            std::copy (points, points + count, captured.begin());
        }
        else
        {
            const auto& universal = defaultBase();
            captured.resize (std::min (universal.size(), captured.capacity()));
            std::copy (universal.begin(), universal.begin() + static_cast<std::ptrdiff_t> (captured.size()), captured.begin());
        }

        capturedSet = valid;
        readCapturedBands();
    }

    void TargetCurve::readCapturedBands() noexcept
    {
        auto& bands = profileBands[capturedIndex];
        for (std::size_t b = 0; b < bands.size(); ++b)
            bands[b] = readBase (profilePoints[capturedIndex], centres[b]);

        if (currentProfile == TargetProfile::captured)
            setHandles (current);
    }

    void TargetCurve::setProfile (TargetProfile profile) noexcept
    {
        const auto index = static_cast<int> (profile);
        currentProfile = index >= 0 && index < numTargetProfiles ? profile : TargetProfile::universal;
        setHandles (current);
    }

    float TargetCurve::at (float hz) const noexcept
    {
        const float amounts[] = { current.weight, current.body, current.presence, current.air };
        auto t = readBase (basePoints(), hz);
        for (int h = 0; h < 4; ++h)
            t += std::clamp (amounts[h], -handleRangeDb, handleRangeDb) * handleShape (h, hz);
        return t;
    }
} // namespace unfurl
