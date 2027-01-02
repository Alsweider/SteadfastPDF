function Start-TestExe([string] $Exe, [string[]] $Cli) {
    $quoted = $Cli | ForEach-Object { '"' + $_.Replace('"', '\"') + '"' }
    Start-Process -FilePath $Exe -ArgumentList ($quoted -join " ") -WorkingDirectory $root -WindowStyle Hidden -PassThru
}

function Assert-Exit([Diagnostics.Process] $Process, [int] $Code) {
    if (!$Process.WaitForExit(25000)) {
        throw "The test process did not exit."
    }
    if ($Process.ExitCode -ne $Code) {
        throw "Process exited $($Process.ExitCode); expected $Code."
    }
}

Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
public static class UpgradeTestDialog {
    private delegate bool Visit(IntPtr hwnd, IntPtr context);
    [DllImport("user32.dll")] private static extern bool EnumWindows(Visit cb, IntPtr context);
    [DllImport("user32.dll")] private static extern bool EnumChildWindows(IntPtr hwnd, Visit cb, IntPtr context);
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint pid);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] private static extern int GetClassName(IntPtr hwnd, StringBuilder name, int max);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] private static extern int GetWindowText(IntPtr hwnd, StringBuilder text, int max);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] private static extern IntPtr SendMessageTimeout(IntPtr hwnd, uint message, IntPtr wparam, StringBuilder text, uint flags, uint timeout, out IntPtr result);
    [DllImport("user32.dll")] private static extern int GetDlgCtrlID(IntPtr hwnd);
    [DllImport("user32.dll")] private static extern bool IsWindowEnabled(IntPtr hwnd);
    [DllImport("user32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
    private static extern bool PostMessage(IntPtr hwnd, uint message, IntPtr wparam, IntPtr lparam);
    [DllImport("kernel32.dll", SetLastError=true)] private static extern IntPtr OpenProcess(uint access, bool inherit, int pid);
    [DllImport("kernel32.dll")] private static extern bool CloseHandle(IntPtr handle);
    [DllImport("advapi32.dll", SetLastError=true)] private static extern bool OpenProcessToken(IntPtr process, uint access, out IntPtr token);
    [DllImport("advapi32.dll", SetLastError=true)] private static extern bool GetTokenInformation(IntPtr token, int kind, out int value, int size, out int needed);
    public static bool IsElevated(int pid) {
        IntPtr process = OpenProcess(0x1000, false, pid), token = IntPtr.Zero;
        if (process == IntPtr.Zero) throw new System.ComponentModel.Win32Exception();
        try {
            if (!OpenProcessToken(process, 8, out token) ||
                !GetTokenInformation(token, 20, out int elevated, 4, out _))
                throw new System.ComponentModel.Win32Exception();
            return elevated != 0;
        } finally {
            if (token != IntPtr.Zero) CloseHandle(token);
            CloseHandle(process);
        }
    }
    public static bool Answer(int pid, string buttonText, string expected, out string seen) {
        bool posted = false;
        var windows = new List<string>();
        EnumWindows((hwnd, context) => {
            GetWindowThreadProcessId(hwnd, out uint owner);
            if (owner != (uint)pid) return true;
            var cls = new StringBuilder(32);
            GetClassName(hwnd, cls, cls.Capacity);
            var title = new StringBuilder(256);
            GetWindowText(hwnd, title, title.Capacity);
            windows.Add(cls + " [" + title + "]");
            if (cls.ToString() != "#32770") return true;
            bool matches = false;
            var buttons = new List<IntPtr>();
            EnumChildWindows(hwnd, (child, unused) => {
                var childClass = new StringBuilder(32);
                GetClassName(child, childClass, childClass.Capacity);
                string kind = childClass.ToString();
                if (kind != "Static" && kind != "Button") return true;
                var value = new StringBuilder(2048);
                // GetWindowText cannot read child controls in another process.
                if (SendMessageTimeout(child, 0x000D, (IntPtr)value.Capacity, value, 2, 200, out _) != IntPtr.Zero && value.Length != 0) {
                    string label = value.ToString();
                    if (kind == "Static") {
                        windows.Add(label);
                        matches |= label.Contains(expected, StringComparison.Ordinal);
                    } else {
                        int controlId = GetDlgCtrlID(child);
                        windows.Add("button [" + label + "] id=" + controlId);
                        if (IsWindowEnabled(child) &&
                            string.Equals(label.Replace("&", "").Trim(), buttonText, StringComparison.OrdinalIgnoreCase)) {
                            buttons.Add(child);
                        }
                    }
                }
                return true;
            }, IntPtr.Zero);
            if (title.ToString() != "SteadfastPDF Update" || !matches) return true;
            if (buttonText.Length == 0) { posted = true; return false; }
            if (buttons.Count != 1) return true;
            // A native OK-only dialog need not use the same control ID as OK/Cancel.
            // Send BN_CLICKED (notification zero) with the actual control's ID.
            var button = buttons[0];
            int id = GetDlgCtrlID(button);
            if (id <= 0 || id > 0xffff) return true;
            posted = PostMessage(hwnd, 0x0111, (IntPtr)id, button);
            if (!posted) windows.Add("PostMessage Win32 error " + Marshal.GetLastWin32Error());
            return !posted;
        }, IntPtr.Zero);
        seen = string.Join(" | ", windows);
        return posted;
    }
}
'@

function Answer-Dialog([Diagnostics.Process] $Process, [string] $Button, [string] $Stage, [string] $Expected, [string] $DiagnosticPattern = '') {
    $until = (Get-Date).AddSeconds(20)
    $lastSeen = "(none)"
    do {
        if ($Process.HasExited) { throw "${Stage}: Process exited with code $($Process.ExitCode); last observed windows: $lastSeen" }
        $seen = ""
        if ([UpgradeTestDialog]::Answer($Process.Id, $Button, $Expected, [ref] $seen)) {
            Write-Host "${Stage}: observed and answered the expected dialog."
            if ($DiagnosticPattern) {
                if ($seen -notmatch $DiagnosticPattern) { throw "${Stage}: missing expected diagnostic: $seen" }
                if ($DiagnosticPattern.Contains("pwsh") -and $seen -match "Close thumbnail helper and retry") {
                    throw "${Stage}: offered to terminate a non-thumbnail process."
                }
                Write-Host "Diagnostic: $seen"
            }
            return
        }
        if ($seen) { $lastSeen = $seen }
        Start-Sleep -Milliseconds 100
    } while ((Get-Date) -lt $until)
    throw "${Stage}: Expected upgrade dialog not recognized. Observed for candidate process: $lastSeen"
}
