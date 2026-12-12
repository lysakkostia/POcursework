#pragma once

#include <chrono>
#include <cmath>
#include <exception>
#include <functional>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace testfw {

struct AssertionFailure : public std::runtime_error {
    explicit AssertionFailure(const std::string& msg) : std::runtime_error(msg) {}
};

class TestRunner {
private:
    std::string suiteName_;
    int passed_ = 0;
    int failed_ = 0;

public:
    explicit TestRunner(std::string suiteName) : suiteName_(std::move(suiteName)) {}

    void run(const std::string& testName, const std::function<void()>& fn) {
        auto start = std::chrono::steady_clock::now();
        try {
            fn();
            auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - start
            ).count();
            ++passed_;
            std::cout << "[PASS] " << suiteName_ << "::" << testName
                      << " (" << ms << " ms)\n";
        } catch (const AssertionFailure& e) {
            ++failed_;
            std::cerr << "[FAIL] " << suiteName_ << "::" << testName
                      << "\n       " << e.what() << "\n";
        } catch (const std::exception& e) {
            ++failed_;
            std::cerr << "[FAIL] " << suiteName_ << "::" << testName
                      << "\n       Unhandled std::exception: " << e.what() << "\n";
        } catch (...) {
            ++failed_;
            std::cerr << "[FAIL] " << suiteName_ << "::" << testName
                      << "\n       Unhandled unknown exception\n";
        }
    }

    int summary() const {
        std::cout << "=== " << suiteName_ << ": " << passed_ << " passed, "
                  << failed_ << " failed ===\n";
        return failed_ == 0 ? 0 : 1;
    }
};

template <typename A, typename B>
inline std::string formatComparison(
    const char* file,
    int line,
    const char* op,
    const char* lhsExpr,
    const char* rhsExpr,
    const A& lhsVal,
    const B& rhsVal
) {
    std::ostringstream oss;
    oss << file << ":" << line << ": assertion failed: (" << lhsExpr << " " << op << " " << rhsExpr << ")"
        << " [lhs=" << lhsVal << ", rhs=" << rhsVal << "]";
    return oss.str();
}

} // namespace testfw

#define ASSERT_TRUE(cond)                                                                      \
    do {                                                                                       \
        if (!(cond)) {                                                                         \
            std::ostringstream _oss;                                                           \
            _oss << __FILE__ << ":" << __LINE__ << ": expected TRUE: " << #cond;               \
            throw ::testfw::AssertionFailure(_oss.str());                                      \
        }                                                                                      \
    } while (false)

#define ASSERT_FALSE(cond)                                                                     \
    do {                                                                                       \
        if ((cond)) {                                                                          \
            std::ostringstream _oss;                                                           \
            _oss << __FILE__ << ":" << __LINE__ << ": expected FALSE: " << #cond;              \
            throw ::testfw::AssertionFailure(_oss.str());                                      \
        }                                                                                      \
    } while (false)

#define ASSERT_EQ(lhs, rhs)                                                                    \
    do {                                                                                       \
        const auto& _lhs = (lhs);                                                              \
        const auto& _rhs = (rhs);                                                              \
        if (!(_lhs == _rhs)) {                                                                 \
            throw ::testfw::AssertionFailure(                                                  \
                ::testfw::formatComparison(__FILE__, __LINE__, "==", #lhs, #rhs, _lhs, _rhs)); \
        }                                                                                      \
    } while (false)

#define ASSERT_NE(lhs, rhs)                                                                    \
    do {                                                                                       \
        const auto& _lhs = (lhs);                                                              \
        const auto& _rhs = (rhs);                                                              \
        if (!(_lhs != _rhs)) {                                                                 \
            throw ::testfw::AssertionFailure(                                                  \
                ::testfw::formatComparison(__FILE__, __LINE__, "!=", #lhs, #rhs, _lhs, _rhs)); \
        }                                                                                      \
    } while (false)

#define ASSERT_LT(lhs, rhs)                                                                    \
    do {                                                                                       \
        const auto& _lhs = (lhs);                                                              \
        const auto& _rhs = (rhs);                                                              \
        if (!(_lhs < _rhs)) {                                                                  \
            throw ::testfw::AssertionFailure(                                                  \
                ::testfw::formatComparison(__FILE__, __LINE__, "<", #lhs, #rhs, _lhs, _rhs));  \
        }                                                                                      \
    } while (false)

#define ASSERT_LE(lhs, rhs)                                                                    \
    do {                                                                                       \
        const auto& _lhs = (lhs);                                                              \
        const auto& _rhs = (rhs);                                                              \
        if (!(_lhs <= _rhs)) {                                                                 \
            throw ::testfw::AssertionFailure(                                                  \
                ::testfw::formatComparison(__FILE__, __LINE__, "<=", #lhs, #rhs, _lhs, _rhs)); \
        }                                                                                      \
    } while (false)

#define ASSERT_GT(lhs, rhs)                                                                    \
    do {                                                                                       \
        const auto& _lhs = (lhs);                                                              \
        const auto& _rhs = (rhs);                                                              \
        if (!(_lhs > _rhs)) {                                                                  \
            throw ::testfw::AssertionFailure(                                                  \
                ::testfw::formatComparison(__FILE__, __LINE__, ">", #lhs, #rhs, _lhs, _rhs));  \
        }                                                                                      \
    } while (false)

#define ASSERT_GE(lhs, rhs)                                                                    \
    do {                                                                                       \
        const auto& _lhs = (lhs);                                                              \
        const auto& _rhs = (rhs);                                                              \
        if (!(_lhs >= _rhs)) {                                                                 \
            throw ::testfw::AssertionFailure(                                                  \
                ::testfw::formatComparison(__FILE__, __LINE__, ">=", #lhs, #rhs, _lhs, _rhs)); \
        }                                                                                      \
    } while (false)

#define ASSERT_NEAR(lhs, rhs, eps)                                                             \
    do {                                                                                       \
        const double _lhs = static_cast<double>(lhs);                                          \
        const double _rhs = static_cast<double>(rhs);                                          \
        const double _eps = static_cast<double>(eps);                                          \
        if (std::fabs(_lhs - _rhs) > _eps) {                                                   \
            std::ostringstream _oss;                                                           \
            _oss << __FILE__ << ":" << __LINE__ << ": expected |" << #lhs << " - " << #rhs     \
                 << "| <= " << _eps << " [lhs=" << _lhs << ", rhs=" << _rhs                    \
                 << ", diff=" << std::fabs(_lhs - _rhs) << "]";                                \
            throw ::testfw::AssertionFailure(_oss.str());                                      \
        }                                                                                      \
    } while (false)

#define ASSERT_THROWS(expr, exceptionType)                                                     \
    do {                                                                                       \
        bool _caught = false;                                                                  \
        try {                                                                                  \
            (void)(expr);                                                                      \
        } catch (const exceptionType&) {                                                       \
            _caught = true;                                                                    \
        }                                                                                      \
        if (!_caught) {                                                                        \
            std::ostringstream _oss;                                                           \
            _oss << __FILE__ << ":" << __LINE__ << ": expected exception " << #exceptionType   \
                 << " from: " << #expr;                                                        \
            throw ::testfw::AssertionFailure(_oss.str());                                      \
        }                                                                                      \
    } while (false)
