// MSVC header units currently mis-emit CRT TLS destructor registration when
// ThreadExitNotifier::instance is imported inline. Keep TLS in a normal TU.
#include <vendor/concurrentqueue/concurrentqueue.h>
#if defined(MOODYCAMEL_CPP11_THREAD_LOCAL_SUPPORTED) && !defined(MCDBGQ_USE_RELACY)
moodycamel::details::ThreadExitNotifier& moodycamel::details::ThreadExitNotifier::instance() {
    static thread_local ThreadExitNotifier notifier;
    return notifier;
}
#endif
