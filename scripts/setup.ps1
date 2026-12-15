# PenguinDS - comprobacion del entorno (Windows / PowerShell)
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

# 2) El motor ya forma parte del repositorio: no hay submodulos que descargar.
if (-not (Test-Path "core/engine/CMakeLists.txt")) {
    throw "Falta core/engine/. El arbol del repositorio esta incompleto."
}
if (-not (Test-Path "android")) {
    throw "Falta la carpeta android/. El arbol del repositorio esta incompleto."
}
if (-not (Test-Path "LICENSE")) {
    throw "Falta LICENSE en la raiz del repositorio."
}

Write-Host "Motor: core/engine (incluido en el repositorio; sin submodulos)." -ForegroundColor Green
Write-Host ""
Write-Host "Siguientes pasos:" -ForegroundColor Green
Write-Host "  1. Abre la carpeta 'android' con Android Studio (File > Open)."
Write-Host "  2. SDK Manager > SDK Tools: instala 'NDK (Side by side)' y 'CMake 3.22.1'."
Write-Host "  3. Conecta tu movil (depuracion USB) y pulsa Run."
