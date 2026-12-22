param(
    [string]$Verifier = (Join-Path $PSScriptRoot '../build/verify-local.exe'),
    [ValidateRange(100, 10000)]
    [int]$TransportTrackMs = 6000
)
$ErrorActionPreference = 'Stop'
$verifierPath = (Resolve-Path -LiteralPath $Verifier).Path
$parent = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '../build')).Path
$fixture = Join-Path $parent ('audio-test-' + [Guid]::NewGuid().ToString('N'))

function Write-SilentWav([string]$Path, [int]$Milliseconds) {
    $dataBytes = [int][Math]::Floor(44.1 * $Milliseconds) * 4
    $stream = [IO.File]::Open($Path, [IO.FileMode]::CreateNew)
    $writer = [IO.BinaryWriter]::new($stream)
    try {
        $writer.Write([Text.Encoding]::ASCII.GetBytes('RIFF'))
        $writer.Write([int](36 + $dataBytes))
        $writer.Write([Text.Encoding]::ASCII.GetBytes('WAVEfmt '))
        $writer.Write([int]16)
        $writer.Write([Int16]1)
        $writer.Write([Int16]2)
        $writer.Write([int]44100)
        $writer.Write([int]176400)
        $writer.Write([Int16]4)
        $writer.Write([Int16]16)
        $writer.Write([Text.Encoding]::ASCII.GetBytes('data'))
        $writer.Write([int]$dataBytes)
        $writer.Write([byte[]]::new($dataBytes))
    } finally { $writer.Dispose() }
}

try {
    foreach ($folder in 'mixed', 'mixed/nested', 'bad', 'empty', 'silent') {
        New-Item -ItemType Directory -Path (Join-Path $fixture $folder) -Force | Out-Null
    }
    Write-SilentWav (Join-Path $fixture 'mixed/02-first.wav') 4000
    Write-SilentWav (Join-Path $fixture 'mixed/nested/03-second.wav') 4000
    Write-SilentWav (Join-Path $fixture 'silent/01-silent.wav') $TransportTrackMs
    [IO.File]::WriteAllBytes((Join-Path $fixture 'mixed/01-damaged.wav'), [byte[]](1,2,3))
    [IO.File]::WriteAllBytes((Join-Path $fixture 'bad/01-damaged.wav'), [byte[]](1,2,3))
    [IO.File]::WriteAllBytes((Join-Path $fixture 'bad/02-damaged.ogg'), [byte[]](79,103,103,83,0,1,2,3))
    $folderPath = Join-Path $fixture 'silent'
    [IO.File]::WriteAllText((Join-Path $fixture 'SpotifyRadio.ini'),
        "[Source]`r`nMode=folder`r`nFolder=$folderPath`r`n", [Text.Encoding]::Unicode)
    & $verifierPath $fixture
    if ($LASTEXITCODE -ne 0) { throw "Audio verifier exited with $LASTEXITCODE." }
} finally {
    if (Test-Path -LiteralPath $fixture) {
        $resolved = (Resolve-Path -LiteralPath $fixture).Path
        if ([IO.Path]::GetDirectoryName($resolved) -ieq $parent -and
            [IO.Path]::GetFileName($resolved) -match '^audio-test-[a-f0-9]{32}$') {
            Remove-Item -LiteralPath $resolved -Recurse -Force
        }
    }
}
