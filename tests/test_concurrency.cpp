#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "../src/concurrency/rw_lock.hpp"
#include "../src/concurrency/thread_pool.hpp"
#include "test_framework.hpp"

// ============================================================================
// ConcurrentQueue tests
// ============================================================================

void testConcurrentQueueBasicFifoAndSize() {
    concurrency::ConcurrentQueue<int> q;
    ASSERT_EQ(q.size(), 0u);

    q.push(10);
    q.push(20);
    q.push(30);
    ASSERT_EQ(q.size(), 3u);

    int out = 0;
    ASSERT_TRUE(q.pop(out));
    ASSERT_EQ(out, 10);
    ASSERT_TRUE(q.pop(out));
    ASSERT_EQ(out, 20);
    ASSERT_TRUE(q.pop(out));
    ASSERT_EQ(out, 30);
    ASSERT_EQ(q.size(), 0u);
}

void testConcurrentQueueBlockingPopAndStopDrain() {
    concurrency::ConcurrentQueue<int> q;
    std::atomic<bool> consumerStarted{false};
    std::atomic<int> received{0};

    std::thread consumer([&]() {
        consumerStarted.store(true, std::memory_order_release);
        int v = 0;
        if (q.pop(v)) {
            received.store(v, std::memory_order_release);
        }
    });

    while (!consumerStarted.load(std::memory_order_acquire)) {
        std::this_thread::yield();
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    q.push(42);
    consumer.join();
    ASSERT_EQ(received.load(), 42);

    // Push items, call stop(), and verify queued items are drained in FIFO order before returning false
    q.push(1);
    q.push(2);
    q.push(3);
    q.stop();

    int val = 0;
    ASSERT_TRUE(q.pop(val));
    ASSERT_EQ(val, 1);
    ASSERT_TRUE(q.pop(val));
    ASSERT_EQ(val, 2);
    ASSERT_TRUE(q.pop(val));
    ASSERT_EQ(val, 3);
    ASSERT_FALSE(q.pop(val));
}

void testConcurrentQueueStopWakesBlockedConsumersAndReset() {
    concurrency::ConcurrentQueue<int> q;
    constexpr int numConsumers = 4;
    std::atomic<int> waiting{0};
    std::atomic<int> exitedFalse{0};

    std::vector<std::thread> consumers;
    for (int i = 0; i < numConsumers; ++i) {
        consumers.emplace_back([&]() {
            waiting.fetch_add(1, std::memory_order_acq_rel);
            int val = 0;
            if (!q.pop(val)) {
                exitedFalse.fetch_add(1, std::memory_order_acq_rel);
            }
        });
    }

    while (waiting.load(std::memory_order_acquire) < numConsumers) {
        std::this_thread::yield();
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(15));
    q.stop();

    for (auto& t : consumers) t.join();
    ASSERT_EQ(exitedFalse.load(), numConsumers);

    // Reset queue and verify it works again
    q.push(999);
    q.reset();
    ASSERT_EQ(q.size(), 0u);
    q.push(77);
    int out = 0;
    ASSERT_TRUE(q.pop(out));
    ASSERT_EQ(out, 77);
}

void testConcurrentQueueMultiProducerMultiConsumer() {
    concurrency::ConcurrentQueue<uint64_t> q;
    constexpr int numProducers = 4;
    constexpr int numConsumers = 4;
    constexpr uint64_t itemsPerProducer = 2000;
    constexpr uint64_t totalItems = numProducers * itemsPerProducer;

    std::atomic<uint64_t> consumedCount{0};
    std::atomic<uint64_t> consumedSum{0};

    std::vector<std::thread> consumers;
    for (int c = 0; c < numConsumers; ++c) {
        consumers.emplace_back([&]() {
            uint64_t val = 0;
            while (q.pop(val)) {
                consumedSum.fetch_add(val, std::memory_order_relaxed);
                consumedCount.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }

    std::vector<std::thread> producers;
    for (int p = 0; p < numProducers; ++p) {
        producers.emplace_back([&, p]() {
            uint64_t base = static_cast<uint64_t>(p) * itemsPerProducer;
            for (uint64_t i = 1; i <= itemsPerProducer; ++i) {
                q.push(base + i);
            }
        });
    }

    for (auto& t : producers) t.join();
    q.stop();
    for (auto& t : consumers) t.join();

    uint64_t expectedSum = totalItems * (totalItems + 1) / 2;
    ASSERT_EQ(consumedCount.load(), totalItems);
    ASSERT_EQ(consumedSum.load(), expectedSum);
}

// ============================================================================
// ReadWriteLock tests
// ============================================================================

void testReadWriteLockConcurrentReaders() {
    concurrency::ReadWriteLock rwLock;
    constexpr int numReaders = 4;
    std::atomic<int> insideReaders{0};
    std::atomic<bool> allSimultaneous{false};

    std::vector<std::thread> readers;
    for (int i = 0; i < numReaders; ++i) {
        readers.emplace_back([&]() {
            concurrency::SharedLockGuard guard(rwLock);
            if (insideReaders.fetch_add(1, std::memory_order_acq_rel) + 1 == numReaders) {
                allSimultaneous.store(true, std::memory_order_release);
            }
            // Wait until all readers are inside the shared section simultaneously
            auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            while (!allSimultaneous.load(std::memory_order_acquire) &&
                   std::chrono::steady_clock::now() < deadline) {
                std::this_thread::yield();
            }
        });
    }

    for (auto& t : readers) t.join();
    ASSERT_TRUE(allSimultaneous.load());
}

void testReadWriteLockWriterExclusivityAndDataConsistency() {
    concurrency::ReadWriteLock rwLock;
    std::atomic<int> activeReaders{0};
    std::atomic<int> activeWriters{0};
    std::atomic<int> violations{0};

    // Shared invariant: a == b && c == a * 2
    int a = 0, b = 0, c = 0;
    constexpr int writerThreads = 3;
    constexpr int readerThreads = 5;
    constexpr int writesPerWriter = 300;
    std::atomic<bool> writersDone{false};

    std::vector<std::thread> threads;

    for (int r = 0; r < readerThreads; ++r) {
        threads.emplace_back([&]() {
            int reads = 0;
            while (!writersDone.load(std::memory_order_acquire) || reads < 50) {
                concurrency::SharedLockGuard guard(rwLock);
                int curReaders = activeReaders.fetch_add(1, std::memory_order_acq_rel) + 1;
                if (activeWriters.load(std::memory_order_acquire) != 0 || curReaders <= 0) {
                    violations.fetch_add(1, std::memory_order_relaxed);
                }
                if (a != b || c != a * 2) {
                    violations.fetch_add(1, std::memory_order_relaxed);
                }
                activeReaders.fetch_sub(1, std::memory_order_acq_rel);
                ++reads;
            }
        });
    }

    std::vector<std::thread> writers;
    for (int w = 0; w < writerThreads; ++w) {
        writers.emplace_back([&]() {
            for (int i = 0; i < writesPerWriter; ++i) {
                concurrency::UniqueLockGuard guard(rwLock);
                int curWriters = activeWriters.fetch_add(1, std::memory_order_acq_rel) + 1;
                if (curWriters != 1 || activeReaders.load(std::memory_order_acquire) != 0) {
                    violations.fetch_add(1, std::memory_order_relaxed);
                }
                int nextVal = a + 1;
                a = nextVal;
                b = nextVal;
                c = nextVal * 2;
                activeWriters.fetch_sub(1, std::memory_order_acq_rel);
            }
        });
    }

    for (auto& w : writers) w.join();
    writersDone.store(true, std::memory_order_release);
    for (auto& r : threads) r.join();

    ASSERT_EQ(violations.load(), 0);
    ASSERT_EQ(a, writerThreads * writesPerWriter);
    ASSERT_EQ(b, a);
    ASSERT_EQ(c, a * 2);
}

// ============================================================================
// ThreadPool tests
// ============================================================================

void testThreadPoolConstructionAndZeroClamp() {
    concurrency::ThreadPool pool4(4);
    ASSERT_EQ(pool4.threadCount(), 4u);

    // waitAll on empty pool must return immediately
    pool4.waitAll();

    // Passing 0 threads must clamp to 1 worker
    concurrency::ThreadPool pool0(0);
    ASSERT_EQ(pool0.threadCount(), 1u);

    std::atomic<int> ran{0};
    pool0.submit([&]() { ran.fetch_add(1); });
    pool0.waitAll();
    ASSERT_EQ(ran.load(), 1);
}

void testThreadPoolBasicExecutionAndBarrier() {
    concurrency::ThreadPool pool(4);
    constexpr int numTasks = 1000;
    std::atomic<int> completed{0};
    std::atomic<int64_t> sum{0};

    for (int i = 1; i <= numTasks; ++i) {
        pool.submit([&, i]() {
            sum.fetch_add(i, std::memory_order_relaxed);
            completed.fetch_add(1, std::memory_order_relaxed);
        });
    }

    pool.waitAll();
    ASSERT_EQ(completed.load(), numTasks);
    ASSERT_EQ(sum.load(), static_cast<int64_t>(numTasks) * (numTasks + 1) / 2);
}

void testThreadPoolTrueParallelExecution() {
    constexpr size_t workers = 4;
    concurrency::ThreadPool pool(workers);

    std::atomic<size_t> arrived{0};
    std::atomic<size_t> maxConcurrent{0};
    std::atomic<size_t> currentConcurrent{0};
    std::mutex idMutex;
    std::set<std::thread::id> workerIds;

    for (size_t i = 0; i < workers; ++i) {
        pool.submit([&]() {
            {
                std::lock_guard<std::mutex> lock(idMutex);
                workerIds.insert(std::this_thread::get_id());
            }

            size_t cur = currentConcurrent.fetch_add(1, std::memory_order_acq_rel) + 1;
            size_t prevMax = maxConcurrent.load(std::memory_order_relaxed);
            while (cur > prevMax && !maxConcurrent.compare_exchange_weak(prevMax, cur)) {
            }

            arrived.fetch_add(1, std::memory_order_acq_rel);
            auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            while (arrived.load(std::memory_order_acquire) < workers &&
                   std::chrono::steady_clock::now() < deadline) {
                std::this_thread::yield();
            }

            currentConcurrent.fetch_sub(1, std::memory_order_acq_rel);
        });
    }

    pool.waitAll();
    ASSERT_EQ(arrived.load(), workers);
    ASSERT_EQ(workerIds.size(), workers);
    ASSERT_EQ(maxConcurrent.load(), workers);
}

void testThreadPoolExceptionSafety() {
    concurrency::ThreadPool pool(2);
    std::atomic<int> successfulTasks{0};

    pool.submit([]() { throw std::runtime_error("intentional std::runtime_error"); });
    pool.submit([]() { throw 42; });
    for (int i = 0; i < 20; ++i) {
        pool.submit([&, i]() {
            if (i % 4 == 0) {
                throw std::logic_error("periodic error");
            }
            successfulTasks.fetch_add(1, std::memory_order_relaxed);
        });
    }

    // Must not deadlock or terminate; workers must survive and execute remaining tasks
    pool.waitAll();
    ASSERT_EQ(successfulTasks.load(), 15);

    // Pool remains usable after exceptions
    pool.submit([&]() { successfulTasks.fetch_add(100); });
    pool.waitAll();
    ASSERT_EQ(successfulTasks.load(), 115);
}

void testThreadPoolDynamicResize() {
    concurrency::ThreadPool pool(1);
    ASSERT_EQ(pool.threadCount(), 1u);

    std::atomic<int> counter{0};
    for (int i = 0; i < 50; ++i) {
        pool.submit([&]() { counter.fetch_add(1, std::memory_order_relaxed); });
    }
    // resize() calls shutdown() first, which drains pending tasks before recreating workers
    pool.resize(6);
    ASSERT_EQ(pool.threadCount(), 6u);
    ASSERT_EQ(counter.load(), 50);

    // Scale up work
    for (int i = 0; i < 200; ++i) {
        pool.submit([&]() { counter.fetch_add(1, std::memory_order_relaxed); });
    }
    pool.waitAll();
    ASSERT_EQ(counter.load(), 250);

    // Scale down to 2
    pool.resize(2);
    ASSERT_EQ(pool.threadCount(), 2u);
    for (int i = 0; i < 100; ++i) {
        pool.submit([&]() { counter.fetch_add(1, std::memory_order_relaxed); });
    }
    pool.waitAll();
    ASSERT_EQ(counter.load(), 350);

    // Resize with 0 clamps to 1
    pool.resize(0);
    ASSERT_EQ(pool.threadCount(), 1u);
    pool.submit([&]() { counter.fetch_add(1); });
    pool.waitAll();
    ASSERT_EQ(counter.load(), 351);
}

void testThreadPoolGracefulShutdownAndIdempotency() {
    std::atomic<int> completed{0};
    {
        concurrency::ThreadPool pool(4);
        for (int i = 0; i < 200; ++i) {
            pool.submit([&]() { completed.fetch_add(1, std::memory_order_relaxed); });
        }
        // Explicit shutdown drains remaining tasks
        pool.shutdown();
        ASSERT_EQ(pool.threadCount(), 0u);
        ASSERT_EQ(completed.load(), 200);

        // Second shutdown is safe / idempotent
        pool.shutdown();
        ASSERT_EQ(pool.threadCount(), 0u);
    }

    // Destructor also drains queued tasks cleanly even without waitAll()
    std::atomic<int> destructorCompleted{0};
    {
        concurrency::ThreadPool pool(3);
        for (int i = 0; i < 150; ++i) {
            pool.submit([&]() { destructorCompleted.fetch_add(1, std::memory_order_relaxed); });
        }
    }
    ASSERT_EQ(destructorCompleted.load(), 150);
}

void testThreadPoolConcurrentSubmittersAndMultipleWaiters() {
    concurrency::ThreadPool pool(4);
    constexpr int producerThreads = 4;
    constexpr int tasksPerProducer = 500;
    std::atomic<int> totalExecuted{0};

    std::vector<std::thread> producers;
    for (int p = 0; p < producerThreads; ++p) {
        producers.emplace_back([&]() {
            for (int i = 0; i < tasksPerProducer; ++i) {
                pool.submit([&]() { totalExecuted.fetch_add(1, std::memory_order_relaxed); });
            }
        });
    }
    for (auto& t : producers) t.join();

    // Multiple external threads waiting on waitAll() simultaneously
    std::atomic<int> waitersSawAll{0};
    std::vector<std::thread> waiters;
    for (int w = 0; w < 3; ++w) {
        waiters.emplace_back([&]() {
            pool.waitAll();
            if (totalExecuted.load(std::memory_order_acquire) == producerThreads * tasksPerProducer) {
                waitersSawAll.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }
    for (auto& t : waiters) t.join();

    ASSERT_EQ(waitersSawAll.load(), 3);
    ASSERT_EQ(totalExecuted.load(), producerThreads * tasksPerProducer);
}

void testThreadPoolHighVolumeMultiBatchStress() {
    concurrency::ThreadPool pool(8);
    std::atomic<int> total{0};

    for (int batch = 0; batch < 5; ++batch) {
        for (int i = 0; i < 2000; ++i) {
            pool.submit([&]() { total.fetch_add(1, std::memory_order_relaxed); });
        }
        pool.waitAll();
        ASSERT_EQ(total.load(), (batch + 1) * 2000);
    }
}

int main() {
    testfw::TestRunner runner("Concurrency");

    runner.run("ConcurrentQueue_BasicFifoAndSize", testConcurrentQueueBasicFifoAndSize);
    runner.run("ConcurrentQueue_BlockingPopAndStopDrain", testConcurrentQueueBlockingPopAndStopDrain);
    runner.run("ConcurrentQueue_StopWakesBlockedConsumersAndReset", testConcurrentQueueStopWakesBlockedConsumersAndReset);
    runner.run("ConcurrentQueue_MultiProducerMultiConsumer", testConcurrentQueueMultiProducerMultiConsumer);

    runner.run("ReadWriteLock_ConcurrentReaders", testReadWriteLockConcurrentReaders);
    runner.run("ReadWriteLock_WriterExclusivityAndDataConsistency", testReadWriteLockWriterExclusivityAndDataConsistency);

    runner.run("ThreadPool_ConstructionAndZeroClamp", testThreadPoolConstructionAndZeroClamp);
    runner.run("ThreadPool_BasicExecutionAndBarrier", testThreadPoolBasicExecutionAndBarrier);
    runner.run("ThreadPool_TrueParallelExecution", testThreadPoolTrueParallelExecution);
    runner.run("ThreadPool_ExceptionSafety", testThreadPoolExceptionSafety);
    runner.run("ThreadPool_DynamicResize", testThreadPoolDynamicResize);
    runner.run("ThreadPool_GracefulShutdownAndIdempotency", testThreadPoolGracefulShutdownAndIdempotency);
    runner.run("ThreadPool_ConcurrentSubmittersAndMultipleWaiters", testThreadPoolConcurrentSubmittersAndMultipleWaiters);
    runner.run("ThreadPool_HighVolumeMultiBatchStress", testThreadPoolHighVolumeMultiBatchStress);

    return runner.summary();
}
