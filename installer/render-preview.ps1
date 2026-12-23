param(
    [string]$Installer = "$PSScriptRoot/dist/TheBigRadVIoSetup.exe",
    [string]$Output = "$PSScriptRoot/../build/visual-preview"
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Windows.Forms,System.Drawing,System.Web.Extensions
[Windows.Forms.Application]::EnableVisualStyles()
[Windows.Forms.Application]::SetCompatibleTextRenderingDefault($false)
$assembly = [Reflection.Assembly]::LoadFrom((Resolve-Path -LiteralPath $Installer).Path)
$type = $assembly.GetType('Setup')
$fields = [Reflection.BindingFlags]'Instance,NonPublic'
$form = [Activator]::CreateInstance($type)
New-Item -ItemType Directory -Path $Output -Force | Out-Null
try {
    $form.StartPosition = [Windows.Forms.FormStartPosition]::Manual
    $form.Location = [Drawing.Point]::new(-10000, 20)
    $form.Show()
    $example = 'C:\Games\VODKA'
    $type.GetField('changing',$fields).SetValue($form,$true)
    $type.GetField('root',$fields).GetValue($form).Text = $example
    $type.GetField('game',$fields).GetValue($form).Text = 'C:\Games\Game'
    $type.GetField('changing',$fields).SetValue($form,$false)
    $serializer = New-Object System.Web.Script.Serialization.JavaScriptSerializer
    $layoutJson = '{"root":"C:\\Games\\VODKA","mods":"C:\\Games\\VODKA\\mods","installed":true,"loader":"vicehook","installedLoaderAvailable":true,"viceHook":true,"vise":true,"sourceMode":"ytmdesktop","ytmMasterVolume":75,"ytmAutoplay":true,"loaders":{"vicehook":{"installed":true,"available":true},"vise":{"installed":true,"available":true}}}'
    $layout = $serializer.Deserialize($layoutJson, $assembly.GetType('Layout'))
    $type.GetField('layout',$fields).SetValue($form,$layout)
    $language = $type.GetField('language',$fields).GetValue($form)
    foreach ($sample in @(@(0,'loaderVice','installer-en'),@(1,'loaderVise','installer-es'))) {
        $language.SelectedIndex = $sample[0]
        $null = $type.GetMethod('Translate',$fields).Invoke($form,@())
        $option = $type.GetField($sample[1],$fields).GetValue($form)
        $option.Checked = $true
        $form.PerformLayout()
        if (-not $option.Enabled -or -not $option.Checked -or
            $type.GetField('loaderAuto',$fields).GetValue($form).Enabled) { throw 'Unexpected loader state.' }
        $bitmap = [Drawing.Bitmap]::new($form.Width,$form.Height)
        try {
            $form.DrawToBitmap($bitmap,[Drawing.Rectangle]::new(0,0,$bitmap.Width,$bitmap.Height))
            $bitmap.Save((Join-Path $Output ($sample[2] + '.png')),[Drawing.Imaging.ImageFormat]::Png)
        } finally { $bitmap.Dispose() }
    }
} finally {
    $form.Dispose()
}
