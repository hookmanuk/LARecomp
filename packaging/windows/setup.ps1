# First run of the Midnight Club LA VR release: from your own disc image to bin\larecomp.exe, built on this PC.
#
# The launcher (Midnight Club LA VR.exe) runs this with the disc image you pick. Nothing of the game ships in the release:
# the files are extracted from your image, the game's code is recompiled from your own default.xex here, and the result
# stays on this PC.
#
#   setup\setup.ps1 -Iso C:\path\to\your.iso
#
# Each step is skipped when its result is already there, so after a failure the same run continues.
param([Parameter(Mandatory = $true)][string]$Iso, [switch]$Unattended)

$ErrorActionPreference = "Stop"
$setup = $PSScriptRoot
$root = Split-Path $setup -Parent
$project = "$setup\project"
$sdk = "$setup\sdk"
$tools = "$setup\tools"
$bin = "$root\bin"
$game = "$root\game"
$logs = "$setup\logs"
$build = "$project\out\build\win-amd64-release"
New-Item -ItemType Directory -Force $logs | Out-Null
try { $Host.UI.RawUI.WindowTitle = "Midnight Club LA VR - first-run setup" } catch {}

function Step([string]$text) { Write-Host ""; Write-Host "==> $text" -ForegroundColor Cyan }
function Fail([string]$text) {
    Write-Host ""
    Write-Host "FAILED: $text" -ForegroundColor Red
    Write-Host "Logs: $logs"
    if (-not $Unattended) { Read-Host "Press Enter to close" }
    exit 1
}
# Run a command with its output in a log; on failure show the end of the log.
function Logged([string]$name, [scriptblock]$command) {
    $log = "$logs\$name.log"
    # Windows PowerShell 5.1 turns a program's redirected stderr into errors; the exit code is what counts.
    $ErrorActionPreference = "Continue"
    & $command 2>&1 | ForEach-Object {
        "$_"
        # Ninja's and the shader build's progress, in the window's title bar line.
        if ("$_" -match '^\[(\d+)/(\d+)\]' -and [int]$Matches[2] -gt 0) {
            Write-Progress -Activity $name -Status "$($Matches[1]) of $($Matches[2])" -PercentComplete (100 * [int]$Matches[1] / [int]$Matches[2])
        }
    } > $log
    $code = $LASTEXITCODE
    Write-Progress -Activity $name -Completed
    if ($code -ne 0) {
        Get-Content $log -Tail 25 | ForEach-Object { Write-Host $_ }
        Fail "$name (full log: $log)"
    }
}

Write-Host "Midnight Club: Los Angeles VR - building the game on this PC from your own disc image."
Write-Host "This takes 10 to 40 minutes the first time and needs about 20 GB of free disk space."
if ($root.Length -gt 90) { Fail "this folder's path is too long for the build ($root). Move the folder somewhere shorter, such as C:\Games, and start again" }
$drive = Get-PSDrive -Name $root.Substring(0, 1) -ErrorAction SilentlyContinue
if ($drive -and -not (Test-Path "$bin\larecomp.exe") -and -not (Test-Path "$game\default.xex") -and $drive.Free -lt 18GB) {
    Fail "about 20 GB of free space is needed on drive $($drive.Name):, and it has $([math]::Round($drive.Free / 1GB)) GB"
}

# ---------------------------------------------------------------------------------------------------
Step "1/6 Microsoft C++ Build Tools (the compiler's Windows headers and libraries)"
# Clang, CMake, Ninja and Python come with the release; Microsoft's Build Tools may not be passed on, so they are installed
# from Microsoft (free, several GB, asks for administrator rights once).
$vsInstaller = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer"
function FindVcvars {
    if (-not (Test-Path "$vsInstaller\vswhere.exe")) { return $null }
    $path = & "$vsInstaller\vswhere.exe" -products * -latest -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath |
        Select-Object -First 1
    if ($path -and (Test-Path "$path\VC\Auxiliary\Build\vcvars64.bat")) { return "$path\VC\Auxiliary\Build\vcvars64.bat" }
    return $null
}
$vcvars = FindVcvars
if (-not $vcvars) {
    if (-not (Get-Command winget -ErrorAction SilentlyContinue)) {
        Fail "the Visual Studio 2022 Build Tools (C++ workload) are missing and winget is not available. Install them from https://visualstudio.microsoft.com/visual-cpp-build-tools/ (workload 'Desktop development with C++'), then start the game again"
    }
    Write-Host "Installing the Visual Studio 2022 Build Tools with the C++ workload from Microsoft (several GB; Windows asks for administrator rights)."
    Logged "install-build-tools" {
        winget install --id Microsoft.VisualStudio.2022.BuildTools -e --accept-source-agreements --accept-package-agreements `
            --override "--passive --wait --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"
    }
    $vcvars = FindVcvars
    if (-not $vcvars) { Fail "the Build Tools were installed but vcvars64.bat was not found; restart the PC and start the game again" }
}
"Build Tools: $vcvars"
# The release ships one copy of each LLVM program; the build also calls them by these names.
foreach ($copy in @("clang", "clang++"), @("llvm-ar", "llvm-ranlib"), @("llvm-ar", "llvm-lib"), @("llvm-ar", "llvm-dlltool")) {
    if (-not (Test-Path "$tools\llvm\bin\$($copy[1]).exe")) { Copy-Item "$tools\llvm\bin\$($copy[0]).exe" "$tools\llvm\bin\$($copy[1]).exe" }
}

# ---------------------------------------------------------------------------------------------------
Step "2/6 your game: extract from the disc image"
if (-not (Test-Path "$setup\extracted")) {
    if (-not (Test-Path -LiteralPath $Iso)) { Fail "no such file: $Iso" }
    "from $Iso"
    Logged "extract" { & "$tools\python\python.exe" "$setup\extract_game.py" $Iso $game }
    if (-not (Test-Path "$game\default.xex")) { Fail "game\default.xex is missing after extraction: is this the Complete Edition disc image (title 545407F8)?" }
    Set-Content "$setup\extracted" "from $Iso"
} else {
    "already extracted: $game"
}
# The project is made for this one executable (USA/Europe Complete Edition).
$known = "c386f4001fa569e6ad4b982f441f67412f00b3f47c166134555cd4b59854a432"
if ((Get-FileHash "$game\default.xex" -Algorithm SHA256).Hash -ne $known) {
    Remove-Item "$setup\extracted" -ErrorAction SilentlyContinue
    Fail "this disc image is another version of the game. It must be the unmodified Midnight Club: Los Angeles Complete Edition, Xbox 360, USA/Europe"
}
New-Item -ItemType Directory -Force "$build\assets" | Out-Null
Copy-Item "$game\default.xex" "$build\assets" -Force  # where the recompiler reads it

# ---------------------------------------------------------------------------------------------------
Step "3/6 recompile the game's code from your default.xex"
if (-not (Test-Path "$setup\recompiled")) {
    Push-Location $project
    try { Logged "codegen" { & "$sdk\bin\rexglue.exe" codegen larecomp_manifest.toml } } finally { Pop-Location }
    Set-Content "$setup\recompiled" "done"
} else {
    "already recompiled"
}

# ---------------------------------------------------------------------------------------------------
Step "4/6 build (the long step)"
$source = Get-Content "$setup\source.json" -Raw | ConvertFrom-Json
function Slashes([string]$path) { $path.Replace("\", "/") }
$options = @(
    "-DCMAKE_PREFIX_PATH=$(Slashes $sdk)", "-DCMAKE_C_COMPILER=$(Slashes "$tools\llvm\bin\clang.exe")",
    "-DCMAKE_CXX_COMPILER=$(Slashes "$tools\llvm\bin\clang++.exe")", "-DCMAKE_MAKE_PROGRAM=$(Slashes "$tools\ninja\ninja.exe")",
    "-DPython3_EXECUTABLE=$(Slashes "$tools\python\python.exe")",
    "-DLARECOMP_DXC_HOST_ARCHIVE=$(Slashes "$tools\dxc.zip")",
    # The upscalers' libraries draw one eye's picture and are not used in VR: not downloaded.
    "-DLARECOMP_FFX_FETCH=OFF", "-DLARECOMP_DLSS_FETCH=OFF", "-DLARECOMP_XESS_FETCH=OFF",
    "-DLARECOMP_RELEASE_VERSION=$($source.version)", "-DLARECOMP_BUILD_COMMIT=$($source.commit)"
) | ForEach-Object { "`"$_`"" }
$buildCmd = "$logs\build.cmd"
@(
    "@set `"PATH=$vsInstaller;%PATH%`"",
    "@call `"$vcvars`" >nul || exit /b 1",
    "@set `"PATH=$tools\llvm\bin;$tools\cmake\bin;$tools\ninja;%PATH%`"",
    "cd /d `"$project`" || exit /b 1",
    "if not exist `"$build\build.ninja`" cmake --preset win-amd64-release $($options -join ' ') || exit /b 1",
    "cmake --build `"$build`" --target larecomp || exit /b 1"
) | Set-Content -Encoding Default $buildCmd
Write-Host "Compiling (details in $logs\build.log)..."
Logged "build" { cmd /c $buildCmd }
if (-not (Test-Path "$build\larecomp.exe")) { Fail "larecomp.exe was not built (log: $logs\build.log)" }

# ---------------------------------------------------------------------------------------------------
Step "5/6 install into bin\"
New-Item -ItemType Directory -Force $bin | Out-Null
$manifest = Get-Content "$build\install-manifest.json" -Raw | ConvertFrom-Json
foreach ($entry in $manifest.stage) {
    if ($entry.from -eq "larecomp_online_tool.exe") { continue }  # only LARecomp's own launcher calls it
    $folder = $entry.from.EndsWith("/**")
    $from = Join-Path $build ($entry.from -replace '/\*\*$', '')
    if (Test-Path -LiteralPath $from) {
        $to = Join-Path $bin $entry.to
        if ($folder) {
            New-Item -ItemType Directory -Force $to | Out-Null
            Copy-Item "$from\*" $to -Recurse -Force
            continue
        }
        New-Item -ItemType Directory -Force (Split-Path $to -Parent) | Out-Null
        Copy-Item -LiteralPath $from $to -Force
    } elseif ($entry.required) {
        Fail "the build did not make $($entry.from)"
    }
}
Copy-Item "$setup\runtime\openxr_loader.dll" $bin -Force

# ---------------------------------------------------------------------------------------------------
Step "6/6 prepare the shaders"
# Otherwise the first start does it, with the headset on. Not finishing is no failure: the game makes them then.
$env:MCLA_VR = "1"
$process = Start-Process -PassThru -Wait -WindowStyle Hidden -WorkingDirectory $bin "$bin\larecomp.exe" `
    -ArgumentList "--build_shader_packs", "--game_data_root=`"$game`"" -RedirectStandardOutput "$logs\shaders.log"
if ($process.ExitCode -ne 0) { Write-Host "Not finished (log: $logs\shaders.log): the game does it at its first start." -ForegroundColor Yellow }

Set-Content "$setup\done" $source.version
# The build's intermediate files are several GB; the recompiled code stays for a later rebuild.
Remove-Item -Recurse -Force $build -ErrorAction SilentlyContinue
Write-Host ""
Write-Host "Done. The game starts now; next time the launcher starts it straight away." -ForegroundColor Green
exit 0
