#pragma once

#include <unfurl/ToneShaper.h>

#include <functional>
#include <string>
#include <vector>

/** The measurement harness behind docs/SCORECARD.md (README.md here): objective figures for
    how well Unfurl does its job and what it costs, on synthetic material, so progress can be
    shown by numbers rather than by claims about sound. JUCE-free; it drives the engine
    (ToneShaper) directly. */
namespace unfurl::measure
{
    using Signal = std::vector<float>;
    using Channels = std::vector<Signal>;

    /** Called after every block with the engine, to read its gains. */
    using BlockProbe = std::function<void (const ToneShaper&)>;

    /** Renders channels through a ToneShaper with these parameters, in blocks, and returns the
        output with the reported latency taken out (so it lines up with the input). If
        compensate is false the raw output is returned instead, as long as the input. A
        captured target, if given, is set as a session load would (ToneShaper::setCapturedTarget).
        A key, if given, goes to the sidechain input (heard only with parameters.sidechain on);
        it is padded with silence or cut to the input's length. */
    Channels render (const Channels& input, double sampleRate, const ToneShaperParameters& parameters,
                     int blockSize = 256, bool compensate = true, const BlockProbe& probe = {},
                     const std::vector<TargetCurve::Point>& capturedTarget = {}, const Channels* key = nullptr);

    /** Long-term band levels (dB density, the engine's 32 ERB bands at a 4096-point analysis),
        power averaged over every frame after skipSeconds. */
    std::vector<double> longTermBands (const Signal& signal, double sampleRate, double skipSeconds = 0.0);

    /** The band centres longTermBands() reports, and the engine's target read on them. */
    std::vector<float> bandCentres (double sampleRate);
    std::vector<double> targetBands (double sampleRate, const TargetHandles& handles = {}, TargetProfile profile = TargetProfile::universal);

    /** The curve the plug-in's Capture learns from a reference: the reference played through a
        ToneShaper with capturing on, then capturing turned off. Empty if it was too short.
        With a source, the source is the input and the reference reaches Unfurl through the
        sidechain (Sidechain on), as a reference on another track would. */
    std::vector<TargetCurve::Point> captureCurve (const Signal& reference, double sampleRate, const Signal* source = nullptr);
    /** The curve Capture from a file learns from reference (ReferenceCapture, read in the
        plug-in's pieces). */
    std::vector<TargetCurve::Point> captureFileCurve (const Signal& reference, double sampleRate);

    /** How far a long-term spectrum's shape is from the target: the RMS, over bands between
        40 Hz and 16 kHz, of target minus measured after taking out their median difference
        (level doesn't count, only shape). Bands more than 30 dB short of the target are left
        out, as the engine leaves them (they are essentially empty). In dB.

        Which bands are left out is decided on scoredFromDb when given (pass the unprocessed
        source's spectrum), so every render of a source is scored on the same bands; otherwise
        on bandsDb itself, where processing that moves a band across the 30 dB line changes
        which bands count. */
    double targetError (const std::vector<double>& bandsDb, const std::vector<double>& targetDb,
                        const std::vector<float>& centresHz, const std::vector<double>* scoredFromDb = nullptr);

    /** The least target error any processor could leave if, like Unfurl, it may lift a band
        by at most maxBoostDb and cut it by at most maxCutDb (relative to the others: level is
        free). Scored as targetError() does, on the bands dryDb has. What is left above this
        is the engine's own shortfall; what is left below it no band gain can remove. */
    double reachableFloor (const std::vector<double>& dryDb, const std::vector<double>& targetDb,
                           const std::vector<float>& centresHz, double maxBoostDb, double maxCutDb);

    /** The long-term power spectrum, bin by bin (the analysis's 4096-point FFT, power-averaged
        over every frame after skipSeconds): longTermBands() is this read through the bands. */
    std::vector<double> longTermBinPowers (const Signal& signal, double sampleRate, double skipSeconds);

    /** Band levels in dB after fixed band gains (one per band, dB) applied to a long-term
        spectrum (longTermBinPowers()) through the curve Unfurl draws between band centres,
        read as the analysis reads a band. */
    std::vector<double> bandsAfterGains (const std::vector<double>& binPowers, const std::vector<double>& gainsDb,
                                         double sampleRate);

    /** Like reachableFloor(), but the band gains reach the spectrum as Unfurl applies them: as
        a curve drawn between band centres, so a band's reading follows its neighbours' gains
        too and can't always be set on its own. The least error found by a bounded Levenberg-
        Marquardt search over fixed gains (each within -maxCutDb to +maxBoostDb), scored by
        targetError() on the bands dryBinPowers has. It is never below reachableFloor() (every
        band reading moves by a mix of gains within the limits) and, being found by a search,
        may sit slightly above the true least error. */
    double curveFloor (const std::vector<double>& dryBinPowers, const std::vector<double>& targetDb,
                       double sampleRate, double maxBoostDb, double maxCutDb);

    /** THD+N of a steady sine at a known frequency, in dB relative to the fundamental: least-
        squares fit of the sine (and DC) over the signal, residual RMS over fitted RMS. */
    double thdPlusNoiseDb (const Signal& signal, double frequency, double sampleRate);

    /** Power in everything that is neither the fundamental nor one of its harmonics below
        Nyquist (aliases, intermodulation, modulation noise), relative to the fundamental, in
        dB. Blackman-Harris window over the last 65536 samples. */
    double inharmonicDb (const Signal& signal, double frequency, double sampleRate);

    /** What an impulse response says about phase: h is the response, with the click's expected
        arrival (after latency compensation) at index zeroIndex. */
    struct ImpulseFigures
    {
        double preRingEnergyDb = 0.0;   // energy arriving more than 0.1 ms before zeroIndex, against the total
        double preRingMs = 0.0;         // how long before zeroIndex the response first exceeds -40 dB of its peak
        double maxPhaseDeg = 0.0;       // largest phase departure from a pure delay, 50 Hz to 15 kHz (bins within 60 dB of the strongest)
    };
    ImpulseFigures impulseFigures (const Signal& h, std::size_t zeroIndex, double sampleRate);

    /** RMS of a against b (a - b over b), in dB. */
    double residualDb (const Signal& a, const Signal& b, std::size_t skip = 0);

    /** How fast the band gains follow a real change in balance (README.md here, respond.*): the
        parameters' render of corpus::balanceSwitches() (the balance switching between dark and
        bright every sectionSeconds, at the same level). After each change (the first section only
        lets the gains settle after the reset), the share of the way the gains still have to go,
        projected on the change itself:
            r(t) = sum (g(t) - after) (before - after) / sum (before - after)^2
        over the scored bands and every change, before and after being each band's mean gain over
        the last second of the sections either side. Random fluctuation, which goes either way,
        averages out over bands and changes; the beat's does not, since it moves the gains the
        same way every bar. So on the drums each section is a further 1/(sections - 1) s long,
        which spreads the changes evenly through the drums' one-second bar, before and after are
        means over the last four seconds, and g(t) is compared not with after but with the after
        section's mean gain at the same point of the bar.
        Since after is taken from the section's own end, r always reaches 0.1 within it: the
        sections must be several times the slowest t90, or the times come out cut short.
        Where r crawls through 0.1 (on the drums at a new instance's settings) its first crossing
        depends on where the beats fall, so t90 can be read off r averaged over the smoothSeconds
        around each block (t50 is always read off r itself), and the drums can be rendered
        drumPhases times, render k started drumOffsetSeconds + k (10 + 1/drumPhases) s into them
        (corpus::balanceSwitches()' drumOffsetSeconds; five renders with no offset start 0, 10.2,
        20.4, 30.6 and 40.8 s in), so that each meets the changes at a different point of the bar
        and with different drum noise after them, each figure then the median over those
        renders. */
    struct ResponseTimes
    {
        double t50 = 0.0;      // seconds after a change until r falls to 0.5 (the section's length if never)
        double t90 = 0.0;      // until r falls to 0.1
        double changeDb = 0.0; // RMS over bands and changes of before - after
    };

    struct Responsiveness
    {
        ResponseTimes gains;   // the band gains as applied
        ResponseTimes shape;   // the balance alone: each set of gains' mean over the scored bands taken out first
    };

    /** drums: the synthetic drums switch balance instead of pink noise, so responsiveness is
        scored on the material movement (row 3) is measured on. Sections are rounded to whole
        256-sample blocks. drumPhases and drumOffsetSeconds apply to the drums only. */
    Responsiveness responsiveness (const ToneShaperParameters& parameters, double sampleRate, double sectionSeconds, int sections,
                                   bool drums = false, int drumPhases = 1, double smoothSeconds = 0.0, double drumOffsetSeconds = 0.0);

    /** The EQ as heard (README.md here, respond.heard.*): what the music actually gets, read from
        the output rather than from the gains the analysis computes. The key goes to the
        sidechain (the parameters' sidechain is turned on), so the analysis hears only the key
        (row 18), and unit clicks go to the input: with Colour off, auto-gain and Delta off and
        Mix at 100% (std::invalid_argument otherwise) the audio path is linear for given gains,
        so each click comes out as the impulse response of exactly the EQ applied at that
        moment, look-ahead, apply path and the filters' glide included.

        The clicks sit on a grid, tau_m = H + m * step while tau_m + H <= the key's length, H
        being High's FFT size at the rate (4096 at 48 kHz). Each render carries one click every
        2H samples (2H / step renders in all; step must divide 2H), so every response is read
        on its own (the spectral paths' reach at most H either side; Low latency's filters ring
        down long before): the output from tau_m - H to tau_m + H (latency taken out, so the
        index is the music's time) through a 2H-point FFT, its bin powers read as the analysis
        reads a band (BandLayout::binPowersToBandDensities()), against a flat response. Returns
        the band gains in dB (the engine's 32 bands) at every grid point. */
    std::vector<std::vector<float>> heardGains (const ToneShaperParameters& parameters, double sampleRate, const Signal& key,
                                                std::size_t step);

    /** responsiveness() for the EQ as heard: heardGains() with corpus::balanceSwitches() (pink
        noise) as the key, in the sections responsiveness() renders (rounded to whole 256-sample
        blocks), projected as responsiveness() projects the computed gains, with t counted from
        each change to the grid point (the section's length if r never gets there). Before and
        after are each band's mean over the grid points from 1.1 s to 0.1 s ahead of the change
        and of the next one, and r runs until 0.1 s ahead of the next change: as heard, the EQ
        can start to move up to a frame before a change. The section's length and H must be
        multiples of step; and the grid must hold a change, before, after and while it is
        followed, which takes at least two sections, each at least 1.1 s + H long, 56896
        samples at 48 kHz (std::invalid_argument otherwise, before anything is rendered). */
    struct HeardResponsiveness
    {
        ResponseTimes gains;   // the EQ applied to the music
        ResponseTimes shape;   // the balance alone: each grid point's mean over the scored bands taken out first
        double lead = 0.0;     // seconds: responsiveness()'s shape t50 less this one; positive when the EQ reaches
                               // the music before the analysis has heard that far (look-ahead)
    };

    HeardResponsiveness heardResponsiveness (const ToneShaperParameters& parameters, double sampleRate, double sectionSeconds,
                                             int sections, std::size_t step);

    /** One measured figure. */
    struct Figure
    {
        std::string id;        // stable key, used by docs/SCORECARD.md and the tests
        std::string what;      // plain description
        double value = 0.0;
        std::string unit;
        int decimals = 2;      // places toMarkdown() prints (3 where a grid step of 5.3 ms matters)
    };

    /** Reads a WAV file of 16-bit PCM or 32-bit float samples, mixed to mono. Sets sampleRate.
        Empty if the file can't be read or isn't one of those formats. */
    Signal readWavMono (const std::string& path, double& sampleRate);

    /** Writes a mono 32-bit float WAV file. False if it couldn't be written. */
    bool writeWavMono (const std::string& path, const Signal& signal, double sampleRate);

    /** The folder holding the corpus of real recordings (corpus/README.md here). */
    std::string realCorpusDirectory();

    /** The range the display's Gain line has to show (README.md here, gain.*): the band gains
        the plug-in sends the display (publishDisplay()'s gainDb: the first core's
        bandGainsDb(), the balance gains plus Squash's reduction where Focus lets it act), read
        after every block of a render of input from a reset. The peaks are over every block;
        the share beyond +/-edgeDb only over the blocks from countFromSeconds (by default
        Long-term match's warm-up, before which no long-term trim is applied) to the input's
        end, leaving out the warm-up and the latency's worth of silence the render appends,
        which would weigh more in a short input than a long one. */
    struct GainRange
    {
        double peakBoostDb = 0.0;     // the highest gain any band had in any block
        double peakCutDb = 0.0;       // the lowest (a cut is negative)
        double offPanelShare = 0.0;   // share of the counted blocks, 0 to 1, in which any band was beyond +/-edgeDb
        std::size_t blocks = 0;       // every block rendered
        std::size_t countedBlocks = 0;
    };
    GainRange gainRange (const Signal& input, double sampleRate, const ToneShaperParameters& parameters, double edgeDb,
                         double countFromSeconds = LongTermMatch::warmUpSeconds, int blockSize = 256);

    /** Each band's gain (the bandGainsDb() the display is sent), in dB, averaged over the
        blocks that end in the input's last `seconds` (gain.settled.*): where a render of input
        from a reset has settled. */
    std::vector<double> settledBandGains (const Signal& input, double sampleRate, const ToneShaperParameters& parameters,
                                          double seconds, int blockSize = 256);

    /** The display's Gain line against what a steady tone hears (display.gainline.*). The
        engine analyses a key with lines every 93.75 Hz (period 512 samples, the hop of Normal's
        2048-point frames at 48 kHz, so every analysis frame is the same and the band gains
        settle and hold) while the audio is a tone at each frequency in turn, turnSeconds each
        after settleSeconds; the output's component at the tone's frequency (a least-squares fit,
        latency removed) against the tone gives the gain heard. The fit covers the last 0.25 s
        of the turn that no frame carrying another tone reaches: with the latency taken out, an
        output sample comes from frames reaching at most the latency (the FFT size) either side
        of it (a Normal or High frame spreads each sample over the whole frame, Clean's filter
        over a quarter of it either side), so the fit ends that far before the turn does, clear
        of the next tone's onset and this one's end, and starts no sooner than that far after it
        began (shorter than 0.25 s only if the turn leaves less between). Against it: the line
        the display draws from the band gains averaged over the blocks that made the gains
        applied there (BandLayout::interpolate(), the engine's band-to-bin rule), and the
        straight lines on the log-frequency axis between band centres that earlier betas drew.
        Renders at 48 kHz. Needs parameters.sidechain on (the gains would follow the tones
        without the key) and Normal or High, with or without Clean (Low latency's filters ring
        on after a tone for as long as their responses last, so no part of a turn is surely
        clear of the tone before), and a turn that leaves at least 0.1 s between;
        std::invalid_argument otherwise. */
    struct GainLineTone
    {
        double hz = 0.0, heardDb = 0.0, drawnDb = 0.0, beforeDb = 0.0;
    };
    struct GainLine
    {
        std::vector<GainLineTone> tones;
        std::vector<double> bandGainsDb;   // the held frame, averaged over every tone's turn
        double largestStepDb = 0.0;        // the largest difference between neighbouring bands in it
    };
    GainLine gainLineAgainstHeard (const ToneShaperParameters& parameters, const std::vector<double>& toneHz,
                                   double settleSeconds = 20.0, double turnSeconds = 0.4);

    /** The tones gainLineAgainstHeard() plays for the scorecard: every 3 Hz from 21 to 399 Hz,
        where the band centres are only a few of Normal's bins apart, then a sixth of an octave
        apart to 20 kHz, and every band centre (20 Hz to 20 kHz). */
    std::vector<double> gainLineTones();

    /** One setting renderPairs() renders every source through. */
    struct RenderSetting
    {
        std::string id;        // file name part: <source>.<id>.wav
        std::string what;
        ToneShaperParameters parameters;
    };

    /** The settings renderPairs() uses: the defaults earlier betas and old sessions play
        with, a new instance's settings at Amount 50% and 100%, and one change from the
        defaults at a time (Fast, Low latency, High, Phase Minimum, Squash 6 dB, Steady, the four
        long-term options together, Clean). */
    std::vector<RenderSetting> renderSettings();

    /** Writes, for the perceptual score (perceptual.py here), each source unprocessed
        (<source>.dry.wav) and through every renderSettings() setting (<source>.<id>.wav),
        48 kHz mono, latency taken out. Sources: the four real recordings (each excerpt played
        twice, the second pass written, so the slow options have settled) and the synthetic
        vocal, drums, bass and mix (rendered for twice the length written, the second half
        written). quick shortens the synthetic material. Returns how many files it wrote, or
        -1 if one couldn't be written. */
    int renderPairs (const std::string& directory, bool quick = false);

    /** Every figure the scorecard uses. quick shortens the material (for CI). */
    std::vector<Figure> measureAll (bool quick = false);

    /** A Markdown table of figures. */
    std::string toMarkdown (const std::vector<Figure>& figures);

    /** Whether the EQ the music gets moves ahead of what it reacts to (README.md here,
        respond.heard.early.*): heardGains() with two keys that are the same, sample for sample,
        up to a change C, after which the second one's balance changes (pink noise with
        corpus::balanceSwitches()'s dark tilt, then brightened: 8 dB down below 250 Hz and up
        above 4 kHz, at the same RMS). C is the first multiple of twice High's FFT size at or
        after 1.5 s, so it falls on a hop of every path and the gains have settled from the
        reset. Returns the largest difference between the two, in dB over every band, over the
        clicks before C: the grid's (the last a whole step before C), and clicks 1, 2, 4, ...
        128 samples before C, whatever the step, each rendered alone with each key and read as
        the grid's are (with Look-ahead on the EQ moves most just before the change). Exactly 0
        when every gain a click gets was worked out from audio before the click (Normal and High
        with Look-ahead off), more when a frame's gains reach back over the frame (Look-ahead
        on). Refuses what heardGains() refuses (std::invalid_argument), before anything is
        rendered. */
    double heardEarlyChangeDb (const ToneShaperParameters& parameters, double sampleRate, std::size_t step);

    /** Synthetic corpus (deterministic). */
    namespace corpus
    {
        Signal vocal (double rate, double seconds);
        Signal drums (double rate, double seconds);
        Signal bass (double rate, double seconds);
        Signal mix (double rate, double seconds);
        Signal pinkNoise (double rate, double seconds, float rms, unsigned seed = 7);
        /** Pink noise with a 1 kHz bump (+6 dB, Q 1): a spectrum the engine has to correct. */
        Signal bumpedNoise (double rate, double seconds, float rms, unsigned seed = 7);
        /** Steady pink noise with a kick-like 60 Hz thump every half second. */
        Signal noiseAndKick (double rate, double seconds);
        /** Pink noise (or, with drums, the synthetic drums) whose balance changes every
            sectionSeconds: dark sections (a +4 dB shelf below 250 Hz, -4 dB above 4 kHz)
            alternating with bright ones (the opposite), starting dark, each at the same RMS
            (0.05) so only the balance changes, with a 10 ms crossfade at each change. With drums,
            drumOffsetSeconds starts them that far in (their bar repeats every second, their noise
            does not). */
        Signal balanceSwitches (double rate, double sectionSeconds, int sections, bool drums = false, double drumOffsetSeconds = 0.0);
    }
} // namespace unfurl::measure
