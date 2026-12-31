param(
    [Parameter(Mandatory = $true)][string]$Batch,
    [Parameter(Mandatory = $true)][string]$OutFile
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

Add-Type -TypeDefinition @'
using System;
using System.Text;
using System.Runtime.InteropServices;
public static class WhyfyConsoleProbe {
    [DllImport("kernel32.dll", SetLastError = true)] public static extern bool FreeConsole();
    [DllImport("kernel32.dll", SetLastError = true)] public static extern bool AllocConsole();
    [DllImport("kernel32.dll")] public static extern IntPtr GetConsoleWindow();
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr hWnd, int nCmdShow);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    public static extern IntPtr CreateFileW(string name, uint access, uint share, IntPtr sec, uint disp, uint flags, IntPtr templ);
    [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
    [StructLayout(LayoutKind.Sequential)] public struct COORD { public short X; public short Y; }
    [StructLayout(LayoutKind.Sequential)] public struct SMALL_RECT { public short Left; public short Top; public short Right; public short Bottom; }
    [StructLayout(LayoutKind.Sequential)] public struct CONSOLE_SCREEN_BUFFER_INFO {
        public COORD dwSize;
        public COORD dwCursorPosition;
        public ushort wAttributes;
        public SMALL_RECT srWindow;
        public COORD dwMaximumWindowSize;
    }
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    public static extern bool GetConsoleScreenBufferInfo(IntPtr h, out CONSOLE_SCREEN_BUFFER_INFO info);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    public static extern bool ReadConsoleOutputCharacterW(IntPtr h, [Out] char[] buf, uint len, COORD coord, out uint read);

    public static bool AllocHidden() {
        FreeConsole();
        if (!AllocConsole()) return false;
        IntPtr w = GetConsoleWindow();
        if (w != IntPtr.Zero) ShowWindow(w, 0);
        return true;
    }

    public static string ReadScreen() {
        IntPtr h = CreateFileW("CONOUT$", 0xC0000000u, 3u, IntPtr.Zero, 3u, 0u, IntPtr.Zero);
        if (h == IntPtr.Zero || h == new IntPtr(-1)) return "";
        try {
            CONSOLE_SCREEN_BUFFER_INFO info;
            if (!GetConsoleScreenBufferInfo(h, out info)) return "";
            int w = info.dwSize.X;
            int rows = info.dwSize.Y;
            if (w <= 0 || rows <= 0) return "";
            if (rows > 200) rows = 200;
            long total = (long)w * rows;
            if (total <= 0 || total > 1000000) return "";
            char[] buf = new char[total];
            uint read = 0;
            if (!ReadConsoleOutputCharacterW(h, buf, (uint)total, new COORD { X = 0, Y = 0 }, out read)) return "";
            StringBuilder sb = new StringBuilder();
            for (int row = 0; row * w < (int)read; row++) {
                int start = row * w;
                int len = Math.Min(w, (int)read - start);
                string line = new string(buf, start, len).TrimEnd('\0', ' ');
                if (line.Length > 0) sb.AppendLine(line);
            }
            return sb.ToString();
        } finally {
            CloseHandle(h);
        }
    }
}
'@

if (-not [WhyfyConsoleProbe]::AllocHidden()) {
    throw 'could not allocate a console for the cmd probe'
}
$psi = [System.Diagnostics.ProcessStartInfo]::new()
$psi.FileName = 'cmd.exe'
$psi.UseShellExecute = $false
$psi.Arguments = '/d /s /c ""' + $Batch + '""'
$p = [System.Diagnostics.Process]::Start($psi)
if (-not $p.WaitForExit(30000)) {
    try { $p.Kill($true) } catch {}
    throw 'cmd batch did not exit within 30 seconds'
}
Start-Sleep -Milliseconds 100
$text = [WhyfyConsoleProbe]::ReadScreen()
[System.IO.File]::WriteAllText($OutFile, $text, [System.Text.UTF8Encoding]::new($false))
exit 0
