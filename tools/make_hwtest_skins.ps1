<#
.SYNOPSIS
    Writes the skins used by the skin-switch hardware checklist
    (the L4s cases in docs/guides/e2e-test-plan.md) into a skins root, e.g. the SD card.

.DESCRIPTION
    Creates, under -Destination:
      test_skin   copy of simulation/assets/test_skin (the default skin)
      dark        valid, two screens, a 230 KB font and an image: the switch target
      broken      invalid JSON: rejected at staging, nothing touched (L4s-3)
      halfbroken  valid JSON naming a font that is not there: rolls back (L4s-4, L4s-5)

    Existing directories with those names are replaced. Nothing else under
    -Destination is touched, including .active.

.EXAMPLE
    .\tools\make_hwtest_skins.ps1 -Destination E:\skins
#>
param(
    [Parameter(Mandatory = $true)]
    [string]$Destination
)

$ErrorActionPreference = 'Stop'

$source = Join-Path $PSScriptRoot '..\simulation\assets\test_skin'
if (-not (Test-Path (Join-Path $source 'skin.json'))) {
    throw "test_skin not found at $source"
}

# cJSON rejects a UTF-8 BOM, which Set-Content -Encoding utf8 writes on
# Windows PowerShell 5.1, so write the bytes directly.
function Write-Json([string]$path, [string]$text) {
    [IO.File]::WriteAllText($path, $text, (New-Object Text.UTF8Encoding($false)))
}

function Reset-Dir([string]$path) {
    if (Test-Path $path) { Remove-Item -Recurse -Force $path }
    New-Item -ItemType Directory -Force $path | Out-Null
}

New-Item -ItemType Directory -Force $Destination | Out-Null

# test_skin
$dir = Join-Path $Destination 'test_skin'
Reset-Dir $dir
Copy-Item -Recurse (Join-Path $source '*') $dir

# dark: big font + image, so the switch actually loads assets from the card.
$dir = Join-Path $Destination 'dark'
Reset-Dir $dir
New-Item -ItemType Directory -Force (Join-Path $dir 'fonts'), (Join-Path $dir 'assets') | Out-Null
foreach ($font in 'inter_bold_120.bin', 'inter_bold_40.bin', 'inter_bold_24.bin') {
    Copy-Item (Join-Path $source "fonts\$font") (Join-Path $dir "fonts\$font")
}
$logo = Join-Path $PSScriptRoot '..\simulation\tests\fixtures\test_skin\assets\logo.bin'
Copy-Item $logo (Join-Path $dir 'assets\logo.bin')
Write-Json (Join-Path $dir 'skin.json') @'
{
  "schema_version": 1,
  "name": "Dark",
  "resolution": [1024, 600],
  "screens": [
    {
      "name": "Dark 0",
      "bg_color": "#FF000000",
      "widgets": [
        { "type": "label", "x": 412, "y": 150, "w": 200, "h": 160, "align": "center",
          "text_color": "#FFFFCC00", "font": "fonts/inter_bold_120.bin",
          "binding": "powertrain.gear", "format": "gear", "static_text": "N" },
        { "type": "label", "x": 362, "y": 340, "w": 300, "h": 60, "align": "center",
          "text_color": "#FFFFFFFF", "font": "fonts/inter_bold_40.bin",
          "binding": "powertrain.rpm", "format": "uint16", "static_text": "0" },
        { "type": "image", "x": 20, "y": 20, "w": 100, "h": 100, "src": "assets/logo.bin" },
        { "type": "rect", "x": 0, "y": 590, "w": 1024, "h": 10, "bg_color": "#FFFF6600" }
      ]
    },
    {
      "name": "Dark 1",
      "bg_color": "#FF000040",
      "widgets": [
        { "type": "label", "x": 20, "y": 20, "w": 600, "h": 40,
          "text_color": "#FFFFFFFF", "font": "fonts/inter_bold_24.bin", "static_text": "DARK - screen 1" },
        { "type": "label", "x": 20, "y": 80, "w": 300, "h": 40,
          "text_color": "#FFFFCC00", "font": "fonts/inter_bold_24.bin",
          "binding": "powertrain.rpm", "format": "uint16", "static_text": "0" }
      ]
    }
  ]
}
'@

# broken: fails to parse.
$dir = Join-Path $Destination 'broken'
Reset-Dir $dir
Write-Json (Join-Path $dir 'skin.json') '{ "schema_version": 1, "screens": [ '

# halfbroken: parses and validates, fails only when its font is loaded.
$dir = Join-Path $Destination 'halfbroken'
Reset-Dir $dir
New-Item -ItemType Directory -Force (Join-Path $dir 'fonts') | Out-Null
Write-Json (Join-Path $dir 'skin.json') @'
{
  "schema_version": 1,
  "name": "Half broken",
  "resolution": [1024, 600],
  "screens": [
    {
      "name": "HB0",
      "bg_color": "#FF400000",
      "widgets": [
        { "type": "label", "x": 20, "y": 20, "w": 400, "h": 40,
          "text_color": "#FFFFFFFF", "font": "fonts/missing.bin", "static_text": "you should never see this" }
      ]
    }
  ]
}
'@

Write-Host "Wrote test_skin, dark, broken and halfbroken to $Destination"
