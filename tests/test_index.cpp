#include <cassert>
#include <iostream>
#include <string>

#include "../src/concurrency/thread_pool.hpp"
#include "../src/index/inverted_index.hpp"
#include "../src/search/bm25_scorer.hpp"

int main() {
    idx::ThreadSafeInvertedIndex index;
    concurrency::ThreadPool pool(4);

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

    assert(index.getDocumentCount() == 200);
    assert(index.getTotalUniqueTerms() > 10);

    auto queryTerms = idx::TextTokenizer::tokenize("parallel multithreading");
    auto results = search::BM25Scorer::rank(index, queryTerms, 10);
    assert(results.size() == 10);
    for (size_t i = 0; i < results.size(); ++i) {
        assert(results[i].score > 0.0);
        assert(results[i].docId.find("0.txt") != std::string::npos);
    }

    std::cout << "[PASS] ThreadPool + Sharded ThreadSafeInvertedIndex + BM25Scorer (200 concurrent docs)\n";
    return 0;
}
