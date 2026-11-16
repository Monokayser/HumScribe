#include "hs_test.h"

#include <chrono>
#include <cstring>

int main (int argc, char** argv)
{
    const char* filter = argc > 1 ? argv[1] : nullptr;
    int run = 0, failed = 0;

    for (const auto& test : hs_test::registry())
    {
        if (filter != nullptr && std::strstr (test.name, filter) == nullptr)
            continue;

        ++run;
        hs_test::failuresInCurrentTest() = 0;
        std::printf ("[ RUN  ] %s\n", test.name);
        std::fflush (stdout);
        const auto t0 = std::chrono::steady_clock::now();

        try
        {
            test.fn();
        }
        catch (const hs_test::RequireFailed&)
        {
        }
        catch (const std::exception& e)
        {
            hs_test::reportFailure (__FILE__, __LINE__, std::string ("unexpected exception: ") + e.what());
        }
        catch (...)
        {
            hs_test::reportFailure (__FILE__, __LINE__, "unexpected non-standard exception");
        }

        const double ms = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count();
        const bool ok = hs_test::failuresInCurrentTest() == 0;
        if (! ok)
            ++failed;
        std::printf ("[ %s ] %s (%.0f ms)\n", ok ? " OK " : "FAIL", test.name, ms);
        std::fflush (stdout);
    }

    std::printf ("\n%d test(s) run, %d failed\n", run, failed);
    std::fflush (stdout);

    if (auto& finish = hs_test::onFinished())
        finish();
    return failed;
}
