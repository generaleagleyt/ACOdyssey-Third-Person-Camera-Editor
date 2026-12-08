# Builds the release zip for Nexus: only what players need (no source).
#   dist\Third-Person-Camera-Editor-<version>-<phase>.zip   (phase = $phase below: alpha, beta, ...)
#     plugins\ThirdPersonCameraEditor.asi
#     plugins\ModMenu\Third Person Camera Editor.ini        (the ACO Mod Menu page; ThirdPersonCameraEditor.ini is written on first start)
#     README.txt                        (release\README.txt)
#     THIRD-PARTY-LICENSES.txt
# Run after building: cmake --build build --config Release
$ErrorActionPreference = "Stop"
$root = Split-Path $PSScriptRoot -Parent
$asi = Join-Path $root "build\Release\ThirdPersonCameraEditor.asi"
if (-not (Test-Path $asi)) { throw "No build at $asi. Build first." }
$version = [regex]::Match((Get-Content (Join-Path $root "src\main.cpp") -Raw), 'CAMERA_VERSION "([^"]+)"').Groups[1].Value
if (-not $version) { throw "CAMERA_VERSION not found in src\main.cpp" }
$phase = "beta"   # the release stage written into the zip name

$stage = Join-Path $root "dist\stage"
if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
$plugins = New-Item -ItemType Directory -Force (Join-Path $stage "plugins")
Copy-Item $asi $plugins
$menu = New-Item -ItemType Directory -Force (Join-Path $plugins "ModMenu")
Copy-Item (Join-Path $root "data\ModMenu\Third Person Camera Editor.ini") $menu
Copy-Item (Join-Path $root "release\README.txt") $stage

# The licences of the two libraries built into ThirdPersonCameraEditor.asi (their notices must ship with the plugin).
$kit = if (Test-Path (Join-Path (Split-Path $root -Parent) "ACO Mod Kit\kit.cmake")) { Join-Path (Split-Path $root -Parent) "ACO Mod Kit" } else { Join-Path $root "kit" }
$imguiLic = Join-Path $kit "external\imgui\LICENSE.txt"
$minhookLic = Join-Path $kit "external\minhook\LICENSE.txt"
foreach ($f in $imguiLic, $minhookLic) { if (-not (Test-Path $f)) { throw "Missing $f (run scripts\fetch-deps.ps1)" } }
$rule = "=" * 80
$lic = @(
    "THIRD-PARTY LICENCES",
    "",
    "ThirdPersonCameraEditor.asi contains code from these libraries. Their licences ask that their notices",
    "ship with the plugin; they are reproduced below unchanged.",
    "",
    "- Dear ImGui (https://github.com/ocornut/imgui), MIT licence: draws the preset's name on screen.",
    "- MinHook (https://github.com/TsudaKageyu/minhook), BSD 2-clause licence: lets the mod hook",
    "  into the game's drawing and events.",
    "",
    $rule, "Dear ImGui", $rule, "",
    (Get-Content $imguiLic -Raw).TrimStart([char]0xFEFF).TrimEnd(),
    "",
    $rule, "MinHook", $rule, "",
    (Get-Content $minhookLic -Raw).TrimStart([char]0xFEFF).TrimEnd(),
    ""
) -join "`r`n"
$lic = $lic -replace "(?<!`r)`n", "`r`n"
[IO.File]::WriteAllText((Join-Path $stage "THIRD-PARTY-LICENSES.txt"), $lic, (New-Object Text.UTF8Encoding $false))

# Zip with "/" between folders (Compress-Archive in Windows PowerShell 5.1 writes "\", which some unzip tools and
# mod managers turn into file names like "plugins\ThirdPersonCameraEditor.asi" instead of folders).
$zip = Join-Path $root "dist\Third-Person-Camera-Editor-$version-$phase.zip"
if (Test-Path $zip) { Remove-Item $zip }
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$archive = [IO.Compression.ZipFile]::Open($zip, [IO.Compression.ZipArchiveMode]::Create)
try {
    foreach ($file in Get-ChildItem $stage -Recurse -File) {
        $name = $file.FullName.Substring($stage.Length + 1).Replace('\', '/')
        [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $file.FullName, $name, [IO.Compression.CompressionLevel]::Optimal)
    }
} finally { $archive.Dispose() }
Remove-Item $stage -Recurse -Force
Write-Host "Release: $zip"
