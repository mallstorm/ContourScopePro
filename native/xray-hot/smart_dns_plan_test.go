package libv2ray

import (
    "encoding/json"
    "net"
    "sync/atomic"
    "testing"
    "time"

    mdns "github.com/miekg/dns"
    xd "github.com/xtls/xray-core/features/dns"
)

// Real local TCP DNS servers keep the exercise deterministic; the application's JVM
// test separately verifies the exact DoH URLs, tagged rules and same selection flags.
func fixtureDNS(t *testing.T, answer string, counter *atomic.Int32) string {
    t.Helper()
    listener, err := net.Listen("tcp", "127.0.0.1:0")
    must(t, err)
    server := &mdns.Server{Listener: listener, Handler: mdns.HandlerFunc(func(w mdns.ResponseWriter, q *mdns.Msg) {
        counter.Add(1)
        reply := new(mdns.Msg)
        reply.SetReply(q)
        if len(q.Question) != 0 {
            question := q.Question[0]
            if question.Name == "bad.a.example.test." && answer == "203.0.113.11" {
                reply.Rcode = mdns.RcodeNameError
            } else if question.Qtype == mdns.TypeA {
                reply.Answer = []mdns.RR{&mdns.A{Hdr: mdns.RR_Header{Name: question.Name, Rrtype: mdns.TypeA, Class: mdns.ClassINET, Ttl: 60}, A: net.ParseIP(answer).To4()}}
            }
        }
        _ = w.WriteMsg(reply)
    })}
    go func() { _ = server.ActivateAndServe() }()
    t.Cleanup(func() { _ = server.Shutdown(); _ = listener.Close() })
    return "tcp://" + listener.Addr().String()
}

func TestSmartDnsPlanUsesDisjointResolversWithoutFallback(t *testing.T) {
    var aCount, bCount, defaultCount atomic.Int32
    a := fixtureDNS(t, "203.0.113.11", &aCount)
    b := fixtureDNS(t, "203.0.113.22", &bCount)
    ordinary := fixtureDNS(t, "203.0.113.33", &defaultCount)
    server := func(address, tag, zone string) map[string]any {
        row := map[string]any{"address": address, "tag": tag}
        if zone != "" { row["domains"] = []string{"domain:" + zone}; row["skipFallback"] = true }
        return row
    }
    config := map[string]any{
        "log": map[string]any{"loglevel": "warning"},
        "stats": map[string]any{},
        "policy": map[string]any{"system": map[string]any{"statsOutboundUplink": true, "statsOutboundDownlink": true}},
        "dns": map[string]any{"servers": []any{
            server(a, "app-smart-dns", "a.example.test"),
            server(b, "app-smart-dns-1", "b.example.test"),
            server(ordinary, "app-dns-0", ""),
        }, "queryStrategy": "UseIPv4", "disableFallbackIfMatch": true, "serveStale": false},
        "inbounds": []any{},
        "outbounds": []any{
            map[string]any{"tag": "block", "protocol": "blackhole"},
            map[string]any{"tag": "direct", "protocol": "freedom", "settings": map[string]any{"finalRules": []any{map[string]any{"action": "allow"}}}},
        },
        "routing": map[string]any{"domainStrategy": "AsIs", "rules": []any{
            map[string]any{"type": "field", "inboundTag": []string{"app-dns-0"}, "outboundTag": "direct"},
            map[string]any{"type": "field", "network": "tcp,udp", "outboundTag": "block"},
        }},
    }
    raw, err := json.Marshal(config)
    must(t, err)
    controller := NewCoreController(quiet{})
    must(t, controller.StartLoop(string(raw), 0))
    defer controller.StopLoop()
    for _, tag := range []string{"app-smart-dns-direct", "app-smart-dns-direct-1"} {
        out, err := json.Marshal(map[string]any{"tag": tag, "protocol": "freedom", "settings": map[string]any{"finalRules": []any{map[string]any{"action": "allow"}}}})
        must(t, err)
        must(t, controller.AddExit(string(out)))
    }
    rules, err := json.Marshal(map[string]any{"domainStrategy":"AsIs", "rules": []any{
        map[string]any{"type":"field", "inboundTag":[]string{"app-smart-dns"}, "outboundTag":"app-smart-dns-direct"},
        map[string]any{"type":"field", "inboundTag":[]string{"app-smart-dns-1"}, "outboundTag":"app-smart-dns-direct-1"},
        map[string]any{"type":"field", "inboundTag":[]string{"app-dns-0"}, "outboundTag":"direct"},
        map[string]any{"type":"field", "network":"tcp,udp", "outboundTag":"block"},
    }})
    must(t, err)
    must(t, controller.ReplaceRules(string(rules)))
    client := controller.coreInstance.GetFeature(xd.ClientType()).(xd.Client)
    lookup := func(host, wanted string) {
        t.Helper()
        ips, _, err := client.LookupIP(host, xd.IPOption{IPv4Enable: true})
        must(t, err)
        if len(ips) != 1 || ips[0].String() != wanted {
            t.Fatalf("%s: got %v, want %s", host, ips, wanted)
        }
    }
    // QueryStats returns/reset deltas, and DNS delivers its response before the
    // last copy-stat callback is necessarily published. Accumulate both directions
    // under a bounded wait, checking the other provider every time (never skip).
    measured := func(wanted, other string) {
        t.Helper()
        var up, down int64
        deadline := time.Now().Add(2 * time.Second)
        quiet := 0
        for time.Now().Before(deadline) {
            sent, received := controller.QueryStats(wanted, "uplink"), controller.QueryStats(wanted, "downlink")
            if sent > 0 { up += sent }; if received > 0 { down += received }
            if controller.QueryStats(other, "uplink") != 0 || controller.QueryStats(other, "downlink") != 0 {
                t.Fatalf("unqueried provider %s counted traffic", other)
            }
            if up > 0 && down > 0 && sent == 0 && received == 0 { quiet++ } else { quiet = 0 }
            if quiet >= 5 { return }
            time.Sleep(10 * time.Millisecond)
        }
        t.Fatalf("provider %s missing measured traffic or idle reset: up=%d down=%d", wanted, up, down)
    }
    lookup("sub.a.example.test", "203.0.113.11")
    measured("app-smart-dns-direct", "app-smart-dns-direct-1")
    lookup("b.example.test", "203.0.113.22")
    measured("app-smart-dns-direct-1", "app-smart-dns-direct")
    lookup("unmatched.example.test", "203.0.113.33")
    if aCount.Load() == 0 || bCount.Load() == 0 || defaultCount.Load() == 0 {
        t.Fatal("not all resolver types were reached")
    }
    bBefore, fallbackBefore := bCount.Load(), defaultCount.Load()
    ips, _, err := client.LookupIP("bad.a.example.test", xd.IPOption{IPv4Enable: true})
    if len(ips) != 0 || err == nil { t.Fatalf("failed matched resolver unexpectedly returned %v, %v", ips, err) }
    if bCount.Load() != bBefore || defaultCount.Load() != fallbackBefore {
        t.Fatal("failed matched zone leaked to a different DNS resolver")
    }
}
