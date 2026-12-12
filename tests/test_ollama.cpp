#ifdef _WIN32
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#endif

#include <atomic>
#include <mutex>
#include <string>
#include <thread>

#include "../src/httplib.h"
#include "../src/json.hpp"
#include "../src/llm/ollama_client.hpp"
#include "test_framework.hpp"

namespace {

struct MockOllamaServer {
    httplib::Server svr;
    int port = 0;
    std::thread serverThread;

    std::atomic<int> healthStatus{200};
    std::atomic<int> generateStatus{200};
    std::atomic<int> generateCallCount{0};

    std::mutex bodyMutex;
    std::string generateBody = R"({"response": "kernel, scheduler, process, memory"})";
    std::string lastRequestBody;

    MockOllamaServer() {
        svr.Get("/api/tags", [this](const httplib::Request&, httplib::Response& res) {
            res.status = healthStatus.load();
            res.set_content(R"({"models":[]})", "application/json");
        });

        svr.Post("/api/generate", [this](const httplib::Request& req, httplib::Response& res) {
            generateCallCount.fetch_add(1, std::memory_order_relaxed);
            std::string bodyCopy;
            {
                std::lock_guard<std::mutex> lock(bodyMutex);
                lastRequestBody = req.body;
                bodyCopy = generateBody;
            }
            res.status = generateStatus.load();
            res.set_content(bodyCopy, "application/json");
        });

        port = svr.bind_to_any_port("127.0.0.1");
        serverThread = std::thread([this]() { svr.listen_after_bind(); });
        svr.wait_until_ready();
    }

    ~MockOllamaServer() {
        svr.stop();
        if (serverThread.joinable()) {
            serverThread.join();
        }
    }

    void setGenerateResponse(int status, const std::string& body) {
        generateStatus.store(status);
        std::lock_guard<std::mutex> lock(bodyMutex);
        generateBody = body;
    }

    std::string getLastRequestBody() {
        std::lock_guard<std::mutex> lock(bodyMutex);
        return lastRequestBody;
    }

    std::string baseUrl() const {
        return "http://127.0.0.1:" + std::to_string(port);
    }
};

} // namespace

void testOllamaModelNameAndUrlParsing() {
    llm::OllamaClient defaultClient;
    ASSERT_EQ(defaultClient.modelName(), "llama3.2:1b");

    MockOllamaServer mock;

    // 1. Standard http://host:port
    llm::OllamaClient c1(mock.baseUrl(), "custom-model:latest");
    ASSERT_EQ(c1.modelName(), "custom-model:latest");
    ASSERT_TRUE(c1.checkHealth());

    // 2. Host:port without scheme
    llm::OllamaClient c2("127.0.0.1:" + std::to_string(mock.port));
    ASSERT_TRUE(c2.checkHealth());

    // 3. With trailing path component
    llm::OllamaClient c3(mock.baseUrl() + "/ignored/path");
    ASSERT_TRUE(c3.checkHealth());

    // 4. Invalid port falls back gracefully without throwing
    llm::OllamaClient c4("http://127.0.0.1:not_a_number", "test-model");
    ASSERT_EQ(c4.modelName(), "test-model");

    // 5. https:// scheme and host without explicit port parse cleanly
    llm::OllamaClient c5("https://127.0.0.1:" + std::to_string(mock.port), "https-model");
    ASSERT_EQ(c5.modelName(), "https-model");
    ASSERT_TRUE(c5.checkHealth());

    llm::OllamaClient c6("localhost", "default-port-model");
    ASSERT_EQ(c6.modelName(), "default-port-model");
}

void testOllamaCheckHealthStatusesAndUnreachable() {
    MockOllamaServer mock;
    llm::OllamaClient client(mock.baseUrl());

    mock.healthStatus.store(200);
    ASSERT_TRUE(client.checkHealth());

    mock.healthStatus.store(503);
    ASSERT_FALSE(client.checkHealth());

    // Closed/unreachable local port returns false gracefully
    int closedPort = 0;
    {
        MockOllamaServer temp;
        closedPort = temp.port;
    }
    llm::OllamaClient deadClient("http://127.0.0.1:" + std::to_string(closedPort));
    ASSERT_FALSE(deadClient.checkHealth());
}

void testOllamaExpandQueryValidDeduplicationAndPayload() {
    MockOllamaServer mock;
    // Include duplicates, uppercase, 1-char tokens, and words already in the original query
    mock.setGenerateResponse(
        200,
        R"({"response": "Operating, SYSTEM, kernel, a, scheduler, KERNEL, process, memory"})"
    );

    llm::OllamaClient client(mock.baseUrl(), "llama3.2:1b");
    auto expanded = client.expandQuery("operating system");

    ASSERT_EQ(expanded.size(), 4u);
    ASSERT_EQ(expanded[0], "kernel");
    ASSERT_EQ(expanded[1], "scheduler");
    ASSERT_EQ(expanded[2], "process");
    ASSERT_EQ(expanded[3], "memory");

    // Verify JSON payload sent to /api/generate
    auto reqJson = nlohmann::json::parse(mock.getLastRequestBody());
    ASSERT_EQ(reqJson["model"].get<std::string>(), "llama3.2:1b");
    ASSERT_FALSE(reqJson["stream"].get<bool>());
    ASSERT_NE(reqJson["prompt"].get<std::string>().find("operating system"), std::string::npos);
}

void testOllamaExpandQueryMaxCapAndEmptyInput() {
    MockOllamaServer mock;
    llm::OllamaClient client(mock.baseUrl());

    // Empty query must return immediately without hitting the HTTP server
    auto emptyRes = client.expandQuery("");
    ASSERT_TRUE(emptyRes.empty());
    ASSERT_EQ(mock.generateCallCount.load(), 0);

    // Response with > 8 unique keywords must be capped at 8
    mock.setGenerateResponse(
        200,
        R"({"response": "one two three four five six seven eight nine ten eleven twelve"})"
    );
    auto capped = client.expandQuery("zero");
    ASSERT_EQ(capped.size(), 8u);
    ASSERT_EQ(capped[0], "one");
    ASSERT_EQ(capped[7], "eight");
}

void testOllamaExpandQueryErrorFallbacks() {
    MockOllamaServer mock;
    llm::OllamaClient client(mock.baseUrl());

    // HTTP 500 -> graceful empty fallback
    mock.setGenerateResponse(500, R"({"error": "internal"})");
    ASSERT_TRUE(client.expandQuery("parallel computing").empty());

    // Malformed JSON -> graceful empty fallback
    mock.setGenerateResponse(200, "{not valid json");
    ASSERT_TRUE(client.expandQuery("parallel computing").empty());

    // Missing "response" field -> graceful empty fallback
    mock.setGenerateResponse(200, R"({"done": true})");
    ASSERT_TRUE(client.expandQuery("parallel computing").empty());

    // Non-string "response" field -> graceful empty fallback
    mock.setGenerateResponse(200, R"({"response": 12345})");
    ASSERT_TRUE(client.expandQuery("parallel computing").empty());

    // Unreachable host -> graceful empty fallback
    int closedPort = 0;
    {
        MockOllamaServer temp;
        closedPort = temp.port;
    }
    llm::OllamaClient deadClient("http://127.0.0.1:" + std::to_string(closedPort));
    ASSERT_TRUE(deadClient.expandQuery("parallel computing").empty());
}

int main() {
    testfw::TestRunner runner("OllamaClient");

    runner.run("Ollama_ModelNameAndUrlParsing", testOllamaModelNameAndUrlParsing);
    runner.run("Ollama_CheckHealthStatusesAndUnreachable", testOllamaCheckHealthStatusesAndUnreachable);
    runner.run("Ollama_ExpandQueryValidDeduplicationAndPayload", testOllamaExpandQueryValidDeduplicationAndPayload);
    runner.run("Ollama_ExpandQueryMaxCapAndEmptyInput", testOllamaExpandQueryMaxCapAndEmptyInput);
    runner.run("Ollama_ExpandQueryErrorFallbacks", testOllamaExpandQueryErrorFallbacks);

    return runner.summary();
}
