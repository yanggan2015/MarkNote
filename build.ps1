# MarkNote build script (MinGW-w64 gcc, no MSVC needed)
#   .\build.ps1            -> build\MarkNote.exe        (with AI bridge)
#   .\build.ps1 -Slim      -> build\MarkNote-slim.exe   (no bridge, no port)
#   .\build.ps1 -Dist      -> build 两个 exe, 再打 dist\MarkNote-<ver>-win64.zip
# 说明：webview.cpp 必须用 g++ 编（COM 接口），其余是 C。
param([switch]$Slim, [switch]$Dist)

$ErrorActionPreference = 'Stop'

$mingw = "C:\msys64\mingw64\bin"
if (-not (Test-Path (Join-Path $mingw "gcc.exe"))) {
    throw "MinGW gcc not found at $mingw"
}
$env:Path = "$mingw;" + $env:Path

$root = Split-Path -Parent $MyInvocation.MyCommand.Path
Set-Location $root
$src  = Join-Path $root "src"
$out  = Join-Path $root "build"
New-Item -ItemType Directory -Force -Path $out | Out-Null
$webSrc = Join-Path $root "web"
$webOut = Join-Path $out "web"
New-Item -ItemType Directory -Force -Path $webOut | Out-Null
Copy-Item "$webSrc\preview.html", "$webSrc\marked.min.js", "$webSrc\mermaid.min.js", "$webSrc\WebView2Loader.dll" $webOut -Force

$exe = if ($Slim) { "MarkNote-slim.exe" } else { "MarkNote.exe" }
$defs = @("-DUNICODE", "-D_UNICODE", "-D_WIN32_WINNT=0x0601", "-DWINVER=0x0601",
          "-finput-charset=UTF-8", "-fexec-charset=UTF-8")
if (-not $Slim) { $defs += "-DUI_BRIDGE_ENABLE" }

Write-Host "[1/4] windres icons + version"
& windres -c 65001 "$src\app.rc" -O coff -o "$out\app.res.o"
if ($LASTEXITCODE -ne 0) { throw "windres failed" }

Write-Host "[2/4] compile webview host (C++/COM)"
& g++ -c -O2 -Wall -Wextra -Wno-unknown-pragmas `
      -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0601 -DWINVER=0x0601 `
      -Ithird_party\webview2 "$src\webview.cpp" -o "$out\webview.o"
if ($LASTEXITCODE -ne 0) { throw "g++ failed (webview.cpp)" }

Write-Host "[3/4] compile + link ($exe)"
$files = @("$src\main.c", "$src\md.c")
if (-not $Slim) { $files += "$src\bridge.c" }
& gcc -O2 -municode -mwindows -Wall -Wextra -Wno-unused-parameter `
     @defs @files "$out\webview.o" "$out\app.res.o" -o "$out\$exe" `
     -lcomctl32 -lshlwapi -lws2_32 -lgdi32 -luser32 -lshell32 -lole32 -lcomdlg32 `
     -ladvapi32 -luuid -loleaut32 -lstdc++ -static -static-libgcc -static-libstdc++
if ($LASTEXITCODE -ne 0) { throw "gcc failed" }

Write-Host "[4/4] done: $out\$exe"
Get-Item "$out\$exe" | Select-Object Name, Length, LastWriteTime | Format-List

if ($Dist) {
    $ver = (Get-Item "$out\MarkNote.exe").VersionInfo.ProductVersion
    if ($ver -match '^(\d+\.\d+\.\d+)\.0$') { $ver = $Matches[1] }
    $distDir = Join-Path $root "dist\MarkNote-$ver"
    if (Test-Path $distDir) { Remove-Item $distDir -Recurse -Force }
    New-Item -ItemType Directory -Force -Path "$distDir\web" | Out-Null
    Copy-Item "$out\MarkNote.exe", "$out\MarkNote-slim.exe" $distDir -Force
    Copy-Item "$webOut\*" "$distDir\web" -Force
    Copy-Item (Join-Path $root "dist\README.txt") "$distDir\README.txt" -Force -ErrorAction SilentlyContinue
    $zip = Join-Path $root "dist\MarkNote-$ver-win64.zip"
    if (Test-Path $zip) { Remove-Item $zip -Force }
    Compress-Archive -Path "$distDir\*" -DestinationPath $zip -Force
    Write-Host "packaged: $zip"
}
