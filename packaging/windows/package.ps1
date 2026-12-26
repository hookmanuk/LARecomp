# The version is that of the LARecomp release the code is based on, with -vr.
# Builds the Windows release: a folder and a zip with no game files in them. On first run the launcher asks for the
# player's own disc image; setup\setup.ps1 extracts it and builds the game there.
#
#   .\packaging\windows\package.ps1 -Version 1.0.4-vr -Sdk C:\LAR-RXSDK\out\install\win-amd64 -Llvm C:\clang+llvm-23.1.7-x86_64-pc-windows-msvc
#
# Needs this repository built once (the OpenXR loader beside out\build\win-amd64-release\larecomp.exe, the pinned DirectX
# shader compiler in its _deps) and the Visual Studio Build Tools for the launcher. The source in the release is what is in
# the working tree: commit first, so that what is released can be found again.
param([Parameter(Mandatory = $true)][ValidatePattern('^\d+\.\d+\.\d+(-[a-z0-9]+)?$')][string]$Version,
      [Parameter(Mandatory = $true)][string]$Sdk, [Parameter(Mandatory = $true)][string]$Llvm, [switch]$NoZip)

$ErrorActionPreference = "Stop"
$root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$name = "mcla-$Version-win64"
$dist = "$root\out\release\$name"
$downloads = "$root\out\packaging_dl"
$built = "$root\out\build\win-amd64-release"
$dxc = Get-ChildItem "$built\_deps" -File -Filter "dxc_*.zip" -ErrorAction SilentlyContinue | Select-Object -First 1
foreach ($file in "$Sdk\bin\rexglue.exe", "$Llvm\bin\clang.exe", "$built\openxr_loader.dll") {
    if (-not (Test-Path $file)) { throw "missing $file" }
}
if (-not $dxc) { throw "no dxc_*.zip in $built\_deps: configure and build the repository first" }

function Fetch([string]$file, [string]$url) {
    New-Item -ItemType Directory -Force $downloads | Out-Null
    if (-not (Test-Path "$downloads\$file")) { curl.exe -sSL --fail -o "$downloads\$file" $url; if ($LASTEXITCODE) { throw "download failed: $url" } }
    "$downloads\$file"
}
function Expand-To([string]$zip, [string]$dest) {
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    [IO.Compression.ZipFile]::ExtractToDirectory($zip, $dest)
}
# The files git knows in a work tree and the new ones it does not ignore, and the same of its submodules: no build output,
# no recompiled code, no game files.
function Copy-Source([string]$from, [string]$to) {
    $modules = @(git -C $from ls-files -s | Where-Object { $_ -match '^160000 ' } | ForEach-Object { ($_ -split "`t", 2)[1] })
    foreach ($file in (git -C $from -c core.quotepath=off ls-files -co --exclude-standard)) {
        if ($modules -contains $file -or $file.EndsWith("/") -or $file -match '^\.github/') { continue }
        # The shader compiler for other systems, and LAR-XenosRecomp's second copy of it.
        if ("$from/$file" -match 'dxc-bin[\\/](bin|lib)[\\/]((arm64|x86)[\\/]|.*(-linux|-macos|\.so|\.dylib)$)') { continue }
        if (-not (Test-Path -LiteralPath "$from\$file")) { continue }  # deleted, not committed
        $target = "$to\$file"
        [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($target)) | Out-Null
        [IO.File]::Copy("$from\$file", $target, $true)
    }
    foreach ($module in $modules) {
        if ($module -match 'LAR-XenosRecomp.*dxc-bin') { continue }
        if ("$from" -match 'LAR-XenosRecomp$' -and $module -match 'dxc-bin$') { continue }
        Copy-Source "$from\$($module.Replace('/', '\'))" "$to\$($module.Replace('/', '\'))"
    }
}

if (Test-Path $dist) { Remove-Item -Recurse -Force $dist }
New-Item -ItemType Directory -Force "$dist\setup\project", "$dist\setup\tools\llvm\bin", "$dist\setup\tools\llvm\lib", "$dist\setup\runtime",
    "$dist\setup\licenses" | Out-Null

"--- the launcher"
$vsInstaller = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer"
$vs = & "$vsInstaller\vswhere.exe" -products * -latest -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1
$launcherCmd = "$root\out\launcher.cmd"
@(
    "@set `"PATH=$vsInstaller;%PATH%`"",
    "@call `"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul || exit /b 1",
    "cd /d `"$PSScriptRoot`" || exit /b 1",
    "`"$Llvm\bin\llvm-rc.exe`" /FO `"$root\out\launcher.res`" launcher.rc || exit /b 1",
    "`"$Llvm\bin\clang++.exe`" -O2 -std=c++20 -fuse-ld=lld -municode launcher.cpp `"$root\out\launcher.res`" -o `"$dist\Midnight Club LA VR.exe`" -lole32 -lshell32 -luser32 -Wl,/subsystem:windows || exit /b 1"
) | Set-Content -Encoding Default $launcherCmd
cmd /c $launcherCmd
if ($LASTEXITCODE) { throw "the launcher did not build" }

"--- the source"
Copy-Item "$PSScriptRoot\setup.ps1", "$PSScriptRoot\extract_game.py" "$dist\setup"
Copy-Item "$PSScriptRoot\README.txt" $dist
Copy-Source $root "$dist\setup\project"
@{ version = $Version; commit = "$(git -C $root rev-parse HEAD)"; changed = [bool](git -C $root status --porcelain) } | ConvertTo-Json |
    Set-Content -Encoding Ascii "$dist\setup\source.json"

"--- the SDK and the tools"
Copy-Item -Recurse $Sdk "$dist\setup\sdk"
Remove-Item -Recurse -Force "$dist\setup\sdk\bin\logs" -ErrorAction SilentlyContinue
# The programs of LLVM the build calls; setup makes the copies that go by another name.
foreach ($exe in "clang.exe", "lld-link.exe", "llvm-ar.exe", "llvm-rc.exe", "llvm-mt.exe", "llvm-nm.exe", "clang-scan-deps.exe") {
    Copy-Item "$Llvm\bin\$exe" "$dist\setup\tools\llvm\bin"
}
Copy-Item -Recurse "$Llvm\lib\clang" "$dist\setup\tools\llvm\lib"
Expand-To (Fetch "cmake.zip" "https://github.com/Kitware/CMake/releases/download/v3.31.6/cmake-3.31.6-windows-x86_64.zip") "$dist\setup\tools"
Rename-Item "$dist\setup\tools\cmake-3.31.6-windows-x86_64" "cmake"
Remove-Item -Recurse -Force "$dist\setup\tools\cmake\doc", "$dist\setup\tools\cmake\man" -ErrorAction SilentlyContinue
Expand-To (Fetch "ninja.zip" "https://github.com/ninja-build/ninja/releases/download/v1.12.1/ninja-win.zip") "$dist\setup\tools\ninja"
Expand-To (Fetch "python.zip" "https://www.python.org/ftp/python/3.12.8/python-3.12.8-embed-amd64.zip") "$dist\setup\tools\python"
Copy-Item $dxc.FullName "$dist\setup\tools\dxc.zip"
Copy-Item "$built\openxr_loader.dll" "$dist\setup\runtime"

"--- the licences"
Copy-Item "$root\LICENSE", "$root\LICENSE-ADDITIONAL-TERMS.md", "$root\NOTICE" $dist
Copy-Item "$root\LICENSES\*" "$dist\setup\licenses"
Copy-Item -Recurse "$Sdk\licenses" "$dist\setup\licenses\LAR-RXSDK"
Copy-Item (Fetch "LLVM-LICENSE.txt" "https://raw.githubusercontent.com/llvm/llvm-project/main/llvm/LICENSE.TXT") "$dist\setup\licenses\LLVM-LICENSE.txt"
Copy-Item (Fetch "ninja-COPYING.txt" "https://raw.githubusercontent.com/ninja-build/ninja/v1.12.1/COPYING") "$dist\setup\licenses\ninja-COPYING.txt"
Copy-Item (Fetch "cmake-LICENSE.txt" "https://raw.githubusercontent.com/Kitware/CMake/v3.31.6/Copyright.txt") "$dist\setup\licenses\cmake-LICENSE.txt"
Copy-Item (Fetch "OpenXR-LICENSE.txt" "https://raw.githubusercontent.com/KhronosGroup/OpenXR-SDK-Source/release-1.1.63/LICENSE") "$dist\setup\licenses\OpenXR-LICENSE.txt"
Copy-Item (Fetch "dxc-LICENSE.txt" "https://raw.githubusercontent.com/microsoft/DirectXShaderCompiler/main/LICENSE.TXT") "$dist\setup\licenses\dxc-LICENSE.txt"

# Nothing of the game, and nothing of this PC, in the release.
$bad = Get-ChildItem -Recurse $dist -File | Where-Object {
    $_.Extension -in ".xex", ".iso", ".rpf", ".bik", ".pack" -or ($_.Name -in "larecomp.toml", "machine.json", "mc4.sav" -and $_.FullName -notlike "*\setup\project\src\*\testdata\*") -or
    $_.FullName -match '\\setup\\project\\(generated|out)\\' }
if ($bad) { throw "files that must not be in the release: $($bad.FullName -join ', ')" }
$size = (Get-ChildItem -Recurse $dist -File | Measure-Object Length -Sum).Sum
"release: $dist ($([math]::Round($size / 1MB)) MB)"
if (-not $NoZip) {
    $zip = "$root\out\release\$name.zip"
    if (Test-Path $zip) { Remove-Item $zip }
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    [IO.Compression.ZipFile]::CreateFromDirectory($dist, $zip, [IO.Compression.CompressionLevel]::Optimal, $true)
    "zip: $zip ($([math]::Round((Get-Item $zip).Length / 1MB)) MB)"
}
