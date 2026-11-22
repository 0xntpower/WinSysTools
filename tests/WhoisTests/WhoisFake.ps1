# Fake WHOIS servers on loopback port 43, in process, for WhoisTests. Dot-source
# it, then:
#
#   [RewsWhoisFake]::Reply('127.0.0.1', $text)     answer each query with $text and close
#   [RewsWhoisFake]::Stall('127.0.0.3')            accept, read the query, never answer
#   [RewsWhoisFake]::Flood('127.0.0.4', $bytes)    send $bytes of text, then stall
#   [RewsWhoisFake]::Queries('127.0.0.1')          how many queries that server took
#   [RewsWhoisFake]::StopAll()
#
# The listeners bind 127.0.0.x only, so nothing outside the machine can reach
# them and no firewall prompt is raised. Every connection is closed by StopAll.
Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Threading;
public static class RewsWhoisFake {
    class Server {
        public TcpListener Listener;
        public int Queries;
        public List<TcpClient> Open = new List<TcpClient>();
    }
    static readonly Dictionary<string, Server> servers = new Dictionary<string, Server>();

    static Server Start(string ip, Action<Server, TcpClient> serve) {
        var s = new Server { Listener = new TcpListener(IPAddress.Parse(ip), 43) };
        s.Listener.Start();
        lock (servers) { servers[ip] = s; }
        var t = new Thread(() => {
            try {
                for (;;) {
                    TcpClient c = s.Listener.AcceptTcpClient();
                    lock (s.Open) { s.Open.Add(c); }
                    var w = new Thread(() => {
                        try {
                            var st = c.GetStream();
                            var buf = new byte[512];
                            int got = 0;
                            while (got < buf.Length) {
                                int n = st.Read(buf, got, buf.Length - got);
                                if (n <= 0) break;
                                got += n;
                                if (Array.IndexOf(buf, (byte)'\n', 0, got) >= 0) break;
                            }
                            Interlocked.Increment(ref s.Queries);
                            serve(s, c);
                        } catch { }
                    });
                    w.IsBackground = true;
                    w.Start();
                }
            } catch { }
        });
        t.IsBackground = true;
        t.Start();
        return s;
    }

    public static void Reply(string ip, string text) {
        byte[] bytes = Encoding.ASCII.GetBytes(text);
        Start(ip, (s, c) => { c.GetStream().Write(bytes, 0, bytes.Length); c.Close(); });
    }

    public static void Stall(string ip) {
        Start(ip, (s, c) => { });
    }

    public static void Flood(string ip, int size) {
        Start(ip, (s, c) => {
            byte[] line = Encoding.ASCII.GetBytes(new string('A', 63) + "\n");
            var st = c.GetStream();
            for (int sent = 0; sent < size; sent += line.Length) st.Write(line, 0, line.Length);
        });
    }

    public static int Queries(string ip) {
        lock (servers) { return servers.ContainsKey(ip) ? servers[ip].Queries : -1; }
    }

    public static void StopAll() {
        lock (servers) {
            foreach (var s in servers.Values) {
                try { s.Listener.Stop(); } catch { }
                lock (s.Open) { foreach (var c in s.Open) { try { c.Close(); } catch { } } }
            }
            servers.Clear();
        }
    }
}
'@ -ErrorAction SilentlyContinue
