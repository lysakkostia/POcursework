#include <atomic>
#include <string>
#include <thread>
#include <vector>

#include "../src/concurrency/thread_pool.hpp"
#include "../src/index/inverted_index.hpp"
#include "../src/search/bm25_scorer.hpp"
#include "test_framework.hpp"

// ============================================================================
// IndexShard unit tests
// ============================================================================

void testIndexShardBatchLookupAndClear() {
    idx::IndexShard shard;
    ASSERT_EQ(shard.getTermCount(), 0u);
    ASSERT_TRUE(shard.getPostings("missing").empty());

    // Empty batch should be a no-op
    ds::DynamicArray<idx::ShardTermEntry> emptyBatch;
    shard.addBatch(0, emptyBatch);
    ASSERT_EQ(shard.getTermCount(), 0u);

    ds::DynamicArray<idx::ShardTermEntry> batch1;
    batch1.push_back({"parallel", 3, 12});
    batch1.push_back({"thread", 1, 45});
    shard.addBatch(10, batch1);

    ds::DynamicArray<idx::ShardTermEntry> batch2;
    batch2.push_back({"parallel", 2, 0});
    shard.addBatch(20, batch2);

    ASSERT_EQ(shard.getTermCount(), 2u);
    auto postings = shard.getPostings("parallel");
    ASSERT_EQ(postings.size(), 2u);
    ASSERT_EQ(postings[0].docId, 10u);
    ASSERT_EQ(postings[0].termFreq, 3u);
    ASSERT_EQ(postings[0].firstByteOffset, 12u);
    ASSERT_EQ(postings[1].docId, 20u);
    ASSERT_EQ(postings[1].termFreq, 2u);
    ASSERT_EQ(postings[1].firstByteOffset, 0u);

    shard.clear();
    ASSERT_EQ(shard.getTermCount(), 0u);
    ASSERT_TRUE(shard.getPostings("parallel").empty());
}

void testIndexShardConcurrentReadWrite() {
    idx::IndexShard shard;
    constexpr int writerCount = 4;
    constexpr int docsPerWriter = 100;
    std::atomic<bool> writersDone{false};

    std::vector<std::thread> readers;
    for (int r = 0; r < 3; ++r) {
        readers.emplace_back([&]() {
            while (!writersDone.load(std::memory_order_acquire)) {
                auto p = shard.getPostings("shared_term");
                (void)p.size();
                (void)shard.getTermCount();
            }
        });
    }

    std::vector<std::thread> writers;
    for (int w = 0; w < writerCount; ++w) {
        writers.emplace_back([&, w]() {
            for (int i = 0; i < docsPerWriter; ++i) {
                ds::DynamicArray<idx::ShardTermEntry> batch;
                batch.push_back({"shared_term", 1, static_cast<uint32_t>(i)});
                batch.push_back({"unique_" + std::to_string(w) + "_" + std::to_string(i), 1, 0});
                shard.addBatch(static_cast<uint32_t>(w * docsPerWriter + i), batch);
            }
        });
    }

    for (auto& w : writers) w.join();
    writersDone.store(true, std::memory_order_release);
    for (auto& r : readers) r.join();

    ASSERT_EQ(shard.getPostings("shared_term").size(), static_cast<size_t>(writerCount * docsPerWriter));
    ASSERT_EQ(shard.getTermCount(), static_cast<size_t>(1 + writerCount * docsPerWriter));
}

// ============================================================================
// ThreadSafeInvertedIndex unit tests
// ============================================================================

void testInvertedIndexEmptyStateAndBounds() {
    idx::ThreadSafeInvertedIndex index;
    ASSERT_EQ(index.getDocumentCount(), 0u);
    ASSERT_EQ(index.getTotalTokens(), 0u);
    ASSERT_EQ(index.getTotalUniqueTerms(), 0u);
    ASSERT_TRUE(index.lookupTerm("anything").empty());

    idx::DocumentRecord doc;
    ASSERT_FALSE(index.getDocument(0, doc));

    size_t words = 999;
    ASSERT_FALSE(index.getDocumentWordCount(0, words));
}

void testInvertedIndexSingleDocumentAndSnippetSanitization() {
    idx::ThreadSafeInvertedIndex index;
    const std::string raw =
        "\r\n\t  Parallel   \n\tcomputing\x01\x02 improves   throughput! Parallel!  ";
    index.indexDocumentContent("doc1.txt", "/tmp/doc1.txt", raw);

    ASSERT_EQ(index.getDocumentCount(), 1u);
    ASSERT_EQ(index.getTotalTokens(), 5u); // parallel, computing, improves, throughput, parallel
    ASSERT_EQ(index.getTotalUniqueTerms(), 4u);

    idx::DocumentRecord doc;
    ASSERT_TRUE(index.getDocument(0, doc));
    ASSERT_EQ(doc.id, 0u);
    ASSERT_EQ(doc.filename, "doc1.txt");
    ASSERT_EQ(doc.path, "/tmp/doc1.txt");
    ASSERT_EQ(doc.totalWords, 5u);
    // Whitespace collapsed, leading whitespace removed, control bytes stripped
    ASSERT_EQ(doc.snippetPreview, "Parallel computing improves throughput! Parallel! ");

    size_t words = 0;
    ASSERT_TRUE(index.getDocumentWordCount(0, words));
    ASSERT_EQ(words, 5u);

    auto postings = index.lookupTerm("parallel");
    ASSERT_EQ(postings.size(), 1u);
    ASSERT_EQ(postings[0].docId, 0u);
    ASSERT_EQ(postings[0].termFreq, 2u);
    ASSERT_EQ(postings[0].firstByteOffset, 5u);
}

void testInvertedIndexEmptyAndLongSnippetDocuments() {
    idx::ThreadSafeInvertedIndex index;

    // Empty document and 1-char-only document still register with 0 tokens
    index.indexDocumentContent("empty.txt", "", "");
    index.indexDocumentContent("tiny.txt", "", "a b c ! ?");

    // Document longer than 180 chars should have snippetPreview bounded to <= 180 chars
    std::string longBody(300, 'a');
    index.indexDocumentContent("long.txt", "", longBody);

    ASSERT_EQ(index.getDocumentCount(), 3u);
    ASSERT_EQ(index.getTotalTokens(), 1u);
    ASSERT_EQ(index.getTotalUniqueTerms(), 1u);

    idx::DocumentRecord emptyDoc;
    ASSERT_TRUE(index.getDocument(0, emptyDoc));
    ASSERT_EQ(emptyDoc.snippetPreview, "");
    ASSERT_EQ(emptyDoc.totalWords, 0u);

    idx::DocumentRecord longDoc;
    ASSERT_TRUE(index.getDocument(2, longDoc));
    ASSERT_EQ(longDoc.snippetPreview.size(), 180u);
}

void testInvertedIndexClearAndReindex() {
    idx::ThreadSafeInvertedIndex index;
    index.indexDocumentContent("a.txt", "", "alpha beta gamma");
    index.indexDocumentContent("b.txt", "", "beta delta");
    ASSERT_EQ(index.getDocumentCount(), 2u);
    ASSERT_EQ(index.getTotalTokens(), 5u);
    ASSERT_EQ(index.getTotalUniqueTerms(), 4u);

    index.clear();
    ASSERT_EQ(index.getDocumentCount(), 0u);
    ASSERT_EQ(index.getTotalTokens(), 0u);
    ASSERT_EQ(index.getTotalUniqueTerms(), 0u);
    ASSERT_TRUE(index.lookupTerm("alpha").empty());

    // Re-indexing after clear starts docId cleanly at 0
    index.indexDocumentContent("fresh.txt", "", "omega sigma");
    ASSERT_EQ(index.getDocumentCount(), 1u);
    idx::DocumentRecord doc;
    ASSERT_TRUE(index.getDocument(0, doc));
    ASSERT_EQ(doc.filename, "fresh.txt");
    ASSERT_EQ(index.lookupTerm("omega").size(), 1u);
}

void testConcurrentIndexingWithSimultaneousReadersAndBM25() {
    idx::ThreadSafeInvertedIndex index;
    concurrency::ThreadPool pool(4);
    std::atomic<bool> indexingDone{false};

    // Concurrent readers querying while ThreadPool indexes 200 documents
    std::vector<std::thread> readers;
    for (int r = 0; r < 2; ++r) {
        readers.emplace_back([&]() {
            auto q = idx::TextTokenizer::tokenize("parallel multithreading");
            while (!indexingDone.load(std::memory_order_acquire)) {
                (void)index.lookupTerm("parallel");
                (void)index.getDocumentCount();
                (void)index.getTotalUniqueTerms();
                (void)search::BM25Scorer::rank(index, q, 5);
            }
        });
    }

    for (int i = 0; i < 200; ++i) {
        pool.submit([&index, i]() {
            std::string name = "doc_" + std::to_string(i) + ".txt";
            std::string body = (i % 10 == 0)
                ? "Parallel computing and multithreading with thread pools improve search latency."
                : "General historical narrative about literature and classical philosophy.";
            index.indexDocumentContent(name, "", body);
        });
    }
    pool.waitAll();
    indexingDone.store(true, std::memory_order_release);
    for (auto& r : readers) r.join();

    ASSERT_EQ(index.getDocumentCount(), 200u);
    ASSERT_GT(index.getTotalUniqueTerms(), 10u);
    ASSERT_EQ(index.lookupTerm("parallel").size(), 20u);

    auto queryTerms = idx::TextTokenizer::tokenize("parallel multithreading");
    auto results = search::BM25Scorer::rank(index, queryTerms, 10);
    ASSERT_EQ(results.size(), 10u);
    for (size_t i = 0; i < results.size(); ++i) {
        ASSERT_GT(results[i].score, 0.0);
        ASSERT_NE(results[i].docId.find("0.txt"), std::string::npos);
        if (i > 0) {
            ASSERT_GE(results[i - 1].score, results[i].score);
        }
    }
}

int main() {
    testfw::TestRunner runner("InvertedIndex");

    runner.run("IndexShard_BatchLookupAndClear", testIndexShardBatchLookupAndClear);
    runner.run("IndexShard_ConcurrentReadWrite", testIndexShardConcurrentReadWrite);
    runner.run("InvertedIndex_EmptyStateAndBounds", testInvertedIndexEmptyStateAndBounds);
    runner.run("InvertedIndex_SingleDocumentAndSnippetSanitization", testInvertedIndexSingleDocumentAndSnippetSanitization);
    runner.run("InvertedIndex_EmptyAndLongSnippetDocuments", testInvertedIndexEmptyAndLongSnippetDocuments);
    runner.run("InvertedIndex_ClearAndReindex", testInvertedIndexClearAndReindex);
    runner.run("InvertedIndex_ConcurrentIndexingWithSimultaneousReadersAndBM25", testConcurrentIndexingWithSimultaneousReadersAndBM25);

    return runner.summary();
}
