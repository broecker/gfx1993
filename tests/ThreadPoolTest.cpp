#include <GUnit.h>

#include <atomic>
#include <vector>

#include "ThreadPool.h"

namespace gfx1993 {

GTEST("ThreadPool") {
  SHOULD("Run every task once") {
    ThreadPool pool;
    // None, fewer than there are threads, and many.
    for (size_t count : {0, 1, 1000}) {
      std::vector<std::atomic<int>> runs(count);
      std::atomic<bool> workersValid{true};
      pool.parallelTasks(count, [&](size_t worker, size_t task) {
        ++runs[task];
        if (worker >= pool.getThreadCount()) {
          workersValid = false;
        }
      });
      for (const auto &r : runs) {
        EXPECT_EQ(r.load(), 1);
      }
      EXPECT_TRUE(workersValid.load());
    }
  }
}

} // namespace gfx1993
