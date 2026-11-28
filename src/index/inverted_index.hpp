#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <string>
#include <utility>

#include "../concurrency/rw_lock.hpp"
#include "../ds/dynamic_array.hpp"
#include "../ds/hash_table.hpp"
#include "tokenizer.hpp"

namespace idx {

struct Posting {
    uint32_t docId = 0;
    uint32_t termFreq = 0;
    uint32_t firstByteOffset = 0;
};

struct DocumentRecord {
    uint32_t id = 0;
    std::string filename;
    std::string path;
    size_t totalWords = 0;
    std::string snippetPreview;
};

struct ShardTermEntry {
    std::string term;
    uint32_t freq = 0;
    uint32_t firstByteOffset = 0;
};

/**
 * @brief Single shard of the inverted index protected by a cross-platform Reader-Writer lock.
 *        Uses custom ds::HashTable and ds::DynamicArray (zero std::map).
 */
class IndexShard {
private:
    mutable concurrency::ReadWriteLock rwLock_;
    ds::HashTable<std::string, ds::DynamicArray<Posting>> indexMap_;

public:
    void addBatch(uint32_t docId, const ds::DynamicArray<ShardTermEntry>& entries) {
        if (entries.empty()) return;
        concurrency::UniqueLockGuard lock(rwLock_);
        for (size_t i = 0; i < entries.size(); ++i) {
            const auto& e = entries[i];
            ds::DynamicArray<Posting>& postings = indexMap_.get_or_insert(e.term);
            postings.push_back({docId, e.freq, e.firstByteOffset});
        }
    }

    ds::DynamicArray<Posting> getPostings(const std::string& term) const {
        concurrency::SharedLockGuard lock(rwLock_);
        const ds::DynamicArray<Posting>* found = indexMap_.find(term);
        if (found != nullptr) {
            return *found;
        }
        return {};
    }

    size_t getTermCount() const {
        concurrency::SharedLockGuard lock(rwLock_);
        return indexMap_.size();
    }

    void clear() {
        concurrency::UniqueLockGuard lock(rwLock_);
        indexMap_.clear();
    }
};

/**
 * @brief Sharded thread-safe inverted index built on top of custom data structures.
 *        Partitions terms into 128 independent shards to eliminate lock contention and race conditions.
 */
class ThreadSafeInvertedIndex {
public:
    static constexpr size_t NUM_SHARDS = 128;

private:
    IndexShard shards_[NUM_SHARDS];
    mutable concurrency::ReadWriteLock docRegistryLock_;
    ds::DynamicArray<DocumentRecord> documents_;
    std::atomic<size_t> totalIndexedTokens_{0};

    static size_t getShardIndex(const std::string& term) noexcept {
        return ds::CustomHasher<std::string>::hash(term) % NUM_SHARDS;
    }

    static std::string makeCleanSnippet(const std::string& text, size_t startOffset, size_t maxLen = 180) {
        if (text.empty()) return "";
        if (startOffset >= text.size()) startOffset = 0;
        size_t len = std::min(maxLen, text.size() - startOffset);
        std::string snippet;
        snippet.reserve(len);
        bool lastWasSpace = false;
        for (size_t i = 0; i < len; ++i) {
            unsigned char c = static_cast<unsigned char>(text[startOffset + i]);
            if (c == '\r' || c == '\n' || c == '\t' || c == ' ') {
                if (!lastWasSpace && !snippet.empty()) {
                    snippet += ' ';
                    lastWasSpace = true;
                }
            } else if (c >= 32) {
                snippet += static_cast<char>(c);
                lastWasSpace = false;
            }
        }
        return snippet;
    }

public:
    void clear() {
        for (size_t i = 0; i < NUM_SHARDS; ++i) {
            shards_[i].clear();
        }
        concurrency::UniqueLockGuard lock(docRegistryLock_);
        documents_.clear();
        totalIndexedTokens_.store(0, std::memory_order_relaxed);
    }

    uint32_t registerDocument(
        const std::string& filename,
        const std::string& path,
        size_t totalWords,
        std::string snippet
    ) {
        concurrency::UniqueLockGuard lock(docRegistryLock_);
        uint32_t docId = static_cast<uint32_t>(documents_.size());
        documents_.push_back({docId, filename, path, totalWords, std::move(snippet)});
        totalIndexedTokens_.fetch_add(totalWords, std::memory_order_relaxed);
        return docId;
    }

    /**
     * @brief Indexes an entire document cleanly: aggregates terms in a thread-local hash table,
     *        registers document metadata, and flushes per-shard batches with one lock per shard.
     */
    void indexDocumentContent(
        const std::string& filename,
        const std::string& path,
        const std::string& content
    ) {
        ds::HashTable<std::string, DocTermStat> localCounts(251);
        size_t totalWords = TextTokenizer::tokenizeIntoCounts(content, localCounts);
        std::string preview = makeCleanSnippet(content, 0, 180);

        uint32_t docId = registerDocument(filename, path, totalWords, std::move(preview));

        ds::DynamicArray<ShardTermEntry> shardBatches[NUM_SHARDS];
        localCounts.for_each([&](const std::string& term, const DocTermStat& stat) {
            size_t shardIdx = getShardIndex(term);
            shardBatches[shardIdx].push_back({term, stat.freq, stat.firstByteOffset});
        });

        for (size_t s = 0; s < NUM_SHARDS; ++s) {
            if (!shardBatches[s].empty()) {
                shards_[s].addBatch(docId, shardBatches[s]);
            }
        }
    }

    ds::DynamicArray<Posting> lookupTerm(const std::string& term) const {
        size_t shard = getShardIndex(term);
        return shards_[shard].getPostings(term);
    }

    bool getDocument(uint32_t docId, DocumentRecord& outDoc) const {
        concurrency::SharedLockGuard lock(docRegistryLock_);
        if (docId < documents_.size()) {
            outDoc = documents_[docId];
            return true;
        }
        return false;
    }

    bool getDocumentWordCount(uint32_t docId, size_t& outWords) const {
        concurrency::SharedLockGuard lock(docRegistryLock_);
        if (docId < documents_.size()) {
            outWords = documents_[docId].totalWords;
            return true;
        }
        return false;
    }

    size_t getDocumentCount() const {
        concurrency::SharedLockGuard lock(docRegistryLock_);
        return documents_.size();
    }

    size_t getTotalTokens() const noexcept {
        return totalIndexedTokens_.load(std::memory_order_relaxed);
    }

    size_t getTotalUniqueTerms() const {
        size_t count = 0;
        for (size_t i = 0; i < NUM_SHARDS; ++i) {
            count += shards_[i].getTermCount();
        }
        return count;
    }
};

} // namespace idx
