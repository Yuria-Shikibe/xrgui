# Atlas concurrency dependencies

* Xenium: https://github.com/mpoeter/xenium/tree/1c449ae953ce2a440b0d16c5ed1181d2754860ab (MIT).
  Only hazard_pointer.hpp and its recursive header dependencies are vendored.
  Header contents are unmodified. It supplies protection/reclamation, not a
  source-compatible implementation of the C++26 standard API. The adapter lives
  in image_view_registry.ixx. Guards stay on one thread; GPU frames own a separate
  project referenced_ptr to the immutable root. Zero-reference roots release their
  device payload immediately; only empty headers await hazard reclamation.
* ConcurrentQueue: https://github.com/cameron314/concurrentqueue/tree/683b9e31ea15eb69f1b81cc1defc7850d5f20b71 (BSD-2-Clause / Boost).
  Vendored concurrentqueue.h and LICENSE.md. Namespace-scope static inline
  functions use external inline linkage for MSVC header units. ThreadExitNotifier
  TLS initialization is out of line in src/graphic/image/concurrentqueue.thread_exit.cpp
  to avoid MSVC's incorrect __tlregdtor linkage for imported inline TLS functions.
  These are compiler integration patches; queue algorithms are unchanged.
  Cross-producer dequeue order is not globally linearizable: atlas wait_load
  uses a bounded completion sequence ring, never queue emptiness or total counts.
