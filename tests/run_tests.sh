#!/usr/bin/env bash
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT_DIR="${REPO_ROOT}/tests_bin"
mkdir -p "${OUT_DIR}"

CXX_FLAGS=(-std=c++20 -Wall -Wextra -pthread)
if [[ "${1:-}" == "--coverage" ]]; then
    CXX_FLAGS+=(-O0 --coverage)
else
    CXX_FLAGS+=(-O2)
fi

SUITES=(
    test_ds
    test_concurrency
    test_tokenizer
    test_index
    test_bm25
    test_ollama
)

cd "${REPO_ROOT}"
for suite in "${SUITES[@]}"; do
    echo ">>> Building ${suite}..."
    g++ "${CXX_FLAGS[@]}" "tests/${suite}.cpp" -o "${OUT_DIR}/${suite}"
    echo ">>> Running ${suite}..."
    "${OUT_DIR}/${suite}"
    echo ""
done

echo "ALL ${#SUITES[@]} UNIT TEST SUITES PASSED!"
