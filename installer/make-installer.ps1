# Collects EchoDrill, the dictionary, Piper and the LJSpeech voice into installer\stage,
# then compiles EchoDrill.iss with Inno Setup into installer\Output\EchoDrill-Setup-<version>.exe.
#
# Before running it:
#   1. Download EchoDrill-windows-x64.zip from the GitHub release and unzip it.
#   2. Build the dictionary once: python tools/build_dict.py
#   3. Download Piper for Windows (piper_windows_amd64.zip from
#      https://github.com/rhasspy/piper/releases/tag/2023.11.14-2) and unzip it.
#   4. Download en_US-ljspeech-medium.onnx, .onnx.json and MODEL_CARD from
#      https://huggingface.co/rhasspy/piper-voices/tree/v1.0.0/en/en_US/ljspeech/medium
#   5. Put the license texts of Piper (MIT), espeak-ng (GPLv3) and ONNX Runtime (MIT)
#      in one folder as piper-LICENSE.txt, espeak-ng-COPYING.txt, onnxruntime-LICENSE.txt.
#   6. winget install JRSoftware.InnoSetup
#
# Example:
#   .\make-installer.ps1 -EchoDrillDir F:\...\release-v0.3\EchoDrill -PiperDir F:\...\piper `
#                        -VoiceDir F:\...\voices -PiperLicenseDir F:\...\licenses -Version 0.3

param(
    [Parameter(Mandatory)] [string] $EchoDrillDir,     # unzipped EchoDrill-windows-x64\EchoDrill
    [Parameter(Mandatory)] [string] $PiperDir,         # folder with piper.exe and espeak-ng-data
    [Parameter(Mandatory)] [string] $VoiceDir,         # en_US-ljspeech-medium.onnx(.json) + MODEL_CARD
    [Parameter(Mandatory)] [string] $PiperLicenseDir,  # piper / espeak-ng / onnxruntime licenses
    [string] $DictDir = "$env:LOCALAPPDATA\EchoDrill\EchoDrill\dict",
    [string] $Version = "0.3"
)
$ErrorActionPreference = "Stop"
$here = $PSScriptRoot
$stage = Join-Path $here "stage"

function Assert-Path($p, $what) { if (-not (Test-Path $p)) { throw "$what not found: $p" } }
Assert-Path "$EchoDrillDir\echodrill.exe" "EchoDrill"
Assert-Path "$EchoDrillDir\vc_redist.x64.exe" "Visual C++ runtime installer"
Assert-Path "$DictDir\echodrill-dict.tsv" "Dictionary (run tools/build_dict.py)"
Assert-Path "$DictDir\ATTRIBUTION.txt" "Dictionary attribution"
Assert-Path "$PiperDir\piper.exe" "Piper"
Assert-Path "$PiperDir\espeak-ng-data" "Piper espeak-ng-data"
Assert-Path "$VoiceDir\en_US-ljspeech-medium.onnx" "LJSpeech voice"
Assert-Path "$VoiceDir\en_US-ljspeech-medium.onnx.json" "LJSpeech voice config"
Assert-Path "$VoiceDir\MODEL_CARD" "LJSpeech model card"
foreach ($l in "piper-LICENSE.txt", "espeak-ng-COPYING.txt", "onnxruntime-LICENSE.txt") {
    Assert-Path "$PiperLicenseDir\$l" "License"
}

if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
$null = New-Item -ItemType Directory "$stage\app", "$stage\dict", "$stage\piper", "$stage\voices\ljspeech", "$stage\licenses"

# EchoDrill + Qt (vc_redist is run by setup, not installed)
Copy-Item "$EchoDrillDir\*" "$stage\app" -Recurse -Exclude "vc_redist.x64.exe"
Copy-Item "$EchoDrillDir\vc_redist.x64.exe" $stage

# Dictionary
Copy-Item "$DictDir\echodrill-dict.tsv", "$DictDir\ATTRIBUTION.txt" "$stage\dict"

# Piper + LJSpeech voice
Copy-Item "$PiperDir\*" "$stage\piper" -Recurse
Copy-Item "$VoiceDir\en_US-ljspeech-medium.onnx", "$VoiceDir\en_US-ljspeech-medium.onnx.json" "$stage\voices\ljspeech"

# Licenses
Copy-Item "$here\THIRD-PARTY-NOTICES.txt" "$stage\licenses"
Copy-Item "$DictDir\ATTRIBUTION.txt" "$stage\licenses\dictionary-ATTRIBUTION.txt"
Copy-Item "$PiperLicenseDir\piper-LICENSE.txt", "$PiperLicenseDir\espeak-ng-COPYING.txt", "$PiperLicenseDir\onnxruntime-LICENSE.txt" "$stage\licenses"
Copy-Item "$VoiceDir\MODEL_CARD" "$stage\licenses\voice-ljspeech-MODEL_CARD.txt"

# Remove "downloaded from the internet" marks so the installed files don't warn
Get-ChildItem $stage -Recurse -File | Unblock-File

$iscc = @("$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe", "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe") |
        Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $iscc) { throw "Inno Setup not found: winget install JRSoftware.InnoSetup" }
& $iscc "/DAppVersion=$Version" (Join-Path $here "EchoDrill.iss")
if ($LASTEXITCODE -ne 0) { throw "Inno Setup failed ($LASTEXITCODE)" }
Get-Item (Join-Path $here "Output\EchoDrill-Setup-$Version.exe")
