#ifdef _WIN32
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#endif

#include "httplib.h"
#include "json.hpp"

#include <iostream>
#include <string>

using json = nlohmann::json;

namespace {

void printUsage(const char* prog) {
    std::cout << "Usage: " << prog << " \"<query>\" [options]\n\n"
              << "Options:\n"
              << "  --host <host:port>   Server address (default: localhost:8080)\n"
              << "  --rest               Use synchronous REST POST /api/search instead of WebSocket\n"
              << "  --mode <mode>        Search mode for REST: keyword | expanded (default: keyword)\n"
              << "  -h, --help           Show this help message\n";
}

void printResults(const json& results, long long timeMs) {
    if (!results.is_array() || results.empty()) {
        std::cout << "No matching documents found (" << timeMs << " ms).\n";
        return;
    }

    std::cout << "\nFound " << results.size() << " results (" << timeMs << " ms):\n";
    std::cout << "------------------------------------------------------------\n";
    for (size_t i = 0; i < results.size(); ++i) {
        const auto& r = results[i];
        std::string docId = r.value("doc_id", "unknown");
        double score = r.value("score", 0.0);
        std::string snippet = r.value("snippet", "");

        std::cout << "[" << (i + 1) << "] " << docId << "  (BM25: " << score << ")\n";
        if (!snippet.empty()) {
            std::cout << "    " << snippet << "...\n";
        }
    }
    std::cout << "------------------------------------------------------------\n";
}

int runRestSearch(const std::string& host, int port, const std::string& query, const std::string& mode) {
    httplib::Client cli(host, port);
    cli.set_connection_timeout(3, 0);
    cli.set_read_timeout(30, 0);

    json payload = {
        {"query", query},
        {"mode", mode}
    };

    auto res = cli.Post("/api/search", payload.dump(), "application/json");
    if (!res) {
        std::cerr << "Error: Failed to connect to search server at " << host << ":" << port << "\n";
        return 1;
    }
    if (res->status != 200) {
        std::cerr << "Error: Server returned HTTP " << res->status << ": " << res->body << "\n";
        return 1;
    }

    try {
        auto parsed = json::parse(res->body);
        printResults(parsed.value("results", json::array()), parsed.value("time_ms", 0LL));
    } catch (const std::exception& e) {
        std::cerr << "Error: Failed to parse server JSON response: " << e.what() << "\n";
        return 1;
    }
    return 0;
}

int runWebSocketSearch(const std::string& host, int port, const std::string& query) {
    std::string wsUrl = "ws://" + host + ":" + std::to_string(port) + "/ws/search";
    httplib::ws::WebSocketClient ws(wsUrl);
    ws.set_connection_timeout(3, 0);
    ws.set_read_timeout(30, 0);

    if (!ws.is_valid()) {
        std::cerr << "Error: Invalid WebSocket URL: " << wsUrl << "\n";
        return 1;
    }

    auto connRes = ws.connect();
    if (!connRes) {
        std::cerr << "Error: WebSocket connection failed to " << wsUrl << "\n";
        return 1;
    }

    json reqPayload = {{"query", query}};
    if (!ws.send(reqPayload.dump())) {
        std::cerr << "Error: Failed to send query over WebSocket.\n";
        return 1;
    }

    std::cout << "Searching: \"" << query << "\" via WebSocket (" << wsUrl << ")...\n";

    std::string msg;
    while (true) {
        auto rr = ws.read(msg);
        if (rr == httplib::ws::Fail) {
            break;
        }
        if (rr == httplib::ws::Timeout) {
            std::cerr << "Error: WebSocket read timeout.\n";
            ws.close();
            return 1;
        }

        json parsed;
        try {
            parsed = json::parse(msg);
        } catch (const std::exception& e) {
            std::cerr << "Error: Failed to parse WebSocket JSON frame: " << e.what() << "\n";
            ws.close();
            return 1;
        }
        std::string stage = parsed.value("stage", "");

        if (stage == "query_expansion") {
            const auto& data = parsed["data"];
            std::cout << "[Stage 1: query_expansion] Expanded terms: ";
            const auto& terms = data["expanded_terms"];
            if (terms.is_array() && !terms.empty()) {
                for (size_t i = 0; i < terms.size(); ++i) {
                    std::cout << terms[i].get<std::string>() << (i + 1 < terms.size() ? ", " : "");
                }
            } else {
                std::cout << "(none - using original terms)";
            }
            std::cout << "\n";
        } else if (stage == "keyword_search") {
            const auto& data = parsed["data"];
            std::cout << "[Stage 2: keyword_search]";
            printResults(data.value("results", json::array()), data.value("time_ms", 0LL));
        } else if (stage == "done") {
            std::cout << "[Stage 3: done]\n";
            break;
        } else if (stage == "error") {
            std::cerr << "Server error: " << parsed["data"].value("message", "unknown") << "\n";
            ws.close();
            return 1;
        }
    }

    ws.close();
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        printUsage(argv[0]);
        return 1;
    }

    std::string query;
    std::string hostPort = "localhost:8080";
    std::string mode = "keyword";
    bool useRest = false;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "-h" || arg == "--help") {
            printUsage(argv[0]);
            return 0;
        } else if (arg == "--rest") {
            useRest = true;
        } else if (arg == "--mode" && i + 1 < argc) {
            mode = argv[++i];
        } else if (arg == "--host" && i + 1 < argc) {
            hostPort = argv[++i];
        } else if (arg.rfind("--", 0) == 0) {
            std::cerr << "Unknown option: " << arg << "\n";
            printUsage(argv[0]);
            return 1;
        } else {
            if (!query.empty()) query += " ";
            query += arg;
        }
    }

    if (query.empty()) {
        std::cerr << "Error: Empty search query.\n";
        printUsage(argv[0]);
        return 1;
    }

    // Parse hostPort
    if (hostPort.rfind("http://", 0) == 0) hostPort = hostPort.substr(7);
    if (hostPort.rfind("ws://", 0) == 0) hostPort = hostPort.substr(5);
    std::string host = hostPort;
    int port = 8080;
    size_t colonPos = hostPort.find(':');
    if (colonPos != std::string::npos) {
        host = hostPort.substr(0, colonPos);
        try {
            port = std::stoi(hostPort.substr(colonPos + 1));
            if (port <= 0 || port > 65535) {
                throw std::out_of_range("port out of range");
            }
        } catch (...) {
            std::cerr << "Error: Invalid port in --host: " << hostPort << "\n";
            return 1;
        }
    }

    if (useRest) {
        return runRestSearch(host, port, query, mode);
    }
    return runWebSocketSearch(host, port, query);
}
