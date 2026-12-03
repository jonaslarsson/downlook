# Builds the portable zip and the installer into build\dist. Needs Visual Studio and NSIS.
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$dist = "$root\build\dist"
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -property installationPath
$nsis = "${env:ProgramFiles(x86)}\NSIS\makensis.exe"

if (Test-Path $dist) { Remove-Item "$dist\*" -Recurse }
& "$vs\MSBuild\Current\Bin\amd64\MSBuild.exe" "$root\Downlook.vcxproj" /t:Rebuild /p:Configuration=Release /p:Platform=x64 "/p:OutDir=$dist\tmp\" "/p:IntDir=$dist\obj\" /v:m /nologo
if ($LASTEXITCODE) { throw 'The build failed.' }

$exe = "$dist\tmp\Downlook.exe"
$version = (Get-Item $exe).VersionInfo.ProductVersion
$portable = "$dist\Downlook-$version-portable.zip"
$setup = "$dist\Downlook-$version-setup.exe"
Copy-Item "$root/LICENSE" "$dist/tmp/LICENSE.txt"
Compress-Archive -Path $exe, "$dist/tmp/LICENSE.txt", "$root/THIRD_PARTY_NOTICES.txt" -DestinationPath $portable -CompressionLevel Optimal
& $nsis /V2 "/DVERSION=$version" "/DEXE=$exe" "/DOUT=$setup" "$root\installer\downlook.nsi"
if ($LASTEXITCODE) { throw 'The installer could not be built.' }
Remove-Item "$dist\tmp", "$dist\obj" -Recurse

$sums = Get-ChildItem $dist -File | ForEach-Object { (Get-FileHash $_.FullName).Hash.ToLower() + '  ' + $_.Name }
[IO.File]::WriteAllText("$dist\SHA256SUMS.txt", ($sums -join "`n") + "`n")
Get-ChildItem $dist | Select-Object Name, Length
