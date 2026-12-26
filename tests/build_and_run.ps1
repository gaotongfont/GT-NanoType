# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Genitop (高通字库)
#
# Full-Repository MSVC /W4 /WX Build, Zero-Malloc .obj Symbol Audit & Verification Script
param(
    [switch]$SkipRun,
    [switch]$CleanAfter
)

$ErrorActionPreference = "Stop"
$repoRoot   = Split-Path -Parent $PSScriptRoot
$outDir     = Join-Path $repoRoot "build"
$objDllDir  = Join-Path $outDir "obj_dll"
$objStatDir = Join-Path $outDir "obj_static"

New-Item -ItemType Directory -Force -Path $outDir, $objDllDir, $objStatDir | Out-Null

function Import-vcvars64 {
    if (Get-Command cl.exe -ErrorAction SilentlyContinue) {
        return
    }
    $vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
    if (-not (Test-Path -LiteralPath $vswhere)) {
        throw "Cannot find vswhere.exe."
    }
    $installPath = & $vswhere -latest -products * `
        -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 `
        -property installationPath
    $vcvars64 = Join-Path $installPath "VC\Auxiliary\Build\vcvars64.bat"
    if (-not (Test-Path -LiteralPath $vcvars64)) {
        throw "Cannot find vcvars64.bat under: $installPath"
    }
    $envFile = Join-Path ([System.IO.Path]::GetTempPath()) ("gt-nano-vcvars-" + [guid]::NewGuid().ToString("N") + ".env")
    $cmd = "`"$vcvars64`" >NUL 2>&1 && set > `"$envFile`""
    & cmd.exe /d /s /c $cmd
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $envFile)) {
        if (Test-Path -LiteralPath $envFile) { Remove-Item -LiteralPath $envFile -Force }
        throw "vcvars64.bat failed."
    }
    foreach ($line in Get-Content -LiteralPath $envFile) {
        $sep = $line.IndexOf("=")
        if ($sep -gt 0) {
            [Environment]::SetEnvironmentVariable($line.Substring(0, $sep), $line.Substring($sep + 1))
        }
    }
    Remove-Item -LiteralPath $envFile -Force
}

Import-vcvars64

$coreSources = @(
    (Join-Path $repoRoot "src\gt_nanotype_core.c"),
    (Join-Path $repoRoot "src\gt_nanotype_glyf.c"),
    (Join-Path $repoRoot "src\gt_nanotype_cff.c"),
    (Join-Path $repoRoot "src\gt_nanotype_raster.c"),
    (Join-Path $repoRoot "adapters\lvgl\lv_gt_nanotype.c")
)

$incArgs = @(
    "/I$(Join-Path $repoRoot 'include')",
    "/I$(Join-Path $repoRoot 'src')",
    "/I$(Join-Path $repoRoot 'adapters\lvgl')",
    "/I$(Join-Path $repoRoot 'benchmarks\mcu_board_harness')"
)

Write-Host "[1/5] Compiling GT-NanoType Shared Library (gt_nanotype.dll) with /W4 /WX /O2..."
$dllPath = Join-Path $outDir "gt_nanotype.dll"
$dllArgs = @("/nologo", "/utf-8", "/W4", "/WX", "/O2", "/MD", "/LD", "/DGT_NANO_BUILD_DLL") +
           $incArgs +
           @("/Fo$(Join-Path $objDllDir '')\") +
           $coreSources +
           @("/Fe$dllPath")
& cl.exe @dllArgs
if ($LASTEXITCODE -ne 0) {
    throw "DLL compilation failed with exit code $LASTEXITCODE"
}

Write-Host "[2/5] Compiling Static Core .obj & MCU Board Benchmark Harness (.obj) with /W4 /WX /O2..."
$statArgs = @("/nologo", "/utf-8", "/W4", "/WX", "/O2", "/MD", "/c") +
            $incArgs +
            @("/Fo$(Join-Path $objStatDir '')\") +
            $coreSources
& cl.exe @statArgs
if ($LASTEXITCODE -ne 0) {
    throw "Static core object compilation failed with exit code $LASTEXITCODE"
}

$benchSrc     = Join-Path $repoRoot "benchmarks\mcu_board_harness\gt_nano_mcu_bench.c"
$benchHostSrc = Join-Path $repoRoot "benchmarks\mcu_board_harness\host_self_test_bench.c"
$benchPureObj = Join-Path $objStatDir "gt_nano_mcu_bench_pure.obj"
$benchCmpObj  = Join-Path $objStatDir "gt_nano_mcu_bench_cmp.obj"

& cl.exe /nologo /utf-8 /W4 /WX /O2 /MD /c @incArgs $benchSrc "/Fo$benchPureObj"
if ($LASTEXITCODE -ne 0) { throw "gt_nano_mcu_bench.c pure compilation failed" }

& cl.exe /nologo /utf-8 /W4 /WX /O2 /MD /c /DGT_BENCH_COMPARE_LV_TINY_TTF=1 @incArgs $benchSrc "/Fo$benchCmpObj"
if ($LASTEXITCODE -ne 0) { throw "gt_nano_mcu_bench.c shootout compilation failed" }

$coreObjs = @(
    (Join-Path $objStatDir "gt_nanotype_core.obj"),
    (Join-Path $objStatDir "gt_nanotype_glyf.obj"),
    (Join-Path $objStatDir "gt_nanotype_cff.obj"),
    (Join-Path $objStatDir "gt_nanotype_raster.obj"),
    (Join-Path $objStatDir "lv_gt_nanotype.obj")
)

Write-Host "[3/5] Auditing compiled .obj symbol tables for 100% zero dynamic heap allocation..."
$auditedObjs = $coreObjs + @($benchPureObj, $benchCmpObj)
$symReport = Join-Path $outDir "obj_symbols_audit.txt"
"" | Set-Content -LiteralPath $symReport -Encoding UTF8
foreach ($objPath in $auditedObjs) {
    $objName = Split-Path -Leaf $objPath
    $dump = & dumpbin.exe /symbols $objPath
    $dump | Add-Content -LiteralPath $symReport -Encoding UTF8
    $forbidden = $dump | Select-String -Pattern "\b(malloc|calloc|realloc|free|_aligned_malloc|aligned_alloc|_alloca|alloca|HeapAlloc|VirtualAlloc)\b"
    if ($forbidden) {
        throw "ZERO-MALLOC VIOLATION in ${objName}: $($forbidden | Out-String)"
    }
}
Write-Host "  [OK] Binary .obj symbol audit across all 7 engine/adapter/harness objects: 0 heap symbols!"

Write-Host "[4/5] Linking Test Suite, MCU Benchmark Self-Test & Dual-Engine 1-Line Switch POC (/W4 /WX /O2)..."
$testExe = Join-Path $outDir "test_gt_nanotype.exe"
$testObj = Join-Path $objStatDir "test_gt_nanotype.obj"
& cl.exe /nologo /utf-8 /W4 /WX /O2 /MD @incArgs "/Fo$testObj" (Join-Path $PSScriptRoot "test_gt_nanotype.c") @coreObjs "/Fe$testExe"
if ($LASTEXITCODE -ne 0) { throw "test_gt_nanotype.exe build failed" }

$benchExe = Join-Path $outDir "gt_nano_mcu_bench_selftest.exe"
$benchHostObj = Join-Path $objStatDir "host_self_test_bench.obj"
& cl.exe /nologo /utf-8 /W4 /WX /O2 /MD /DGT_BENCH_COMPARE_LV_TINY_TTF=1 @incArgs "/Fo$benchHostObj" $benchHostSrc $benchCmpObj @coreObjs "/Fe$benchExe"
if ($LASTEXITCODE -ne 0) { throw "gt_nano_mcu_bench_selftest.exe build failed" }

$pocExe = Join-Path $outDir "demo_dual_engine_switch.exe"
$pocObj = Join-Path $objStatDir "demo_dual_engine_switch.obj"
& cl.exe /nologo /utf-8 /W4 /WX /O2 /MD @incArgs "/Fo$pocObj" (Join-Path $repoRoot "examples\dual_engine_switch_poc\demo_dual_engine_switch.c") @coreObjs "/Fe$pocExe"
if ($LASTEXITCODE -ne 0) { throw "demo_dual_engine_switch.exe build failed" }

if (-not $SkipRun) {
    Write-Host "[5/5] Executing all 3 verification suites..."
    $jsonReport = Join-Path $outDir "c_bench_report.json"
    & $testExe "--json" $jsonReport
    if ($LASTEXITCODE -ne 0) { throw "test_gt_nanotype.exe failed!" }

    & $benchExe
    if ($LASTEXITCODE -ne 0) { throw "gt_nano_mcu_bench_selftest.exe failed!" }

    & $pocExe
    if ($LASTEXITCODE -ne 0) { throw "demo_dual_engine_switch.exe failed!" }
}

if ($CleanAfter) {
    Remove-Item -Recurse -Force -LiteralPath $outDir
}
