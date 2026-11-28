#ifdef _WIN32
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#endif

#include "httplib.h"
#include "json.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>

#include "concurrency/thread_pool.hpp"
#include "ds/dynamic_array.hpp"
#include "index/inverted_index.hpp"
#include "index/tokenizer.hpp"
#include "llm/ollama_client.hpp"
#include "search/bm25_scorer.hpp"

using json = nlohmann::json;
namespace fs = std::filesystem;

namespace {

json resultsToJson(const ds::DynamicArray<search::SearchResultItem>& results) {
    json arr = json::array();
    for (size_t i = 0; i < results.size(); ++i) {
        arr.push_back({
            {"doc_id", results[i].docId},
            {"score", std::round(results[i].score * 1000.0) / 1000.0},
            {"snippet", results[i].snippet}
        });
    }
    return arr;
}

ds::DynamicArray<std::string> collectDatasetFiles(const std::string& datasetPath) {
    ds::DynamicArray<std::string> files;
    if (!fs::exists(datasetPath)) {
        return files;
    }
    for (const auto& entry : fs::recursive_directory_iterator(datasetPath)) {
        if (entry.is_regular_file() && entry.path().extension() == ".txt") {
            files.push_back(entry.path().string());
        }
    }
    return files;
}

std::string getEnvOrDefault(const char* key, const std::string& fallback) {
    const char* val = std::getenv(key);
    return (val && *val) ? std::string(val) : fallback;
}

} // namespace

int main() {
    int port = 8080;
    try {
        port = std::stoi(getEnvOrDefault("PORT", "8080"));
    } catch (...) {
        port = 8080;
    }
    const std::string ollamaHost = getEnvOrDefault("OLLAMA_HOST", "http://ollama:11434");
    const std::string ollamaModel = getEnvOrDefault("OLLAMA_MODEL", "llama3.2:1b");
    const std::string datasetPath = getEnvOrDefault("DATASET_PATH", "./data/dataset");

    idx::ThreadSafeInvertedIndex invertedIndex;
    concurrency::ThreadPool threadPool(4);
    llm::OllamaClient ollama(ollamaHost, ollamaModel);

    std::mutex indexBuildMutex;
    std::atomic<size_t> lastBuildTimeMs{0};
    std::atomic<size_t> lastThreadsUsed{4};

    httplib::Server svr;

    // 1. GET /api/health
    svr.Get("/api/health", [&](const httplib::Request&, httplib::Response& res) {
        bool ollamaAlive = ollama.checkHealth();
        json response = {
            {"status", "ok"},
            {"ollama", ollamaAlive}
        };
        res.set_content(response.dump(), "application/json");
        res.status = 200;
    });

    // 2. GET /api/stats
    svr.Get("/api/stats", [&](const httplib::Request&, httplib::Response& res) {
        json response = {
            {"documents", invertedIndex.getDocumentCount()},
            {"index_build_time_ms", lastBuildTimeMs.load()},
            {"threads_used", lastThreadsUsed.load()},
            {"total_tokens", invertedIndex.getTotalTokens()},
            {"unique_terms", invertedIndex.getTotalUniqueTerms()}
        };
        res.set_content(response.dump(), "application/json");
        res.status = 200;
    });

    // 3. POST /api/index
    svr.Post("/api/index", [&](const httplib::Request& req, httplib::Response& res) {
        size_t threads = 4;
        try {
            if (!req.body.empty()) {
                auto parsed = json::parse(req.body);
                if (parsed.contains("threads") && parsed["threads"].is_number_integer()) {
                    long long val = parsed["threads"].get<long long>();
                    threads = static_cast<size_t>(std::clamp<long long>(val, 1, 128));
                }
            }
        } catch (...) {
            res.status = 400;
            res.set_content(R"({"error": "Invalid JSON payload"})", "application/json");
            return;
        }

        std::lock_guard<std::mutex> buildLock(indexBuildMutex);
        lastThreadsUsed.store(threads);
        auto startTime = std::chrono::high_resolution_clock::now();

        invertedIndex.clear();
        threadPool.resize(threads);

        ds::DynamicArray<std::string> filePaths = collectDatasetFiles(datasetPath);
        const size_t totalFiles = filePaths.size();
        const size_t targetTasks = threads * 8;
        const size_t chunkSize = std::max<size_t>(1, totalFiles / std::max<size_t>(1, targetTasks));

        for (size_t start = 0; start < totalFiles; start += chunkSize) {
            size_t end = std::min(totalFiles, start + chunkSize);
            threadPool.submit([&invertedIndex, &filePaths, start, end]() {
                for (size_t idx = start; idx < end; ++idx) {
                    const std::string& filePath = filePaths[idx];
                    std::ifstream f(filePath, std::ios::binary);
                    if (!f.is_open()) continue;

                    std::ostringstream buffer;
                    buffer << f.rdbuf();
                    std::string content = buffer.str();
                    std::string filename = fs::path(filePath).filename().string();

                    invertedIndex.indexDocumentContent(filename, filePath, content);
                }
            });
        }

        threadPool.waitAll();

        auto endTime = std::chrono::high_resolution_clock::now();
        size_t durationMs = static_cast<size_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(endTime - startTime).count()
        );
        lastBuildTimeMs.store(durationMs);

        json response = {
            {"status", "ok"},
            {"documents_indexed", invertedIndex.getDocumentCount()},
            {"time_ms", durationMs}
        };
        res.set_content(response.dump(), "application/json");
        res.status = 200;
    });

    // 4. POST /api/search
    svr.Post("/api/search", [&](const httplib::Request& req, httplib::Response& res) {
        std::string queryText;
        std::string mode = "keyword";

        try {
            auto parsed = json::parse(req.body);
            if (!parsed.contains("query") || !parsed["query"].is_string()) {
                res.status = 400;
                res.set_content(R"({"error": "Field 'query' (string) is required"})", "application/json");
                return;
            }
            queryText = parsed["query"].get<std::string>();
            if (parsed.contains("mode") && parsed["mode"].is_string()) {
                mode = parsed["mode"].get<std::string>();
            }
        } catch (...) {
            res.status = 400;
            res.set_content(R"({"error": "Invalid JSON payload"})", "application/json");
            return;
        }

        auto startTime = std::chrono::high_resolution_clock::now();
        ds::DynamicArray<std::string> queryTerms = idx::TextTokenizer::tokenize(queryText);

        if (mode == "expanded") {
            ds::DynamicArray<std::string> expanded = ollama.expandQuery(queryText);
            for (size_t i = 0; i < expanded.size(); ++i) {
                queryTerms.push_back(expanded[i]);
            }
        }

        auto searchResults = search::BM25Scorer::rank(invertedIndex, queryTerms, 10);
        auto endTime = std::chrono::high_resolution_clock::now();
        size_t durationMs = static_cast<size_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(endTime - startTime).count()
        );

        json response = {
            {"results", resultsToJson(searchResults)},
            {"time_ms", durationMs}
        };
        res.set_content(response.dump(), "application/json");
        res.status = 200;
    });

    // 5. WebSocket /ws/search (3-stage streaming pipeline: query_expansion -> keyword_search -> done)
    svr.WebSocket("/ws/search", [&](const httplib::Request&, httplib::ws::WebSocket& ws) {
        std::string msg;
        while (true) {
            auto readRes = ws.read(msg);
            if (readRes == httplib::ws::Fail) {
                break;
            }
            if (readRes == httplib::ws::Timeout) {
                continue;
            }

            std::string queryText;
            try {
                auto parsed = json::parse(msg);
                if (!parsed.contains("query") || !parsed["query"].is_string()) {
                    ws.send(json({{"stage", "error"}, {"data", {{"message", "Missing string field 'query'"}}}}).dump());
                    ws.send(json({{"stage", "done"}}).dump());
                    continue;
                }
                queryText = parsed["query"].get<std::string>();
            } catch (...) {
                ws.send(json({{"stage", "error"}, {"data", {{"message", "Invalid JSON message"}}}}).dump());
                ws.send(json({{"stage", "done"}}).dump());
                continue;
            }

            // Stage 1: LLM Query Expansion via Ollama
            ds::DynamicArray<std::string> expandedTerms = ollama.expandQuery(queryText);
            json expandedJson = json::array();
            for (size_t i = 0; i < expandedTerms.size(); ++i) {
                expandedJson.push_back(expandedTerms[i]);
            }

            json stage1 = {
                {"stage", "query_expansion"},
                {"data", {
                    {"original", queryText},
                    {"expanded_terms", expandedJson}
                }}
            };
            if (!ws.send(stage1.dump())) break;

            // Stage 2: Parallel Inverted Index Lookup & BM25 Ranking
            auto searchStart = std::chrono::high_resolution_clock::now();
            ds::DynamicArray<std::string> allTerms = idx::TextTokenizer::tokenize(queryText);
            for (size_t i = 0; i < expandedTerms.size(); ++i) {
                allTerms.push_back(expandedTerms[i]);
            }
            auto searchResults = search::BM25Scorer::rank(invertedIndex, allTerms, 10);
            auto searchEnd = std::chrono::high_resolution_clock::now();
            size_t searchMs = static_cast<size_t>(
                std::chrono::duration_cast<std::chrono::milliseconds>(searchEnd - searchStart).count()
            );

            json stage2 = {
                {"stage", "keyword_search"},
                {"data", {
                    {"results", resultsToJson(searchResults)},
                    {"time_ms", searchMs}
                }}
            };
            if (!ws.send(stage2.dump())) break;

            // Stage 3: Done
            json stage3 = {
                {"stage", "done"}
            };
            if (!ws.send(stage3.dump())) break;
        }
    });

    // Static Web UI mount
    if (fs::exists("./static")) {
        svr.set_mount_point("/", "./static");
    }

    std::cout << "========================================================\n";
    std::cout << " Parallel Computing Search Engine Backend (KPI PO 2026)\n";
    std::cout << " Listening on http://0.0.0.0:" << port << " (REST + WS)\n";
    std::cout << " Ollama host: " << ollamaHost << " (model: " << ollamaModel << ")\n";
    std::cout << " Dataset dir: " << datasetPath << "\n";
    std::cout << "========================================================\n";

    svr.listen("0.0.0.0", port);
    return 0;
}
