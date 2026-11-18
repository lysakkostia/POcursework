#pragma once

#include <string>
#include <utility>

#include "../ds/dynamic_array.hpp"
#include "../ds/hash_table.hpp"
#include "../httplib.h"
#include "../index/tokenizer.hpp"
#include "../json.hpp"

namespace llm {

/**
 * @brief HTTP client for local Ollama LLM service (/api/tags & /api/generate).
 */
class OllamaClient {
private:
    std::string host_ = "ollama";
    int port_ = 11434;
    std::string model_ = "llama3.2:1b";

    void parseHostUrl(const std::string& hostUrl) {
        std::string clean = hostUrl;
        if (clean.rfind("http://", 0) == 0) {
            clean = clean.substr(7);
        } else if (clean.rfind("https://", 0) == 0) {
            clean = clean.substr(8);
        }
        size_t slashPos = clean.find('/');
        if (slashPos != std::string::npos) {
            clean = clean.substr(0, slashPos);
        }
        size_t colonPos = clean.find(':');
        if (colonPos != std::string::npos) {
            host_ = clean.substr(0, colonPos);
            try {
                port_ = std::stoi(clean.substr(colonPos + 1));
            } catch (...) {
                port_ = 11434;
            }
        } else if (!clean.empty()) {
            host_ = clean;
            port_ = 11434;
        }
    }

public:
    explicit OllamaClient(
        const std::string& hostUrl = "http://ollama:11434",
        std::string modelName = "llama3.2:1b"
    ) : model_(std::move(modelName)) {
        parseHostUrl(hostUrl);
    }

    const std::string& modelName() const noexcept { return model_; }

    bool checkHealth() const {
        try {
            httplib::Client cli(host_, port_);
            cli.set_connection_timeout(1, 0);
            cli.set_read_timeout(2, 0);
            auto res = cli.Get("/api/tags");
            return (res && res->status == 200);
        } catch (...) {
            return false;
        }
    }

    /**
     * @brief Expands the original user search query with synonyms and related keywords
     *        using Ollama /api/generate. Falls back gracefully on timeout/errors.
     */
    ds::DynamicArray<std::string> expandQuery(const std::string& originalQuery) const {
        ds::DynamicArray<std::string> expandedTerms;
        if (originalQuery.empty()) return expandedTerms;

        const std::string prompt =
            "You are a search query expansion engine. Given a search query, output ONLY 4 to 6 "
            "closely related English synonyms or technical keywords as a comma-separated list on a single line, "
            "with no explanations, no numbering, and no extra text.\n"
            "Query: \"" + originalQuery + "\"\n"
            "Keywords:";

        nlohmann::json payload = {
            {"model", model_},
            {"prompt", prompt},
            {"stream", false},
            {"options", {
                {"temperature", 0.2},
                {"num_predict", 48}
            }}
        };

        try {
            httplib::Client cli(host_, port_);
            cli.set_connection_timeout(2, 0);
            cli.set_read_timeout(20, 0);

            auto res = cli.Post("/api/generate", payload.dump(), "application/json");
            if (!res || res->status != 200) {
                return expandedTerms;
            }

            auto parsed = nlohmann::json::parse(res->body);
            if (!parsed.contains("response") || !parsed["response"].is_string()) {
                return expandedTerms;
            }

            std::string rawResponse = parsed["response"].get<std::string>();

            // Deduplicate against original query tokens and each other
            ds::HashTable<std::string, bool> seen(37);
            auto origTokens = idx::TextTokenizer::tokenize(originalQuery);
            for (size_t i = 0; i < origTokens.size(); ++i) {
                seen.insert(origTokens[i], true);
            }

            auto candidateTokens = idx::TextTokenizer::tokenize(rawResponse);
            for (size_t i = 0; i < candidateTokens.size(); ++i) {
                const std::string& tok = candidateTokens[i];
                if (seen.find(tok) == nullptr) {
                    seen.insert(tok, true);
                    expandedTerms.push_back(tok);
                    if (expandedTerms.size() >= 8) break;
                }
            }
        } catch (...) {
            // Graceful fallback: return empty expansion list so keyword search still completes
        }

        return expandedTerms;
    }
};

} // namespace llm
