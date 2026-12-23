param([Parameter(Mandatory=$true)][string]$GameFolder)
$ErrorActionPreference = 'Stop'
$work = Join-Path $PSScriptRoot ('verification-' + [Guid]::NewGuid().ToString('N'))
$temp = Join-Path $work 'temp'
$game = Join-Path $work 'game'
$null = New-Item -ItemType Directory -Path "$game/data/ttdb/ui",$temp -Force
$paths = @('data.rpf','data/ttdb/ui/ttdb_ui.ttpf')
foreach ($name in $paths) {
    $from = Join-Path $GameFolder $name
    if (Test-Path -LiteralPath "$from.thebigradvio-original") { $from += '.thebigradvio-original' }
    Copy-Item -LiteralPath $from -Destination (Join-Path $game $name)
}
function Digest($file) { (Get-FileHash -LiteralPath $file).Hash }
$original = $paths | ForEach-Object { Digest (Join-Path $game $_) }
$exe = Join-Path $PSScriptRoot 'dist/TheBigRadVIoSetup.exe'
$assembly = [Reflection.Assembly]::LoadFrom($exe)
$driver = [Activator]::CreateInstance($assembly.GetType('Engine'), $true)
$processSource = Join-Path $work 'ProcessFixture.cs'
Set-Content -LiteralPath $processSource -Value 'class ProcessFixture { static void Main() { System.Threading.Thread.Sleep(25000); } }' -Encoding ascii
$fixtureExe = Join-Path $work 'larp.exe'
$csc = "$env:WINDIR/Microsoft.NET/Framework64/v4.0.30319/csc.exe"
& $csc /nologo /target:winexe /platform:x64 "/out:$fixtureExe" $processSource
if ($LASTEXITCODE -ne 0) { throw 'Could not compile the process fixture.' }
function RunEngine($action,$root,$gameFolder) {
    $driver.Run($action,$root,$gameFolder,$null)
}
$originalTemp = $env:TEMP
$originalTmp = $env:TMP
$originalPath = $env:PATH
try {
    $env:TEMP = $temp
    $env:TMP = $temp
    $env:PATH = "$env:SystemRoot\System32"
    foreach ($kind in 'root','bin') {
        $root = Join-Path $work "LARP $kind é"
        $mods = if ($kind -eq 'bin') { "$root/bin/mods" } else { "$root/mods" }
        $null = New-Item -ItemType Directory -Path $mods,"$root/bin" -Force
        Copy-Item -LiteralPath $fixtureExe -Destination "$root/bin/larp.exe"
        $pe = [byte[]]::new(128)
        [BitConverter]::GetBytes([uint16]0x5a4d).CopyTo($pe, 0)
        [BitConverter]::GetBytes([uint32]64).CopyTo($pe, 60)
        [BitConverter]::GetBytes([uint32]0x4550).CopyTo($pe, 64)
        [BitConverter]::GetBytes([uint16]0x8664).CopyTo($pe, 68)
        [BitConverter]::GetBytes([uint16]0x2000).CopyTo($pe, 86)
        [BitConverter]::GetBytes([uint16]0x20b).CopyTo($pe, 88)
        [IO.File]::WriteAllBytes("$mods/ViceHook.dll", $pe)
        Set-Content -LiteralPath "$mods/OtherMod.asi" -Value 'Independent fixture'
        $other = Digest "$mods/OtherMod.asi"
        $status = RunEngine 'status' $root $null | ConvertFrom-Json
        if ($status.installed -or !$status.viceHook -or $status.mods -ne (Resolve-Path $mods).Path) {
            throw "Incorrect initial status for $kind."
        }
        RunEngine 'install' $root $game
        $status = RunEngine 'status' $root $null | ConvertFrom-Json
        if (!$status.installed) { throw 'Installation status not detected.' }
        $patch = $paths | ForEach-Object { Digest (Join-Path $game $_) }
        Add-Content -LiteralPath "$mods/TheBigRadVIo.ini" -Value '# fixture user setting'
        $ini = Digest "$mods/TheBigRadVIo.ini"
        RunEngine 'update' $root $null
        if ((Digest "$mods/TheBigRadVIo.ini") -ne $ini -or
            (Compare-Object $patch ($paths | ForEach-Object { Digest (Join-Path $game $_) }))) {
            throw 'Update changed configuration or resources.'
        }
        if ($kind -eq 'bin') {
            $fake = Start-Process -FilePath "$root/bin/larp.exe" -WindowStyle Hidden -PassThru
            try {
                if ((Get-Process -Id $fake.Id).ProcessName -ne 'larp') { throw 'Process fixture did not start.' }
                $blocked = $false
                try { RunEngine 'audio' $root $null } catch {
                    if ($_.Exception.Message -notmatch 'Setup stopped before making changes') { throw }
                    $blocked = $true
                }
                if (!$blocked -or (Digest "$mods/TheBigRadVIo.ini") -ne $ini) { throw 'Audio setup was not blocked.' }
            } finally {
                if (!$fake.HasExited) { Stop-Process -Id $fake.Id }
            }
        }
        Remove-Item -LiteralPath "$mods/ViceHook.dll"
        RunEngine 'uninstall' $root $null
        if ((Compare-Object $original ($paths | ForEach-Object { Digest (Join-Path $game $_) })) -or
            (Digest "$mods/OtherMod.asi") -ne $other -or (Digest "$mods/TheBigRadVIo.ini") -ne $ini -or
            (Compare-Object @('OtherMod.asi', 'TheBigRadVIo.ini') @(Get-ChildItem $mods -Name))) {
            throw 'Uninstall did not preserve the independent mod and original resources.'
        }
        Write-Host "Verified $kind layout."
    }
    foreach ($name in $paths) { Remove-Item -LiteralPath (Join-Path $game $name) }
} finally {
    $driver.Dispose()
    $env:TEMP = $originalTemp
    $env:TMP = $originalTmp
    $env:PATH = $originalPath
}
