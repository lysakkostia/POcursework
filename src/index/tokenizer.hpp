#pragma once

#include <cctype>
#include <string>

#include "../ds/dynamic_array.hpp"
#include "../ds/hash_table.hpp"

namespace idx {

struct DocTermStat {
    uint32_t freq = 0;
    uint32_t firstByteOffset = 0;
};

/**
 * @brief Text normalization and tokenization utilities.
 */
class TextTokenizer {
public:
    static ds::DynamicArray<std::string> tokenize(const std::string& text) {
        ds::DynamicArray<std::string> tokens;
        std::string current;
        for (unsigned char c : text) {
            if (std::isalnum(c)) {
                current += static_cast<char>(std::tolower(c));
            } else if (!current.empty()) {
                if (current.length() >= 2) {
                    tokens.push_back(std::move(current));
                }
                current.clear();
            }
        }
        if (current.length() >= 2) {
            tokens.push_back(std::move(current));
        }
        return tokens;
    }

    /**
     * @brief Streams text directly into a thread-local custom hash table of term frequencies
     *        and byte offsets without allocating an intermediate array of all tokens.
     * @return Total number of valid tokens processed.
     */
    static size_t tokenizeIntoCounts(
        const std::string& text,
        ds::HashTable<std::string, DocTermStat>& outCounts
    ) {
        size_t totalTokens = 0;
        std::string current;
        size_t tokenStart = 0;
        const size_t n = text.size();

        for (size_t i = 0; i < n; ++i) {
            unsigned char c = static_cast<unsigned char>(text[i]);
            if (std::isalnum(c)) {
                if (current.empty()) {
                    tokenStart = i;
                }
                current += static_cast<char>(std::tolower(c));
            } else if (!current.empty()) {
                if (current.length() >= 2) {
                    DocTermStat& stat = outCounts.get_or_insert(current);
                    if (stat.freq == 0) {
                        stat.firstByteOffset = static_cast<uint32_t>(tokenStart);
                    }
                    ++stat.freq;
                    ++totalTokens;
                }
                current.clear();
            }
        }

        if (current.length() >= 2) {
            DocTermStat& stat = outCounts.get_or_insert(current);
            if (stat.freq == 0) {
                stat.firstByteOffset = static_cast<uint32_t>(tokenStart);
            }
            ++stat.freq;
            ++totalTokens;
        }
        return totalTokens;
    }
};

} // namespace idx
