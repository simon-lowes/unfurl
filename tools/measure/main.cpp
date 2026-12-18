// unfurl_measure: prints the scorecard figures (README.md here).
//
//   unfurl_measure [--quick] [--out figures.md]
//   unfurl_measure [--quick] --render <folder>   (WAV pairs for perceptual.py)

#include "MeasureCore.h"

#include <cstring>
#include <fstream>
#include <iostream>

int main (int argc, char** argv)
{
    bool quick = false;
    const char* outPath = nullptr;
    const char* renderDir = nullptr;

    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp (argv[i], "--quick") == 0)
            quick = true;
        else if (std::strcmp (argv[i], "--out") == 0 && i + 1 < argc)
            outPath = argv[++i];
        else if (std::strcmp (argv[i], "--render") == 0 && i + 1 < argc)
            renderDir = argv[++i];
        else
        {
            std::cerr << "usage: unfurl_measure [--quick] [--out figures.md | --render folder]\n";
            return 2;
        }
    }

    if (renderDir != nullptr)
    {
        const auto written = unfurl::measure::renderPairs (renderDir, quick);
        if (written < 0)
        {
            std::cerr << "could not write into " << renderDir << "\n";
            return 1;
        }
        std::cout << written << " files written to " << renderDir << "\n";
        return 0;
    }

    const auto table = unfurl::measure::toMarkdown (unfurl::measure::measureAll (quick));

    if (outPath != nullptr)
    {
        std::ofstream file (outPath);
        file << table;
        if (! file)
        {
            std::cerr << "could not write " << outPath << "\n";
            return 1;
        }
    }

    std::cout << table;
    return 0;
}
