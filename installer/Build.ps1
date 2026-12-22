param(
    [string]$StableSource = "$PSScriptRoot/..",
    [string]$Node = (Get-Command node.exe).Source,
    [string]$TestTempRoot = $PSScriptRoot,
    [ValidatePattern('^[a-zA-Z0-9][a-zA-Z0-9._-]*\.exe$')]
    [string]$OutputName = 'SpotifyRadioSetup.exe',
    [switch]$VerifyAudio,
    [string]$PreserveReleaseBinaries
)
$ErrorActionPreference = 'Stop'
$record = (Get-Content -LiteralPath "$PSScriptRoot/third-party/Node-runtime.txt" -Raw).Trim() -split ' '
if ((Get-FileHash -LiteralPath $Node).Hash -ne $record[1]) { throw 'Node binary does not match the verified runtime.' }
$signature = Get-AuthenticodeSignature -FilePath $Node
if ($signature.Status -ne 'Valid' -or $signature.SignerCertificate.Subject -notmatch '(^|,\s*)CN=OpenJS Foundation(,|$)') {
    throw 'The bundled runtime must carry a valid OpenJS Foundation signature.'
}
if ($PreserveReleaseBinaries) {
    if ($VerifyAudio) { throw 'Run audio verification independently when preserving published binaries.' }
    $preserved = (Resolve-Path -LiteralPath $PreserveReleaseBinaries).Path
    $approved = @{
        'audio-check.exe' = 'b09f173f7ec747afc9ce7f19912862fd2f18ce12c89cb6ef2300295464bde4ec'
        'mods/SpotifySpatialAudio.exe' = 'a199752d38a81ac5092d21002b687abdab0197cef5daa060a963f77a9bff2e66'
        'mods/SpotifyRadioMetadata.exe' = 'dadf1ef73c3acf3e5b4926c8e7fb26a191a32a2e72aff049ad48798740071a7d'
        'mods/zSpotifyRadioTrial.dll' = '36cb43375f506110af554dbf50ae09649a5bea2902bdf0416564df9ad4b59c99'
        'mods/SpotifyRadioVise.asi' = '271467eb9b1e7c7a7a66d349779cefac0c744827d71a6811d14ad3f07aa47a66'
    }
    foreach ($file in $approved.Keys) {
        if ((Get-FileHash -LiteralPath (Join-Path $preserved $file)).Hash -ne $approved[$file]) {
            throw "Unverified v2.0.0 release component: $file"
        }
    }
}
$build = Join-Path $PSScriptRoot ('build-' + [Guid]::NewGuid().ToString('N'))
$payload = Join-Path $build 'payload'
$null = New-Item -ItemType Directory -Path "$payload/engine","$PSScriptRoot/dist" -Force
$sourceRoot = (Resolve-Path -LiteralPath $StableSource).Path
if (!$PreserveReleaseBinaries) {
    Push-Location $sourceRoot
    try {
        if ($VerifyAudio) { & cmd.exe /d /c build.cmd --verify-audio }
        else { & cmd.exe /d /c build.cmd }
        if ($LASTEXITCODE -ne 0) { throw 'Could not build Spotify Radio.' }
    } finally { Pop-Location }
}
foreach ($item in 'Install.mjs','README.txt','INSTALL.txt','CREDITS.md','LICENSE') {
    Copy-Item -LiteralPath (Join-Path $sourceRoot $item) -Destination "$payload/engine"
}
$null = New-Item -ItemType Directory -Path "$payload/engine/tools"
foreach ($item in 'setup-transaction.mjs','prepare-wktt-logo.mjs','reencode-chunk.mjs') {
    Copy-Item -LiteralPath (Join-Path $sourceRoot "tools/$item") -Destination "$payload/engine/tools"
}
$assets = Join-Path $sourceRoot 'assets'
$null = New-Item -ItemType Directory -Path "$payload/engine/assets"
foreach ($file in 'SpotifyRadio.rgb','YTMusicRadio.rgb','LocalMusicRadio.rgb') {
    Copy-Item -LiteralPath (Join-Path $assets $file) -Destination "$payload/engine/assets"
}
$null = New-Item -ItemType Directory -Path "$payload/engine/mods"
$mods = if ($PreserveReleaseBinaries) { Join-Path $preserved 'mods' } else { Join-Path $sourceRoot 'build/mods' }
foreach ($item in 'zSpotifyRadioTrial.dll','SpotifyRadioVise.asi','SpotifySpatialAudio.exe','SpotifyRadioMetadata.exe') {
    Copy-Item -LiteralPath (Join-Path $mods $item) -Destination "$payload/engine/mods"
}
Copy-Item -LiteralPath (Join-Path $sourceRoot 'config/SpotifyRadio.ini') -Destination "$payload/engine/mods"
Copy-Item -LiteralPath $Node -Destination "$payload/node.exe"
Copy-Item -LiteralPath "$PSScriptRoot/third-party/NODE-LICENSE.txt" -Destination "$payload/NODE-LICENSE.txt"
Copy-Item -LiteralPath "$PSScriptRoot/src/audio-setup.mjs" -Destination "$payload/engine/audio-setup.mjs"
$build = (Resolve-Path -LiteralPath $build).Path
$check = [IO.Path]::Combine($build, 'payload', 'engine', 'audio-check.exe')
if ($PreserveReleaseBinaries) {
    Copy-Item -LiteralPath (Join-Path $preserved 'audio-check.exe') -Destination $check
    foreach ($file in $approved.Keys) {
        if ((Get-FileHash -LiteralPath (Join-Path "$payload/engine" $file)).Hash -ne $approved[$file]) {
            throw "Staged release component changed: $file"
        }
    }
} else {
    $include = (Resolve-Path -LiteralPath "$StableSource/src/spatial-radio").Path
    & "$PSScriptRoot/src/Build-AudioCheck.cmd" $include $build $check (Join-Path $sourceRoot 'build/SpotifyRadio.res')
    if ($LASTEXITCODE -ne 0) { throw 'Could not compile the standalone audio check.' }
}
Copy-Item -LiteralPath "$sourceRoot/src/vise-sdk/LICENSE" -Destination "$payload/VISE-LICENSE.txt"
Copy-Item -LiteralPath "$sourceRoot/src/third-party/RadioVolume-LICENSE.txt" -Destination "$payload/RadioVolume-LICENSE.txt"
$zip = "$build/payload.zip"
Compress-Archive -Path "$payload/*" -DestinationPath $zip
$csc = "$env:WINDIR/Microsoft.NET/Framework64/v4.0.30319/csc.exe"
$exe = [IO.Path]::Combine($PSScriptRoot, 'dist', $OutputName)
$zip = (Resolve-Path -LiteralPath $zip).Path
$source = (Resolve-Path -LiteralPath "$PSScriptRoot/src/Setup.cs").Path
$manifest = (Resolve-Path -LiteralPath "$PSScriptRoot/src/Setup.manifest").Path
$icon = Join-Path $assets 'SpotifyRadio.ico'
$artwork = Join-Path $assets 'SpotifyRadio.png'
& $csc /nologo /warnaserror /optimize+ /target:winexe /platform:x64 /codepage:65001 "/out:$exe" "/win32manifest:$manifest" "/win32icon:$icon" "/resource:$artwork,SpotifyRadio.BrandArtwork" "/resource:$zip,SpotifyRadio.Payload" /r:System.Windows.Forms.dll /r:System.Drawing.dll /r:System.IO.Compression.dll /r:System.IO.Compression.FileSystem.dll /r:System.Web.Extensions.dll $source (Join-Path $sourceRoot 'src\common\RunnerIdentity.cs') (Join-Path $sourceRoot 'src\common\Brand.cs')
if ($LASTEXITCODE -ne 0) { throw 'Could not compile the GUI.' }
$temp = Join-Path $TestTempRoot ('sr-' + [Guid]::NewGuid().ToString('N').Substring(0,12))
$null = New-Item -ItemType Directory -Path $temp
$originalTemp = $env:TEMP
$originalTmp = $env:TMP
try {
    $env:TEMP = $env:TMP = $temp
    $testError = Join-Path $build 'self-test.error'
    $test = Start-Process -FilePath $exe -ArgumentList '--self-test' -WindowStyle Hidden -Wait -PassThru -RedirectStandardError $testError
    if ($test.ExitCode -ne 0) { throw "Installer self-test failed: $($test.ExitCode) $(Get-Content -LiteralPath $testError -Raw)" }
} finally {
    $env:TEMP = $originalTemp
    $env:TMP = $originalTmp
    for ($attempt = 0; $attempt -lt 5 -and (Test-Path -LiteralPath $temp); $attempt++) {
        try { Remove-Item -LiteralPath $temp -Recurse -Force -ErrorAction Stop }
        catch {
            if ($attempt -eq 4) { throw }
            Start-Sleep -Milliseconds 250
        }
    }
}
Get-FileHash -LiteralPath $exe
