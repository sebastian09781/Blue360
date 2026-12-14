# Lee los reportes que envian los usuarios desde el Manager (Cloudflare D1 "blue360-reports").
# Uso: .\tools\reports.ps1            -> lista los ultimos 50
#      .\tools\reports.ps1 -Id 12     -> guarda el reporte 12 en logs\reports\ y lo abre
#      .\tools\reports.ps1 -All       -> guarda todos en logs\reports\
# Requiere haber iniciado sesion una vez: .\tools\reports.ps1 -Login
param([int]$Id, [switch]$All, [switch]$Login, [int]$Limit = 50)
$ErrorActionPreference = "Stop"
$root = Split-Path $PSScriptRoot -Parent
$worker = Join-Path $root "server\report-worker"
$out = Join-Path $root "logs\reports"   # logs\ esta en .gitignore: los reportes son datos de usuarios
$node = "C:\Program Files\nodejs\node.exe"
# El npx normal falla en este PC ('"node" no se reconoce') y el wrangler global esta roto: se llama npx-cli directo.
$npx = "C:\Program Files\nodejs\node_modules\npm\bin\npx-cli.js"
$env:Path = "C:\Program Files\nodejs;" + $env:Path
$env:NPM_CONFIG_UPDATE_NOTIFIER = "false"   # su aviso sale por stderr y con "Stop" aborta el script

function Invoke-Wrangler([string[]]$a) {
    Push-Location $worker
    try { & $node $npx --yes wrangler@4 @a } finally { Pop-Location }
}
function Invoke-Sql([string]$sql) {
    $json = Invoke-Wrangler @("d1", "execute", "blue360-reports", "--remote", "--json", "--command", $sql) 2>$null
    if ($LASTEXITCODE -ne 0) { throw "wrangler fallo (sin sesion? usa -Login): $json" }
    ($json -join "`n" | ConvertFrom-Json)[0].results
}
function Save-Report($r) {
    New-Item -ItemType Directory -Force $out | Out-Null
    $f = Join-Path $out ("report_{0}.txt" -f $r.id)
    [IO.File]::WriteAllText($f, "id: $($r.id)`ncreated: $($r.created)`ncountry: $($r.country)`n---`n$($r.body)", (New-Object Text.UTF8Encoding($false)))
    $f
}

if ($Login) { Invoke-Wrangler @("login"); return }
if ($Id) {
    $r = (Invoke-Sql "SELECT id, created, country, body FROM reports WHERE id = $Id")[0]
    $f = Save-Report $r; $f
    # "Enviar mi mando": que campo HID mueve cada boton y si Blue360 ya lo mapea bien
    if ($r.body -match "^Blue360 report\r?\nkind: controller") { python (Join-Path $PSScriptRoot "padreport.py") $f }
    Start-Process notepad $f; return
}
if ($All) { Invoke-Sql "SELECT id, created, country, body FROM reports ORDER BY id" | ForEach-Object { Save-Report $_ }; return }
# Los reportes de mando no tienen dongle: se muestra el nombre del mando (linea "pad:")
$isPad = "substr(body,1,40) LIKE 'Blue360 report' || char(10) || 'kind: controller%'"
$pad = "substr(body, instr(body, char(10)||'pad: ')+6, instr(substr(body, instr(body, char(10)||'pad: ')+6), char(10))-1)"
Invoke-Sql "SELECT id, substr(created,1,16) AS fecha, country AS pais, CASE WHEN $isPad THEN 'mando' ELSE 'diag' END AS tipo, version, CASE WHEN $isPad THEN $pad ELSE dongle END AS dongle, status, length(body) AS bytes FROM reports ORDER BY id DESC LIMIT $Limit" | Format-Table -AutoSize
