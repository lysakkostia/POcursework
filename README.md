# Паралельна пошукова система з інтеграцією LLM

Курсова робота з дисципліни **«Паралельні обчислення»** (кафедра СП, НН ІПСА, КПІ ім. Ігоря Сікорського).  
Високопродуктивна контейнеризована пошукова система на **C++20** із багатопотоковою побудовою інвертованого індексу, власною потокобезпечною структурою даних поверх масивів і зв'язаних списків, ранжуванням **Okapi BM25**, семантичним розширенням запитів через локальну LLM (**Ollama**) та стрімінгом результатів через **WebSocket**.

---

## Архітектурні особливості

* **Власні структури даних поверх масивів/списків (`src/ds/`):**
  * `ds::DynamicArray<T>` — динамічний масив поверх сирого буфера `T*`.
  * `ds::LinkedQueue<T>` — однозв'язана FIFO-черга для черги задач пулу потоків.
  * `ds::HashTable<K, V>` — хеш-таблиця методом ланцюжків (сирий масив бакетів + зв'язані списки вузлів, хешування FNV-1a / SplitMix64, автоматичне рехешування при `loadFactor > 0.75`).
  * Жодних `std::map`, `std::unordered_map` чи `std::queue` у ядрі індексу, черзі задач або ранжувальника.
* **Шардований потокобезпечний індекс (`src/index/inverted_index.hpp`):**
  * Розбиття на **128 незалежних шардів** (`IndexShard`), кожен із власним блокуванням читачів-письменників (`concurrency::ReadWriteLock`: `SRWLOCK` на Windows / `std::shared_mutex` на Linux).
  * Пакетна вставка термінів на рівні документа (`addBatch`) мінімізує конкуренцію за блокування (lock contention) та повністю виключає стани гонки (race conditions) і взаємні блокування (deadlocks).
* **Пул потоків (`src/concurrency/thread_pool.hpp`):**
  * Власна реалізація `ThreadPool` із динамічним налаштуванням кількості потоків (`threads` у `POST /api/index`) та бар'єрною синхронізацією `waitAll()`.
* **Інтеграція з LLM (`src/llm/ollama_client.hpp`):**
  * Окремий сервіс `ollama` у Docker Compose з автоматичним завантаженням компактної моделі `llama3.2:1b` при старті (`ollama-init`).

---

## Швидкий запуск зі свіжого клону (Docker Compose)

Система запускається однією командою без жодних ручних кроків:

```bash
git clone <URL_репозиторію>
cd POcursework
docker compose up --build
```

*(Або у фоновому режимі: `docker compose up --build -d`)*

**Що відбувається автоматично при першому запуску:**
1. Збирається контейнер `search-engine` з бінарниками `/app/search_server` та `/app/search`.
2. Піднімається окремий сервіс `search-ollama` (порт `11434`).
3. Сервіс `ollama-init` очікує готовності `search-ollama` та автоматично завантажує модель `llama3.2:1b` у том `./ollama_models`.
4. Веб-сервер та Web UI стають доступними за адресою **`http://localhost:8080`**.

Перевірка готовності:
```bash
curl http://localhost:8080/api/health
```

Зупинка системи:
```bash
docker compose down
```

### Локальна збірка без Docker (C++20 / g++)

**Linux / macOS:**
```bash
g++ -std=c++20 -O3 -pthread src/main.cpp -o search_server
g++ -std=c++20 -O3 -pthread src/cli.cpp -o search
./search_server
```

**Windows (MSYS2 / MinGW-w64 g++):**
```powershell
g++ -std=c++20 -O2 -D_WIN32_WINNT=0x0A00 -pthread src/main.cpp -o search_server.exe -lws2_32 -lbcrypt
g++ -std=c++20 -O2 -D_WIN32_WINNT=0x0A00 -pthread src/cli.cpp -o search.exe -lws2_32 -lbcrypt
.\search_server.exe
```

---

## Датасет: шлях та формат

* **Локальний шлях:** `./data/dataset/` (монтується в контейнер у режимі читання за шляхом `/data/dataset`, задається змінною середовища `DATASET_PATH`).
* **Формат файлів:** звичайні текстові документи з розширенням **`.txt`** у кодуванні **UTF-8** англійською мовою (рекурсивно скануються всі `.txt` файли в межах `DATASET_PATH`).
* **Стартовий набір у репозиторії:** для миттєвого запуску зі свіжого клону в репозиторій додано 13 базових текстових файлів (`doc1.txt`–`doc3.txt`, `sample_01.txt`–`sample_10.txt`).
* **Повномасштабний корпус для тестування (>= 1 ГБ, >= 10 000 документів):** великі файли корпусу Project Gutenberg ігноруються в `.gitignore` і завантажуються у `./data/dataset/` локально перед навантажувальним тестуванням.

---

## Специфікація спроєктованого API

Усі REST-ендпоінти приймають і повертають дані у форматі `application/json`.

### 1. `GET /api/health` — Перевірка стану системи
Перевіряє доступність пошукового сервера та окремого сервісу Ollama (`GET /api/tags`).

* **Тіло запиту:** відсутнє.
* **Відповідь (`200 OK`):**
  ```json
  {
    "status": "ok",
    "ollama": true
  }
  ```
  * `status` (`string`) — стан пошукового сервера (`"ok"`).
  * `ollama` (`boolean`) — `true`, якщо контейнер Ollama відповідає, інакше `false`.

---

### 2. `POST /api/index` — Паралельна побудова інвертованого індексу
Очищає попередній індекс, налаштовує пул потоків на задану кількість воркерів і паралельно індексує всі `.txt` файли з `DATASET_PATH`.

* **Тіло запиту (опціональне):**
  ```json
  {
    "threads": 4
  }
  ```
  * `threads` (`integer`, опціонально, за замовчуванням `4`, мінімум `1`) — кількість робочих потоків у `ThreadPool`.
* **Відповідь (`200 OK`):**
  ```json
  {
    "status": "ok",
    "documents_indexed": 10000,
    "time_ms": 1842
  }
  ```
  * `status` (`string`) — статус виконання (`"ok"`).
  * `documents_indexed` (`integer`) — кількість успішно проіндексованих документів.
  * `time_ms` (`integer`) — загальний час побудови індексу в мілісекундах.
* **Помилка (`400 Bad Request`):**
  ```json
  {
    "error": "Invalid JSON payload"
  }
  ```
  * `error` (`string`) — опис помилки синтаксису JSON.

---

### 3. `POST /api/search` — Пошук за запитом (REST)
Виконує пошук документів з ранжуванням Okapi BM25 (повертає топ-10 найбільш релевантних документів).

* **Тіло запиту:**
  ```json
  {
    "query": "parallel computing",
    "mode": "keyword"
  }
  ```
  * `query` (`string`, обов'язкове) — пошуковий запит користувача.
  * `mode` (`string`, опціонально, за замовчуванням `"keyword"`) — режим пошуку:
    * `"keyword"` — прямий пошук за токенізованими словами запиту;
    * `"expanded"` — попереднє розширення запиту через Ollama LLM перед пошуком.
* **Відповідь (`200 OK`):**
  ```json
  {
    "results": [
      {
        "doc_id": "doc1.txt",
        "score": 2.451,
        "snippet": "Parallel computing is a type of computation in which many calculations..."
      }
    ],
    "time_ms": 4
  }
  ```
  * `results` (`array<object>`) — відсортований за спаданням `score` масив знайдених документів:
    * `doc_id` (`string`) — ім'я/ідентифікатор файлу документа;
    * `score` (`number` / `float`) — оцінка релевантності Okapi BM25;
    * `snippet` (`string`) — контекстний фрагмент тексту навколо знайденого терміна.
  * `time_ms` (`integer`) — час виконання пошуку в мілісекундах.
* **Помилка (`400 Bad Request`):**
  ```json
  {
    "error": "Field 'query' (string) is required"
  }
  ```

---

### 4. `GET /api/stats` — Статистика індексу
Повертає поточні метрики проіндексованого корпусу.

* **Тіло запиту:** відсутнє.
* **Відповідь (`200 OK`):**
  ```json
  {
    "documents": 10000,
    "index_build_time_ms": 1842,
    "threads_used": 4,
    "total_tokens": 18500000,
    "unique_terms": 142310
  }
  ```
  * `documents` (`integer`) — загальна кількість документів в індексі.
  * `index_build_time_ms` (`integer`) — тривалість останньої індексації (мс).
  * `threads_used` (`integer`) — кількість потоків, використаних під час останньої індексації.
  * `total_tokens` (`integer`) — сумарна кількість проіндексованих слів (токенів).
  * `unique_terms` (`integer`) — кількість унікальних термінів у словнику індексу.

---

### 5. `WebSocket /ws/search` — Стрімінговий пошук із розширенням запиту (LLM)
Повнодуплексний WebSocket-ендпоінт, що в реальному часі транслює клієнту всі 3 етапи пошукового пайплайну.

* **Вхідне повідомлення клієнта (JSON text frame):**
  ```json
  {
    "query": "operating system"
  }
  ```
  * `query` (`string`, обов'язкове) — пошуковий запит.

* **Вихідні повідомлення сервера (JSON text frames, послідовно):**
  1. **Етап 1 (`query_expansion`)** — розширення запиту синонімами через Ollama `/api/generate`:
     ```json
     {
       "stage": "query_expansion",
       "data": {
         "original": "operating system",
         "expanded_terms": ["kernel", "process", "scheduler", "memory"]
       }
     }
     ```
     * `stage` (`string`) — `"query_expansion"`.
     * `data.original` (`string`) — початковий текст запиту.
     * `data.expanded_terms` (`array<string>`) — згенеровані LLM додаткові ключові слова.

  2. **Етап 2 (`keyword_search`)** — паралельний пошук у шардованому індексі за вихідними та розширеними термінами:
     ```json
     {
       "stage": "keyword_search",
       "data": {
         "results": [
           {
             "doc_id": "doc2.txt",
             "score": 3.812,
             "snippet": "An operating system manages computer hardware and software resources..."
           }
         ],
         "time_ms": 2
       }
     }
     ```
     * `stage` (`string`) — `"keyword_search"`.
     * `data.results` (`array<object>`) — масив об'єктів `{ "doc_id": string, "score": number, "snippet": string }`.
     * `data.time_ms` (`integer`) — час пошуку в індексі (мс).

  3. **Етап 3 (`done`)** — сигнал завершення обробки запиту:
     ```json
     {
       "stage": "done"
     }
     ```
     * `stage` (`string`) — `"done"`.

  * **У разі некоректного запиту (`error`):**
    ```json
    {
      "stage": "error",
      "data": {
        "message": "Invalid JSON message"
      }
    }
    ```
    після чого надсилається `{ "stage": "done" }`.

---

## Використання CLI-клієнта (`./search`)

CLI-клієнт збирається автоматично всередині контейнера (`Dockerfile` $\to$ `/app/search`), а також може бути зібраний локально з `src/cli.cpp`.

### Запуск усередині Docker-контейнера:
```bash
# Стрімінговий пошук через WebSocket /ws/search (з LLM Query Expansion, режим за замовчуванням)
docker compose exec search-engine ./search "operating system"

# Синхронний пошук лише за ключовими словами через REST POST /api/search
docker compose exec search-engine ./search "parallel computing" --rest --mode keyword
```

### Локальний запуск (після збірки `search` / `search.exe`):
```bash
# Пошук через WebSocket на localhost:8080
./search "thread pool"

# Вказати іншу адресу сервера
./search "deadlock prevention" --host 127.0.0.1:8080

# Використати REST API у режимі expanded або keyword
./search "virtual memory" --rest --mode expanded

# Довідка
./search --help
```

---

## Запуск модульних тестів (Unit Tests)

У каталозі `tests/` реалізовано набір модульних і стрес-тестів для всіх основних компонентів системи (`DynamicArray`, `LinkedQueue`, `HashTable`, `ConcurrentQueue`, `ReadWriteLock`, `ThreadPool`, `TextTokenizer`, `IndexShard`, `ThreadSafeInvertedIndex`, `BM25Scorer`, `OllamaClient` з локальним mock-сервером):

**Windows (PowerShell + MSYS2/MinGW g++):**
```powershell
.\tests\run_tests.ps1
```

**Linux / macOS / Docker:**
```bash
bash ./tests/run_tests.sh
```

---

## Структура проєкту

```text
POcursework/
├── docker-compose.yml        # Оркестрація: search-engine, ollama, ollama-init
├── Dockerfile                # Багатоетапна збірка C++20 сервера та CLI
├── README.md                 # Документація API, запуску, датасету та CLI
├── data/
│   └── dataset/              # Корпус текстових .txt документів
├── diagrams/                 # UML-діаграми моделі системи
├── src/
│   ├── main.cpp              # HTTP/WebSocket сервер та маршрути API
│   ├── cli.cpp               # Консольний CLI-клієнт (./search)
│   ├── ds/                   # Власні структури даних (HashTable, DynamicArray, LinkedQueue)
│   ├── concurrency/          # ThreadPool, ConcurrentQueue, ReadWriteLock
│   ├── index/                # ThreadSafeInvertedIndex (128 шардів), TextTokenizer
│   ├── search/               # BM25Scorer та екстрактор сніппетів
│   ├── llm/                  # OllamaClient (/api/tags, /api/generate)
│   ├── httplib.h             # cpp-httplib (HTTP + WebSocket)
│   └── json.hpp              # nlohmann/json
├── static/
│   └── index.html            # Web UI з live-візуалізацією етапів WebSocket
└── tests/
    ├── test_framework.hpp    # Легкий заголовок модульного тестування (ASSERT_* / TestRunner)
    ├── test_ds.cpp           # Модульні тести DynamicArray, LinkedQueue, HashTable, CustomHasher
    ├── test_concurrency.cpp  # Модульні та стрес-тести ThreadPool, ConcurrentQueue, ReadWriteLock
    ├── test_tokenizer.cpp    # Модульні тести TextTokenizer (токенізація, частоти, байтові зміщення)
    ├── test_index.cpp        # Модульні та конкурентні тести IndexShard і ThreadSafeInvertedIndex
    ├── test_bm25.cpp         # Модульні тести формули Okapi BM25, ранжування та екстракції сніппетів
    ├── test_ollama.cpp       # Модульні тести OllamaClient з локальним mock HTTP-сервером
    ├── run_tests.ps1         # Скрипт збірки та запуску всіх тестів (Windows PowerShell)
    └── run_tests.sh          # Скрипт збірки та запуску всіх тестів (Linux / macOS)
```
