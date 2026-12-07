# CPU seconds per thread name (Chromium names its threads), grouped by process type, for
# the given comma-separated process ids. Prints the 25 busiest.
param([string]$PidList)
$Pids = $PidList -split "," | ForEach-Object { [int]$_ }
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class Thr {
    [DllImport("kernel32.dll", SetLastError = true)] public static extern IntPtr OpenThread(int access, bool inherit, int id);
    [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
    [DllImport("kernel32.dll")] public static extern int GetThreadDescription(IntPtr h, out IntPtr desc);
    [DllImport("kernel32.dll")] public static extern IntPtr LocalFree(IntPtr p);
    public static string Name(int id) {
        IntPtr h = OpenThread(0x0800, false, id); // THREAD_QUERY_LIMITED_INFORMATION
        if (h == IntPtr.Zero) return "?";
        try {
            IntPtr p;
            if (GetThreadDescription(h, out p) < 0 || p == IntPtr.Zero) return "?";
            string s = Marshal.PtrToStringUni(p);
            LocalFree(p);
            return s;
        } finally { CloseHandle(h); }
    }
}
'@
$cmd = @{}
Get-CimInstance Win32_Process | Where-Object { $Pids -contains [int]$_.ProcessId } | ForEach-Object {
    $t = if ($_.CommandLine -match '--type=([a-z-]+)') { $Matches[1] } else { 'browser' }
    $cmd[[int]$_.ProcessId] = $t
}
$rows = @{}
foreach ($p in Get-Process -Id $Pids -ErrorAction SilentlyContinue) {
    $type = $cmd[$p.Id]
    foreach ($t in $p.Threads) {
        try { $cpu = $t.TotalProcessorTime.TotalSeconds } catch { continue }
        $n = [Thr]::Name($t.Id) -replace '\d+$', '' -replace '/$', ''
        if (!$n) { $n = '(unnamed)' }
        $key = "$type :: $n"
        $rows[$key] = $rows[$key] + $cpu
    }
}
$rows.GetEnumerator() | Sort-Object Value -Descending | Select-Object -First 25 | ForEach-Object {
    [string]::Format([Globalization.CultureInfo]::InvariantCulture, '{0,7:F1}s  {1}', $_.Value, $_.Key)
}
