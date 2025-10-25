# Build script for j2534-shim (MinGW x64)
$ErrorActionPreference = "Stop"

Write-Host "Checking for MSYS2..."
if (-not (Test-Path "C:\msys64\usr\bin\bash.exe")) {
    Write-Host "MSYS2 not found. Downloading installer..."
    $installer = "$env:TEMP\msys2-installer.exe"
    Invoke-WebRequest "https://github.com/msys2/msys2-installer/releases/download/2023-07-18/msys2-x86_64-20230718.exe" -OutFile $installer
    Write-Host "Running MSYS2 installer..."
    Start-Process -FilePath $installer -ArgumentList @('/SP-', '/VERYSILENT') -Wait
    Write-Host "MSYS2 installed. Starting setup..."
}

$msys2 = "C:\msys64\usr\bin\bash.exe"
Write-Host "Running MSYS2 package updates..."

# Install packages
$cmd = @"
pacman -Syu --noconfirm &&
pacman -S --needed --noconfirm base-devel mingw-w64-x86_64-toolchain mingw-w64-x86_64-cmake
"@

Start-Process -FilePath $msys2 -ArgumentList '-l', '-c', $cmd -Wait

# Build the project
$buildCmd = @"
cd /c/workspace/j2534-shim &&
mkdir -p build &&
cd build &&
cmake -G 'MinGW Makefiles' -DCMAKE_BUILD_TYPE=Release .. &&
mingw32-make -j4
"@

Write-Host "Building project..."
Start-Process -FilePath $msys2 -ArgumentList '-l', '-c', $buildCmd -Wait

Write-Host "Build complete. Check build folder for j2534_shim.dll"
