# Collects EchoDrill (and the dictionary, if you built it) into installer\stage,
# then compiles EchoDrill.iss with Inno Setup into installer\Output\EchoDrill-Setup-<version>.exe.
#
# Before running it:
#   1. Get EchoDrill with its Qt DLLs in one folder: unzip EchoDrill-windows-x64.zip, or
#      copy your build's echodrill.exe into a folder and run windeployqt --release on it.
#      Put vc_redist.x64.exe in that folder too (windeployqt --compiler-runtime does this).
#   2. Optional: build the dictionary once with python tools/build_dict.py.
#      If it isn't found, the installer is made without the dictionary.
#   3. winget install JRSoftware.InnoSetup
#
# Read uses a Chatterbox TTS Server and the Mic window uses whisper.cpp; neither is bundled.
#
# Example:
#   .\make-installer.ps1 -EchoDrillDir F:\...\EchoDrill -Version 0.4

param(
    [Parameter(Mandatory)] [string] $EchoDrillDir,     # folder with echodrill.exe, Qt DLLs, vc_redist.x64.exe
    [string] $DictDir = "$env:LOCALAPPDATA\EchoDrill\EchoDrill\dict",
    [string] $Version = "0.4"
)
$ErrorActionPreference = "Stop"
$here = $PSScriptRoot
$stage = Join-Path $here "stage"

function Assert-Path($p, $what) { if (-not (Test-Path $p)) { throw "$what not found: $p" } }
Assert-Path "$EchoDrillDir\echodrill.exe" "EchoDrill"
Assert-Path "$EchoDrillDir\vc_redist.x64.exe" "Visual C++ runtime installer"
$haveDict = (Test-Path "$DictDir\echodrill-dict.tsv") -and (Test-Path "$DictDir\ATTRIBUTION.txt")
if (-not $haveDict) { Write-Warning "No dictionary in ${DictDir}: making the installer without it." }

if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
$null = New-Item -ItemType Directory "$stage\app", "$stage\licenses"

# EchoDrill + Qt (vc_redist is run by setup, not installed)
Copy-Item "$EchoDrillDir\*" "$stage\app" -Recurse -Exclude "vc_redist.x64.exe"
Copy-Item "$EchoDrillDir\vc_redist.x64.exe" $stage

# Licenses
Copy-Item "$here\THIRD-PARTY-NOTICES.txt" "$stage\licenses"

# Dictionary
if ($haveDict) {
    $null = New-Item -ItemType Directory "$stage\dict"
    Copy-Item "$DictDir\echodrill-dict.tsv", "$DictDir\ATTRIBUTION.txt" "$stage\dict"
    Copy-Item "$DictDir\ATTRIBUTION.txt" "$stage\licenses\dictionary-ATTRIBUTION.txt"
}

# Remove "downloaded from the internet" marks so the installed files don't warn
Get-ChildItem $stage -Recurse -File | Unblock-File

$iscc = @("$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe", "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe") |
        Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $iscc) { throw "Inno Setup not found: winget install JRSoftware.InnoSetup" }
& $iscc "/DAppVersion=$Version" (Join-Path $here "EchoDrill.iss")
if ($LASTEXITCODE -ne 0) { throw "Inno Setup failed ($LASTEXITCODE)" }
Get-Item (Join-Path $here "Output\EchoDrill-Setup-$Version.exe")
