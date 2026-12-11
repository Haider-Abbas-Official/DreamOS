param(
    [Parameter(Mandatory = $true)]
    [string]$Kernel
)

$ErrorActionPreference = 'Stop'
$kernelPath = (Resolve-Path -LiteralPath $Kernel).Path
$qemuPath = (Get-Command qemu-system-i386.exe -CommandType Application).Source

Add-Type -AssemblyName System.Windows.Forms
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;

public static class DreamOSWindow
{
    [DllImport("user32.dll", SetLastError = true)]
    public static extern bool SetWindowPos(IntPtr window, IntPtr insertAfter,
        int x, int y, int width, int height, uint flags);
}
'@

# Keep the guest at its native scale so the larger window adds black margins.
$arguments = @('-m', '128M', '-kernel', ('"{0}"' -f $kernelPath),
               '-display', 'gtk,zoom-to-fit=off')
$qemu = Start-Process -FilePath $qemuPath -ArgumentList $arguments -NoNewWindow -PassThru
try {
    $deadline = [Diagnostics.Stopwatch]::StartNew()
    while (!$qemu.HasExited -and $deadline.Elapsed.TotalSeconds -lt 8) {
        $qemu.Refresh()
        if ($qemu.MainWindowHandle -ne [IntPtr]::Zero) {
            # QEMU can resize itself while firmware switches to the kernel's text display.
            Start-Sleep -Milliseconds 1000
            break
        }
        Start-Sleep -Milliseconds 100
    }

    $qemu.Refresh()
    if (!$qemu.HasExited -and $qemu.MainWindowHandle -ne [IntPtr]::Zero) {
        $window = $qemu.MainWindowHandle
        $workArea = [Windows.Forms.Screen]::FromHandle($window).WorkingArea
        $width = [Math]::Min(1032, $workArea.Width)
        $height = [Math]::Min(674, $workArea.Height)
        $left = $workArea.Left + [int](($workArea.Width - $width) / 2)
        $top = $workArea.Top + [int](($workArea.Height - $height) / 2)
        $preserveOrderAndFocus = 0x0014
        if (![DreamOSWindow]::SetWindowPos($window, [IntPtr]::Zero, $left, $top,
                                          $width, $height, $preserveOrderAndFocus)) {
            Write-Warning 'DreamOS started, but Windows could not resize the QEMU window.'
        }
    }

    $qemu.WaitForExit()
    exit $qemu.ExitCode
}
finally {
    $qemu.Dispose()
}
