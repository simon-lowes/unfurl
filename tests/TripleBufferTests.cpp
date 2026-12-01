#include <unfurl/TripleBuffer.h>

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <thread>

TEST_CASE ("The triple buffer hands over the newest value", "[triplebuffer]")
{
    unfurl::TripleBuffer<int> tb;
    REQUIRE_FALSE (tb.update());

    tb.back() = 1;
    tb.publish();
    tb.back() = 2;
    tb.publish();

    REQUIRE (tb.update());
    REQUIRE (tb.front() == 2);
    REQUIRE_FALSE (tb.update());
    REQUIRE (tb.front() == 2);

    tb.back() = 3;
    tb.publish();
    REQUIRE (tb.update());
    REQUIRE (tb.front() == 3);
}

TEST_CASE ("The triple buffer never tears across threads", "[triplebuffer][threads]")
{
    struct Pair
    {
        long a = 0, b = 0;
    };

    unfurl::TripleBuffer<Pair> tb;
    std::atomic<bool> done { false };

    std::thread writer ([&] {
        for (long i = 1; i <= 200000; ++i)
        {
            tb.back() = { i, -i };
            tb.publish();
        }
        done = true;
    });

    long last = 0;
    int reads = 0;
    bool torn = false, backwards = false;

    while (! done.load())
    {
        if (tb.update())
        {
            const auto& p = tb.front();
            torn |= p.a != -p.b;
            backwards |= p.a < last;
            last = p.a;
            ++reads;
        }
    }

    writer.join();

    // The last value written is there once the writer has finished.
    tb.update();
    REQUIRE (tb.front().a == 200000);
    REQUIRE (tb.front().a == -tb.front().b);

    INFO (reads << " reads while writing");
    REQUIRE_FALSE (torn);
    REQUIRE_FALSE (backwards);
}
