#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>

#include "../src/index/inverted_index.hpp"
#include "../src/index/tokenizer.hpp"
#include "../src/search/bm25_scorer.hpp"
#include "test_framework.hpp"

namespace fs = std::filesystem;

void testBM25EmptyAndNoMatchEdgeCases() {
    idx::ThreadSafeInvertedIndex emptyIndex;
    auto q = idx::TextTokenizer::tokenize("parallel");
    ASSERT_TRUE(search::BM25Scorer::rank(emptyIndex, q, 10).empty());

    idx::ThreadSafeInvertedIndex index;
    index.indexDocumentContent("doc1.txt", "", "parallel computing thread pool");

    // Empty query
    ds::DynamicArray<std::string> emptyQuery;
    ASSERT_TRUE(search::BM25Scorer::rank(index, emptyQuery, 10).empty());

    // Unknown term
    auto unknownQuery = idx::TextTokenizer::tokenize("nonexistent_quantum_term");
    ASSERT_TRUE(search::BM25Scorer::rank(index, unknownQuery, 10).empty());

    // topK == 0
    ASSERT_TRUE(search::BM25Scorer::rank(index, q, 0).empty());
}

void testBM25ExactFormulaCalculation() {
    idx::ThreadSafeInvertedIndex index;
    // 3 documents:
    // doc0: 4 words ("alpha beta gamma delta") -> alpha tf=1
    // doc1: 6 words ("alpha alpha beta gamma delta epsilon") -> alpha tf=2
    // doc2: 2 words ("zeta eta") -> alpha tf=0
    // Total docs N=3, total tokens = 12, avgdl = 4.0, df("alpha") = 2
    index.indexDocumentContent("doc0.txt", "", "alpha beta gamma delta");
    index.indexDocumentContent("doc1.txt", "", "alpha alpha beta gamma delta epsilon");
    index.indexDocumentContent("doc2.txt", "", "zeta eta");

    auto q = idx::TextTokenizer::tokenize("alpha");
    auto res = search::BM25Scorer::rank(index, q, 10);
    ASSERT_EQ(res.size(), 2u);

    constexpr double k1 = 1.2;
    constexpr double b = 0.75;
    double N = 3.0;
    double df = 2.0;
    double avgdl = 4.0;
    double idf = std::log(1.0 + (N - df + 0.5) / (df + 0.5));

    double expectedDoc0 = idf * (1.0 * (k1 + 1.0)) / (1.0 + k1 * (1.0 - b + b * (4.0 / avgdl)));
    double expectedDoc1 = idf * (2.0 * (k1 + 1.0)) / (2.0 + k1 * (1.0 - b + b * (6.0 / avgdl)));

    // doc1 has higher TF (2 vs 1), outweighing slightly longer length (6 vs 4)
    ASSERT_GT(expectedDoc1, expectedDoc0);
    ASSERT_EQ(res[0].docId, "doc1.txt");
    ASSERT_NEAR(res[0].score, expectedDoc1, 1e-9);
    ASSERT_EQ(res[1].docId, "doc0.txt");
    ASSERT_NEAR(res[1].score, expectedDoc0, 1e-9);
}

void testBM25QueryTermDeduplication() {
    idx::ThreadSafeInvertedIndex index;
    index.indexDocumentContent("doc1.txt", "", "kernel scheduler memory");
    index.indexDocumentContent("doc2.txt", "", "compiler linker loader");

    auto single = idx::TextTokenizer::tokenize("kernel");
    auto duplicated = idx::TextTokenizer::tokenize("kernel kernel KERNEL");

    auto resSingle = search::BM25Scorer::rank(index, single, 10);
    auto resDup = search::BM25Scorer::rank(index, duplicated, 10);

    ASSERT_EQ(resSingle.size(), 1u);
    ASSERT_EQ(resDup.size(), 1u);
    ASSERT_EQ(resSingle[0].docId, resDup[0].docId);
    ASSERT_NEAR(resSingle[0].score, resDup[0].score, 1e-12);
}

void testBM25TFMonotonicityAndLengthNormalization() {
    // 1. TF monotonicity with equal document lengths
    {
        idx::ThreadSafeInvertedIndex index;
        index.indexDocumentContent("low_tf.txt", "", "mutex one two three four");
        index.indexDocumentContent("high_tf.txt", "", "mutex mutex mutex one two");
        index.indexDocumentContent("other.txt", "", "alpha beta gamma delta epsilon");

        auto q = idx::TextTokenizer::tokenize("mutex");
        auto res = search::BM25Scorer::rank(index, q, 10);
        ASSERT_EQ(res.size(), 2u);
        ASSERT_EQ(res[0].docId, "high_tf.txt");
        ASSERT_EQ(res[1].docId, "low_tf.txt");
        ASSERT_GT(res[0].score, res[1].score);
    }

    // 2. Document length normalization with equal TF
    {
        idx::ThreadSafeInvertedIndex index;
        index.indexDocumentContent("short.txt", "", "deadlock prevention");
        index.indexDocumentContent(
            "long.txt",
            "",
            "deadlock prevention plus many extra filler words that dilute document relevance significantly today"
        );
        index.indexDocumentContent("unrelated.txt", "", "music art cinema");

        auto q = idx::TextTokenizer::tokenize("deadlock");
        auto res = search::BM25Scorer::rank(index, q, 10);
        ASSERT_EQ(res.size(), 2u);
        ASSERT_EQ(res[0].docId, "short.txt");
        ASSERT_EQ(res[1].docId, "long.txt");
        ASSERT_GT(res[0].score, res[1].score);
    }
}

void testBM25IdfWeightingAndFloor() {
    // Rarer term has higher IDF than common term
    idx::ThreadSafeInvertedIndex index;
    index.indexDocumentContent("common_only.txt", "", "system alpha beta");
    index.indexDocumentContent("rare_match.txt", "", "system semaphore beta");
    index.indexDocumentContent("d3.txt", "", "system gamma delta");
    index.indexDocumentContent("d4.txt", "", "system epsilon zeta");

    auto qCommon = idx::TextTokenizer::tokenize("system");
    auto qRare = idx::TextTokenizer::tokenize("semaphore");

    auto resCommon = search::BM25Scorer::rank(index, qCommon, 10);
    auto resRare = search::BM25Scorer::rank(index, qRare, 10);

    ASSERT_EQ(resCommon.size(), 4u);
    ASSERT_EQ(resRare.size(), 1u);
    ASSERT_GT(resRare[0].score, resCommon[0].score);

    // Every doc contains "system" -> IDF still stays strictly positive (>= 0.01)
    for (size_t i = 0; i < resCommon.size(); ++i) {
        ASSERT_GT(resCommon[i].score, 0.0);
    }

    // Corpus of 60 docs all containing "ubiquitous" triggers the idf < 0.01 floor
    idx::ThreadSafeInvertedIndex bigCommon;
    for (int i = 0; i < 60; ++i) {
        bigCommon.indexDocumentContent("c_" + std::to_string(i) + ".txt", "", "ubiquitous word");
    }
    auto qUbiq = idx::TextTokenizer::tokenize("ubiquitous");
    auto resUbiq = search::BM25Scorer::rank(bigCommon, qUbiq, 5);
    ASSERT_EQ(resUbiq.size(), 5u);
    ASSERT_NEAR(resUbiq[0].score, 0.01, 1e-9);
}

void testBM25TopKLimitAndDescendingOrder() {
    idx::ThreadSafeInvertedIndex index;
    for (int i = 1; i <= 15; ++i) {
        std::string content;
        for (int r = 0; r < i; ++r) content += "target ";
        for (int p = 0; p < 20 - i; ++p) content += "filler ";
        index.indexDocumentContent("d_" + std::to_string(i) + ".txt", "", content);
    }

    auto q = idx::TextTokenizer::tokenize("target");
    auto top5 = search::BM25Scorer::rank(index, q, 5);
    ASSERT_EQ(top5.size(), 5u);
    ASSERT_EQ(top5[0].docId, "d_15.txt");
    for (size_t i = 1; i < top5.size(); ++i) {
        ASSERT_GE(top5[i - 1].score, top5[i].score);
    }

    auto top50 = search::BM25Scorer::rank(index, q, 50);
    ASSERT_EQ(top50.size(), 15u);
}

void testBM25ZeroTokenCorpusSafety() {
    idx::ThreadSafeInvertedIndex index;
    index.indexDocumentContent("empty1.txt", "", "");
    index.indexDocumentContent("empty2.txt", "", "! ! !");
    auto q = idx::TextTokenizer::tokenize("hello");
    auto res = search::BM25Scorer::rank(index, q, 10);
    ASSERT_TRUE(res.empty());
}

void testBM25ContextualSnippetFromDiskAndFallback() {
    // Create a temporary file where the matching rare keyword appears well after byte 180
    fs::path tmpPath = fs::temp_directory_path() / "po_bm25_snippet_test.txt";
    std::string prefix(250, 'x');
    std::string content = prefix + " introductory text before \n\t supercalifragilistic \n\t trailing context words.";
    {
        std::ofstream out(tmpPath, std::ios::binary);
        ASSERT_TRUE(out.is_open());
        out << content;
    }

    fs::path emptyFilePath = fs::temp_directory_path() / "po_bm25_empty_snippet_test.txt";
    fs::path wsFilePath = fs::temp_directory_path() / "po_bm25_ws_snippet_test.txt";
    {
        std::ofstream outEmpty(emptyFilePath, std::ios::binary);
        ASSERT_TRUE(outEmpty.is_open());
        std::ofstream outWs(wsFilePath, std::ios::binary);
        ASSERT_TRUE(outWs.is_open());
        outWs << "   \r\n\t   \x01\x02   ";
    }

    idx::ThreadSafeInvertedIndex index;
    index.indexDocumentContent("disk_doc.txt", tmpPath.string(), content);
    index.indexDocumentContent("missing_file_doc.txt", (tmpPath.string() + ".does_not_exist"), "fallback preview supercalifragilistic");
    index.indexDocumentContent("empty_file_doc.txt", emptyFilePath.string(), "empty disk fallback supercalifragilistic");
    index.indexDocumentContent("ws_file_doc.txt", wsFilePath.string(), "whitespace disk fallback supercalifragilistic");

    auto q = idx::TextTokenizer::tokenize("supercalifragilistic");
    auto res = search::BM25Scorer::rank(index, q, 10);
    ASSERT_EQ(res.size(), 4u);

    bool checkedDisk = false;
    bool checkedFallback = false;
    bool checkedEmptyDisk = false;
    bool checkedWsDisk = false;
    for (size_t i = 0; i < res.size(); ++i) {
        if (res[i].docId == "disk_doc.txt") {
            // Contextual snippet read from disk around byte offset ~275 must contain the matched term
            ASSERT_NE(res[i].snippet.find("supercalifragilistic"), std::string::npos);
            // Whitespace/newlines must be collapsed to single spaces
            ASSERT_EQ(res[i].snippet.find('\n'), std::string::npos);
            ASSERT_EQ(res[i].snippet.find('\t'), std::string::npos);
            checkedDisk = true;
        } else if (res[i].docId == "missing_file_doc.txt") {
            ASSERT_EQ(res[i].snippet, "fallback preview supercalifragilistic");
            checkedFallback = true;
        } else if (res[i].docId == "empty_file_doc.txt") {
            ASSERT_EQ(res[i].snippet, "empty disk fallback supercalifragilistic");
            checkedEmptyDisk = true;
        } else if (res[i].docId == "ws_file_doc.txt") {
            ASSERT_EQ(res[i].snippet, "whitespace disk fallback supercalifragilistic");
            checkedWsDisk = true;
        }
    }

    std::error_code ec;
    fs::remove(tmpPath, ec);
    fs::remove(emptyFilePath, ec);
    fs::remove(wsFilePath, ec);

    ASSERT_TRUE(checkedDisk);
    ASSERT_TRUE(checkedFallback);
    ASSERT_TRUE(checkedEmptyDisk);
    ASSERT_TRUE(checkedWsDisk);
}

int main() {
    testfw::TestRunner runner("BM25Scorer");

    runner.run("BM25_EmptyAndNoMatchEdgeCases", testBM25EmptyAndNoMatchEdgeCases);
    runner.run("BM25_ExactFormulaCalculation", testBM25ExactFormulaCalculation);
    runner.run("BM25_QueryTermDeduplication", testBM25QueryTermDeduplication);
    runner.run("BM25_TFMonotonicityAndLengthNormalization", testBM25TFMonotonicityAndLengthNormalization);
    runner.run("BM25_IdfWeightingAndFloor", testBM25IdfWeightingAndFloor);
    runner.run("BM25_TopKLimitAndDescendingOrder", testBM25TopKLimitAndDescendingOrder);
    runner.run("BM25_ZeroTokenCorpusSafety", testBM25ZeroTokenCorpusSafety);
    runner.run("BM25_ContextualSnippetFromDiskAndFallback", testBM25ContextualSnippetFromDiskAndFallback);

    return runner.summary();
}
