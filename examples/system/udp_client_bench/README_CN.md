# UDP client throughput diagnostic

Board-as-client UDP diagnostic for comparing VW553 Wi-Fi/UDP throughput with the TCP benchmark.

Build with `UDP_CLIENT_BENCH_SERVER_IP`, `UDP_CLIENT_BENCH_WIFI_SSID`, and
`UDP_CLIENT_BENCH_WIFI_PASSWORD` environment variables. The board sends 1 MiB
in 1024-byte datagrams to the PC UDP server on port 9001.

Run `tools/udp_bench_server.ps1` on the PC after allowing inbound UDP port 9001.
The server prints received byte progress and the final rate.
