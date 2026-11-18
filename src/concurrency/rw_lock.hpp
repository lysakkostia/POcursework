#pragma once

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <mutex>
#include <shared_mutex>
#endif

namespace concurrency {

/**
 * @brief Cross-platform Reader-Writer Lock.
 *        Uses native Windows SRWLOCK on Win32 (avoiding MinGW winpthreads shared_mutex races)
 *        and std::shared_mutex on POSIX/Linux.
 */
class ReadWriteLock {
private:
#ifdef _WIN32
    mutable SRWLOCK lock_ = SRWLOCK_INIT;
#else
    mutable std::shared_mutex lock_;
#endif

public:
    ReadWriteLock() = default;
    ~ReadWriteLock() = default;

    ReadWriteLock(const ReadWriteLock&) = delete;
    ReadWriteLock& operator=(const ReadWriteLock&) = delete;

    void lock_shared() const noexcept {
#ifdef _WIN32
        AcquireSRWLockShared(&lock_);
#else
        lock_.lock_shared();
#endif
    }

    void unlock_shared() const noexcept {
#ifdef _WIN32
        ReleaseSRWLockShared(&lock_);
#else
        lock_.unlock_shared();
#endif
    }

    void lock() noexcept {
#ifdef _WIN32
        AcquireSRWLockExclusive(&lock_);
#else
        lock_.lock();
#endif
    }

    void unlock() noexcept {
#ifdef _WIN32
        ReleaseSRWLockExclusive(&lock_);
#else
        lock_.unlock();
#endif
    }
};

class SharedLockGuard {
private:
    const ReadWriteLock& rw_;
public:
    explicit SharedLockGuard(const ReadWriteLock& rw) noexcept : rw_(rw) { rw_.lock_shared(); }
    ~SharedLockGuard() { rw_.unlock_shared(); }
    SharedLockGuard(const SharedLockGuard&) = delete;
    SharedLockGuard& operator=(const SharedLockGuard&) = delete;
};

class UniqueLockGuard {
private:
    ReadWriteLock& rw_;
public:
    explicit UniqueLockGuard(ReadWriteLock& rw) noexcept : rw_(rw) { rw_.lock(); }
    ~UniqueLockGuard() { rw_.unlock(); }
    UniqueLockGuard(const UniqueLockGuard&) = delete;
    UniqueLockGuard& operator=(const UniqueLockGuard&) = delete;
};

} // namespace concurrency
