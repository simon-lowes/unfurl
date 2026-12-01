#include <unfurl/Fft.h>

#include <pffft/pffft.h>

#include <cassert>
#include <cstring>
#include <stdexcept>

namespace unfurl
{
    struct Fft::Setup
    {
        PFFFT_Setup* handle = nullptr;
    };

    bool Fft::isValidSize (std::size_t size) noexcept
    {
        // PFFFT's real transform takes multiples of 32 made of the factors 2, 3 and 5; only
        // powers of two are used here.
        return size >= 32 && (size & (size - 1)) == 0;
    }

    Fft::Fft (std::size_t size)
        : n (size), setup (std::make_unique<Setup>())
    {
        if (! isValidSize (size))
            throw std::invalid_argument ("FFT size must be a power of two of at least 32");

        setup->handle = pffft_new_setup (static_cast<int> (n), PFFFT_REAL);

        if (setup->handle == nullptr)
            throw std::runtime_error ("PFFFT could not set up a transform of this size");

        work = static_cast<float*> (pffft_aligned_malloc (n * sizeof (float)));
        scratchIn = static_cast<float*> (pffft_aligned_malloc (n * sizeof (float)));
        scratchOut = static_cast<float*> (pffft_aligned_malloc (n * sizeof (float)));

        if (work == nullptr || scratchIn == nullptr || scratchOut == nullptr)
        {
            pffft_aligned_free (work);
            pffft_aligned_free (scratchIn);
            pffft_aligned_free (scratchOut);
            pffft_destroy_setup (setup->handle);
            throw std::bad_alloc();
        }
    }

    Fft::~Fft()
    {
        pffft_aligned_free (work);
        pffft_aligned_free (scratchIn);
        pffft_aligned_free (scratchOut);
        pffft_destroy_setup (setup->handle);
    }

    void Fft::forward (const float* input, float* spectrum) noexcept
    {
        std::memcpy (scratchIn, input, n * sizeof (float));
        pffft_transform_ordered (setup->handle, scratchIn, scratchOut, work, PFFFT_FORWARD);

        // PFFFT's ordered real layout packs the Nyquist bin's real part into slot 1.
        spectrum[0] = scratchOut[0];
        spectrum[1] = 0.0f;
        std::memcpy (spectrum + 2, scratchOut + 2, (n - 2) * sizeof (float));
        spectrum[n] = scratchOut[1];
        spectrum[n + 1] = 0.0f;
    }

    void Fft::inverse (const float* spectrum, float* output) noexcept
    {
        scratchIn[0] = spectrum[0];
        scratchIn[1] = spectrum[n];
        std::memcpy (scratchIn + 2, spectrum + 2, (n - 2) * sizeof (float));

        pffft_transform_ordered (setup->handle, scratchIn, scratchOut, work, PFFFT_BACKWARD);

        const auto scale = 1.0f / static_cast<float> (n);

        for (std::size_t i = 0; i < n; ++i)
            output[i] = scratchOut[i] * scale;
    }
} // namespace unfurl
