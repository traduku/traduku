<#
  The Windows release artifacts, in one run: the portable zip and the .msi,
  from one staging tree, each read back by the tool the user has - zipfldr
  (Explorer, "Extract All") for the archive, msi.dll for the package. The
  writers (cmake/windeployqt/heat/candle/light) all exit 0 on artifacts that
  install the wrong thing; the readers are the check.

  Windows only, on purpose: an .msi is a Windows Installer database, zipfldr
  and msi.dll live here, and Linux packaging is packaging/arch + packaging/debian.

    powershell -ExecutionPolicy Bypass -File packaging\windows\build.ps1
      [-BuildDir build-win] [-OutDir dist] [-Qt C:\Qt\6.8.3\mingw_64] [-Wix <bin dir>]

  Needs cmake, ninja and WiX v3 (winget install --id Kitware.CMake,
  --id Ninja-build.Ninja - ninja is not Kitware's - and --id
  WiXToolset.WiXToolset). The PATH those installs write is read from the
  registry, so the window you run this from does not have to be younger than
  they are; Qt's MinGW is found in C:\Qt\Tools\mingw*_64 and needs no PATH at
  all. A missing tool stops the script with its name and its install command.

  Run the test suite first (`ctest --test-dir build-win`): this script packages
  bytes, it does not judge them. Tests are a separate step so that a package
  never depends on a test that depends on a package - that loop is how a green
  build shipped a zip no Windows user could open.

  Artifacts (with SHA256SUMS / SHA256SUMS.msi beside them):
    dist\traduku-<v>-win64-portable.zip
    dist\traduku-<v>-x64.msi
#>
param(
    [string]$BuildDir = 'build-win',
    [string]$OutDir   = 'dist',
    [string]$Qt       = $env:QTDIR,
    [string]$Wix      = $env:WIX_BIN
)

$ErrorActionPreference = 'Stop'
Set-Location (Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $PSCommandPath)))
if (-not $Qt) { $Qt = 'C:\Qt\6.8.3\mingw_64' }

function Fail($msg) { Write-Output "FAIL  $msg"; exit 1 }
function Ok($msg)   { Write-Output "ok    $msg" }
function Sha($p)    { (Get-FileHash -Algorithm SHA256 -LiteralPath $p).Hash.ToLower() }

# Run a staged/built traduku.exe and return its output. Two facts about this
# binary make the helper necessary:
#   * it is a GUI-subsystem exe (src/app/windows: a console binary flashes a
#     window on every run), and PowerShell cannot capture a GUI app's output -
#     it reaches the console buffer, not the pipe, and the caller sees nothing.
#     cmd's own redirect can, so the run is one cmd line;
#   * no check may write the account's own settings: $TRADUKU_CONFIG is the
#     program's documented isolation switch, and a packaging run that replaced a
#     developer's config (API key, model, language) with the mock values it was
#     testing with is the accident that switch exists for.
# -NoQt narrows PATH to Windows itself: only the DLLs beside the exe may load.
function Invoke-Traduku([string]$dir, [string[]]$exeArgs, [switch]$NoQt) {
    $out = Join-Path $env:TEMP "traduku-out-$(Get-Random).txt"
    $cfg = Join-Path $env:TEMP "traduku-isolated-$(Get-Random).ini"
    Set-Content -LiteralPath $cfg -Value '' -NoNewline   # existing file: first-run detection must not fire
    $savedPath = $env:PATH
    # The exe is linked against this Qt, and a build directory has no Qt DLLs
    # beside the exe - without this line `traduku.exe --version` from build-win
    # answers 0xc0000135 (STATUS_DLL_NOT_FOUND) in a shell that has no Qt on
    # PATH, which is the loader talking, not the program. -NoQt is the opposite
    # claim, and the reason the check exists: only the shipped DLLs may load.
    if ($NoQt) { $env:PATH = "$env:SystemRoot\System32;$env:SystemRoot" }
    else { $env:PATH = "$Qt\bin;$env:PATH" }
    $env:TRADUKU_CONFIG = $cfg
    $env:QT_QPA_PLATFORM = 'offscreen'
    try {
        Push-Location $dir
        & cmd.exe /c "traduku.exe $($exeArgs -join ' ') > `"$out`" 2>&1" | Out-Null
        Get-Content -LiteralPath $out
    } finally {
        Pop-Location
        $env:PATH = $savedPath
        Remove-Item Env:TRADUKU_CONFIG, Env:QT_QPA_PLATFORM -ErrorAction SilentlyContinue
        Remove-Item -LiteralPath $cfg, $out -ErrorAction SilentlyContinue
    }
}

if ($env:OS -notlike 'Windows*') {
    Fail "this writes a Windows Installer database and an archive checked by zipfldr: both exist on Windows only."
}

# --- the tools ----------------------------------------------------------------
# The machine's PATH, not the one this process was born with: winget installs
# into the registry, and a terminal opened before the install - including a new
# tab of Windows Terminal, which inherits from the terminal process - never sees
# it. Telling a developer to open a new window is a bug report away; taking the
# registry PATH is three lines and ends the class of failure.
foreach ($hive in 'Machine', 'User') {
    $reg = [Environment]::GetEnvironmentVariable('Path', $hive)
    if (-not $reg) { continue }
    $have = @($env:PATH -split ';' | ForEach-Object { $_.TrimEnd('\').ToLower() } | Where-Object { $_ })
    $add = @($reg -split ';' | Where-Object { $_ -and $have -notcontains $_.TrimEnd('\').ToLower() })
    if ($add) { $env:PATH = (@($env:PATH) + $add) -join ';' }
}

# Every missing one is named with the command that installs it: "cmake not found"
# is a dead end, the winget line is a way out. The IDs are the ones winget
# actually has (ninja is Ninja-build.Ninja; Kitware publishes cmake only), and
# winget edits PATH for the next shell, so the message says that too.
$missing = @('cmake', 'ninja') | Where-Object { -not (Get-Command $_ -ErrorAction SilentlyContinue) }
if ($missing) {
    Fail "$($missing -join ' and ') not on PATH - not in this shell and not in the machine's PATH either. Install:  winget install --id Kitware.CMake  (cmake)  and  winget install --id Ninja-build.Ninja  (ninja is not Kitware's). No new window is needed afterwards: this script reads the PATH out of the registry."
}
if (-not (Test-Path -LiteralPath "$Qt\bin\windeployqt.exe")) {
    Fail @"
no Qt 6 at $Qt (bin\windeployqt.exe is missing), and the package carries Qt's
DLLs and plugins: without them there is no portable zip. Install Qt 6.8.3 with
the Qt online installer (https://www.qt.io/download-qt-installer) and tick
    Qt 6.8.3 > MinGW 64-bit
    Developer and Designers > MinGW 13.1.0 64-bit
6.4+ builds, 6.8.3 is what releases ship with. Then name it:
    build.ps1 -Qt C:\Qt\6.8.3\mingw_64        (or set QTDIR)
"@
}
if (-not (Test-Path -LiteralPath "$Qt\plugins\platforms\qwindows.dll")) {
    Fail "$Qt has no platforms\qwindows.dll - that is a Qt installation without the win64_mingw kit"
}

# Qt's MinGW on PATH, for the build and not only for a first configure. c++.exe
# spawns cc1plus.exe from lib\gcc\x86_64-w64-mingw32\<ver>\, and that child
# resolves libwinpthread/libstdc++/libgcc through PATH: from a shell without
# Qt's bin, ninja dies in "Automatic MOC" with return value 1 and an empty
# Output block - no compiler message exists, the child never started. Measured.
if (-not (Get-Command g++ -ErrorAction SilentlyContinue)) {
    # The Tools directory keeps every kit ever installed. Pick the newest 64-bit
    # one *numerically*: a lexical sort puts mingw810_64 above mingw1310_64, and
    # Qt 6.8's headers do not compile with g++ 8 - they answer
    # Q_DECLARE_EQUALITY_COMPARABLE static assertions in QtCore.
    $gpp = Get-ChildItem 'C:\Qt\Tools\mingw*_64\bin\g++.exe' -ErrorAction SilentlyContinue |
        ForEach-Object {
            if ($_.FullName -match 'mingw(\d+)_64') {
                [pscustomobject]@{ Ver = [int]$Matches[1]; Path = $_.FullName }
            }
        } | Sort-Object Ver -Descending | Select-Object -First 1
    if ($gpp) { $env:PATH = (Split-Path -Parent $gpp.Path) + ';' + $env:PATH; Ok "using $($gpp.Path)" }
}
if (-not (Get-Command g++ -ErrorAction SilentlyContinue)) {
    Fail "g++ not on PATH and no C:\Qt\Tools\mingw*_64\bin to find it in. It is the MinGW the Qt installer installs (Developer and Designers > MinGW 13.1.0 64-bit); without its bin on PATH the build fails in AutoMoc with an empty message."
}

$work = Join-Path $env:TEMP "traduku-build-$(Get-Random)"
New-Item -ItemType Directory -Force -Path $work | Out-Null
try {

# --- the build ----------------------------------------------------------------
# The generator and the prefix come from the build directory's own cache once it
# exists, so a re-run packages the tree it found, not a tree reconfigured by
# accident with a different Qt.
if (-not (Test-Path -LiteralPath "$BuildDir\CMakeCache.txt")) {
    Ok "cmake -B $BuildDir (Ninja, Release, Qt $Qt)"
    & cmake -B $BuildDir -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=$Qt"
    if ($LASTEXITCODE) { Fail 'cmake configure failed' }
}
& cmake --build $BuildDir
if ($LASTEXITCODE) { Fail 'cmake --build failed' }

$exe = "$BuildDir\bin\traduku.exe"
if (-not (Test-Path -LiteralPath $exe)) { Fail "$exe was not produced" }

# The MinGW runtime lives beside the compiler this build used, not beside some
# MinGW that happens to be installed.
$cxx = (Select-String -Path "$BuildDir\CMakeCache.txt" -Pattern '^CMAKE_CXX_COMPILER:(?:.+=)(.+)').Matches[0].Groups[1].Value
$mingwBin = Split-Path -Parent ($cxx -replace '/', '\')
if (-not (Test-Path -LiteralPath "$mingwBin\libgcc_s_seh-1.dll")) { Fail "no MinGW runtime at $mingwBin" }

$version = (Invoke-Traduku (Split-Path -Parent $exe) @('--version')) |
    Select-String -Pattern '^traduku (\d+\.\d+\.\d+)' | Select-Object -First 1
if (-not $version) {
    Fail "cannot read a major.minor.patch version from '$exe --version'"
}
$version = $version.Matches[0].Groups[1].Value
# An MSI ProductVersion is three numbers, each <= 65535: "0.4.0-rc1" is a build
# name, not a package version, and light would write a package Windows ignores.

# --- the staging tree: the payload of both packages --------------------------
# One tree, two packages, so the zip and the .msi cannot carry different bytes.
# A running traduku is asked about first, and always: it holds the staged exe
# open, so the copy below dies on a sharing violation (measured: "being used by
# another process", in a build started after the user ran dist\portable\traduku.exe
# to look at the app), and being single-instance it makes every --selftest in
# this script answer nothing. The path is printed because traduku lives in the
# tray, and nobody remembers what they launched an hour ago.
$running = @(Get-Process traduku -ErrorAction SilentlyContinue)
if ($running) {
    Fail "traduku is running (pid $($running[0].Id) from $($running[0].Path)); quit it from the tray, or: Get-Process traduku | Stop-Process"
}
$stage = Join-Path $OutDir 'portable'
Remove-Item -Recurse -Force $stage -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force -Path $stage | Out-Null
Copy-Item $exe "$stage\traduku.exe"

# --no-compiler-runtime: windeployqt picks the runtime by pattern and version,
# which makes the package depend on whoever built it. The three DLLs are copied
# by name below, where a reader can see the list.
# The preference is lowered around this one call: windeployqt warns on stderr
# (dxcompiler.dll is a component it never deploys here), and a caller that
# merges streams - `build.ps1 2>&1 | tee log` - turns every stderr line into a
# terminating error under Stop. The tool's verdict is its exit code, not its
# stderr, and the warning is worth printing.
$eap = $ErrorActionPreference
$ErrorActionPreference = 'Continue'
& "$Qt\bin\windeployqt.exe" --release --no-translations --no-compiler-runtime `
    --no-system-d3d-compiler --no-opengl-sw "$stage\traduku.exe" | Out-Null
$windeployqtRc = $LASTEXITCODE
$ErrorActionPreference = $eap
if ($windeployqtRc) { Fail 'windeployqt refused' }
foreach ($dll in 'libgcc_s_seh-1.dll', 'libstdc++-6.dll', 'libwinpthread-1.dll') {
    if (-not (Test-Path -LiteralPath "$mingwBin\$dll")) { Fail "$dll missing from $mingwBin" }
    Copy-Item "$mingwBin\$dll" $stage
}
# The headless platform, shipped on purpose: --selftest is what a user runs to
# prove an install, including over ssh, and windeployqt does not deploy it
# because a normal GUI app never asks for it.
New-Item -ItemType Directory -Force -Path "$stage\platforms" | Out-Null
if (-not (Test-Path -LiteralPath "$Qt\plugins\platforms\qoffscreen.dll")) { Fail 'qoffscreen.dll missing from the Qt install' }
Copy-Item "$Qt\plugins\platforms\qoffscreen.dll" "$stage\platforms"

$staged = (Get-ChildItem -Recurse -File -Force $stage | Measure-Object).Count
Ok "staged $staged files in $stage"

# --- the portable zip ---------------------------------------------------------
# Written by .NET's ZipFile, whose members are the paths a user sees after
# extraction (`traduku.exe`, `platforms\qwindows.dll`), never `./traduku.exe`:
# zipfldr calls an archive with './' members an invalid compressed folder, and
# bsdtar, the tool that wrote such an archive for 0.4.0, reads it happily.
$zipName = "traduku-$version-win64-portable.zip"
$zip = Join-Path $OutDir $zipName
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
Remove-Item -LiteralPath $zip -ErrorAction SilentlyContinue
Add-Type -AssemblyName System.IO.Compression.FileSystem
[System.IO.Compression.ZipFile]::CreateFromDirectory(
    (Resolve-Path $stage).Path, (Join-Path (Resolve-Path $OutDir).Path $zipName),
    ([System.IO.Compression.CompressionLevel]::Optimal), $false)

$archive = [System.IO.Compression.ZipFile]::OpenRead($zip)
try {
    $members = @($archive.Entries | Where-Object { $_.Name -ne '' })
    foreach ($m in $members) {
        if ($m.FullName.StartsWith('./')) { Fail "archive member '$($m.FullName)' starts with './' - Explorer calls such an archive invalid" }
    }
    if ($members.Count -ne $staged) { Fail "$staged staged files, $($members.Count) archive members - the zip is not the tree" }
    Ok "$zipName`: $($members.Count) members, traduku.exe at the root, no ./ prefix"
} finally { $archive.Dispose() }

# The reader a double-click uses, then what it produced, run headless.
$dst = Join-Path $work 'extracted'
New-Item -ItemType Directory -Force -Path $dst | Out-Null
$sh = New-Object -ComObject Shell.Application
$srcFolder = $sh.NameSpace((Resolve-Path $zip).Path)
if (-not $srcFolder) { Fail 'zipfldr cannot open the archive as a folder' }
$items = $srcFolder.Items()
if (-not $items -or $items.Count -eq 0) { Fail 'zipfldr sees no items in the archive' }
$sh.NameSpace((Resolve-Path $dst).Path).CopyHere($items, 4 + 16)
$prev = -1
for ($i = 0; $i -lt 120; $i++) {
    Start-Sleep -Milliseconds 500
    $n = (Get-ChildItem -Recurse -File -Force $dst -ErrorAction SilentlyContinue | Measure-Object).Count
    if ($n -gt 0 -and $n -eq $prev) { break }
    $prev = $n
}
if (-not (Test-Path -LiteralPath "$dst\traduku.exe")) { Fail 'zipfldr produced no traduku.exe at the extraction root' }
$builtSha = Sha $exe
$shippedSha = Sha "$dst\traduku.exe"
if ($builtSha -ne $shippedSha) {
    Fail "the archive holds a different binary than the build produced:
  built   $builtSha
  shipped $shippedSha"
}
if (-not ((Invoke-Traduku $dst @('--selftest') -NoQt) -match '^SELFTEST PASSED')) {
    Fail 'the unzipped package does not pass --selftest with no Qt on PATH - a shipped DLL is missing (this is the check that finds it), or a traduku is already running (single-instance, and then it answers nothing)'
}
Ok "zipfldr extracted $n files; that tree runs --selftest with no Qt on PATH and is the bytes this build made"

# --- the installer ------------------------------------------------------------
# WiX v3. v5 (dotnet tool install --global wix) is a different schema and CLI;
# product.wxs here is v3.
$wixDirs = @($Wix, "$env:LOCALAPPDATA\wix314", "$env:LOCALAPPDATA\WiX",
    "${env:ProgramFiles(x86)}\WiX Toolset v3.14\bin", "$env:ProgramFiles\WiX Toolset v3.14\bin")
foreach ($d in $(Get-Command candle.exe -ErrorAction SilentlyContinue | ForEach-Object { Split-Path -Parent $_.Source })) { $wixDirs += $d }
$wixbin = $wixDirs | Where-Object { $_ -and (Test-Path -LiteralPath "$_\light.exe") } | Select-Object -First 1
if (-not $wixbin) {
    Fail @"
WiX Toolset v3 not found (candle.exe, light.exe, heat.exe). Either
    winget install --id WiXToolset.WiXToolset
or, with no admin rights, unpack its binaries zip into the profile:
    curl -sL -o wix.zip https://github.com/wixtoolset/wix3/releases/download/wix3141rtm/wix314-binaries.zip
    mkdir -p \"`$env:LOCALAPPDATA\wix314\"
    tar -xf wix.zip -C \"`$env:LOCALAPPDATA\wix314\"
Then re-run, or name the directory:  build.ps1 -Wix '<path to the WiX bin directory>'   (or set WIX_BIN)
The portable zip above is built; a release without the installer is a decision, and this line is where it gets recorded.
"@
}
Ok "wix $wixbin"

# The licence dialog shows the repository's own LICENSE, converted here to Rich
# Text. No .rtf is committed: a second licence file in the tree is a licence that
# goes stale the first time LICENSE is edited.
$rtf = Join-Path $work 'license.rtf'
$cp1252 = [System.Text.Encoding]::GetEncoding(1252)
$body = New-Object System.Text.StringBuilder
foreach ($line in ((Get-Content -Raw -Encoding UTF8 'LICENSE') -split "`n")) {
    foreach ($c in $line.ToCharArray()) {
        $n = [int]$c
        if ($c -eq '\') { [void]$body.Append('\\') }
        elseif ($c -eq '{' -or $c -eq '}') { [void]$body.Append('\').Append($c) }
        elseif ($n -lt 128) { [void]$body.Append($c) }
        else { foreach ($b in $cp1252.GetBytes([string]$c)) { [void]$body.Append('\').Append(('{0:x2}' -f $b)) } }
    }
    [void]$body.Append('\par')
}
Set-Content -LiteralPath $rtf -Encoding Ascii -NoNewline -Value `
    ('{\rtf1\ansi\ansicpg1252\deff0\deflang1033{\fonttbl{\f0\fnil\fcharset0 Courier New;};}\f0\fs16 ' + $body + '}')
if ((Get-Item -LiteralPath $rtf).Length -lt 100) { Fail 'the licence RTF came out empty' }

# The file list is harvested from the tree, never written by hand: a package
# with a list that must be edited when a DLL appears ships yesterday's list, and
# the user meets it as "Qt6Svg.dll not found" from a green build.
# Permanent: every traduku .msi carries this UpgradeCode, and it is the only
# thing that makes 0.5 replace 0.4. A new GUID produces two installed products
# both called traduku.
$upgradeCode = '3465F681-627E-4794-BD55-F1AF9FC134CE'
$stageW = (Resolve-Path $stage).Path
$filesWxs = Join-Path $work 'files.wxs'
& "$wixbin\heat.exe" dir $stageW -cg RuntimeFiles -dr INSTALLFOLDER -gg -64 -srd -sreg -scom -sdep `
    -var var.SourceDir -o $filesWxs | Out-Null
if ($LASTEXITCODE) { Fail "heat could not harvest $stage" }
$harvested = (Select-String -Path $filesWxs -Pattern '<Component ' -AllMatches |
    ForEach-Object { $_.Matches.Count } | Measure-Object -Sum).Sum
if ($harvested -ne $staged) { Fail "heat harvested $harvested components for $staged staged files - the package would ship a tree that is not the one that was tested" }

$msiName = "traduku-$version-x64.msi"
$msi = Join-Path $OutDir $msiName
Remove-Item -LiteralPath $msi -ErrorAction SilentlyContinue
& "$wixbin\candle.exe" -arch x64 -nologo "-dProductVersion=$version" "-dManufacturer=traduku" `
    "-dUpgradeCode=$upgradeCode" "-dLicenseRtf=$rtf" "-dSourceDir=$stageW" -out "$work\" `
    packaging\windows\product.wxs packaging\windows\shortcuts.wxs $filesWxs
if ($LASTEXITCODE) { Fail 'candle (compile) failed' }
& "$wixbin\light.exe" -nologo -ext WixUIExtension -cultures:en-us -out $msi `
    "$work\product.wixobj" "$work\shortcuts.wixobj" "$work\files.wixobj"
if ($LASTEXITCODE) { Fail 'light (link) failed' }

# Read back through the engine on the user's machine, not through the writer.
& "$PSScriptRoot\msi-inspect.ps1" -Msi $msi -ExpectFiles $staged -ExpectUpgradeCode $upgradeCode
if ($LASTEXITCODE) { Fail "$msiName does not survive a reading by msi.dll" }

# The install round-trip needs an elevated token: a per-machine .msi in a plain
# shell answers 1603 for a package that is fine, and a red row that measured the
# shell is worse than a skip that names its reason and its fix.
$elevated = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()
).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if ($elevated) {
    & "$PSScriptRoot\test-msi-install.ps1" -Msi $msi
    if ($LASTEXITCODE) { Fail 'the install round-trip failed' }
} else {
    Ok 'SKIP the install round-trip: this shell is not elevated, and the package installs into %ProgramFiles% and HKLM. Run this script from an elevated shell to install traduku, run --selftest from the install dir, and uninstall for real.'
}

# --- the checksums ------------------------------------------------------------
$msiSha = Sha $msi
Set-Content -LiteralPath "$OutDir\SHA256SUMS" -Encoding Ascii -Value @(
    "$((Sha $zip))  $zipName", "$builtSha  traduku-$version-win64-portable/traduku.exe")
Set-Content -LiteralPath "$OutDir\SHA256SUMS.msi" -Encoding Ascii -Value @(
    "$msiSha  $msiName", "$builtSha  portable/traduku.exe")

Ok "$zip  sha256 $((Sha $zip))"
Ok "$msi  sha256 $msiSha"
Ok "traduku.exe in all three places: $builtSha"

} finally {
    Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
}
