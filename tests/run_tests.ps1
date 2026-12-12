param(
    [switch]$Coverage
)

$ErrorActionPreference = "Stop"

$repoRoot = Split-Path -Parent $PSScriptRoot
$outDir = Join-Path $repoRoot "tests_bin"
New-Item -ItemType Directory -Force -Path $outDir | Out-Null

$suites = @(
    @{ Name = "test_ds";          Source = "tests/test_ds.cpp";          Libs = @() },
    @{ Name = "test_concurrency"; Source = "tests/test_concurrency.cpp"; Libs = @() },
    @{ Name = "test_tokenizer";   Source = "tests/test_tokenizer.cpp";   Libs = @() },
    @{ Name = "test_index";       Source = "tests/test_index.cpp";       Libs = @() },
    @{ Name = "test_bm25";        Source = "tests/test_bm25.cpp";        Libs = @() },
    @{ Name = "test_ollama";      Source = "tests/test_ollama.cpp";      Libs = @("-lws2_32", "-lbcrypt") }
)

$baseFlags = @("-std=c++20", "-Wall", "-Wextra", "-D_WIN32_WINNT=0x0A00", "-pthread")
if ($Coverage) {
    $baseFlags += @("-O0", "--coverage")
} else {
    $baseFlags += @("-O2")
}

Push-Location $repoRoot
try {
    $failedSuites = @()
    foreach ($suite in $suites) {
        $exePath = Join-Path $outDir ($suite.Name + ".exe")
        Write-Host ">>> Building $($suite.Name)..." -ForegroundColor Cyan
        $args = $baseFlags + @($suite.Source, "-o", $exePath) + $suite.Libs
        & g++ @args
        if ($LASTEXITCODE -ne 0) {
            throw "Compilation failed for $($suite.Name)"
        }

        Write-Host ">>> Running $($suite.Name)..." -ForegroundColor Cyan
        & $exePath
        if ($LASTEXITCODE -ne 0) {
            $failedSuites += $suite.Name
        }
        Write-Host ""
    }

    if ($failedSuites.Count -gt 0) {
        Write-Host "FAILED SUITES: $($failedSuites -join ', ')" -ForegroundColor Red
        exit 1
    }

    Write-Host "ALL $($suites.Count) UNIT TEST SUITES PASSED!" -ForegroundColor Green
} finally {
    Pop-Location
}
