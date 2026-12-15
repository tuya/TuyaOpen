#!/usr/bin/env pwsh
<#
.SYNOPSIS
Windows TCP server for the board-as-client TCP benchmark.

.EXAMPLE
Set-ExecutionPolicy -Scope Process Bypass
.\tcp_bench_server.ps1 -ListenAddress 192.168.88.247 -Port 9000
#>

param(
    [string]$ListenAddress = "0.0.0.0",
    [int]$Port = 9000,
    [int]$TimeoutSec = 300
)

$source = @'
using System;
using System.Diagnostics;
using System.IO;
using System.Net;
using System.Net.Sockets;
using System.Threading;

public sealed class BenchDownloadState
{
    public long Sent;
    public double Seconds;
    public string Error = "";
}

public static class BoardClientBenchServer
{
    private const uint Magic = 0x434C424E;
    private const uint AckMagic = 0x4B434142;
    private const int ControlLength = 29;
    private const int MaxTransferBytes = 4 * 1024 * 1024;

    private static volatile bool cancelled;
    private static TcpClient activeClient;
    private static NetworkStream activeStream;
    private static readonly object activeLock = new object();

    private static void WriteU32(byte[] data, int offset, uint value)
    {
        data[offset + 0] = (byte)value;
        data[offset + 1] = (byte)(value >> 8);
        data[offset + 2] = (byte)(value >> 16);
        data[offset + 3] = (byte)(value >> 24);
    }

    private static uint ReadU32(byte[] data, int offset)
    {
        return (uint)(data[offset] | (data[offset + 1] << 8) |
                      (data[offset + 2] << 16) | (data[offset + 3] << 24));
    }

    private static byte[] ReadExact(NetworkStream stream, int length)
    {
        byte[] result = new byte[length];
        int used = 0;
        while (used < length)
        {
            int count = stream.Read(result, used, length - used);
            if (count <= 0)
                throw new EndOfStreamException("client closed at " + used + "/" + length);
            used += count;
        }
        return result;
    }

    private static void RegisterActive(TcpClient client, NetworkStream stream)
    {
        lock (activeLock)
        {
            activeClient = client;
            activeStream = stream;
        }
    }

    private static void ClearActive(TcpClient client)
    {
        lock (activeLock)
        {
            if (object.ReferenceEquals(activeClient, client))
            {
                activeClient = null;
                activeStream = null;
            }
        }
    }

    private static void CancelServer()
    {
        cancelled = true;
        lock (activeLock)
        {
            try { if (activeStream != null) activeStream.Close(); } catch (Exception) { }
            try { if (activeClient != null) activeClient.Close(); } catch (Exception) { }
        }
    }

    private static void HandleCancelKeyPress(object sender, ConsoleCancelEventArgs args)
    {
        args.Cancel = true;
        Console.WriteLine("");
        Console.WriteLine("cancel requested; closing active connection...");
        CancelServer();
    }

    private static void SendDownload(NetworkStream stream, int bytes, int chunk,
                                     int gapMs, BenchDownloadState state)
    {
        Stopwatch watch = Stopwatch.StartNew();
        byte[] pattern = new byte[4096];
        for (int i = 0; i < pattern.Length; i++)
            pattern[i] = (byte)((i * 17 + 7) & 0xFF);
        try
        {
            int remaining = bytes;
            while (remaining > 0 && !cancelled)
            {
                int count = Math.Min(remaining, chunk);
                stream.Write(pattern, 0, count);
                state.Sent += count;
                remaining -= count;
                if (gapMs > 0) Thread.Sleep(gapMs);
            }
        }
        catch (Exception ex)
        {
            state.Error = ex.GetType().Name + ": " + ex.Message;
        }
        finally
        {
            watch.Stop();
            state.Seconds = Math.Max(watch.Elapsed.TotalSeconds, 1e-9);
        }
    }

    private static bool RunConnection(TcpClient client, int index, int timeoutMs)
    {
        using (client)
        {
            NetworkStream stream = client.GetStream();
            RegisterActive(client, stream);
            try
            {
                stream.ReadTimeout = timeoutMs;
                stream.WriteTimeout = timeoutMs;

                byte[] hello = ReadExact(stream, 24);
                uint magic = ReadU32(hello, 0);
                uint mode = ReadU32(hello, 4);
                int uploadBytes = checked((int)ReadU32(hello, 8));
                int downloadBytes = checked((int)ReadU32(hello, 12));
                int uploadChunk = checked((int)ReadU32(hello, 16));
                int downChunk = checked((int)ReadU32(hello, 20));
                if (magic != Magic || uploadBytes <= 0 || uploadBytes > MaxTransferBytes ||
                    downloadBytes < 0 || downloadBytes > MaxTransferBytes ||
                    uploadChunk < 1 || uploadChunk > 4096)
                    throw new InvalidDataException("invalid client hello");

                string modeName = mode == 2 ? "full-duplex" : mode == 1 ? "upload-only" : "invalid";
                Console.WriteLine("accept[" + index + "]: mode=" + modeName + " upload=" +
                                  uploadBytes + " download=" + downloadBytes +
                                  " upload_chunk=" + uploadChunk);

                byte[] ack = new byte[24];
                WriteU32(ack, 0, Magic);
                WriteU32(ack, 4, mode);
                WriteU32(ack, 8, (uint)uploadBytes);
                WriteU32(ack, 12, (uint)downloadBytes);
                WriteU32(ack, 16, (uint)uploadChunk);
                WriteU32(ack, 20, (uint)downChunk);
                stream.Write(ack, 0, ack.Length);

                BenchDownloadState sender = new BenchDownloadState();
                Thread senderThread = null;
                if (mode == 2 && downloadBytes > 0)
                {
                    senderThread = new Thread(delegate() {
                        SendDownload(stream, downloadBytes, downChunk, 128, sender);
                    });
                    senderThread.IsBackground = true;
                    senderThread.Start();
                }

                int expected = uploadBytes + ControlLength;
                long received = 0;
                long mismatches = 0;
                byte[] buffer = new byte[65536];
                Stopwatch uploadWatch = Stopwatch.StartNew();
                while (received < expected && !cancelled)
                {
                    int want = (int)Math.Min((long)buffer.Length, expected - received);
                    int count = stream.Read(buffer, 0, want);
                    if (count <= 0)
                        throw new EndOfStreamException("upload closed at " + received + "/" + expected);
                    for (int i = 0; i < count; i++)
                    {
                        long global = received + i;
                        long local = global < uploadBytes ? global % uploadChunk : global - uploadBytes;
                        byte expectedByte = (byte)((local * 31 + 7) & 0xFF);
                        if (buffer[i] != expectedByte) mismatches++;
                    }
                    received += count;
                }
                uploadWatch.Stop();
                if (cancelled)
                    throw new OperationCanceledException("cancel requested");

                if (senderThread != null)
                {
                    senderThread.Join(timeoutMs);
                    if (senderThread.IsAlive)
                        throw new TimeoutException("download sender stuck at " + sender.Sent + "/" + downloadBytes);
                }

                byte[] done = new byte[4];
                WriteU32(done, 0, AckMagic);
                stream.Write(done, 0, done.Length);

                double upRate = received / Math.Max(uploadWatch.Elapsed.TotalSeconds, 1e-9);
                Console.WriteLine("upload[" + index + "]: bytes=" + received + " mismatches=" + mismatches +
                                  " rate=" + upRate.ToString("F0") + "B/s " +
                                  (upRate / 1024.0).ToString("F2") + "KiB/s " +
                                  (upRate * 8.0 / 1000000.0).ToString("F3") + "Mbps");
                bool ok = mismatches == 0 && received == expected;
                if (senderThread != null)
                {
                    double downRate = sender.Sent / Math.Max(sender.Seconds, 1e-9);
                    Console.WriteLine("download[" + index + "]: bytes=" + sender.Sent + "/" + downloadBytes +
                                      " rate=" + downRate.ToString("F0") + "B/s " +
                                      (downRate / 1024.0).ToString("F2") + "KiB/s " +
                                      (downRate * 8.0 / 1000000.0).ToString("F3") + "Mbps" +
                                      " error=" + (sender.Error.Length == 0 ? "none" : sender.Error));
                    ok = ok && sender.Sent == downloadBytes && sender.Error.Length == 0;
                }
                Console.WriteLine("connection[" + index + "]: " + (ok ? "PASS" : "FAIL"));
                return ok;
            }
            finally
            {
                ClearActive(client);
            }
        }
    }

    public static int Run(string listenAddress, int port, int timeoutSec)
    {
        cancelled = false;
        Console.CancelKeyPress += HandleCancelKeyPress;

        IPAddress address;
        if (!IPAddress.TryParse(listenAddress, out address)) address = IPAddress.Any;
        TcpListener listener = new TcpListener(address, port);
        listener.Start(4);
        Console.WriteLine("tcp bench server listening on " + address + ":" + port);
        int failures = 0;
        int index = 0;
        try
        {
            while (index < 3 && !cancelled)
            {
                Console.WriteLine("waiting for client[" + index + "]...");
                while (!cancelled && !listener.Pending())
                    Thread.Sleep(50);
                if (cancelled)
                    break;

                TcpClient client = listener.AcceptTcpClient();
                client.NoDelay = true;
                try
                {
                    Console.WriteLine("connected[" + index + "]: " + client.Client.RemoteEndPoint);
                    if (!RunConnection(client, index, Math.Max(timeoutSec, 1) * 1000))
                        failures++;
                }
                catch (Exception ex)
                {
                    if (!cancelled)
                    {
                        failures++;
                        Console.WriteLine("connection[" + index + "]: FAIL error=" +
                                          ex.GetType().Name + ": " + ex.Message);
                    }
                }
                finally
                {
                    ClearActive(client);
                }
                index++;
            }
        }
        catch (Exception ex)
        {
            if (!cancelled)
            {
                failures++;
                Console.WriteLine("SERVER ERROR: " + ex.GetType().Name + ": " + ex.Message);
            }
        }
        finally
        {
            listener.Stop();
        }

        if (cancelled)
        {
            Console.WriteLine("SERVER RESULT: CANCELED");
            return 130;
        }
        Console.WriteLine(failures == 0 ? "SERVER RESULT: PASS" : "SERVER RESULT: FAIL");
        return failures == 0 ? 0 : 1;
    }
}
'@

Add-Type -TypeDefinition $source -Language CSharp

try {
    $result = [BoardClientBenchServer]::Run($ListenAddress, $Port, $TimeoutSec)
    exit $result
}
catch {
    Write-Error $_
    exit 1
}
