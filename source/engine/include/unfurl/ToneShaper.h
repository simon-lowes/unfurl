#pragma once

#include <unfurl/Colour.h>
#include <unfurl/DelayLine.h>
#include <unfurl/LowLatencyProcessor.h>
#include <unfurl/Ramp.h>
#include <unfurl/Realtime.h>
#include <unfurl/SpectralProcessor.h>
#include <unfurl/TargetCapture.h>

#include <array>
#include <vector>

namespace unfurl
{
    enum class Quality
    {
        lowLatency = 0,
        normal = 1,
        high = 2
    };

    enum class StereoMode
    {
        linked = 0,     // one analysis of both channels, the same gains on each
        leftRight = 1,  // each channel analysed and shaped on its own
        midSide = 2,    // mid and side each analysed and shaped on their own
        midOnly = 3,    // only the mid is shaped; the side passes through
        sideOnly = 4    // only the side is shaped; the mid passes through
    };

    /** How the Normal and High paths apply their gains. Low latency is minimum phase
        whatever this says (its filters are). */
    enum class Phase
    {
        linear = 0,  // no phase shift; a correction rings a little before a transient too (as earlier betas)
        minimum = 1  // the same magnitude, minimum phase: ringing only after a transient
    };

    /** Every control the engine takes, in its natural units. */
    struct ToneShaperParameters
    {
        float amount = 0.5f;          // 0 to 1
        TargetHandles handles {};     // dB each
        TargetProfile profile = TargetProfile::universal; // the base curve the handles bend
        Speed speed = Speed::medium;
        float speedFine = 0.0f;       // -1 (slower) to 1 (faster)
        float squashDb = 0.0f;        // Squash range, 0 (off) to 12 dB
        float squashCharacter = 0.5f; // 0 gentle to 1 firm
        float colour = 0.0f;          // 0 (off) to 1
        Quality quality = Quality::normal;
        StereoMode stereo = StereoMode::linked;
        float stereoLink = 0.0f;      // Left/Right and Mid/Side: 0 each channel's gains its own (as before), 1 the same gains on both
        float focusLowHz = 20.0f;     // the range Unfurl works in
        float focusHighHz = 20000.0f;
        float mix = 1.0f;             // 0 (dry) to 1 (wet)
        float outputDb = 0.0f;
        bool autoGain = false;        // match the processed signal's loudness to the input's
        bool delta = false;           // hear only what Unfurl changes: output minus dry
        bool steadyLevel = false;     // keep the level over seconds, not frame by frame (no cross-band pumping)
        bool longTermMatch = false;   // trim slowly so the balance over seconds lands where Amount says
        bool fullReach = false;       // with longTermMatch: its trim may use the whole boost/cut range
        bool preciseMatch = false;       // with longTermMatch: its aim isn't smoothed across bands
        bool bandFit = false;         // with longTermMatch: the gains land in the long-term spectrum as set (BandFit)
        Phase phase = Phase::linear;  // Normal and High only
        bool clean = false;           // Normal and High only: apply without hop-rate sidebands (SpectralProcessor)
        bool lookAhead = true;        // Normal and High only: on, a frame's gains reach that frame (as before); off, only four
                                      // hops later, so no gain reaches audio before the audio it was worked out from
        bool capturing = false;       // listen to the input and learn the Captured target from it (see ToneShaper)
        bool sidechain = false;       // analyse (and capture from) the key given to process(), not the input
    };

    /** The whole of Unfurl's processing for up to two channels: stereo encoding, the adaptive
        apply path for the chosen quality, Colour, auto-gain, then mix with the latency-
        compensated dry signal, output gain and Delta.

        A change of quality, stereo mode or Clean while running fades the output out over 10 ms,
        switches, stays silent while the new path fills (its latency), then fades back in:
        a short gap rather than a cut and a burst. With Look-ahead off, Normal and High stay
        silent one FFT size longer: they apply each frame's gains one FFT size after it, so the
        new path's first frames carry no gains, and the music comes back once the first gains
        worked out reach it, with the EQ in place, as with Look-ahead on. Before any audio has
        gone through since prepare() or reset(), it switches at once. Phase and Look-ahead
        switch at once at any time (neither changes the latency or needs a reset).

        prepare() allocates everything; process() is real-time safe. */
    class ToneShaper
    {
    public:
        static constexpr std::size_t maxChannels = 2;

        /** The FFT size of the Normal and High paths at a sample rate (2048 and 4096 at 44.1
            and 48 kHz, scaled with the rate so the resolution in Hz stays about the same). */
        static std::size_t fftSizeFor (Quality quality, double sampleRate) noexcept;

        /** The latency of a quality at a sample rate, in samples (what latencySamples() reports
            once that quality is running). */
        static int latencyFor (Quality quality, double sampleRate) noexcept;

        void prepare (double sampleRate, int maximumBlockSize, int numChannels);
        void reset() noexcept;

        void setParameters (const ToneShaperParameters& parameters) noexcept;
        const ToneShaperParameters& parameters() const noexcept { return params; }

        /** Processes the channels in place. key, when given with keyChannels above 0 and
            parameters().sidechain on, is an external sidechain: the analysis (and Capture)
            hears it instead of the input, and the gains it sets shape the input. One key
            channel feeds both of a stereo input; a stereo key is averaged for a mono one. The
            key goes through the same stereo encoding as the input (M/S modes analyse its mid
            and side). With the switch off, or no key, the key is ignored and the output is
            sample for sample what it is without one. */
        void process (float* const* channels, int numChannels, int numSamples,
                      const float* const* key = nullptr, int keyChannels = 0) noexcept UNFURL_NONBLOCKING;

        /** Whether the last process() call analysed a key (the switch on and a key given). */
        bool isKeyed() const noexcept { return keyedNow; }

        /** The latency of the current quality, in samples. */
        int latencySamples() const noexcept;

        /** Capture: while parameters().capturing is on, the input's long-term balance is
            learned (TargetCapture; it doesn't change what is heard). When it goes off, a curve
            from at least TargetCapture::minimumSeconds of audio becomes the Captured target
            profile and capturedSerial() counts up; less than that leaves the curve as it was.
            The plug-in reads the curve back with capturedTarget() to keep it in the session,
            and sets it again with setCapturedTarget() when a session loads (count 0 clears it:
            Captured is then the Universal curve). Both real-time safe. */
        void setCapturedTarget (const TargetCurve::Point* points, std::size_t count) noexcept;
        std::size_t capturedTarget (TargetCurve::Point* points, std::size_t maxCount) const noexcept;
        std::size_t capturedSerial() const noexcept { return captureSerial; }
        double secondsCaptured() const noexcept { return capture.secondsHeard(); }

        /** The apply path running now (its cores hold the latest analysis and gains). */
        const ApplyPath& activePath() const noexcept { return *active; }

    private:
        ApplyPath& pathFor (Quality q) noexcept;

        ToneShaperParameters params;
        LowLatencyProcessor lowLatency;
        SpectralProcessor normal, high;
        ApplyPath* active = &normal;
        Colour colour;

        TargetCapture capture;
        std::array<TargetCurve::Point, TargetCurve::maxCapturedPoints> capturedPoints {};
        std::size_t capturedCount = 0, captureSerial = 0;
        bool wasCapturing = false;
        std::vector<float> captureMono;
        void listen (const float* const* block, std::size_t chans, int n) noexcept;

        // The sidechain, copied into the input's channel layout and stereo encoding.
        std::array<std::vector<float>, maxChannels> keyCopy;
        bool keyedNow = false;
        void prepareKey (const float* const* key, std::size_t keyChans, int offset, std::size_t chans, int n, float** into) noexcept;

        void encode (float* const* block, std::size_t chans, int n) noexcept;
        void decode (float* const* block, std::size_t chans, int n) noexcept;
        void applyPath (float* const* block, const float* const* key, std::size_t chans, int n) noexcept;
        void configurePaths() noexcept;
        void applyStructure() noexcept;
        bool structureMatches() const noexcept { return params.quality == activeQuality && params.stereo == stereo
                                                         && (params.clean == activeClean || params.quality == Quality::lowLatency); }
        float nextSwitchGain() noexcept;

        std::array<DelayLine, maxChannels> dryDelay, passDelay;
        std::array<std::vector<float>, maxChannels> dry;
        Ramp mix, output, deltaBlend;
        StereoMode stereo = StereoMode::linked;
        Quality activeQuality = Quality::normal;
        bool activeClean = false;

        // Switching quality or stereo mode while running (see the class comment).
        enum class Switch { none, fadingOut, holding, fadingIn };
        Switch switching = Switch::none;
        float switchGain = 1.0f, switchStep = 0.01f;
        std::size_t holdLeft = 0;
        bool holdLonger = false;   // the hold has had its extra FFT size for Look-ahead off
        bool fresh = true;   // nothing processed since prepare() or reset()

        // Auto-gain: K-weighted (ITU-R BS.1770's shape) mean squares of dry and wet.
        struct KWeighting
        {
            Biquad shelf, highPass;
            float process (float x) noexcept { return highPass.process (shelf.process (x)); }
            void reset() noexcept { shelf.reset(); highPass.reset(); }
        };
        std::array<KWeighting, maxChannels> dryWeighting, wetWeighting;
        double dryLoudness = 0.0, wetLoudness = 0.0, loudnessCoeff = 0.9999;
        float autoGainValue = 1.0f, autoGainCoeff = 0.999f;
        double rate = 48000.0;
        int maxBlock = 0;
    };
} // namespace unfurl
