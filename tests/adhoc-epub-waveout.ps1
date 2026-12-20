$ErrorActionPreference = 'Stop'
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class AudioProbe {
    [StructLayout(LayoutKind.Sequential, Pack=2)]
    public struct WaveFormat {
        public ushort Format, Channels;
        public uint SampleRate, BytesPerSecond;
        public ushort BlockAlign, BitsPerSample, ExtraSize;
    }
    [DllImport("winmm.dll")] public static extern uint waveOutGetNumDevs();
    [DllImport("winmm.dll")] public static extern uint waveOutOpen(
        IntPtr handle, UIntPtr device, ref WaveFormat format, IntPtr callback, IntPtr instance, uint flags);
    public static uint ProbeDefault() {
        var f = new WaveFormat {Format=1, Channels=1, SampleRate=16000, BytesPerSecond=32000,
                                BlockAlign=2, BitsPerSample=16, ExtraSize=0};
        return waveOutOpen(IntPtr.Zero, new UIntPtr(UInt32.MaxValue), ref f, IntPtr.Zero, IntPtr.Zero, 1);
    }
}
'@
Get-Service Audiosrv,AudioEndpointBuilder | Format-Table Name, Status, StartType
$devices = [AudioProbe]::waveOutGetNumDevs()
$probe = [AudioProbe]::ProbeDefault()
Write-Output "WinMM playback devices: $devices"
Write-Output "WinMM default-device format query result: $probe"
$player = New-Object System.Media.SoundPlayer((Resolve-Path .\narration-probe.wav).Path)
try {
    $player.Load()
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $player.PlaySync()
    Write-Output ("SoundPlayer.PlaySync returned normally after {0:F2}s" -f $sw.Elapsed.TotalSeconds)
} catch {
    $err = $_.Exception.GetBaseException()
    Write-Output ("SoundPlayer failed independently: {0}: {1}" -f $err.GetType().FullName, $err.Message)
} finally {
    $player.Dispose()
}
