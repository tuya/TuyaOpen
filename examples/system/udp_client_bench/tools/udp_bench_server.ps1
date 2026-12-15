param(
    [string]$ListenAddress = "192.168.88.247",
    [int]$Port = 9001,
    [int]$TimeoutSec = 120
)
$source = @'
using System;
using System.Diagnostics;
using System.Net;
using System.Net.Sockets;

public static class UdpBoardBenchServer
{
    private const uint Magic = 0x55445042;
    private const uint EndMagic = 0x454E4455;

    private static uint ReadU32(byte[] data, int offset)
    {
        return (uint)(data[offset] | (data[offset + 1] << 8) |
                      (data[offset + 2] << 16) | (data[offset + 3] << 24));
    }

    public static int Run(string listenAddress, int port, int timeoutSec)
    {
        IPAddress address = IPAddress.Parse(listenAddress);
        UdpClient udp = new UdpClient(new IPEndPoint(address, port));
        udp.Client.ReceiveTimeout = Math.Max(timeoutSec, 1) * 1000;
        Console.WriteLine("udp bench server listening on " + address + ":" + port);
        IPEndPoint remote = new IPEndPoint(IPAddress.Any, 0);
        int total = 1024 * 1024;
        int chunk = 1024;
        long received = 0;
        long payloadBytes = 0;
        long gaps = 0;
        int expectedSeq = 0;
        long nextProgress = 65536;
        Stopwatch watch = null;
        Console.WriteLine("udp accept: waiting for 1024-byte payloads, total=" + total);
        try
        {
            while (received < total)
            {
                byte[] data = udp.Receive(ref remote);
                if (data.Length == 16 && ReadU32(data, 0) == Magic)
                {
                    Console.WriteLine("udp hello: remote=" + remote);
                    continue;
                }
                if (data.Length == 12 && ReadU32(data, 0) == EndMagic)
                    break;
                if (data.Length != chunk)
                {
                    Console.WriteLine("udp ignore: unexpected datagram length=" + data.Length);
                    continue;
                }
                if (watch == null)
                {
                    watch = Stopwatch.StartNew();
                    Console.WriteLine("udp first payload: remote=" + remote + " chunk=" + chunk);
                }
                int seq = checked((int)ReadU32(data, 0));
                if (seq != expectedSeq)
                    gaps += Math.Abs(seq - expectedSeq);
                expectedSeq = seq + 1;
                payloadBytes += data.Length;
                received = payloadBytes;
                if (received >= nextProgress)
                {
                    Console.WriteLine("udp-progress: received=" + received + "/" + total +
                                      " elapsed=" + watch.Elapsed.TotalSeconds.ToString("F3") + "s");
                    while (received >= nextProgress) nextProgress += 65536;
                }
            }
        }
        catch (SocketException ex)
        {
            Console.WriteLine("udp receive timeout/error: " + ex.Message);
        }
        if (watch == null)
            watch = Stopwatch.StartNew();
        watch.Stop();
        double rate = received / Math.Max(watch.Elapsed.TotalSeconds, 1e-9);
        Console.WriteLine("udp upload: bytes=" + received + "/" + total +
                          " gaps=" + gaps + " rate=" + rate.ToString("F0") + "B/s " +
                          (rate / 1024.0).ToString("F2") + "KiB/s " +
                          (rate * 8.0 / 1000000.0).ToString("F3") + "Mbps");
        bool ok = received >= total;
        Console.WriteLine("UDP RESULT: " + (ok ? "PASS" : "FAIL"));
        return ok ? 0 : 1;
    }
}
'@
Add-Type -TypeDefinition $source -Language CSharp
try {
    $result = [UdpBoardBenchServer]::Run($ListenAddress, $Port, $TimeoutSec)
    exit $result
}
catch {
    Write-Error $_
    exit 1
}
