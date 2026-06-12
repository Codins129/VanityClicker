# Builds VanityClicker.exe (the standalone app) and, if a JDK is available, vanityagent.dll
# (the JVMTI held-item reader for the weapons-only / blocks-only gates).
#
#   ./build.ps1                                     # auto-detect g++ and JDK
#   ./build.ps1 -Cxx C:/msys64/ucrt64/bin/g++.exe   # point at a specific g++
#   $env:JDK_HOME = 'C:/Program Files/Java/jdk1.8.0_201'; ./build.ps1   # point at a JDK
param(
    [string] $Cxx = $env:CXX,
    [string] $JdkHome = $env:JDK_HOME
)

$ErrorActionPreference = "Stop"
$flags = @(
    "-O2", "-s", "-std=c++17",
    "-finput-charset=UTF-8",                 # source files (with ✕ — ✓ …) are UTF-8
    "-static", "-static-libgcc", "-static-libstdc++"
)
$appSources = @("src/main.cpp", "src/ui.cpp", "src/clicker.cpp", "src/config.cpp", "src/inject.cpp")
$appInc     = @("-Isrc", "-Iinclude", "-I.")   # -I. picks up resource.h at the repo root
$appLibs    = @("-luser32", "-lgdi32", "-lgdiplus", "-lwinmm", "-lshell32", "-lole32")

function Resolve-Compiler {
    param([string] $Requested)
    if ($Requested) {
        $cmd = Get-Command $Requested -ErrorAction SilentlyContinue
        if ($cmd) { return $cmd.Source }
        if (Test-Path $Requested) { return (Resolve-Path $Requested).Path }
        throw "Requested compiler was not found: $Requested"
    }
    foreach ($name in @("g++", "x86_64-w64-mingw32-g++", "c++")) {
        $cmd = Get-Command $name -ErrorAction SilentlyContinue
        if ($cmd) { return $cmd.Source }
    }
    $candidates = @(
        "C:/msys64/ucrt64/bin/g++.exe",
        "C:/msys64/mingw64/bin/g++.exe",
        "C:/msys64/mingw64/bin/x86_64-w64-mingw32-g++.exe",
        "C:/mingw64/bin/g++.exe",
        "C:/w64devkit/bin/g++.exe",
        "C:/WinLibs/mingw64/bin/g++.exe"
    )
    foreach ($candidate in $candidates) {
        if (Test-Path $candidate) { return (Resolve-Path $candidate).Path }
    }
    foreach ($root in @("C:/Program Files/mingw-w64", "C:/Program Files/WinLibs",
                        "C:/ProgramData/chocolatey/lib/mingw", "C:/tools")) {
        if (-not (Test-Path $root)) { continue }
        $hit = Get-ChildItem -Path $root -Recurse -Filter "g++.exe" -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($hit) { return $hit.FullName }
    }
    throw "MinGW-w64 g++ not found. Add g++ to PATH, pass -Cxx C:/path/to/g++.exe, or set `$env:CXX."
}

function Resolve-Windres {
    param([string] $Compiler)
    # windres ships in the same bin dir as g++; prefer that, then PATH.
    $dir  = Split-Path $Compiler
    $leaf = Split-Path $Compiler -Leaf
    $sib  = Join-Path $dir ($leaf -replace 'g\+\+|c\+\+', 'windres')
    if ((Split-Path $sib -Leaf) -ne $leaf -and (Test-Path $sib)) { return $sib }
    foreach ($name in @("windres", "x86_64-w64-mingw32-windres")) {
        $cmd = Get-Command $name -ErrorAction SilentlyContinue
        if ($cmd) { return $cmd.Source }
    }
    $plain = Join-Path $dir "windres.exe"
    if (Test-Path $plain) { return $plain }
    throw "windres not found next to g++ ($dir) or on PATH; it is part of MinGW-w64 binutils."
}

function Resolve-Jdk {
    param([string] $Requested)
    $tries = @()
    if ($Requested) { $tries += $Requested }
    $tries += "C:/Program Files/Java/jdk1.8.0_201"
    if (Test-Path "C:/Program Files/Java") {
        Get-ChildItem "C:/Program Files/Java" -Directory -ErrorAction SilentlyContinue |
            Where-Object { Test-Path "$($_.FullName)/include/jvmti.h" } |
            ForEach-Object { $tries += $_.FullName }
    }
    foreach ($t in $tries) { if (Test-Path "$t/include/jvmti.h") { return $t } }
    return $null
}

function Test-Locked {
    param([string] $Path)
    if (-not (Test-Path $Path)) { return $false }
    try { $s = [System.IO.File]::Open($Path, 'Open', 'Write'); $s.Close(); return $false }
    catch { return $true }
}

$cxx = Resolve-Compiler $Cxx
Write-Host "Using compiler: $cxx" -ForegroundColor DarkGray
$windres = Resolve-Windres $cxx

# 1) Build the agent DLL first so it can be embedded into the exe below.
$jdk = Resolve-Jdk $JdkHome
if ($jdk -and (Test-Locked "vanityagent.dll")) {
    Write-Host "vanityagent.dll is in use (Minecraft is running) -- embedding the existing one." -ForegroundColor Yellow
    Write-Host "Close Minecraft and rebuild if you changed the agent." -ForegroundColor Yellow
} elseif ($jdk) {
    Write-Host "Building vanityagent.dll (JDK: $jdk) ..." -ForegroundColor Cyan
    $inc = @("-Iinclude", "-I$jdk/include", "-I$jdk/include/win32")
    & $cxx @($flags + @("-shared") + $inc + @("-o", "vanityagent.dll", "agent/agent.cpp", "-luser32"))
    if ($LASTEXITCODE -ne 0) { throw "vanityagent.dll build failed" }
} else {
    Write-Host "No JDK found (set `$env:JDK_HOME) -- building without an embedded agent." -ForegroundColor Yellow
    Write-Host "Weapons-only / Blocks-only / stack-split need the agent; set JDK_HOME and rebuild." -ForegroundColor Yellow
}

# 2) Compile resources. Embed vanityagent.dll into the exe when present (-DHAVE_AGENT) so the exe
#    is fully self-contained -- it extracts and injects the agent itself, no sibling DLL required.
$haveAgent = Test-Path "vanityagent.dll"
$resArgs   = @("app.rc", "--include-dir", ".")
if ($haveAgent) { $resArgs += "-DHAVE_AGENT" }
Write-Host ("Compiling resources (icon + logo{0}) ..." -f $(if ($haveAgent) { " + embedded agent" } else { "" })) -ForegroundColor Cyan
& $windres @($resArgs + @("-O", "coff", "-o", "app.res.o"))
if ($LASTEXITCODE -ne 0) { throw "resource compile (app.rc) failed" }

# 3) Build the exe (links the resources).
Write-Host "Building VanityClicker.exe ..." -ForegroundColor Cyan
& $cxx @($flags + @("-mwindows") + $appInc + @("-o", "VanityClicker.exe") + $appSources + @("app.res.o") + $appLibs)
if ($LASTEXITCODE -ne 0) { throw "VanityClicker.exe build failed" }

if ($haveAgent) {
    Write-Host "Done. VanityClicker.exe (agent embedded -- runs standalone from anywhere)" -ForegroundColor Green
} else {
    Write-Host "Done. VanityClicker.exe (no embedded agent -- gates/stack-split disabled)" -ForegroundColor Green
}
