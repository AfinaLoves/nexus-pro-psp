# Serial references: https://psxdatacenter.com/psp/ulist.html
# https://psxdatacenter.com/psp/jlist.html and https://www.serialstation.com/
# tip 1 native FPS, 2 shaders off, 3 ISO over CSO. Suggestions only.
$ErrorActionPreference = 'Stop'
$data = @(Import-Csv -LiteralPath (Join-Path $PSScriptRoot 'nexus_compat.csv') | Sort-Object game_id)
if ($data.Count -gt 65535) { throw 'Too many entries' }
$bytes = [Collections.Generic.List[byte]]::new()
$bytes.AddRange([byte[]](78,88,68,66,1,10,($data.Count -band 255),($data.Count -shr 8)))
$prev = ''
foreach ($entry in $data) {
    $id = $entry.game_id
    if ($id -cnotmatch '^[A-Z]{4}[0-9]{5}$' -or $entry.tip -notmatch '^[123]$' -or [string]::CompareOrdinal($prev,$id) -ge 0) { throw "Invalid entry $id" }
    $bytes.AddRange([Text.Encoding]::ASCII.GetBytes($id))
    $bytes.Add([byte]$entry.tip)
    $prev = $id
}
[IO.File]::WriteAllBytes((Join-Path $PSScriptRoot 'nexus_compat.db'), $bytes.ToArray())
