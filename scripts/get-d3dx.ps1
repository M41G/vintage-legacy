# Downloads Microsoft's D3DX9 NuGet package and unpacks the headers, import library and DLL
# into CSGO SDK\Libraries\d3dx, where the project expects them. Run once before the first build.
$ErrorActionPreference = 'Stop'

$version = '9.29.952.8'
$target  = Join-Path $PSScriptRoot '..\CSGO SDK\Libraries\d3dx'
$temp    = Join-Path ([IO.Path]::GetTempPath()) "d3dx-$version"

New-Item -ItemType Directory -Force $temp | Out-Null
$package = Join-Path $temp 'd3dx.zip'
Invoke-WebRequest "https://api.nuget.org/v3-flatcontainer/microsoft.dxsdk.d3dx/$version/microsoft.dxsdk.d3dx.$version.nupkg" -OutFile $package
Expand-Archive $package (Join-Path $temp 'pkg') -Force

$native = Join-Path $temp 'pkg\build\native'
New-Item -ItemType Directory -Force "$target\include", "$target\lib" | Out-Null
Copy-Item "$native\include\*" "$target\include" -Recurse -Force
Copy-Item "$native\release\lib\x86\d3dx9.lib" "$target\lib" -Force
Copy-Item "$native\release\bin\x86\D3DX9_43.dll" "$target\lib" -Force
Copy-Item (Join-Path $temp 'pkg\LICENSE.txt') $target -Force

Write-Host "D3DX $version ready in $((Resolve-Path $target).Path)"
