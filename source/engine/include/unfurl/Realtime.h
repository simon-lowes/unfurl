#pragma once

/*  Marks for Clang's RealtimeSanitizer (-fsanitize=realtime, Clang 20 and later; CI builds
    the tests with it, see .github/workflows/build.yml).

    UNFURL_NONBLOCKING goes after a function's parameter list, before override:

        void process (...) noexcept UNFURL_NONBLOCKING;

    In a RealtimeSanitizer build every call into such a function is checked as it runs:
    allocating or freeing memory, taking a lock, or a blocking system call anywhere beneath
    it stops the program with the stack that did it. In every other build it is nothing. */

#if defined (__has_feature)
 #if __has_feature (realtime_sanitizer)
  #define UNFURL_REALTIME_SANITIZER 1
 #endif
#endif

#if defined (UNFURL_REALTIME_SANITIZER)
 #include <sanitizer/rtsan_interface.h>
 #define UNFURL_NONBLOCKING [[clang::nonblocking]]
#else
 #define UNFURL_NONBLOCKING
#endif
