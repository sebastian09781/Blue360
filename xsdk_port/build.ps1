$ErrorActionPreference = 'Stop'
$portPath = (& wsl.exe -d Ubuntu --exec wslpath -a $PSScriptRoot).Trim()
if ($LASTEXITCODE -ne 0) { throw 'Nao foi possivel acessar o projeto pelo WSL.' }
& wsl.exe -d Ubuntu --cd $portPath --exec make -j2
if ($LASTEXITCODE -ne 0) { throw 'A compilacao xSDK falhou.' }
Write-Host "XEX gerado em: $PSScriptRoot\build\bt360.xex"
