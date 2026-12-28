# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Genitop (高通字库)
#
# Full-Repository MSVC /W4 /WX Build, Zero-Malloc/Zero-Float/Zero-BSS .obj Audit & Verification Script
param(
    [switch]$SkipRun,
    [switch]$CleanAfter
)

$ErrorActionPreference = "Stop"
$repoRoot   = Split-Path -Parent $PSScriptRoot
$outDir     = Join-Path $repoRoot "build"
$objDllDir  = Join-Path $outDir "obj_dll"
$objStatDir = Join-Path $outDir "obj_static"
$objTtfDir  = Join-Path $outDir "obj_ttf_only"
$objOtfDir  = Join-Path $outDir "obj_otf_only"
$objXipDual = Join-Path $outDir "obj_xip_dual"
$objXipTtf  = Join-Path $outDir "obj_xip_ttf"

New-Item -ItemType Directory -Force -Path $outDir, $objDllDir, $objStatDir, $objTtfDir, $objOtfDir, $objXipDual, $objXipTtf | Out-Null

function Import-vcvars64 {
    if (Get-Command cl.exe -ErrorAction SilentlyContinue) {
        return
    }
    $vcvars = $null
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path $vswhere) {
        $vsInstalls = & $vswhere -all -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2>$null
        foreach ($inst in $vsInstalls) {
            $cand = Join-Path $inst "VC\Auxiliary\Build\vcvars64.bat"
            if (Test-Path $cand) {
                $vcvars = $cand
                break
            }
        }
    }
    if (-not $vcvars) {
        $candidates = @(
            "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat",
            "C:\Program Files\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat",
            "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat",
            "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat",
            "C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat",
            "C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat",
            "C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
        )
        $vcvars = $candidates | Where-Object { Test-Path $_ } | Select-Object -First 1
    }
    if (-not $vcvars) {
        throw "Cannot locate vcvars64.bat; install Visual Studio C++ BuildTools."
    }
    $envLines = cmd.exe /c "`"$vcvars`" >nul && set"
    foreach ($line in $envLines) {
        if ($line -match "^([^=]+)=(.*)$") {
            [System.Environment]::SetEnvironmentVariable($Matches[1], $Matches[2], "Process")
        }
    }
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

function Assert-ZeroHeapFloatBssObjs([string]$dirPath, [string]$auditOutPath) {
    $engineObjs = @(
        "gt_nanotype_core.obj",
        "gt_nanotype_glyf.obj",
        "gt_nanotype_cff.obj",
        "gt_nanotype_raster.obj",
        "lv_gt_nanotype.obj"
    )
    "" | Set-Content -LiteralPath $auditOutPath -Encoding UTF8
    foreach ($objName in $engineObjs) {
        $objPath = Join-Path $dirPath $objName
        $dump = & dumpbin.exe /symbols /headers $objPath
        $dump | Add-Content -LiteralPath $auditOutPath -Encoding UTF8
        $forbiddenHeap = $dump | Select-String -Pattern "\b(malloc|calloc|realloc|free|_aligned_malloc|aligned_alloc|_alloca|alloca|HeapAlloc|VirtualAlloc)\b"
        if ($forbiddenHeap) {
            throw "ZERO-MALLOC VIOLATION in ${objName}: $($forbiddenHeap | Out-String)"
        }
        $forbiddenFloat = $dump | Select-String -Pattern "\b(_fltused|__imp__fltused)\b"
        if ($forbiddenFloat) {
            throw "ZERO-FLOAT VIOLATION in ${objName}: $($forbiddenFloat | Out-String)"
        }
        $bssSec = $dump | Select-String -Pattern "SECTION HEADER.*(\.bss)"
        if ($bssSec) {
            throw "ZERO-BSS VIOLATION in ${objName}: $($bssSec | Out-String)"
        }
    }
}

Write-Host "[1/6] Compiling GT-NanoType Shared Library (gt_nanotype.dll) with /W4 /WX /O2..."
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

Write-Host "[2/6] Compiling Static Core .obj & MCU Board Benchmark Harness (.obj) with /W4 /WX /O2..."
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

Write-Host "[3/6] Auditing compiled .obj symbol & section tables (0 heap / 0 float / 0 .bss)..."
Assert-ZeroHeapFloatBssObjs $objStatDir (Join-Path $outDir "obj_symbols_audit.txt")
foreach ($objPath in @($benchPureObj, $benchCmpObj)) {
    $objName = Split-Path -Leaf $objPath
    $dump = & dumpbin.exe /symbols $objPath
    $forbidden = $dump | Select-String -Pattern "\b(malloc|calloc|realloc|free|_aligned_malloc|aligned_alloc|_alloca|alloca|HeapAlloc|VirtualAlloc)\b"
    if ($forbidden) {
        throw "ZERO-MALLOC VIOLATION in ${objName}: $($forbidden | Out-String)"
    }
}
Write-Host "  [OK] Binary .obj symbol audit: 0 heap, 0 float (_fltused), 0 .bss!"

Write-Host "[4/6] Linking Test Suite, MCU Benchmark Self-Test & Dual-Engine 1-Line Switch POC (/W4 /WX /O2)..."
$testSrc = Join-Path $PSScriptRoot "test_gt_nanotype.c"
$testExe = Join-Path $outDir "test_gt_nanotype.exe"
$testObj = Join-Path $objStatDir "test_gt_nanotype.obj"
& cl.exe /nologo /utf-8 /W4 /WX /O2 /MD @incArgs "/Fo$testObj" $testSrc @coreObjs "/Fe$testExe"
if ($LASTEXITCODE -ne 0) { throw "test_gt_nanotype.exe build failed" }

$benchExe = Join-Path $outDir "gt_nano_mcu_bench_selftest.exe"
$benchHostObj = Join-Path $objStatDir "host_self_test_bench.obj"
& cl.exe /nologo /utf-8 /W4 /WX /O2 /MD /DGT_BENCH_COMPARE_LV_TINY_TTF=1 @incArgs "/Fo$benchHostObj" $benchHostSrc $benchCmpObj @coreObjs "/Fe$benchExe"
if ($LASTEXITCODE -ne 0) { throw "gt_nano_mcu_bench_selftest.exe build failed" }

$pocExe = Join-Path $outDir "demo_dual_engine_switch.exe"
$pocObj = Join-Path $objStatDir "demo_dual_engine_switch.obj"
& cl.exe /nologo /utf-8 /W4 /WX /O2 /MD @incArgs "/Fo$pocObj" (Join-Path $repoRoot "examples\dual_engine_switch_poc\demo_dual_engine_switch.c") @coreObjs "/Fe$pocExe"
if ($LASTEXITCODE -ne 0) { throw "demo_dual_engine_switch.exe build failed" }

Write-Host "[5/6] Compiling Modular Cropping & XIP Profiles (-DGT_NANO_DISABLE_CFF / GLYF / -DGT_NANO_XIP_ONLY)..."
$exeTtfPath = Join-Path $outDir "test_gt_nanotype_ttf_only.exe"
$exeTtfArgs = @("/nologo", "/utf-8", "/W4", "/WX", "/O2", "/MD", "/DGT_NANO_DISABLE_CFF") +
              $incArgs + @("/Fo$(Join-Path $objTtfDir '')\") + $coreSources + @($testSrc, "/Fe$exeTtfPath")
& cl.exe @exeTtfArgs
if ($LASTEXITCODE -ne 0) { throw "TTF-only (-DGT_NANO_DISABLE_CFF) compilation failed" }
Assert-ZeroHeapFloatBssObjs $objTtfDir (Join-Path $outDir "obj_symbols_audit_ttf_only.txt")

$exeOtfPath = Join-Path $outDir "test_gt_nanotype_otf_only.exe"
$exeOtfArgs = @("/nologo", "/utf-8", "/W4", "/WX", "/O2", "/MD", "/DGT_NANO_DISABLE_GLYF") +
              $incArgs + @("/Fo$(Join-Path $objOtfDir '')\") + $coreSources + @($testSrc, "/Fe$exeOtfPath")
& cl.exe @exeOtfArgs
if ($LASTEXITCODE -ne 0) { throw "OTF-only (-DGT_NANO_DISABLE_GLYF) compilation failed" }
Assert-ZeroHeapFloatBssObjs $objOtfDir (Join-Path $outDir "obj_symbols_audit_otf_only.txt")

$exeXipDualPath = Join-Path $outDir "test_gt_nanotype_xip_dual.exe"
$exeXipDualArgs = @("/nologo", "/utf-8", "/W4", "/WX", "/O2", "/MD", "/DGT_NANO_XIP_ONLY") +
                  $incArgs + @("/Fo$(Join-Path $objXipDual '')\") + $coreSources + @($testSrc, "/Fe$exeXipDualPath")
& cl.exe @exeXipDualArgs
if ($LASTEXITCODE -ne 0) { throw "XIP-only Dual (-DGT_NANO_XIP_ONLY) compilation failed" }
Assert-ZeroHeapFloatBssObjs $objXipDual (Join-Path $outDir "obj_symbols_audit_xip_dual.txt")

$exeXipTtfPath = Join-Path $outDir "test_gt_nanotype_xip_ttf.exe"
$exeXipTtfArgs = @("/nologo", "/utf-8", "/W4", "/WX", "/O2", "/MD", "/DGT_NANO_DISABLE_CFF", "/DGT_NANO_XIP_ONLY") +
                 $incArgs + @("/Fo$(Join-Path $objXipTtf '')\") + $coreSources + @($testSrc, "/Fe$exeXipTtfPath")
& cl.exe @exeXipTtfArgs
if ($LASTEXITCODE -ne 0) { throw "XIP Pure-TTF (-DGT_NANO_DISABLE_CFF -DGT_NANO_XIP_ONLY) compilation failed" }
Assert-ZeroHeapFloatBssObjs $objXipTtf (Join-Path $outDir "obj_symbols_audit_xip_ttf.txt")
Write-Host "  [OK] All 5 build profiles compiled with 0 warnings, 0 heap, 0 float, 0 .bss!"

if (-not $SkipRun) {
    Write-Host "[6/6] Executing all 7 verification suites..."
    & $testExe "--json" (Join-Path $outDir "c_bench_report.json")
    if ($LASTEXITCODE -ne 0) { throw "test_gt_nanotype.exe failed!" }

    & $exeTtfPath "--json" (Join-Path $outDir "c_bench_report_ttf_only.json")
    if ($LASTEXITCODE -ne 0) { throw "test_gt_nanotype_ttf_only.exe failed!" }

    & $exeOtfPath "--json" (Join-Path $outDir "c_bench_report_otf_only.json")
    if ($LASTEXITCODE -ne 0) { throw "test_gt_nanotype_otf_only.exe failed!" }

    & $exeXipDualPath "--json" (Join-Path $outDir "c_bench_report_xip_dual.json")
    if ($LASTEXITCODE -ne 0) { throw "test_gt_nanotype_xip_dual.exe failed!" }

    & $exeXipTtfPath "--json" (Join-Path $outDir "c_bench_report_xip_ttf.json")
    if ($LASTEXITCODE -ne 0) { throw "test_gt_nanotype_xip_ttf.exe failed!" }

    & $benchExe
    if ($LASTEXITCODE -ne 0) { throw "gt_nano_mcu_bench_selftest.exe failed!" }

    & $pocExe
    if ($LASTEXITCODE -ne 0) { throw "demo_dual_engine_switch.exe failed!" }
}

if ($CleanAfter) {
    Remove-Item -Recurse -Force -LiteralPath $outDir
}
