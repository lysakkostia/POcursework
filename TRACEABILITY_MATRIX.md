# Requirements Traceability Matrix (RTM)
## Parallel Computing Search Engine with LLM Integration

**Document Identifier:** `RTM-PO-2026-V2`  
**Associated SRS:** [`REQUIREMENTS.md`](REQUIREMENTS.md)  
**Syllabus Reference:** `Курсова_ПО_2026-2027.pdf`  
**Date:** 2026-11-27

---

## 1. Bidirectional Traceability Mapping (Requirement -> Architecture -> Code -> Client/UI -> Verification -> Commit)

| Req ID | Requirement Summary | Design / UML Artifact | Implementation File & Symbol | API / CLI / UI Interface | Verification / Test Criterion | Actual Atomic Commit | Status |
|---|---|---|---|---|---|---|---|
| **REQ-FR-01** | Docker Compose zero-step launch & Health Check | Deployment Diagram (`diagrams/deployment_diagram.png`) | `docker-compose.yml`, `Dockerfile`, `src/main.cpp` (`OllamaClient::checkHealth`) | `GET /api/health` (`200 OK`) | Fresh clone `_fresh_clone_test`: `docker compose up` auto-pulled `llama3.2:1b` & returned `{"status":"ok","ollama":true}` | `5171a0c` | **VERIFIED (PASS)** |
| **REQ-FR-02** | Inverted Index build & Stats endpoints | Sequence 1 (`diagrams/sequence_build_index.png`) | `src/main.cpp`, `src/index/inverted_index.hpp` | `POST /api/index`, `GET /api/stats` | Indexed 10,063 docs (`635,827,106` tokens, `1,232,715` unique terms) | `79b4acc` | **VERIFIED (PASS)** |
| **REQ-FR-03** | Synchronous Keyword Search (BM25) | Class Diagram (`BM25Scorer`) | `src/search/bm25_scorer.hpp` (`BM25Scorer::rank`) | `POST /api/search` (`query`, `mode`) | Verified 5 test queries (`12–26 ms` latency across 10,063 docs) | `33d7a52` | **VERIFIED (PASS)** |
| **REQ-FR-04** | Custom Thread Pool (`threads` parameter) | Class Diagram (`ThreadPool`, `ConcurrentQueue`) | `src/concurrency/thread_pool.hpp`, `src/concurrency/rw_lock.hpp` | `POST /api/index` (`{"threads": N}`) | Speedup `1->16` threads: `111,179 ms -> 19,561 ms` (`5.68x`, `98.5%` eff. @2t) | `566fc05` | **VERIFIED (PASS)** |
| **REQ-FR-05** | **Custom parallel data structure over arrays/lists** (No `std::map` / `std::unordered_map` / `std::queue`) | Class Diagram (`ds::HashTable`, `IndexShard`) | `src/ds/hash_table.hpp`, `src/ds/dynamic_array.hpp`, `src/ds/linked_queue.hpp` | Internal core structures | `tests/test_ds.cpp` (`PASS`); `tests/test_index.cpp`: Win `SRWLOCK` `200/200 PASS`, Linux `TSan` `100/100 PASS`, `ASan` `100/100 PASS` | `e37901a` | **VERIFIED (PASS)** |
| **REQ-FR-06** | LLM Query Expansion via Ollama (`/api/generate`) | Sequence 2 (`diagrams/sequence_ws_search.png`), Use Case `UC5.1` | `src/llm/ollama_client.hpp` (`OllamaClient::expandQuery`) | `POST http://ollama:11434/api/generate` (`llama3.2:1b`) | `"parallel computing"` -> `[distributed, supercomputing, processing, multiprocessor, algorithms]` | `ce0472a` | **VERIFIED (PASS)** |
| **REQ-FR-07** | WebSocket Streaming Pipeline (`/ws/search`) | Sequence 2 (`diagrams/sequence_ws_search.png`), Use Case `UC5` | `src/main.cpp` (`svr.WebSocket("/ws/search", ...)`) | `WS /ws/search` (`query_expansion` → `keyword_search` → `done`) | Verified live 3-stage JSON frames via `./search` CLI & WebSocket client | `79b4acc` | **VERIFIED (PASS)** |
| **REQ-FR-08** | Standalone CLI Search Client | Use Case Diagram (`CLI Client`), Deployment Diagram | `src/cli.cpp` -> `/app/search` | `./search "query"` (`--rest`, `--mode`, `--host`) | Verified `docker compose exec search-engine ./search "parallel computing"` & `"deadlock"` | `c934384` | **VERIFIED (PASS)** |
| **REQ-FR-09** | Web UI with Live WebSocket Visualization | Use Case Diagram (`Web UI`), Deployment Diagram | `static/index.html` | Browser `http://localhost:8080` (`new WebSocket(...)`) | Live UI stage pills wired to real `/ws/search` frames + HTML escaping | `5ef03b8` | **VERIFIED (PASS)** |
| **REQ-FR-10** | Complete API Docs, README & Clean Code | N/A (Docs) | `README.md`, `src/*` | REST + WS JSON schemas, dataset path/format, CLI guide | 1:1 parity between `README.md` API spec and `src/main.cpp` / `src/cli.cpp` | `513617d` | **VERIFIED (PASS)** |
| **REQ-FR-11** | Dataset (`>=1GB`, `>=10,000` docs) & Scalability Benchmarks | Report Section 4 | `data/dataset/` (`10,063` docs, `3.65 GB`), `../benchmark_scalability.py` | Charts: `benchmark_indexing_speedup.png`, `benchmark_throughput_clients.png` | `1..16` threads + `1..64` clients (`514.5 req/s` peak) saved in `../benchmark_results.json` | N/A (Data/Bench in `PO/`) | **VERIFIED (PASS)** |
| **REQ-NFR-01** | Compiled C++20 Backend + 2 Clients | Class & Deployment Diagrams | `src/main.cpp`, `src/cli.cpp`, `static/index.html` | C++20 server + C++20 CLI + Web UI | Compiles cleanly with `-std=c++20 -Wall -Wextra` on Debian Bookworm & MinGW | `79b4acc`, `c934384` | **VERIFIED (PASS)** |
| **REQ-NFR-02** | Zero-Step Fresh Clone Execution | Deployment Diagram | `.gitignore`, `docker-compose.yml`, `data/dataset/doc*.txt`, `sample_*.txt` | `git clone ... && docker compose up` | End-to-end verified in `_fresh_clone_test` (`health` + `index` + `./search`) | `ec637fc`, `5171a0c` | **VERIFIED (PASS)** |
| **REQ-NFR-03** | Atomic Git Commits (Conventional Commits) | Syllabus p. 6, 8 | `.git` | `git log --oneline` | Atomic Conventional Commits (`init` -> `chore` -> `feat` -> `docs`) | `ec637fc`..`d0447ef` | **VERIFIED (PASS)** |
| **REQ-NFR-04** | Final PDF Report (5 Syllabus Sections) | `../Курсова_Робота_ПО_Лисак.docx` / `.pdf` | `../generate_full_report.py` | Sections 1–5 (Introduction, Model, Implementation, Testing, Conclusions) | Generated DOCX & PDF via Word COM | N/A (Report in `PO/`) | **VERIFIED (PASS)** |
| **REQ-NFR-05** | UML System Model (Use Case, Class, Sequence, Deployment) | `diagrams/*.png` | `../generate_uml_diagrams.py` | All 5 UML diagrams synced with custom DS | `diagrams/class_diagram.png` updated to match `ds::HashTable` & `HttpAndWsServer` | `d0447ef` | **VERIFIED (PASS)** |
| **REQ-NFR-06** | Defense Preparation (25 Theory Questions) | Syllabus Appendix B | Ready for oral defense | 25 questions covered in implementation & report | Student review before defense | N/A | **READY FOR DEFENSE** |

---

## 2. Coverage Summary

* **Functional Requirements Covered & Verified:** `11 / 11` (`REQ-FR-01`..`REQ-FR-11`, **100%**)
* **Non-Functional & Process Requirements Covered:** `5 / 6` verified + `1` oral defense ready (`REQ-NFR-06`)
* **Fresh-Clone Verification:** Passed end-to-end with zero manual steps
* **Concurrency Verification:** `0` race conditions (`100/100` Linux TSan, `100/100` Linux ASan, `200/200` Windows `SRWLOCK`)
