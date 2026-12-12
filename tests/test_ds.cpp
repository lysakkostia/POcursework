#include <cstdint>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

#include "../src/ds/dynamic_array.hpp"
#include "../src/ds/hash_table.hpp"
#include "../src/ds/linked_queue.hpp"
#include "test_framework.hpp"

namespace {

struct CollidingKey {
    int id = 0;
    bool operator==(const CollidingKey& other) const noexcept { return id == other.id; }
};

struct TrackedObject {
    static int liveCount;
    int value = 0;

    TrackedObject() : value(0) { ++liveCount; }
    explicit TrackedObject(int v) : value(v) { ++liveCount; }
    TrackedObject(const TrackedObject& other) : value(other.value) { ++liveCount; }
    TrackedObject(TrackedObject&& other) noexcept : value(other.value) {
        other.value = -1;
        ++liveCount;
    }
    TrackedObject& operator=(const TrackedObject& other) = default;
    TrackedObject& operator=(TrackedObject&& other) noexcept {
        value = other.value;
        other.value = -1;
        return *this;
    }
    ~TrackedObject() { --liveCount; }
};

int TrackedObject::liveCount = 0;

} // namespace

namespace std {
template <>
struct hash<CollidingKey> {
    size_t operator()(const CollidingKey&) const noexcept {
        // Deliberately force every key into the same bucket to test separate chaining
        return 42;
    }
};
} // namespace std

// ============================================================================
// DynamicArray tests
// ============================================================================

void testDynamicArrayBasicAndGrowth() {
    ds::DynamicArray<int> arr;
    ASSERT_TRUE(arr.empty());
    ASSERT_EQ(arr.size(), 0u);
    ASSERT_EQ(arr.capacity(), 0u);

    for (int i = 0; i < 1000; ++i) {
        arr.push_back(i * 2);
    }
    ASSERT_FALSE(arr.empty());
    ASSERT_EQ(arr.size(), 1000u);
    ASSERT_GE(arr.capacity(), 1000u);
    ASSERT_EQ(arr[0], 0);
    ASSERT_EQ(arr[500], 1000);
    ASSERT_EQ(arr[999], 1998);
    ASSERT_EQ(arr.back(), 1998);

    const ds::DynamicArray<int>& cref = arr;
    ASSERT_EQ(cref[0], 0);
    ASSERT_EQ(cref.at(999), 1998);
    ASSERT_EQ(cref.back(), 1998);
}

void testDynamicArrayConstructorsAndReserve() {
    ds::DynamicArray<int> zeroCap(0);
    ASSERT_TRUE(zeroCap.empty());
    ASSERT_EQ(zeroCap.capacity(), 0u);

    ds::DynamicArray<int> prealloc(32);
    ASSERT_TRUE(prealloc.empty());
    ASSERT_EQ(prealloc.capacity(), 32u);

    prealloc.reserve(10); // smaller than current capacity -> no-op
    ASSERT_EQ(prealloc.capacity(), 32u);

    for (int i = 0; i < 10; ++i) {
        prealloc.push_back(i);
    }
    prealloc.reserve(64);
    ASSERT_EQ(prealloc.capacity(), 64u);
    ASSERT_EQ(prealloc.size(), 10u);
    for (int i = 0; i < 10; ++i) {
        ASSERT_EQ(prealloc[static_cast<size_t>(i)], i);
    }
}

void testDynamicArrayBoundsAndClear() {
    ds::DynamicArray<std::string> arr;
    ASSERT_THROWS(arr.at(0), std::out_of_range);

    arr.push_back("first");
    arr.push_back("second");
    ASSERT_EQ(arr.at(0), "first");
    ASSERT_EQ(arr.at(1), "second");
    ASSERT_THROWS(arr.at(2), std::out_of_range);

    const auto& cref = arr;
    ASSERT_THROWS(cref.at(2), std::out_of_range);

    size_t capBeforeClear = arr.capacity();
    arr.clear();
    ASSERT_TRUE(arr.empty());
    ASSERT_EQ(arr.size(), 0u);
    ASSERT_EQ(arr.capacity(), capBeforeClear);
    ASSERT_THROWS(arr.at(0), std::out_of_range);

    // Reuse after clear
    arr.push_back("reused");
    ASSERT_EQ(arr.size(), 1u);
    ASSERT_EQ(arr[0], "reused");
}

void testDynamicArrayCopyMoveSwapAndIteration() {
    ds::DynamicArray<int> a;
    for (int i = 1; i <= 5; ++i) a.push_back(i);

    // Copy constructor
    ds::DynamicArray<int> b(a);
    ASSERT_EQ(b.size(), 5u);
    b[0] = 99;
    ASSERT_EQ(a[0], 1); // deep copy

    // Copy assignment + self-assignment
    ds::DynamicArray<int> c;
    c.push_back(777);
    c = a;
    ASSERT_EQ(c.size(), 5u);
    ASSERT_EQ(c[4], 5);
    c = c;
    ASSERT_EQ(c.size(), 5u);
    ASSERT_EQ(c[4], 5);

    // Move constructor
    ds::DynamicArray<int> d(std::move(b));
    ASSERT_EQ(d.size(), 5u);
    ASSERT_EQ(d[0], 99);
    ASSERT_TRUE(b.empty());
    ASSERT_EQ(b.capacity(), 0u);

    // Move assignment + self-move
    ds::DynamicArray<int> e;
    e.push_back(123);
    e = std::move(d);
    ASSERT_EQ(e.size(), 5u);
    ASSERT_EQ(e[0], 99);
    ASSERT_TRUE(d.empty());
    auto& eSelf = e;
    e = std::move(eSelf);
    ASSERT_EQ(e.size(), 5u);

    // Swap
    a.swap(e);
    ASSERT_EQ(a[0], 99);
    ASSERT_EQ(e[0], 1);

    // Mutable & const range-based for
    int sum = 0;
    for (int& x : e) {
        x *= 10;
    }
    const auto& ce = e;
    for (int x : ce) {
        sum += x;
    }
    ASSERT_EQ(sum, 150);
}

void testDynamicArrayMoveOnlyAndLifecycle() {
    ds::DynamicArray<std::unique_ptr<int>> ptrs;
    for (int i = 0; i < 20; ++i) {
        ptrs.push_back(std::make_unique<int>(i * 3));
    }
    ASSERT_EQ(ptrs.size(), 20u);
    ASSERT_EQ(*ptrs[19], 57);
    ptrs.clear();
    ASSERT_TRUE(ptrs.empty());

    TrackedObject::liveCount = 0;
    {
        ds::DynamicArray<TrackedObject> objs;
        for (int i = 0; i < 50; ++i) {
            objs.push_back(TrackedObject(i));
        }
        ds::DynamicArray<TrackedObject> copy = objs;
        ASSERT_EQ(copy.size(), 50u);
        ASSERT_EQ(copy[49].value, 49);
    }
    ASSERT_EQ(TrackedObject::liveCount, 0);
}

// ============================================================================
// LinkedQueue tests
// ============================================================================

void testLinkedQueueFifoAndReuse() {
    ds::LinkedQueue<std::string> q;
    ASSERT_TRUE(q.empty());
    ASSERT_EQ(q.size(), 0u);

    std::string out;
    ASSERT_FALSE(q.pop(out));

    // Single-element transition head==tail -> nullptr -> push again
    q.push("only");
    ASSERT_EQ(q.size(), 1u);
    ASSERT_TRUE(q.pop(out));
    ASSERT_EQ(out, "only");
    ASSERT_TRUE(q.empty());
    ASSERT_FALSE(q.pop(out));

    // Interleaved pushes & pops
    std::string alpha = "alpha";
    q.push(alpha); // lvalue push
    q.push(std::string("beta")); // rvalue push
    q.push("gamma");
    ASSERT_EQ(q.size(), 3u);

    ASSERT_TRUE(q.pop(out));
    ASSERT_EQ(out, "alpha");
    ASSERT_TRUE(q.pop(out));
    ASSERT_EQ(out, "beta");
    q.push("delta");
    ASSERT_TRUE(q.pop(out));
    ASSERT_EQ(out, "gamma");
    ASSERT_TRUE(q.pop(out));
    ASSERT_EQ(out, "delta");
    ASSERT_FALSE(q.pop(out));
    ASSERT_TRUE(q.empty());
}

void testLinkedQueueLargeFifoClearAndMove() {
    ds::LinkedQueue<int> q;
    for (int i = 0; i < 5000; ++i) {
        q.push(i);
    }
    ASSERT_EQ(q.size(), 5000u);
    for (int i = 0; i < 5000; ++i) {
        int val = -1;
        ASSERT_TRUE(q.pop(val));
        ASSERT_EQ(val, i);
    }
    ASSERT_TRUE(q.empty());

    // Clear and reuse
    q.push(10);
    q.push(20);
    q.clear();
    ASSERT_TRUE(q.empty());
    ASSERT_EQ(q.size(), 0u);
    q.clear(); // clear on already empty queue
    q.push(30);

    // Move constructor
    ds::LinkedQueue<int> q2(std::move(q));
    ASSERT_TRUE(q.empty());
    ASSERT_EQ(q2.size(), 1u);

    // Move assignment into non-empty queue + self-move
    ds::LinkedQueue<int> q3;
    q3.push(999);
    q3.push(888);
    q3 = std::move(q2);
    ASSERT_TRUE(q2.empty());
    ASSERT_EQ(q3.size(), 1u);
    auto& q3Self = q3;
    q3 = std::move(q3Self);
    int out = 0;
    ASSERT_TRUE(q3.pop(out));
    ASSERT_EQ(out, 30);
    ASSERT_TRUE(q3.empty());
}

void testLinkedQueueMoveOnlyAndDestructorCleanup() {
    ds::LinkedQueue<std::unique_ptr<int>> pq;
    pq.push(std::make_unique<int>(42));
    pq.push(std::make_unique<int>(84));
    std::unique_ptr<int> out;
    ASSERT_TRUE(pq.pop(out));
    ASSERT_EQ(*out, 42);
    ASSERT_TRUE(pq.pop(out));
    ASSERT_EQ(*out, 84);
    ASSERT_FALSE(pq.pop(out));

    TrackedObject::liveCount = 0;
    {
        ds::LinkedQueue<TrackedObject> tq;
        for (int i = 0; i < 100; ++i) {
            tq.push(TrackedObject(i));
        }
        ASSERT_EQ(TrackedObject::liveCount, 100);
    }
    ASSERT_EQ(TrackedObject::liveCount, 0);
}

// ============================================================================
// HashTable & CustomHasher tests
// ============================================================================

void testCustomHasher() {
    ASSERT_EQ(ds::CustomHasher<std::string>::hash("parallel"),
              ds::CustomHasher<std::string>::hash("parallel"));
    ASSERT_NE(ds::CustomHasher<std::string>::hash("parallel"),
              ds::CustomHasher<std::string>::hash("computing"));
    ASSERT_EQ(ds::CustomHasher<std::string>::hash(""),
              ds::CustomHasher<std::string>::hash(""));

    ASSERT_EQ(ds::CustomHasher<uint32_t>::hash(12345u),
              ds::CustomHasher<uint32_t>::hash(12345u));
    ASSERT_NE(ds::CustomHasher<uint32_t>::hash(0u),
              ds::CustomHasher<uint32_t>::hash(1u));
    ASSERT_NE(ds::CustomHasher<int>::hash(-1),
              ds::CustomHasher<int>::hash(1));

    // Fallback std::hash path
    ASSERT_EQ(ds::CustomHasher<CollidingKey>::hash(CollidingKey{1}), 42u);
}

void testHashTableInsertRehashOverwriteAndFind() {
    ds::HashTable<std::string, int> ht(1);
    ASSERT_TRUE(ht.empty());
    ASSERT_EQ(ht.capacity(), 17u); // rounded up to first prime

    // Trigger multiple prime rehashes
    for (int i = 0; i < 5000; ++i) {
        ht.insert("term_" + std::to_string(i), i);
    }
    ASSERT_EQ(ht.size(), 5000u);
    ASSERT_GT(ht.capacity(), 5000u);

    const auto& cht = ht;
    for (int i = 0; i < 5000; ++i) {
        int* val = ht.find("term_" + std::to_string(i));
        ASSERT_TRUE(val != nullptr);
        ASSERT_EQ(*val, i);

        const int* cval = cht.find("term_" + std::to_string(i));
        ASSERT_TRUE(cval != nullptr);
        ASSERT_EQ(*cval, i);
    }
    ASSERT_TRUE(ht.find("nonexistent") == nullptr);
    ASSERT_TRUE(cht.find("nonexistent") == nullptr);

    // Overwrite existing key via insert() without increasing size
    ht.insert("term_42", 9999);
    ASSERT_EQ(ht.size(), 5000u);
    ASSERT_EQ(*ht.find("term_42"), 9999);

    // get_or_insert existing and new keys
    ht.get_or_insert("term_42") += 1;
    ASSERT_EQ(*ht.find("term_42"), 10000);
    ASSERT_EQ(ht.size(), 5000u);

    int& fresh = ht.get_or_insert("brand_new_key");
    ASSERT_EQ(fresh, 0);
    fresh = 77;
    ASSERT_EQ(*ht.find("brand_new_key"), 77);
    ASSERT_EQ(ht.size(), 5001u);
}

void testHashTableCollisionsAndEraseChainPositions() {
    ds::HashTable<CollidingKey, int> ht(17);

    // Insert 10 colliding keys (all hash to same bucket)
    // Bucket list order (prepend): 9 -> 8 -> 7 -> ... -> 1 -> 0
    for (int i = 0; i < 10; ++i) {
        ht.insert(CollidingKey{i}, i * 10);
    }
    ASSERT_EQ(ht.size(), 10u);

    // Erase head of chain (9)
    ASSERT_TRUE(ht.erase(CollidingKey{9}));
    ASSERT_TRUE(ht.find(CollidingKey{9}) == nullptr);
    ASSERT_EQ(ht.size(), 9u);

    // Erase middle of chain (5)
    ASSERT_TRUE(ht.erase(CollidingKey{5}));
    ASSERT_TRUE(ht.find(CollidingKey{5}) == nullptr);
    ASSERT_EQ(ht.size(), 8u);

    // Erase tail of chain (0)
    ASSERT_TRUE(ht.erase(CollidingKey{0}));
    ASSERT_TRUE(ht.find(CollidingKey{0}) == nullptr);
    ASSERT_EQ(ht.size(), 7u);

    // Erase already-erased / missing key
    ASSERT_FALSE(ht.erase(CollidingKey{5}));
    ASSERT_FALSE(ht.erase(CollidingKey{999}));
    ASSERT_EQ(ht.size(), 7u);

    // Verify all remaining keys intact
    for (int i = 0; i < 10; ++i) {
        int* val = ht.find(CollidingKey{i});
        if (i == 0 || i == 5 || i == 9) {
            ASSERT_TRUE(val == nullptr);
        } else {
            ASSERT_TRUE(val != nullptr);
            ASSERT_EQ(*val, i * 10);
        }
    }

    // Trigger rehash with heavy collisions
    for (int i = 10; i < 40; ++i) {
        ht.insert(CollidingKey{i}, i * 10);
    }
    ASSERT_EQ(ht.size(), 37u);
    for (int i = 10; i < 40; ++i) {
        ASSERT_EQ(*ht.find(CollidingKey{i}), i * 10);
    }
}

void testHashTableCopyMoveSwapClearAndIteration() {
    ds::HashTable<uint32_t, double> scores(17);
    for (uint32_t id = 1; id <= 200; ++id) {
        scores.get_or_insert(id) += 1.5 * id;
    }
    ASSERT_EQ(scores.size(), 200u);
    ASSERT_NEAR(*scores.find(100u), 150.0, 1e-9);

    // for_each & for_each_mutable
    size_t visited = 0;
    double sum = 0.0;
    scores.for_each([&](const uint32_t&, const double& v) {
        ++visited;
        sum += v;
    });
    ASSERT_EQ(visited, 200u);
    // 1.5 * (200 * 201 / 2) = 1.5 * 20100 = 30150.0
    ASSERT_NEAR(sum, 30150.0, 1e-6);

    scores.for_each_mutable([](const uint32_t&, double& v) {
        v *= 2.0;
    });
    ASSERT_NEAR(*scores.find(100u), 300.0, 1e-9);

    // Copy constructor & copy assignment (including self-assignment)
    ds::HashTable<uint32_t, double> copyCtor(scores);
    ASSERT_EQ(copyCtor.size(), 200u);
    copyCtor.insert(100u, -1.0);
    ASSERT_NEAR(*scores.find(100u), 300.0, 1e-9); // original untouched

    ds::HashTable<uint32_t, double> copyAssign;
    copyAssign.insert(999u, 1.0);
    copyAssign = scores;
    ASSERT_EQ(copyAssign.size(), 200u);
    ASSERT_TRUE(copyAssign.find(999u) == nullptr);
    copyAssign = copyAssign;
    ASSERT_EQ(copyAssign.size(), 200u);

    // Move constructor & operations on moved-from table
    ds::HashTable<uint32_t, double> moved(std::move(copyAssign));
    ASSERT_EQ(moved.size(), 200u);
    ASSERT_TRUE(copyAssign.empty());
    ASSERT_EQ(copyAssign.capacity(), 0u);
    ASSERT_TRUE(copyAssign.find(100u) == nullptr);
    const auto& cMovedFrom = copyAssign;
    ASSERT_TRUE(cMovedFrom.find(100u) == nullptr);
    ASSERT_FALSE(copyAssign.erase(100u));
    size_t movedFromVisits = 0;
    copyAssign.for_each([&](const uint32_t&, const double&) { ++movedFromVisits; });
    ASSERT_EQ(movedFromVisits, 0u);
    copyAssign.clear();
    // Re-insert into moved-from table should lazily reallocate buckets
    copyAssign.insert(7u, 77.0);
    ASSERT_EQ(copyAssign.size(), 1u);
    ASSERT_NEAR(*copyAssign.find(7u), 77.0, 1e-9);

    // Move assignment + self-move
    ds::HashTable<uint32_t, double> moveAssign;
    moveAssign.insert(1u, 1.0);
    moveAssign = std::move(moved);
    ASSERT_EQ(moveAssign.size(), 200u);
    ASSERT_TRUE(moved.empty());
    auto& moveAssignSelf = moveAssign;
    moveAssign = std::move(moveAssignSelf);
    ASSERT_EQ(moveAssign.size(), 200u);

    // Swap
    copyAssign.swap(moveAssign);
    ASSERT_EQ(copyAssign.size(), 200u);
    ASSERT_EQ(moveAssign.size(), 1u);

    // Clear and reuse
    copyAssign.clear();
    ASSERT_TRUE(copyAssign.empty());
    ASSERT_EQ(copyAssign.size(), 0u);
    ASSERT_TRUE(copyAssign.find(100u) == nullptr);
    copyAssign.insert(5u, 5.5);
    ASSERT_EQ(copyAssign.size(), 1u);
    ASSERT_NEAR(*copyAssign.find(5u), 5.5, 1e-9);
}

int main() {
    testfw::TestRunner runner("DataStructures");

    runner.run("DynamicArray_BasicAndGrowth", testDynamicArrayBasicAndGrowth);
    runner.run("DynamicArray_ConstructorsAndReserve", testDynamicArrayConstructorsAndReserve);
    runner.run("DynamicArray_BoundsAndClear", testDynamicArrayBoundsAndClear);
    runner.run("DynamicArray_CopyMoveSwapAndIteration", testDynamicArrayCopyMoveSwapAndIteration);
    runner.run("DynamicArray_MoveOnlyAndLifecycle", testDynamicArrayMoveOnlyAndLifecycle);

    runner.run("LinkedQueue_FifoAndReuse", testLinkedQueueFifoAndReuse);
    runner.run("LinkedQueue_LargeFifoClearAndMove", testLinkedQueueLargeFifoClearAndMove);
    runner.run("LinkedQueue_MoveOnlyAndDestructorCleanup", testLinkedQueueMoveOnlyAndDestructorCleanup);

    runner.run("CustomHasher_StringsIntegersAndFallback", testCustomHasher);
    runner.run("HashTable_InsertRehashOverwriteAndFind", testHashTableInsertRehashOverwriteAndFind);
    runner.run("HashTable_CollisionsAndEraseChainPositions", testHashTableCollisionsAndEraseChainPositions);
    runner.run("HashTable_CopyMoveSwapClearAndIteration", testHashTableCopyMoveSwapClearAndIteration);

    return runner.summary();
}
