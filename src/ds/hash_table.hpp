#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <type_traits>
#include <utility>

namespace ds {

/**
 * @brief Custom hash functions (FNV-1a 64-bit for strings, SplitMix64 for integers).
 */
template <typename K>
struct CustomHasher {
    static size_t hash(const K& key) noexcept {
        if constexpr (std::is_same_v<K, std::string>) {
            uint64_t h = 14695981039346656037ULL;
            for (unsigned char c : key) {
                h ^= static_cast<uint64_t>(c);
                h *= 1099511628211ULL;
            }
            return static_cast<size_t>(h);
        } else if constexpr (std::is_integral_v<K>) {
            uint64_t x = static_cast<uint64_t>(key);
            x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
            x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
            x = x ^ (x >> 31);
            return static_cast<size_t>(x);
        } else {
            return std::hash<K>{}(key);
        }
    }
};

/**
 * @brief Custom separate-chaining HashTable built from scratch over a raw array of bucket linked lists.
 *        Evolved from 1st-year ASD HashTable/LinkedList implementation (REQ-FR-05).
 *        Zero usage of std::map or std::unordered_map.
 */
template <typename K, typename V>
class HashTable {
private:
    struct BucketNode {
        K key;
        V value;
        BucketNode* next = nullptr;

        BucketNode(const K& k, const V& v, BucketNode* n = nullptr)
            : key(k), value(v), next(n) {}

        BucketNode(K&& k, V&& v, BucketNode* n = nullptr)
            : key(std::move(k)), value(std::move(v)), next(n) {}

        BucketNode(const K& k, BucketNode* n = nullptr)
            : key(k), value(), next(n) {}
    };

    BucketNode** buckets_ = nullptr;
    size_t capacity_ = 0;
    size_t size_ = 0;
    static constexpr double MAX_LOAD_FACTOR = 0.75;

    static size_t nextPrimeCapacity(size_t minCap) noexcept {
        static constexpr size_t PRIMES[] = {
            17, 37, 79, 163, 331, 673, 1361, 2729, 5471, 10949,
            21911, 43853, 87719, 175447, 350899, 701819, 1403641,
            2807303, 5614657, 11229331
        };
        for (size_t p : PRIMES) {
            if (p >= minCap) return p;
        }
        return minCap | 1ULL;
    }

    size_t bucketIndex(const K& key, size_t cap) const noexcept {
        return CustomHasher<K>::hash(key) % cap;
    }

    void allocateBuckets(size_t newCapacity) {
        buckets_ = new BucketNode*[newCapacity];
        for (size_t i = 0; i < newCapacity; ++i) {
            buckets_[i] = nullptr;
        }
        capacity_ = newCapacity;
    }

    void rehash(size_t newCapacity) {
        BucketNode** newBuckets = new BucketNode*[newCapacity];
        for (size_t i = 0; i < newCapacity; ++i) {
            newBuckets[i] = nullptr;
        }

        for (size_t i = 0; i < capacity_; ++i) {
            BucketNode* node = buckets_[i];
            while (node != nullptr) {
                BucketNode* nextNode = node->next;
                size_t newIdx = bucketIndex(node->key, newCapacity);
                node->next = newBuckets[newIdx];
                newBuckets[newIdx] = node;
                node = nextNode;
            }
        }

        delete[] buckets_;
        buckets_ = newBuckets;
        capacity_ = newCapacity;
    }

    void ensureCapacityForInsert() {
        if (capacity_ == 0) {
            allocateBuckets(nextPrimeCapacity(17));
        } else if (static_cast<double>(size_ + 1) / static_cast<double>(capacity_) > MAX_LOAD_FACTOR) {
            rehash(nextPrimeCapacity(capacity_ * 2));
        }
    }

public:
    explicit HashTable(size_t initialCapacity = 17) {
        allocateBuckets(nextPrimeCapacity(initialCapacity));
    }

    ~HashTable() {
        clear();
        delete[] buckets_;
        buckets_ = nullptr;
        capacity_ = 0;
    }

    HashTable(const HashTable& other) {
        if (other.capacity_ > 0) {
            allocateBuckets(other.capacity_);
            for (size_t i = 0; i < other.capacity_; ++i) {
                BucketNode* node = other.buckets_[i];
                while (node != nullptr) {
                    insert(node->key, node->value);
                    node = node->next;
                }
            }
        }
    }

    HashTable& operator=(const HashTable& other) {
        if (this == &other) return *this;
        HashTable tmp(other);
        swap(tmp);
        return *this;
    }

    HashTable(HashTable&& other) noexcept
        : buckets_(other.buckets_), capacity_(other.capacity_), size_(other.size_) {
        other.buckets_ = nullptr;
        other.capacity_ = 0;
        other.size_ = 0;
    }

    HashTable& operator=(HashTable&& other) noexcept {
        if (this == &other) return *this;
        clear();
        delete[] buckets_;
        buckets_ = other.buckets_;
        capacity_ = other.capacity_;
        size_ = other.size_;
        other.buckets_ = nullptr;
        other.capacity_ = 0;
        other.size_ = 0;
        return *this;
    }

    void swap(HashTable& other) noexcept {
        std::swap(buckets_, other.buckets_);
        std::swap(capacity_, other.capacity_);
        std::swap(size_, other.size_);
    }

    void clear() {
        if (!buckets_) return;
        for (size_t i = 0; i < capacity_; ++i) {
            BucketNode* node = buckets_[i];
            while (node != nullptr) {
                BucketNode* nextNode = node->next;
                delete node;
                node = nextNode;
            }
            buckets_[i] = nullptr;
        }
        size_ = 0;
    }

    void insert(const K& key, V value) {
        ensureCapacityForInsert();
        size_t idx = bucketIndex(key, capacity_);
        BucketNode* node = buckets_[idx];
        while (node != nullptr) {
            if (node->key == key) {
                node->value = std::move(value);
                return;
            }
            node = node->next;
        }
        buckets_[idx] = new BucketNode(K(key), std::move(value), buckets_[idx]);
        ++size_;
    }

    V& get_or_insert(const K& key) {
        ensureCapacityForInsert();
        size_t idx = bucketIndex(key, capacity_);
        BucketNode* node = buckets_[idx];
        while (node != nullptr) {
            if (node->key == key) {
                return node->value;
            }
            node = node->next;
        }
        BucketNode* newNode = new BucketNode(key, buckets_[idx]);
        buckets_[idx] = newNode;
        ++size_;
        return newNode->value;
    }

    V* find(const K& key) noexcept {
        if (capacity_ == 0) return nullptr;
        size_t idx = bucketIndex(key, capacity_);
        BucketNode* node = buckets_[idx];
        while (node != nullptr) {
            if (node->key == key) {
                return &node->value;
            }
            node = node->next;
        }
        return nullptr;
    }

    const V* find(const K& key) const noexcept {
        if (capacity_ == 0) return nullptr;
        size_t idx = bucketIndex(key, capacity_);
        BucketNode* node = buckets_[idx];
        while (node != nullptr) {
            if (node->key == key) {
                return &node->value;
            }
            node = node->next;
        }
        return nullptr;
    }

    bool erase(const K& key) {
        if (capacity_ == 0) return false;
        size_t idx = bucketIndex(key, capacity_);
        BucketNode* prev = nullptr;
        BucketNode* node = buckets_[idx];
        while (node != nullptr) {
            if (node->key == key) {
                if (prev) {
                    prev->next = node->next;
                } else {
                    buckets_[idx] = node->next;
                }
                delete node;
                --size_;
                return true;
            }
            prev = node;
            node = node->next;
        }
        return false;
    }

    template <typename Func>
    void for_each(Func&& fn) const {
        if (!buckets_) return;
        for (size_t i = 0; i < capacity_; ++i) {
            BucketNode* node = buckets_[i];
            while (node != nullptr) {
                fn(node->key, node->value);
                node = node->next;
            }
        }
    }

    template <typename Func>
    void for_each_mutable(Func&& fn) {
        if (!buckets_) return;
        for (size_t i = 0; i < capacity_; ++i) {
            BucketNode* node = buckets_[i];
            while (node != nullptr) {
                fn(node->key, node->value);
                node = node->next;
            }
        }
    }

    size_t size() const noexcept { return size_; }
    size_t capacity() const noexcept { return capacity_; }
    bool empty() const noexcept { return size_ == 0; }
};

} // namespace ds
