# Installs Play! as a user would, runs a program with each renderer, checks its
# picture, and removes it. Needs the software graphics drivers that
# build-windows.yaml sets up (MESA_DIR, MESA_DRIVER and VULKAN_DRIVERS_KEY).
#
# Usage: try_windows_app.ps1 <installer.exe> <directory of Play.pdb> [-StartsPaused]
#
# -StartsPaused: builds with the debugger don't run the program by themselves
param([Parameter(Mandatory)][string]$Installer, [Parameter(Mandatory)][string]$Symbols, [switch]$StartsPaused)

$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type -Namespace Native -Name User32 -MemberDefinition @'
public struct RECT { public int Left, Top, Right, Bottom; }
[DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr window, out RECT rect);
[DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr window, IntPtr after, int x, int y, int cx, int cy, uint flags);
'@

# As on a user's system, the app only finds what the installer put there
Remove-Item env:QT_* -ErrorAction SilentlyContinue
$env:PATH = "C:\Windows\System32;C:\Windows;" + (Split-Path (Get-Command python).Source)

$programs = Resolve-Path "tests\bench"

# Has Windows keep a dump of each crash
$dumpsPath = "$env:RUNNER_TEMP\dumps"
$dumpsKey = "HKLM:\SOFTWARE\Microsoft\Windows\Windows Error Reporting\LocalDumps\Play.exe"
New-Item -ItemType Directory -Force $dumpsPath | Out-Null
New-Item $dumpsKey -Force | Out-Null
New-ItemProperty $dumpsKey -Name DumpFolder -Value $dumpsPath -Force | Out-Null
New-ItemProperty $dumpsKey -Name DumpType -Value 2 -PropertyType DWord -Force | Out-Null

function Show-Crash
{
	Start-Sleep 5
	$debugger = "${env:ProgramFiles(x86)}\Windows Kits\10\Debuggers\x64\cdb.exe"
	foreach($dump in Get-ChildItem $dumpsPath)
	{
		if(Test-Path $debugger) { & $debugger -z $dump.FullName -y (Resolve-Path $Symbols) -lines -c ".ecxr;kc 60;lm;q" | Write-Host }
		else { Write-Host "Crashed: no debugger to read $dump" }
	}
}

# Saves a picture of the screen, and tells if the app's window shows the program
function Test-Picture($app, $name)
{
	$screen = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
	$picture = New-Object System.Drawing.Bitmap $screen.Width, $screen.Height
	[System.Drawing.Graphics]::FromImage($picture).CopyFromScreen(0, 0, 0, 0, $picture.Size)
	$picture.Save("$PWD\app_$name.png", [System.Drawing.Imaging.ImageFormat]::Png)
	$rect = New-Object Native.User32+RECT
	$null = [Native.User32]::GetWindowRect($app.MainWindowHandle, [ref]$rect)
	$middle = New-Object System.Drawing.Rectangle ([int](($rect.Left + $rect.Right) / 2) - 200), ([int](($rect.Top + $rect.Bottom) / 2) - 150), 400, 300
	$picture.Clone($middle, [System.Drawing.Imaging.PixelFormat]::Format24bppRgb).Save("$PWD\app.bmp", [System.Drawing.Imaging.ImageFormat]::Bmp)
	python .github/CI_MISC/check_picture.py app.bmp | Write-Host
	return $LASTEXITCODE -eq 0
}

function Try-App($name, $renderer, $mustDraw)
{
	Write-Host "== $name"
	# Quitting mustn't ask for a confirmation
	New-Item -ItemType Directory -Force $dataPath | Out-Null
	@"
<Config>
	<Preference Name="video.gshandler" Type="integer" Value="$renderer"/>
	<Preference Name="ui.showexitconfirmation" Type="boolean" Value="false"/>
</Config>
"@ | Set-Content "$dataPath\config.xml"

	$app = Start-Process "$installPath\Play.exe" -ArgumentList "--elf", "`"$programs\gs_scenes.elf`"" -PassThru
	$null = $app.Handle # Or there's no exit code
	Start-Sleep 15
	$app.Refresh()
	if($app.HasExited) { Show-Crash; throw "${name}: stopped, exit code $($app.ExitCode)" }
	if($app.MainWindowHandle -eq 0) { throw "${name}: no window" }
	Write-Host "Window: $($app.MainWindowTitle)"
	$app.Modules | Where-Object ModuleName -Match "^(vcruntime|msvcp|vulkan|opengl32)" | ForEach-Object { Write-Host "  $($_.FileName)" }

	# On top of the runner's own windows (don't move, don't resize)
	$null = [Native.User32]::SetWindowPos($app.MainWindowHandle, [IntPtr](-1), 0, 0, 0, 0, 3)
	Start-Sleep 2
	# The key can be lost, if another window takes the focus
	$tries = if($StartsPaused) { 4 } else { 1 }
	for($try = 1; $try -le $tries; $try++)
	{
		if($StartsPaused)
		{
			$null = (New-Object -ComObject WScript.Shell).AppActivate($app.Id)
			Start-Sleep 1
			[System.Windows.Forms.SendKeys]::SendWait("^r")
			Start-Sleep 6
		}
		if(Test-Picture $app $name) { break }
		if($mustDraw -and ($try -eq $tries)) { throw "${name}: no picture" }
		if(!$mustDraw) { break }
	}

	$null = $app.CloseMainWindow()
	if(!$app.WaitForExit(20000)) { $app.Kill(); throw "${name}: didn't quit" }
	if($app.ExitCode -ne 0) { Show-Crash; throw "${name}: exit code $($app.ExitCode)" }
}

Start-Process $Installer -ArgumentList "/S" -Wait
$installPath = @("$env:ProgramFiles\Play", "${env:ProgramFiles(x86)}\Play") | Where-Object { Test-Path "$_\Play.exe" }
if(!$installPath) { throw "Not installed" }
Write-Host "Installed in $installPath"
$dataPath = "$([Environment]::GetFolderPath('MyDocuments'))\Play Data Files"

Try-App "vulkan" 1 $true

# From here on Vulkan has no device, so it falls back
Remove-ItemProperty $env:VULKAN_DRIVERS_KEY -Name $env:MESA_DRIVER
Try-App "no_driver" 1 $false
Copy-Item "$env:MESA_DIR\opengl32.dll", "$env:MESA_DIR\libgallium_wgl.dll" $installPath
# Not on Direct3D 12, which needs a graphics driver too
$env:GALLIUM_DRIVER = "llvmpipe"
Try-App "opengl" 1 $true
Remove-Item "$installPath\opengl32.dll", "$installPath\libgallium_wgl.dll"

# _?= has it wait for the end, but leaves the uninstaller there
Start-Process "$installPath\uninstall.exe" -ArgumentList "/S", "_?=$installPath" -Wait
$left = Get-ChildItem $installPath -ErrorAction SilentlyContinue | Where-Object Name -ne "uninstall.exe"
if($left) { throw "Left after uninstalling: $left" }
Write-Host "The app works."
