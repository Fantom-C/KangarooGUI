# Runs the GUI binary in selftest mode and waits for it (cmd does not wait for
# a GUI-subsystem process). The binary writes selftest_report.txt itself, so do
# NOT redirect its stdout (that used to truncate the report).
$exe = Join-Path $PSScriptRoot 'KangarooGUI.exe'
$done = Join-Path $PSScriptRoot 'selftest_done.txt'
if (Test-Path $done) { Remove-Item $done -Force }
$p = Start-Process -FilePath $exe -ArgumentList '--selftest' -Wait -PassThru
"EXIT=$($p.ExitCode)" | Out-File -FilePath $done -Encoding ascii
