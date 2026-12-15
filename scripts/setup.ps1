# PenguinDS - preparacion del proyecto (Windows / PowerShell)
# Uso (desde la carpeta del proyecto):
#   powershell -ExecutionPolicy Bypass -File scripts\setup.ps1
$ErrorActionPreference = "Stop"

$root = Split-Path -Parent $PSScriptRoot
Set-Location $root
Write-Host "Proyecto: $root" -ForegroundColor Cyan

# 1) Git
if (-not (Get-Command git -ErrorAction SilentlyContinue)) {
    throw "Falta Git. Instalalo desde https://git-scm.com/download/win y vuelve a ejecutar."
}
if (-not (Test-Path ".git")) { git init -b main | Out-Null }

# 2) melonDS como submodulo, fijado al commit con el que se verifico esta base
$melon  = "third_party/melonDS"
$commit = "068ef39083b4983819ee4ee25c748ff4be59f049"

if (-not (Test-Path "$melon/CMakeLists.txt")) {
    if (Test-Path $melon) { Remove-Item $melon -Recurse -Force }
    git submodule add https://github.com/melonDS-emu/melonDS.git $melon
}
git -C $melon fetch --quiet origin
git -C $melon checkout --quiet $commit
git submodule update --init --recursive
git add $melon

# 3) Licencia GPLv3 (copiada de melonDS: nuestro proyecto deriva de su codigo)
Copy-Item "$melon/LICENSE" "LICENSE" -Force

Write-Host ""
Write-Host "Listo. Siguientes pasos:" -ForegroundColor Green
Write-Host "  1. Abre la carpeta 'android' con Android Studio (File > Open)."
Write-Host "  2. SDK Manager > SDK Tools: instala 'NDK (Side by side)' y 'CMake 3.22.1'."
Write-Host "  3. Conecta tu movil (depuracion USB) y pulsa Run."
