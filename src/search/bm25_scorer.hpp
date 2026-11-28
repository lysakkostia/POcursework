#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <string>

#include "../ds/dynamic_array.hpp"
#include "../ds/hash_table.hpp"
#include "../index/inverted_index.hpp"

namespace search {

struct SearchResultItem {
    std::string docId;
    double score = 0.0;
    std::string snippet;
};

/**
 * @brief Okapi BM25 relevance ranking over custom HashTable & DynamicArray structures.
 */
class BM25Scorer {
private:
    struct DocScoreState {
        double score = 0.0;
        uint32_t bestOffset = 0;
        double bestTermWeight = -1.0;
    };

    struct ScoredDoc {
        uint32_t docId = 0;
        double score = 0.0;
        uint32_t bestOffset = 0;
    };

    static std::string extractContextualSnippet(
        const idx::DocumentRecord& doc,
        uint32_t matchOffset
    ) {
        if (doc.path.empty()) return doc.snippetPreview;
        std::ifstream f(doc.path, std::ios::binary);
        if (!f.is_open()) return doc.snippetPreview;

        const size_t windowBefore = 60;
        const size_t windowTotal = 200;
        size_t start = (matchOffset > windowBefore) ? (matchOffset - windowBefore) : 0;

        f.seekg(static_cast<std::streamoff>(start));
        std::string buf(windowTotal, '\0');
        f.read(buf.data(), static_cast<std::streamsize>(windowTotal));
        std::streamsize bytesRead = f.gcount();
        if (bytesRead <= 0) return doc.snippetPreview;
        buf.resize(static_cast<size_t>(bytesRead));

        std::string cleaned;
        cleaned.reserve(buf.size());
        bool lastSpace = false;
        for (unsigned char c : buf) {
            if (c == '\r' || c == '\n' || c == '\t' || c == ' ') {
                if (!lastSpace && !cleaned.empty()) {
                    cleaned += ' ';
                    lastSpace = true;
                }
            } else if (c >= 32 && c < 127) {
                cleaned += static_cast<char>(c);
                lastSpace = false;
            }
        }
        return cleaned.empty() ? doc.snippetPreview : cleaned;
    }

public:
    static ds::DynamicArray<SearchResultItem> rank(
        const idx::ThreadSafeInvertedIndex& index,
        const ds::DynamicArray<std::string>& queryTerms,
        size_t topK = 10
    ) {
        ds::DynamicArray<SearchResultItem> results;
        size_t totalDocs = index.getDocumentCount();
        if (totalDocs == 0 || queryTerms.empty()) return results;

        double avgDocLength = static_cast<double>(index.getTotalTokens()) / static_cast<double>(totalDocs);
        if (avgDocLength <= 0.0) avgDocLength = 1.0;

        constexpr double k1 = 1.2;
        constexpr double b = 0.75;

        ds::HashTable<uint32_t, DocScoreState> docScores(67);
        ds::HashTable<std::string, bool> seenTerms(17);

        for (size_t t = 0; t < queryTerms.size(); ++t) {
            const std::string& term = queryTerms[t];
            if (seenTerms.find(term) != nullptr) continue;
            seenTerms.insert(term, true);

            ds::DynamicArray<idx::Posting> postings = index.lookupTerm(term);
            size_t docFreq = postings.size();
            if (docFreq == 0) continue;

            double idf = std::log(1.0 + (static_cast<double>(totalDocs) - static_cast<double>(docFreq) + 0.5) /
                                        (static_cast<double>(docFreq) + 0.5));
            if (idf < 0.01) idf = 0.01;

            for (size_t p = 0; p < postings.size(); ++p) {
                const idx::Posting& posting = postings[p];
                size_t totalWords = 0;
                if (!index.getDocumentWordCount(posting.docId, totalWords)) continue;

                double docLen = static_cast<double>(totalWords);
                double tf = static_cast<double>(posting.termFreq);
                double termScore = idf * (tf * (k1 + 1.0)) /
                                   (tf + k1 * (1.0 - b + b * (docLen / avgDocLength)));

                DocScoreState& state = docScores.get_or_insert(posting.docId);
                state.score += termScore;
                if (termScore > state.bestTermWeight) {
                    state.bestTermWeight = termScore;
                    state.bestOffset = posting.firstByteOffset;
                }
            }
        }

        ds::DynamicArray<ScoredDoc> scoreList;
        scoreList.reserve(docScores.size());
        docScores.for_each([&](const uint32_t& docId, const DocScoreState& st) {
            scoreList.push_back({docId, st.score, st.bestOffset});
        });

        std::sort(scoreList.begin(), scoreList.end(), [](const ScoredDoc& a, const ScoredDoc& b) {
            return a.score > b.score;
        });

        size_t limit = std::min(topK, scoreList.size());
        results.reserve(limit);
        for (size_t i = 0; i < limit; ++i) {
            idx::DocumentRecord doc;
            if (index.getDocument(scoreList[i].docId, doc)) {
                std::string snippet = extractContextualSnippet(doc, scoreList[i].bestOffset);
                results.push_back({doc.filename, scoreList[i].score, std::move(snippet)});
            }
        }
        return results;
    }
};

} // namespace search
