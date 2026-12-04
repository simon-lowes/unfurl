// unfurl_measure: prints the scorecard figures (README.md here).
//
//   unfurl_measure [--quick] [--out figures.md]

#include "MeasureCore.h"

#include <cstring>
#include <fstream>
#include <iostream>

int main (int argc, char** argv)
{
    bool quick = false;
    const char* outPath = nullptr;

    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp (argv[i], "--quick") == 0)
            quick = true;
        else if (std::strcmp (argv[i], "--out") == 0 && i + 1 < argc)
            outPath = argv[++i];
        else
        {
            std::cerr << "usage: unfurl_measure [--quick] [--out figures.md]\n";
            return 2;
        }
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
