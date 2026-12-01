param(
    [ValidateSet('x64', 'x86', 'arm64')]
    [string]$Arch = 'x64',
    [ValidateSet('auto', 'msvc', 'clang')]
    [string]$Toolchain = 'auto',
    [switch]$Package
)

$ErrorActionPreference = 'Stop'
$Root = $PSScriptRoot
$OutDir = Join-Path $Root "build\$Arch"
New-Item -ItemType Directory -Path $OutDir -Force | Out-Null

function Initialize-MsvcEnv {
    param([string]$TargetArch)
    $expectedVcArch = switch ($TargetArch) {
        'x64'   { 'x64' }
        'x86'   { 'x86' }
        'arm64' { 'arm64' }
    }
    if ((Get-Command cl.exe -ErrorAction SilentlyContinue) -and ($env:VSCMD_ARG_TGT_ARCH -eq $expectedVcArch)) {
        return $true
    }

    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (-not (Test-Path $vswhere)) {
        return $false
    }

    $vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2>$null
    if (-not $vsPath) {
        $vsPath = & $vswhere -latest -products * -property installationPath 2>$null
    }
    if (-not $vsPath) {
        return $false
    }

    $vcvarsall = Join-Path $vsPath 'VC\Auxiliary\Build\vcvarsall.bat'
    if (-not (Test-Path $vcvarsall)) {
        return $false
    }

    $vcArch = switch ($TargetArch) {
        'x64'   { 'amd64' }
        'x86'   { 'amd64_x86' }
        'arm64' { 'amd64_arm64' }
    }

    $dump = & cmd.exe /c "`"$vcvarsall`" $vcArch >nul && set"
    if ($LASTEXITCODE -ne 0) {
        return $false
    }
    foreach ($line in $dump) {
        if ($line -match '^([^=]+)=(.*)$') {
            [Environment]::SetEnvironmentVariable($matches[1], $matches[2], 'Process')
        }
    }
    return [bool](Get-Command cl.exe -ErrorAction SilentlyContinue)
}

if ($Toolchain -eq 'auto') {
    if (Initialize-MsvcEnv -TargetArch $Arch) {
        $Toolchain = 'msvc'
    } elseif (Get-Command clang.exe -ErrorAction SilentlyContinue) {
        $Toolchain = 'clang'
    } else {
        throw 'No C toolchain found (tried MSVC cl.exe / vswhere and clang.exe).'
    }
} elseif ($Toolchain -eq 'msvc') {
    if (-not (Initialize-MsvcEnv -TargetArch $Arch)) {
        throw "MSVC toolchain not found for arch $Arch."
    }
} elseif ($Toolchain -eq 'clang') {
    if (-not $env:LIB) {
        [void](Initialize-MsvcEnv -TargetArch $Arch)
    }
}

$SrcDir = Join-Path $Root 'src'
$SetupRes = Join-Path $OutDir 'setup.res'
$CopyPathExe = Join-Path $OutDir 'copypath.exe'
$SetupExe = Join-Path $OutDir 'setup.exe'

if ($Toolchain -eq 'msvc') {
    $linkMachine = switch ($Arch) {
        'x64'   { '/MACHINE:X64' }
        'x86'   { '/MACHINE:X86' }
        'arm64' { '/MACHINE:ARM64' }
    }

    $cflags = @('/nologo', '/TC', '/O2', '/Oi', '/GS-', '/Gy', '/Gw', '/GR-', '/EHa-', '/W4', '/WX', "/I$SrcDir")
    $lflags = @('/NOLOGO', '/NODEFAULTLIB', '/SUBSYSTEM:WINDOWS', '/ENTRY:wWinMainCRTStartup',
                '/OPT:REF', '/OPT:ICF=10', '/DEBUG:NONE', '/INCREMENTAL:NO', '/MERGE:.rdata=.text', $linkMachine)

    & rc.exe /nologo /fo $SetupRes (Join-Path $SrcDir 'setup.rc')
    if ($LASTEXITCODE -ne 0) { throw 'rc.exe failed' }

    & cl.exe @cflags "/Fo$OutDir\" (Join-Path $SrcDir 'copypath.c') /link @lflags "/OUT:$CopyPathExe" kernel32.lib user32.lib shell32.lib ole32.lib
    if ($LASTEXITCODE -ne 0) { throw 'copypath.exe build failed' }

    & cl.exe @cflags "/Fo$OutDir\" (Join-Path $SrcDir 'setup.c') (Join-Path $SrcDir 'lang.c') /link @lflags "/OUT:$SetupExe" $SetupRes kernel32.lib user32.lib advapi32.lib shell32.lib comctl32.lib gdi32.lib
    if ($LASTEXITCODE -ne 0) { throw 'setup.exe build failed' }
} else {
    $targetTriple = switch ($Arch) {
        'x64'   { 'x86_64-pc-windows-msvc' }
        'x86'   { 'i686-pc-windows-msvc' }
        'arm64' { 'aarch64-pc-windows-msvc' }
    }

    if (Get-Command llvm-rc.exe -ErrorAction SilentlyContinue) {
        & llvm-rc.exe /fo $SetupRes (Join-Path $SrcDir 'setup.rc')
    } elseif (Get-Command rc.exe -ErrorAction SilentlyContinue) {
        & rc.exe /nologo /fo $SetupRes (Join-Path $SrcDir 'setup.rc')
    } else {
        throw 'Neither llvm-rc.exe nor rc.exe found.'
    }
    if ($LASTEXITCODE -ne 0) { throw 'Resource compilation failed' }

    $cflags = @("--target=$targetTriple", '-O2', '-fno-stack-protector', '-fno-asynchronous-unwind-tables',
                '-ffunction-sections', '-fdata-sections', '-Wall', '-Wextra', '-Werror', "-I$SrcDir")
    $lflags = @('-fuse-ld=lld', '-Wl,/NODEFAULTLIB', '-Wl,/SUBSYSTEM:WINDOWS', '-Wl,/ENTRY:wWinMainCRTStartup',
                '-Wl,/OPT:REF', '-Wl,/OPT:ICF', '-Wl,/DEBUG:NONE', '-Wl,/MERGE:.rdata=.text')

    & clang.exe @cflags @lflags -o $CopyPathExe (Join-Path $SrcDir 'copypath.c') -lkernel32 -luser32 -lshell32 -lole32
    if ($LASTEXITCODE -ne 0) { throw 'copypath.exe build failed' }

    & clang.exe @cflags @lflags -o $SetupExe (Join-Path $SrcDir 'setup.c') (Join-Path $SrcDir 'lang.c') "-Wl,$SetupRes" -lkernel32 -luser32 -ladvapi32 -lshell32 -lcomctl32 -lgdi32
    if ($LASTEXITCODE -ne 0) { throw 'setup.exe build failed' }
}

Copy-Item (Join-Path $Root 'lang.ini') (Join-Path $OutDir 'lang.ini') -Force

Get-Item $CopyPathExe, $SetupExe | ForEach-Object {
    Write-Host ("Built {0}: {1} bytes" -f $_.Name, $_.Length)
}

if ($Package) {
    $DistDir = Join-Path $Root 'dist'
    $StageDir = Join-Path $OutDir 'stage'
    New-Item -ItemType Directory -Path $DistDir, $StageDir -Force | Out-Null
    Copy-Item $CopyPathExe, $SetupExe, (Join-Path $Root 'lang.ini'), (Join-Path $Root 'README.md'), (Join-Path $Root 'README.zh-CN.md'), (Join-Path $Root 'LICENSE') $StageDir -Force
    $ZipPath = Join-Path $DistDir "CopyFullPath-win-$Arch.zip"
    if (Test-Path $ZipPath) { Remove-Item $ZipPath -Force }
    Compress-Archive -Path "$StageDir\*" -DestinationPath $ZipPath -CompressionLevel Optimal
    Write-Host "Packaged: $ZipPath"
}
