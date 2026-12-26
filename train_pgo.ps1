param(
    [string]$InstrPreset = "windows-x64-clang-pgo-instr",
    [string]$FinalPreset = "windows-x64-clang-pgo",
    [string]$InstrBinDir = "",
    [string]$RawProfileDir = "",
    [string]$OutputProfile = "",
    [switch]$SkipInstrBuild,
    [switch]$SkipFinalBuild,
    [switch]$SkipLocalBenchmarks
)

$ErrorActionPreference = "Stop"
$RepoRoot = $PSScriptRoot

if ($InstrBinDir -eq "") {
    $InstrBinDir = Join-Path $RepoRoot "out\build\windows\x64-clang-pgo-instr\bin"
}
if ($RawProfileDir -eq "") {
    $RawProfileDir = Join-Path $RepoRoot "out\perf\clang-pgo"
}
if ($OutputProfile -eq "") {
    $OutputProfile = Join-Path $RepoRoot "out\perf\pgo.profdata"
}

function Find-LlvmProfdata {
    $cmd = Get-Command "llvm-profdata.exe" -ErrorAction SilentlyContinue
    if ($cmd) {
        return $cmd.Source
    }
    $vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path $vswhere) {
        $vsPath = & $vswhere -latest -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        if ($vsPath) {
            $candidate = Join-Path $vsPath "VC\Tools\Llvm\x64\bin\llvm-profdata.exe"
            if (Test-Path $candidate) {
                return $candidate
            }
        }
    }
    throw "llvm-profdata.exe not found in PATH or Visual Studio LLVM toolchain."
}

function Invoke-ShardTraining([string]$ShardExe, [string[]]$Arguments, [int]$TimeoutMs = 120000) {
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $ShardExe
    $psi.Arguments = ($Arguments | ForEach-Object { if ($_ -match '\s') { "`"$_`"" } else { $_ } }) -join " "
    $psi.WorkingDirectory = $RepoRoot
    $psi.UseShellExecute = $false
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true

    $proc = [System.Diagnostics.Process]::Start($psi)
    $stdoutTask = $proc.StandardOutput.ReadToEndAsync()
    $stderrTask = $proc.StandardError.ReadToEndAsync()
    $finished = $proc.WaitForExit($TimeoutMs)
    if (-not $finished) {
        try { $proc.Kill() } catch {}
        Write-Warning "Training invocation timed out: $($psi.Arguments)"
        return
    }
    $null = $stdoutTask.Result
    $null = $stderrTask.Result
}

# --- Step 1: Build instrumented binary --------------------------------------
if (-not $SkipInstrBuild) {
    Write-Host "=== [1/4] Building instrumented preset: $InstrPreset ==="
    & cmd.exe /c (Join-Path $RepoRoot "build_optimized.bat") $InstrPreset
    if ($LASTEXITCODE -ne 0) {
        throw "Instrumented build failed with exit code $LASTEXITCODE"
    }
}

$ShardExe = Join-Path $InstrBinDir "shard.exe"
if (-not (Test-Path $ShardExe)) {
    throw "Instrumented shard.exe not found at: $ShardExe"
}

$libArgs = @()
foreach ($libName in @("Mathlib", "Streams", "Collections", "Linq", "FileSystem")) {
    $dll = Join-Path $InstrBinDir ("lib{0}.dll" -f $libName)
    if (Test-Path $dll) {
        $libArgs += "-l"
        $libArgs += $dll
    }
}

# --- Step 2: Run representative training workloads --------------------------
Write-Host "=== [2/4] Collecting LLVM IR profiles in: $RawProfileDir ==="
if (Test-Path $RawProfileDir) {
    Remove-Item -Path (Join-Path $RawProfileDir "*.profraw") -Force -ErrorAction SilentlyContinue
} else {
    New-Item -ItemType Directory -Path $RawProfileDir -Force | Out-Null
}

$prevProfileEnv = $env:LLVM_PROFILE_FILE
$env:LLVM_PROFILE_FILE = Join-Path $RawProfileDir "shard-%p-%m.profraw"

try {
    # 2a. Compiler frontend, semantic analysis, and VM tests
    $semanticTests = Get-ChildItem -Path (Join-Path $RepoRoot "tests\semantic") -Filter "*.shard" -ErrorAction SilentlyContinue | Sort-Object Name
    Write-Host ("  Running {0} semantic tests..." -f $semanticTests.Count)
    foreach ($t in $semanticTests) {
        Invoke-ShardTraining $ShardExe @("--no-std", $t.FullName)
    }

    $asyncTests = Get-ChildItem -Path (Join-Path $RepoRoot "tests\async") -Filter "*.shard" -ErrorAction SilentlyContinue | Sort-Object Name
    Write-Host ("  Running {0} async tests..." -f $asyncTests.Count)
    foreach ($t in $asyncTests) {
        Invoke-ShardTraining $ShardExe @("--no-std", $t.FullName)
    }

    # 2b. Native C++ plugin libraries, FFI, and GC workloads
    $libWorkloads = @(
        "tests\libraries\alloc_churn.shard",
        "tests\libraries\delegate_invoke_cost.shard",
        "ShardScript.Framework\Linq\tests\linq_transforms.shard",
        "ShardScript.Framework\Linq\tests\linq_ordering_and_sets.shard",
        "ShardScript.Framework\Streams\tests\stream_read_path.shard"
    )
    Write-Host ("  Running {0} framework library workloads..." -f $libWorkloads.Count)
    foreach ($relPath in $libWorkloads) {
        $script = Join-Path $RepoRoot $relPath
        if (Test-Path $script) {
            Invoke-ShardTraining $ShardExe ($libArgs + @($script))
        }
    }
    $churnScript = Join-Path $RepoRoot "tests\libraries\alloc_churn.shard"
    if (Test-Path $churnScript) {
        Invoke-ShardTraining $ShardExe ($libArgs + @("--gc-stress", $churnScript))
    }

    # 2c. Optional hot VM & large-file compilation benchmarks (if present locally)
    if (-not $SkipLocalBenchmarks) {
        $benchDir = Join-Path $RepoRoot "out\bench\scripts"
        if (Test-Path $benchDir) {
            $runtimeBenches = @("fib", "while_loop", "range_sum", "calls", "strings", "alloc", "lambda")
            Write-Host ("  Running {0} local VM benchmark workloads..." -f $runtimeBenches.Count)
            foreach ($b in $runtimeBenches) {
                $script = Join-Path $benchDir ("{0}.07.shard" -f $b)
                if (Test-Path $script) {
                    Invoke-ShardTraining $ShardExe @("--no-std", $script)
                }
            }
            $bigScript = Join-Path $benchDir "compile_big.07.shard"
            if (Test-Path $bigScript) {
                Write-Host "  Running local compile_big lint workload..."
                Invoke-ShardTraining $ShardExe @("--no-std", "--lint", $bigScript)
            }
        }
    }
} finally {
    if ($null -eq $prevProfileEnv) {
        Remove-Item Env:\LLVM_PROFILE_FILE -ErrorAction SilentlyContinue
    } else {
        $env:LLVM_PROFILE_FILE = $prevProfileEnv
    }
}

# --- Step 3: Merge raw profiles into .profdata ------------------------------
$profrawFiles = Get-ChildItem -Path $RawProfileDir -Filter "*.profraw" -ErrorAction SilentlyContinue
if (-not $profrawFiles -or $profrawFiles.Count -eq 0) {
    throw "No .profraw files were generated in $RawProfileDir"
}

$outParent = Split-Path -Parent $OutputProfile
if (-not (Test-Path $outParent)) {
    New-Item -ItemType Directory -Path $outParent -Force | Out-Null
}

$llvmProfdata = Find-LlvmProfdata
$fileListPath = Join-Path $RawProfileDir "profraw_inputs.txt"
($profrawFiles | ForEach-Object { $_.FullName }) | Out-File -FilePath $fileListPath -Encoding ascii

Write-Host ("=== [3/4] Merging {0} raw profiles -> {1} ===" -f $profrawFiles.Count, $OutputProfile)
& $llvmProfdata merge -sparse "-input-files=$fileListPath" "-output=$OutputProfile"
if ($LASTEXITCODE -ne 0) {
    throw "llvm-profdata merge failed with exit code $LASTEXITCODE"
}

$profInfo = Get-Item $OutputProfile
Write-Host ("  Merged profile: {0} ({1:N0} bytes)" -f $profInfo.FullName, $profInfo.Length)

# --- Step 4: Build final PGO-optimized binary -------------------------------
if (-not $SkipFinalBuild) {
    Write-Host "=== [4/4] Building PGO-optimized preset: $FinalPreset ==="
    & cmd.exe /c (Join-Path $RepoRoot "build_optimized.bat") $FinalPreset
    if ($LASTEXITCODE -ne 0) {
        throw "Final PGO build failed with exit code $LASTEXITCODE"
    }
}

Write-Host "Done: PGO workflow completed."
