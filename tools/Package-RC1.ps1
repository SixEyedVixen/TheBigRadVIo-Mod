$ErrorActionPreference = 'Stop'
$project = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
$build = (Resolve-Path -LiteralPath (Join-Path $project 'build')).Path
$installer = Join-Path $project 'installer/dist/TheBigRadVIoSetup.exe'
$mods = Join-Path $project 'build/mods'
if (-not (Test-Path -LiteralPath $installer)) { throw 'Build the installer before packaging.' }
$binaryNames = @('zTheBigRadVIo.dll', 'TheBigRadVIoVise.asi', 'TheBigRadVIoAudio.exe', 'TheBigRadVIoMetadata.exe', 'TheBigRadVIo.ini')
foreach ($name in $binaryNames) {
    if (-not (Test-Path -LiteralPath (Join-Path $mods $name))) { throw "Missing compiled payload: $name" }
}

$stamp = [Guid]::NewGuid().ToString('N')
$stage = Join-Path $build ('rc1-package-stage-' + $stamp)
$source = Join-Path $stage 'source'
$package = Join-Path $stage 'package'
$archiveName = 'TheBigRadVIo-v2.0.0-rc.1-PR5-Community.zip'
$archive = Join-Path $build $archiveName
$sourceZip = Join-Path $stage 'TheBigRadVIo-source.zip'
$resolvedStage = [IO.Path]::GetFullPath($stage)
if (-not $resolvedStage.StartsWith($build + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)) {
    throw 'Temporary package path escaped the build directory.'
}

try {
    $null = New-Item -ItemType Directory -Path $source, (Join-Path $package 'binaries/mods'), (Join-Path $package 'docs') -Force
    foreach ($name in @('build.cmd', 'Install.mjs', 'README.txt', 'INSTALL.txt', 'LICENSE')) {
        Copy-Item -LiteralPath (Join-Path $project $name) -Destination (Join-Path $source $name)
    }
    foreach ($name in @('assets', 'config', 'docs', 'src', 'tools')) {
        Copy-Item -LiteralPath (Join-Path $project $name) -Destination $source -Recurse
    }
    $null = New-Item -ItemType Directory -Path (Join-Path $source 'installer') -Force
    foreach ($name in @('Build.ps1', 'Verify.ps1', 'README.md')) {
        Copy-Item -LiteralPath (Join-Path $project "installer/$name") -Destination (Join-Path $source 'installer')
    }
    Copy-Item -LiteralPath (Join-Path $project 'installer/src') -Destination (Join-Path $source 'installer') -Recurse
    Copy-Item -LiteralPath (Join-Path $project 'installer/third-party') -Destination (Join-Path $source 'installer') -Recurse
    Compress-Archive -Path (Join-Path $source '*') -DestinationPath $sourceZip -CompressionLevel Optimal

    Copy-Item -LiteralPath $installer -Destination (Join-Path $package 'TheBigRadVIoSetup.exe')
    Copy-Item -LiteralPath $sourceZip -Destination (Join-Path $package 'TheBigRadVIo-source.zip')
    foreach ($name in $binaryNames) {
        Copy-Item -LiteralPath (Join-Path $mods $name) -Destination (Join-Path $package "binaries/mods/$name")
    }
    foreach ($name in @('README.txt', 'INSTALL.txt', 'LICENSE')) {
        Copy-Item -LiteralPath (Join-Path $project $name) -Destination $package
    }
    foreach ($name in @('Community-rc1.md', 'PR5-sardinecat-integration.md', 'Native-metadata-experimental.md', 'NativeMetadata-TESTING.txt')) {
        Copy-Item -LiteralPath (Join-Path $project "docs/$name") -Destination (Join-Path $package 'docs')
    }
    $entries = @()
    foreach ($relative in @('TheBigRadVIoSetup.exe', 'TheBigRadVIo-source.zip') +
        ($binaryNames | ForEach-Object { "binaries/mods/$_" })) {
        $file = Join-Path $package $relative
        $entries += ('{0}  {1}' -f (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash.ToLowerInvariant(), $relative.Replace('\', '/'))
    }
    [IO.File]::WriteAllText((Join-Path $package 'SHA256SUMS.txt'), (($entries -join "`r`n") + "`r`n"), [Text.UTF8Encoding]::new($false))
    if (Test-Path -LiteralPath $archive) { throw "Refusing to overwrite existing package: $archive" }
    Compress-Archive -Path (Join-Path $package '*') -DestinationPath $archive -CompressionLevel Optimal
    $hash = (Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash.ToLowerInvariant()
    [IO.File]::WriteAllText($archive + '.sha256', "$hash  $archiveName`r`n", [Text.UTF8Encoding]::new($false))

    $zip = [IO.Compression.ZipFile]::OpenRead($archive)
    try {
        $entryNames = @($zip.Entries | ForEach-Object { $_.FullName.Replace('\', '/') })
        foreach ($required in @('TheBigRadVIoSetup.exe', 'TheBigRadVIo-source.zip', 'SHA256SUMS.txt', 'INSTALL.txt',
                                'binaries/mods/zTheBigRadVIo.dll', 'binaries/mods/TheBigRadVIoVise.asi',
                                'binaries/mods/TheBigRadVIoAudio.exe', 'binaries/mods/TheBigRadVIoMetadata.exe',
                                'binaries/mods/TheBigRadVIo.ini', 'docs/PR5-sardinecat-integration.md')) {
            if ($required -notin $entryNames) { throw "Package entry is missing: $required" }
        }
    } finally { $zip.Dispose() }
    Get-Item -LiteralPath $archive, ($archive + '.sha256') | Select-Object FullName, Length
    Get-Content -LiteralPath ($archive + '.sha256')
} finally {
    $resolved = [IO.Path]::GetFullPath($stage)
    if ($resolved.StartsWith($build + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase) -and
        [IO.Path]::GetFileName($resolved).StartsWith('rc1-package-stage-', [StringComparison]::Ordinal)) {
        [IO.Directory]::Delete($resolved, $true)
    }
}
