#include <string>

#include "../src/ds/hash_table.hpp"
#include "../src/index/tokenizer.hpp"
#include "test_framework.hpp"

void testTokenizeEmptyAndDelimitersOnly() {
    ASSERT_TRUE(idx::TextTokenizer::tokenize("").empty());
    ASSERT_TRUE(idx::TextTokenizer::tokenize("   \t\r\n   ").empty());
    ASSERT_TRUE(idx::TextTokenizer::tokenize("!@#$%^&*()-_=+[]{}|;:'\",.<>?/").empty());
}

void testTokenizeLowercaseAndLengthFiltering() {
    auto tokens = idx::TextTokenizer::tokenize("A I x 1 Parallel COMPUTING c20 42 z");
    ASSERT_EQ(tokens.size(), 4u);
    ASSERT_EQ(tokens[0], "parallel");
    ASSERT_EQ(tokens[1], "computing");
    ASSERT_EQ(tokens[2], "c20");
    ASSERT_EQ(tokens[3], "42");
}

void testTokenizeSeparatorsAndTrailingToken() {
    // Trailing token without delimiter at end
    auto t1 = idx::TextTokenizer::tokenize("thread-pool_v2\n\tfast");
    ASSERT_EQ(t1.size(), 4u);
    ASSERT_EQ(t1[0], "thread");
    ASSERT_EQ(t1[1], "pool");
    ASSERT_EQ(t1[2], "v2");
    ASSERT_EQ(t1[3], "fast");

    // Single-char trailing token must be ignored
    auto t2 = idx::TextTokenizer::tokenize("ok a");
    ASSERT_EQ(t2.size(), 1u);
    ASSERT_EQ(t2[0], "ok");
}

void testTokenizeUtf8HighBytesSafe() {
    // Ensure high-bit UTF-8 bytes do not trigger UB in std::isalnum/std::tolower
    std::string text = "hello \xD0\xBF\xD1\x80\xD0\xB8\xD0\xB2\xD1\x96\xD1\x82 world123!";
    auto tokens = idx::TextTokenizer::tokenize(text);
    ASSERT_EQ(tokens.size(), 2u);
    ASSERT_EQ(tokens[0], "hello");
    ASSERT_EQ(tokens[1], "world123");
}

void testTokenizeIntoCountsEmptyAndSingleChar() {
    ds::HashTable<std::string, idx::DocTermStat> counts;
    ASSERT_EQ(idx::TextTokenizer::tokenizeIntoCounts("", counts), 0u);
    ASSERT_TRUE(counts.empty());

    ASSERT_EQ(idx::TextTokenizer::tokenizeIntoCounts("a b c 1 ! @", counts), 0u);
    ASSERT_TRUE(counts.empty());
}

void testTokenizeIntoCountsFrequenciesAndFirstOffsets() {
    // Byte positions:
    // 01234567890123456789012345678901234567
    // "  Cache, a cache; CACHE -> bm25"
    // "Cache" at 2, "a" at 9 (ignored), "cache" at 11, "CACHE" at 18, "bm25" at 27 (trailing)
    const std::string text = "  Cache, a cache; CACHE -> bm25";
    ds::HashTable<std::string, idx::DocTermStat> counts;

    size_t total = idx::TextTokenizer::tokenizeIntoCounts(text, counts);
    ASSERT_EQ(total, 4u);
    ASSERT_EQ(counts.size(), 2u);

    auto* cacheStat = counts.find("cache");
    ASSERT_TRUE(cacheStat != nullptr);
    ASSERT_EQ(cacheStat->freq, 3u);
    ASSERT_EQ(cacheStat->firstByteOffset, 2u);

    auto* bm25Stat = counts.find("bm25");
    ASSERT_TRUE(bm25Stat != nullptr);
    ASSERT_EQ(bm25Stat->freq, 1u);
    ASSERT_EQ(bm25Stat->firstByteOffset, 27u);
}

void testTokenizeConsistencyBetweenBothMethods() {
    const std::string text =
        "Okapi BM25 is a ranking function used by search engines to estimate the relevance "
        "of documents to a given search query. Search engines love BM25!";
    auto arr = idx::TextTokenizer::tokenize(text);
    ds::HashTable<std::string, idx::DocTermStat> counts;
    size_t countedTotal = idx::TextTokenizer::tokenizeIntoCounts(text, counts);

    ASSERT_EQ(countedTotal, arr.size());

    size_t freqSum = 0;
    counts.for_each([&](const std::string&, const idx::DocTermStat& st) {
        freqSum += st.freq;
    });
    ASSERT_EQ(freqSum, arr.size());
    ASSERT_EQ(counts.find("search")->freq, 3u);
    ASSERT_EQ(counts.find("bm25")->freq, 2u);
    ASSERT_TRUE(counts.find("a") == nullptr);
}

int main() {
    testfw::TestRunner runner("Tokenizer");

    runner.run("Tokenize_EmptyAndDelimitersOnly", testTokenizeEmptyAndDelimitersOnly);
    runner.run("Tokenize_LowercaseAndLengthFiltering", testTokenizeLowercaseAndLengthFiltering);
    runner.run("Tokenize_SeparatorsAndTrailingToken", testTokenizeSeparatorsAndTrailingToken);
    runner.run("Tokenize_Utf8HighBytesSafe", testTokenizeUtf8HighBytesSafe);
    runner.run("TokenizeIntoCounts_EmptyAndSingleChar", testTokenizeIntoCountsEmptyAndSingleChar);
    runner.run("TokenizeIntoCounts_FrequenciesAndFirstOffsets", testTokenizeIntoCountsFrequenciesAndFirstOffsets);
    runner.run("Tokenize_ConsistencyBetweenBothMethods", testTokenizeConsistencyBetweenBothMethods);

    return runner.summary();
}
