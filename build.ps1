[CmdletBinding()]
param(
    [ValidateSet('App','Check','UI','QA','All')][string]$Target='App',
    [switch]$Stage,
    [switch]$CleanBuild
)
$ErrorActionPreference='Stop'
$root=$PSScriptRoot
$native=Join-Path $root 'native'
# A fresh checkout is self-contained. Developer output overrides are local
# to the checkout, ignored by Git and never read by the application.
$outputFile=Join-Path $root '.framecapture-output.local'
$outputDir=if(Test-Path -LiteralPath $outputFile -PathType Leaf){[IO.File]::ReadAllText($outputFile).Trim()}
if(!$outputDir){$outputDir='out'}
$dest=[IO.Path]::GetFullPath([IO.Path]::Combine($root,$outputDir))
$build=Join-Path $dest 'build'
$checks=Join-Path $dest 'checks'
New-Item -Force -ItemType Directory -Path $build,$checks | Out-Null
if (!$env:VCToolsInstallDir) {
    $vswhere=Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    $vs=& $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (!$vs) { throw 'Install the x64 C++ build tools and Windows 11 SDK.' }
    & (Join-Path $vs 'Common7\Tools\Launch-VsDevShell.ps1') -SkipAutomaticLocation -Arch amd64 -HostArch amd64 | Out-Null
}
if ($env:VSCMD_ARG_TGT_ARCH -ne 'x64') { throw 'Use an x64 developer shell.' }
function Invoke-Compiler([string]$tool,[string[]]$flags) {
    & $tool @flags
    if($LASTEXITCODE -ne 0) { throw "$tool returned $LASTEXITCODE" }
}
function Test-Rebuild([string]$file,[string[]]$inputs) {
    if($CleanBuild -or !(Test-Path -LiteralPath $file)) { return $true }
    $mtime=(Get-Item -LiteralPath $file).LastWriteTimeUtc
    foreach($item in $inputs) {
        if((Get-Item -LiteralPath $item).LastWriteTimeUtc -gt $mtime) { return $true }
    }
    return $false
}
Push-Location $native
try {
    $shaders=@()
    foreach($entry in 'vertex','luma','chroma','preview') {
        $profile=if($entry -eq 'vertex'){'vs_5_0'}else{'ps_5_0'}
        $inc=Join-Path $build "$entry.inc"
        if(Test-Rebuild $inc @('color.hlsl',$PSCommandPath)) {
            Invoke-Compiler fxc.exe @('/nologo','/O3','/Qstrip_debug','/Qstrip_reflect','/T',$profile,'/E',$entry,'/Fh',$inc,'/Vn',"g_$entry",'color.hlsl')
        }
        $shaders+=$inc
    }
    $general=@('/nologo','/std:c++20','/permissive-','/Zc:__cplusplus','/EHsc','/utf-8','/DUNICODE','/D_UNICODE','/O2','/Gy','/Gw','/MT','/W4','/MP','/Zc:inline','/guard:cf',"/I$build",'/c')
    $libs=@('user32.lib','gdi32.lib','ole32.lib','oleaut32.lib','shell32.lib','shlwapi.lib','runtimeobject.lib','windowsapp.lib','d3d11.lib','dxgi.lib','mfplat.lib','mfreadwrite.lib','mfuuid.lib','mf.lib','avrt.lib','uuid.lib','dwmapi.lib','comctl32.lib','d2d1.lib','dwrite.lib','windowscodecs.lib','comdlg32.lib','propsys.lib','advapi32.lib')
    $libs+='shcore.lib'
    $headers=@(Get-ChildItem -Filter '*.h' | ForEach-Object FullName)+@($PSCommandPath,'vendor\nvEncodeAPI.h')+$shaders
    $core=@('movie','encoder','audio','capture','cut','share')
    $targets=if($Target -eq 'All'){@('Check','UI','QA','App')}else{@($Target)}
    foreach($kind in $targets) {
        $obj=Join-Path $build $kind
        New-Item -Force -ItemType Directory -Path $obj | Out-Null
        $files=$core
        $clflags=$general+@("/Fo$obj\")
        if($kind -eq 'UI') {
            $files=@('library','paint','displays','overlay','timeline','ui_check')
            $clflags+='/DFC_TEST=1'
            $exe=Join-Path $checks 'ui_check.exe'
            $mode='/SUBSYSTEM:CONSOLE'
        }
        if($kind -eq 'Check') {
            $testShader=Join-Path $build 'scrolling.inc'
            if(Test-Rebuild $testShader @('test_scrolling.hlsl',$PSCommandPath)) {
                Invoke-Compiler fxc.exe @('/nologo','/O3','/Qstrip_debug','/Qstrip_reflect','/T','ps_5_0','/E','scrolling','/Fh',$testShader,'/Vn','g_scrolling','test_scrolling.hlsl')
            }
            $headers+=$testShader
            $files+=@('check','displays','overlay','paint','library','overlay_probe','editor','timeline','editor_check','app','tray','select','cli')
            $clflags+=@('/DFC_TEST=1','/DFC_CONTROL_CHECK=1')
            $exe=Join-Path $checks 'check.exe'
            $mode='/SUBSYSTEM:CONSOLE'
        }
        if($kind -in 'App','QA') {
            $files+=@('app','tray','paint','library','select','displays','overlay','timeline','editor','cli')
            $exe=Join-Path $dest 'FrameCapture.exe'
            if($Stage) { $exe=Join-Path $obj 'FrameCapture.exe' }
            if($kind -eq 'QA') {
                $clflags+='/DFC_TEST=1'
                $exe=Join-Path $checks 'FrameCaptureQA.exe'
            }
            $mode='/SUBSYSTEM:WINDOWS'
        }
        $objects=@()
        $todo=@()
        foreach($u in $files) {
            $o=Join-Path $obj "$u.obj"
            if(Test-Rebuild $o ($headers+@("$u.cpp"))) { $todo+="$u.cpp" }
            $objects+=$o
        }
        if($todo.Count) { Invoke-Compiler cl.exe ($clflags+$todo) }
        if($kind -in 'App','UI','QA','Check') {
            $res=Join-Path $obj 'frame.res'
            Invoke-Compiler rc.exe @('/nologo','/fo',$res,'frame.rc')
            $objects+=$res
        }
        Invoke-Compiler link.exe (@('/NOLOGO','/MACHINE:X64','/OPT:REF','/OPT:ICF','/GUARD:CF','/DYNAMICBASE','/NXCOMPAT','/HIGHENTROPYVA','/MANIFEST:EMBED',"/OUT:$exe",$mode)+$objects+$libs)
        Write-Output $exe
    }
} finally { Pop-Location }
