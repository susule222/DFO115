# Stop R57 desktop service; pristine R56/R55 remain untouched
$flag = 'D:\DNF project\service\115US???\build\R57\run\desktop-stop.flag'
if (Test-Path (Split-Path $flag -Parent)) { New-Item -Path $flag -ItemType File -Force | Out-Null }
Write-Output 'R57 stopped. Pristine R56 remains untouched at build\R56.'
