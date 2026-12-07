param([string]$CommandLineB64, [int]$Width = 1920, [int]$Height = 1080)
# Starts a process without activating it and keeps its windows off the screen (and off the
# taskbar), at a fixed size, while it runs: the user never sees it and keeps the focus.
# Prints the process id on the first line, then stays watching until the process exits.
$CommandLine = [Text.Encoding]::Unicode.GetString([Convert]::FromBase64String($CommandLineB64))
Add-Type @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public static class OffScreen {
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    struct STARTUPINFO {
        public int cb; public string lpReserved; public string lpDesktop; public string lpTitle;
        public int dwX, dwY, dwXSize, dwYSize, dwXCountChars, dwYCountChars, dwFillAttribute, dwFlags;
        public short wShowWindow, cbReserved2; public IntPtr lpReserved2, hStdInput, hStdOutput, hStdError;
    }
    [StructLayout(LayoutKind.Sequential)]
    struct PROCESS_INFORMATION { public IntPtr hProcess, hThread; public int dwProcessId, dwThreadId; }
    [StructLayout(LayoutKind.Sequential)] struct RECT { public int Left, Top, Right, Bottom; }
    delegate bool EnumProc(IntPtr hwnd, IntPtr lParam);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool CreateProcess(string app, string cmd, IntPtr pa, IntPtr ta, bool inherit, uint flags,
        IntPtr env, string dir, ref STARTUPINFO si, out PROCESS_INFORMATION pi);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr h);
    [DllImport("kernel32.dll")] static extern uint WaitForSingleObject(IntPtr h, uint ms);
    [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc f, IntPtr l);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h, out int pid);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] static extern IntPtr GetWindow(IntPtr h, uint cmd);
    [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] static extern bool IsZoomed(IntPtr h);
    [DllImport("user32.dll")] static extern bool ShowWindow(IntPtr h, int cmd);
    [DllImport("user32.dll")] static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
    [DllImport("user32.dll")] static extern int GetSystemMetrics(int i);

    [ComImport, Guid("56FDF342-FD6D-11d0-958A-006097C9A090"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface ITaskbarList {
        void HrInit(); void AddTab(IntPtr h); void DeleteTab(IntPtr h); void ActivateTab(IntPtr h); void SetActiveAlt(IntPtr h);
    }
    [ComImport, Guid("56FDF344-FD6D-11d0-958A-006097C9A090")] class TaskbarList { }

    static IntPtr process;
    public static int Start(string cmd) {
        var si = new STARTUPINFO();
        si.cb = Marshal.SizeOf(si);
        si.dwFlags = 1;          // STARTF_USESHOWWINDOW
        si.wShowWindow = 4;      // SW_SHOWNOACTIVATE: never takes the focus
        // Where the window would show if it ignored everything else: off the screen.
        si.dwFlags |= 4 | 2;     // STARTF_USEPOSITION | STARTF_USESIZE
        si.dwX = GetSystemMetrics(76) + GetSystemMetrics(78) + 200; si.dwY = 0;
        PROCESS_INFORMATION pi;
        if (!CreateProcess(null, cmd, IntPtr.Zero, IntPtr.Zero, false, 0, IntPtr.Zero, null, ref si, out pi))
            throw new Exception("CreateProcess failed: " + Marshal.GetLastWin32Error());
        CloseHandle(pi.hThread);
        process = pi.hProcess;
        return pi.dwProcessId;
    }

    // Until the process exits: every main window of the process goes off the screen.
    public static void Watch(int pid, int width, int height) {
        var taskbar = (ITaskbarList)new TaskbarList();
        taskbar.HrInit();
        var done = new HashSet<IntPtr>();
        var order = new List<IntPtr>(); // main windows, oldest first
        int x = GetSystemMetrics(76) + GetSystemMetrics(78) + 200; // right of every monitor
        while (WaitForSingleObject(process, 10) == 0x102) { // WAIT_TIMEOUT
            EnumWindows((h, l) => {
                int owner;
                GetWindowThreadProcessId(h, out owner);
                if (owner != pid || !IsWindowVisible(h) || GetWindow(h, 4) != IntPtr.Zero) return true; // GW_OWNER
                RECT r;
                GetWindowRect(h, out r);
                bool big = r.Right - r.Left >= 400 && r.Bottom - r.Top >= 300;
                if (!big && !done.Contains(h)) return true; // menus, tooltips…
                if (done.Contains(h) && order.Count > 0 && order[order.Count - 1] != h) return true; // minimized below
                if (IsZoomed(h)) ShowWindow(h, 4); // un-maximize (without activating) so it can move
                if (r.Left != x || r.Right - r.Left != width || r.Bottom - r.Top != height)
                    SetWindowPos(h, IntPtr.Zero, x, 0, width, height, 0x0010 | 0x0004); // NOACTIVATE | NOZORDER
                if (done.Add(h)) {
                    // Only the newest window stays shown: the older ones are minimized, which
                    // Chromium treats as hidden, like background tabs (browsers without tabs).
                    foreach (IntPtr old in order) ShowWindow(old, 7); // SW_SHOWMINNOACTIVE
                    order.Add(h);
                    taskbar.DeleteTab(h); }
                return true;
            }, IntPtr.Zero);
        }
    }
}
'@
$id = [OffScreen]::Start($CommandLine)
[Console]::Out.WriteLine($id)
[Console]::Out.Flush()
[OffScreen]::Watch($id, $Width, $Height)
