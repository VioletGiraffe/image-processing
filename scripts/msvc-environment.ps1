# Dot-sourced by run_tests.ps1, and by CI for its steps that start no script of ours. Puts the x64 MSVC environment
# in place, with Visual Studio's own Clang first on PATH, unless cl is already there.
# Throws when there is no Visual Studio with the C++ toolset or its setup fails.

if (-not (Get-Command cl -ErrorAction SilentlyContinue))
{
	$installerDirectory = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer'
	$vswhere = Join-Path $installerDirectory 'vswhere.exe'
	if (-not (Test-Path $vswhere)) { throw 'vswhere.exe was not found. Install Visual Studio with the C++ toolset.' }

	$visualStudio = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath |
		Select-Object -First 1
	if (-not $visualStudio) { throw 'No Visual Studio with the C++ toolset was found.' }

	# vcvars64.bat itself calls a bare vswhere.exe, which it expects on PATH
	$env:PATH += ';' + $installerDirectory
	# A child process's environment is not inherited back, so vcvars64.bat's is read out of cmd and imported
	$vcvars = Join-Path $visualStudio 'VC\Auxiliary\Build\vcvars64.bat'
	cmd /c "`"$vcvars`" >nul && set" | ForEach-Object {
		if ($_ -match '^([^=]+)=(.*)$') { Set-Item -Path "env:$($Matches[1])" -Value $Matches[2] }
	}
	if ($LASTEXITCODE -ne 0) { throw "`"$vcvars`" failed with exit code $LASTEXITCODE." }

	# Ahead of a standalone LLVM: this toolset's standard library refuses a Clang older than it supports. vcvars64.bat puts it last.
	$env:PATH = (Join-Path $env:VCINSTALLDIR 'Tools\Llvm\x64\bin') + ';' + $env:PATH
}
