$ErrorActionPreference = "Stop"

$Root = if ($env:INSTALLER_ROOT) { $env:INSTALLER_ROOT.TrimEnd('\') } else { Split-Path -Parent $MyInvocation.MyCommand.Path }
$Bin = Join-Path $Root "build_tools\mingw64\bin"
$Cxx = Join-Path $Bin "g++.exe"
$Windres = Join-Path $Bin "windres.exe"
$Stage = Join-Path $Root ".installer_stage"
$Dist = Join-Path $Root "dist"
$IconObject = Join-Path $Root "installer_icon.o"
$PayloadObject = Join-Path $Root "installer_payload.o"
$Uninstaller = Join-Path $Root "installer_uninstall.exe"

# Windows PowerShell 5 treats UTF-8 scripts without a BOM as ANSI. Build all
# non-ASCII payload names from code points so packaging is locale-independent.
function ConvertFrom-CodePoints([int[]]$CodePoints) {
    return -join ($CodePoints | ForEach-Object { [char]$_ })
}
$GuideName = (ConvertFrom-CodePoints @(0x4F7F, 0x7528, 0x8BF4, 0x660E)) + ".md"
$DingName = ConvertFrom-CodePoints @(0x4E01, 0x5B57)
$JiaYinName = ConvertFrom-CodePoints @(0x4F73, 0x97F3, 0x6307, 0x54EA, 0x6253, 0x54EA)
$BattlefieldName = ConvertFrom-CodePoints @(0x6218, 0x5730, 0x4E00)
$CrossName = ConvertFrom-CodePoints @(0x5341, 0x5B57)
$DotName = ConvertFrom-CodePoints @(0x5706, 0x70B9)
$TacticalName = ConvertFrom-CodePoints @(0x6218, 0x672F, 0x5C0F, 0x961F)
$IndicatorName = ConvertFrom-CodePoints @(0x6307, 0x793A, 0x5708)
$DefaultFolder = ConvertFrom-CodePoints @(0x9ED8, 0x8BA4)
$CustomFolder = ConvertFrom-CodePoints @(0x81EA, 0x5B9A, 0x4E49)

$Payloads = [ordered]@{
    101 = "crosshair.exe"
    102 = "logo.png"
    103 = "README.md"
    104 = $GuideName
    105 = "LICENSE"
    106 = "installer_uninstall.exe"
    107 = "images\modern-main.png"
    108 = "images\modern-library.png"
    109 = "images\modern-presets.png"
    110 = "images\compression-original.png"
    111 = "images\compression-line.png"
    112 = "images\compression-mirror.png"
    113 = "CHANGELOG.md"
    202 = "resource\$DefaultFolder\$DingName (1).png"
    203 = "resource\$DefaultFolder\$DingName (2).png"
    204 = "resource\$DefaultFolder\$DingName (3).png"
    205 = "resource\$DefaultFolder\$DingName (4).png"
    206 = "resource\$DefaultFolder\$DingName (5).png"
    207 = "resource\$DefaultFolder\$DingName (6).png"
    208 = "resource\$CustomFolder\$JiaYinName.png"
    209 = "resource\$CustomFolder\$JiaYinName-$BattlefieldName.png"
    210 = "resource\$DefaultFolder\$CrossName (1).png"
    211 = "resource\$DefaultFolder\$CrossName (2).png"
    212 = "resource\$DefaultFolder\$CrossName (3).png"
    213 = "resource\$DefaultFolder\$CrossName (4).png"
    214 = "resource\$DefaultFolder\$CrossName (5).png"
    215 = "resource\$DefaultFolder\$CrossName (6).png"
    216 = "resource\$DefaultFolder\$CrossName (7).png"
    217 = "resource\$DefaultFolder\$CrossName (8).png"
    218 = "resource\$DefaultFolder\$DotName (1).png"
    219 = "resource\$DefaultFolder\$DotName (2).png"
    220 = "resource\$DefaultFolder\$DotName (3).png"
    221 = "resource\$DefaultFolder\$DotName (4).png"
    222 = "resource\$DefaultFolder\$DotName (5).png"
    223 = "resource\$DefaultFolder\${TacticalName}M145.png"
    224 = "resource\$DefaultFolder\$IndicatorName (1).png"
    225 = "resource\$DefaultFolder\$IndicatorName (2).png"
    226 = "resource\$DefaultFolder\$IndicatorName (3).png"
    227 = "resource\$DefaultFolder\$IndicatorName (4).png"
    228 = "resource\$DefaultFolder\$IndicatorName (5).png"
    229 = "resource\$DefaultFolder\$IndicatorName (6).png"
    230 = "resource\$DefaultFolder\$IndicatorName.png"
}

if (-not (Test-Path $Cxx) -or -not (Test-Path $Windres)) {
    throw "Bundled MinGW toolchain is missing."
}

try {
    Remove-Item $Stage -Recurse -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Path $Stage | Out-Null
    New-Item -ItemType Directory -Path $Dist -Force | Out-Null

    Write-Host "[1/4] Building uninstaller..."
    & $Windres (Join-Path $Root "crosshair.rc") -o $IconObject
    if ($LASTEXITCODE -ne 0) { throw "Resource compiler failed." }
    & $Cxx -std=c++17 -O2 -static -static-libgcc -static-libstdc++ -mwindows -municode `
        (Join-Path $Root "uninstaller.cpp") $IconObject -lshell32 -lole32 -o $Uninstaller
    if ($LASTEXITCODE -ne 0) { throw "Uninstaller build failed." }

    Write-Host "[2/4] Staging embedded payload..."
    foreach ($entry in $Payloads.GetEnumerator()) {
        $source = Join-Path $Root $entry.Value
        if (-not (Test-Path -LiteralPath $source)) { throw "Missing payload: $($entry.Value)" }
        Copy-Item -LiteralPath $source -Destination (Join-Path $Stage "$($entry.Key).bin") -Force
    }

    & $Windres (Join-Path $Root "installer_payload.rc") -o $PayloadObject
    if ($LASTEXITCODE -ne 0) { throw "Payload resource compilation failed." }

    Write-Host "[3/4] Building single-file installer..."
    $Setup = Join-Path $Dist "CrosshairStudio_Setup.exe"
    & $Cxx -std=c++17 -O2 -static -static-libgcc -static-libstdc++ -mwindows -municode `
        (Join-Path $Root "installer.cpp") $PayloadObject `
        -lgdiplus -lshell32 -lole32 -luuid -lcomctl32 -ldwmapi -ladvapi32 -o $Setup
    if ($LASTEXITCODE -ne 0) { throw "Installer build failed." }

    Write-Host "[4/4] Installer created: $Setup"
    Get-Item $Setup | Select-Object Name, Length, LastWriteTime | Format-Table -AutoSize
}
finally {
    Remove-Item $Stage -Recurse -Force -ErrorAction SilentlyContinue
    Remove-Item $IconObject, $PayloadObject, $Uninstaller -Force -ErrorAction SilentlyContinue
}
