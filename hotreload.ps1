param(
    [switch]$NoBuild,
    [switch]$UnloadOnly,
    [string]$Config = "Release"
)

$ErrorActionPreference = "Stop"

$RepoRoot   = $PSScriptRoot
$SlnPath    = Join-Path $RepoRoot "ReadyOrNot.sln"
$MsBuild    = "D:\Program Files\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\MSBuild.exe"
$OutDir     = Join-Path $RepoRoot "x64\$Config"
$OutDll     = Join-Path $OutDir "ReadyOrNot.dll"
$HotloadDir = Join-Path $OutDir "hotload"
$ProcName   = "ReadyOrNotSteam-Win64-Shipping"
$UnloadEvt  = "Local\ReadyOrNot_Enhanced_Unload"

function Get-LoadedRonModules {
    param([int]$ProcessId)
    $found = @()
    try {
        $p = Get-Process -Id $ProcessId -ErrorAction Stop
        $repoPrefix = (Join-Path $RepoRoot "x64\").ToLowerInvariant()
        foreach ($m in $p.Modules) {
            if (-not $m.FileName) { continue }
            $fn = $m.FileName.ToLowerInvariant()
            if ($fn -eq "c:\temp\ron_build\readyornot.dll" -or
                ($fn.StartsWith($repoPrefix) -and ($m.ModuleName -like "ReadyOrNot*.dll"))) {
                $found += $m.FileName
            }
        }
    } catch {
        # Process may have exited or denied module enumeration
    }
    return $found
}

function Cleanup-OldShadowDlls {
    if (-not (Test-Path $HotloadDir)) { return }
    Get-ChildItem -Path $HotloadDir -Filter "ReadyOrNot_*.dll" -ErrorAction SilentlyContinue | ForEach-Object {
        try {
            Remove-Item -LiteralPath $_.FullName -Force -ErrorAction Stop
        } catch {
            # Still locked by a running process; skip silently
        }
    }
}

$gameProc = Get-Process -Name $ProcName -ErrorAction SilentlyContinue | Select-Object -First 1

if ($gameProc) {
    $loaded = Get-LoadedRonModules -ProcessId $gameProc.Id
    if ($loaded.Count -gt 0) {
        Write-Host "[HotReload] Found loaded module(s) in PID $($gameProc.Id):" -ForegroundColor Cyan
        $loaded | ForEach-Object { Write-Host "  $_" }

        $signaled = $false
        try {
            $evt = [System.Threading.EventWaitHandle]::OpenExisting($UnloadEvt)
            [void]$evt.Set()
            $evt.Dispose()
            $signaled = $true
            Write-Host "[HotReload] Signaled unload event: $UnloadEvt" -ForegroundColor Cyan
        } catch [System.Threading.WaitHandleCannotBeOpenedException] {
            Write-Host "[HotReload] Unload event not found (likely an older pinned DLL build). Please restart the game once to enable hot-reload." -ForegroundColor Yellow
        }

        if ($signaled) {
            $deadline = (Get-Date).AddSeconds(6)
            do {
                Start-Sleep -Milliseconds 150
                $stillLoaded = Get-LoadedRonModules -ProcessId $gameProc.Id
            } while ($stillLoaded.Count -gt 0 -and (Get-Date) -lt $deadline)

            if ($stillLoaded.Count -gt 0) {
                Write-Host "[HotReload] WARNING: Module still loaded after 6s (may have stayed pinned for safety):" -ForegroundColor Yellow
                $stillLoaded | ForEach-Object { Write-Host "  $_" }
                exit 1
            } else {
                Write-Host "[HotReload] Old module unloaded cleanly; DLL file lock released." -ForegroundColor Green
            }
        } elseif ($UnloadOnly) {
            exit 1
        }
    } else {
        Write-Host "[HotReload] No ReadyOrNot module currently loaded in PID $($gameProc.Id)." -ForegroundColor Gray
    }

    Cleanup-OldShadowDlls
} elseif ($UnloadOnly) {
    Write-Host "[HotReload] Game process ($ProcName) is not running." -ForegroundColor Gray
    exit 0
}

if ($UnloadOnly) {
    exit 0
}

if (-not $NoBuild) {
    if (-not (Test-Path $MsBuild)) {
        Write-Host "[HotReload] ERROR: MSBuild not found at $MsBuild" -ForegroundColor Red
        exit 1
    }
    Write-Host "[HotReload] Building $Config|x64..." -ForegroundColor Cyan
    & $MsBuild $SlnPath -p:Configuration=$Config -p:Platform=x64 -m -nologo -v:m
    if ($LASTEXITCODE -ne 0) {
        Write-Host "[HotReload] Build failed with exit code $LASTEXITCODE" -ForegroundColor Red
        exit $LASTEXITCODE
    }
    Write-Host "[HotReload] Build succeeded: $OutDll" -ForegroundColor Green
}

if (-not (Test-Path $OutDll)) {
    Write-Host "[HotReload] ERROR: Output DLL not found: $OutDll" -ForegroundColor Red
    exit 1
}

$gameProc = Get-Process -Name $ProcName -ErrorAction SilentlyContinue | Select-Object -First 1
if ($gameProc) {
    $remaining = Get-LoadedRonModules -ProcessId $gameProc.Id
    if ($remaining.Count -gt 0) {
        Write-Host "[HotReload] WARNING: A previous module is still loaded in PID $($gameProc.Id):" -ForegroundColor Yellow
        $remaining | ForEach-Object { Write-Host "  $_" }
        Write-Host "[HotReload] Unload it (or restart the game once if it was an older pinned build) before injecting." -ForegroundColor Yellow
        exit 1
    }
    Write-Host "[HotReload] READY: Fresh DLL built and unlocked at: $OutDll" -ForegroundColor Green
    Write-Host "[HotReload] Click Inject in Extreme Injector v3.exe (no game restart needed)." -ForegroundColor Cyan
} else {
    Cleanup-OldShadowDlls
    Write-Host "[HotReload] Game is not running. Built DLL is ready at: $OutDll" -ForegroundColor Green
}
exit 0
