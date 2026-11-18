#pragma once

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>

#include "../ds/dynamic_array.hpp"
#include "../ds/linked_queue.hpp"

namespace concurrency {

/**
 * @brief Thread-safe FIFO task queue backed by ds::LinkedQueue.
 */
template <typename T>
class ConcurrentQueue {
private:
    ds::LinkedQueue<T> queue_;
    mutable std::mutex mutex_;
    std::condition_variable cvNotEmpty_;
    bool stopped_ = false;

public:
    void push(T item) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            queue_.push(std::move(item));
        }
        cvNotEmpty_.notify_one();
    }

    bool pop(T& out) {
        std::unique_lock<std::mutex> lock(mutex_);
        cvNotEmpty_.wait(lock, [this]() { return !queue_.empty() || stopped_; });
        if (queue_.empty() && stopped_) {
            return false;
        }
        return queue_.pop(out);
    }

    void stop() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopped_ = true;
        }
        cvNotEmpty_.notify_all();
    }

    void reset() {
        std::lock_guard<std::mutex> lock(mutex_);
        stopped_ = false;
        queue_.clear();
    }

    size_t size() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return queue_.size();
    }
};

/**
 * @brief Custom thread pool managing worker threads over ConcurrentQueue.
 */
class ThreadPool {
private:
    ds::DynamicArray<std::thread> workers_;
    ConcurrentQueue<std::function<void()>> taskQueue_;
    std::atomic<size_t> activeTasks_{0};
    std::mutex waitMutex_;
    std::condition_variable cvWait_;

public:
    explicit ThreadPool(size_t threads = std::thread::hardware_concurrency()) {
        resize(threads);
    }

    ~ThreadPool() {
        shutdown();
    }

    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;

    void submit(std::function<void()> task) {
        activeTasks_.fetch_add(1, std::memory_order_relaxed);
        taskQueue_.push([this, task = std::move(task)]() {
            try {
                task();
            } catch (...) {
            }
            if (activeTasks_.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                std::lock_guard<std::mutex> lock(waitMutex_);
                cvWait_.notify_all();
            }
        });
    }

    void waitAll() {
        std::unique_lock<std::mutex> lock(waitMutex_);
        cvWait_.wait(lock, [this]() {
            return activeTasks_.load(std::memory_order_acquire) == 0;
        });
    }

    void resize(size_t threads) {
        if (threads == 0) threads = 1;
        shutdown();
        taskQueue_.reset();
        workers_.reserve(threads);
        for (size_t i = 0; i < threads; ++i) {
            workers_.push_back(std::thread([this]() {
                std::function<void()> task;
                while (taskQueue_.pop(task)) {
                    task();
                }
            }));
        }
    }

    void shutdown() {
        taskQueue_.stop();
        for (size_t i = 0; i < workers_.size(); ++i) {
            if (workers_[i].joinable()) {
                workers_[i].join();
            }
        }
        workers_.clear();
    }

    size_t threadCount() const noexcept {
        return workers_.size();
    }
};

} // namespace concurrency
