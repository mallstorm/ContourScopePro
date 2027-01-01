package libv2ray

import (
    "bufio"
    "encoding/base64"
    "fmt"
    "net"
    "net/http"
    "testing"
    "time"
)

// Entirely owned fixture: the VLESS peer redirects to a loopback echo server.
// No Cloudflare requests, public proxies, account registration or external DNS.
func TestWarpRegistrationPlanPrivateConnect(t *testing.T) {
    ports := freePorts(t, 2)
    inlet, peer := ports[0], ports[1]
    echo := echoServer(t)
    const uuid = "11111111-2222-4333-8444-555555555555"
    cfg := fmt.Sprintf(`{
      "log":{"loglevel":"warning"},
      "inbounds":[
        {"tag":"warp-registration-in","listen":"127.0.0.1","port":%d,"protocol":"http","settings":{"accounts":[{"user":"warp","pass":"fixture-pass"}],"allowTransparent":false}},
        {"tag":"fixture-peer","listen":"127.0.0.1","port":%d,"protocol":"vless","settings":{"decryption":"none","clients":[{"id":%q}]}}
      ],
      "outbounds":[
        {"tag":"warp-registration-deny","protocol":"blackhole"},
        {"tag":"warp-registration-vless","protocol":"vless","settings":{"vnext":[{"address":"127.0.0.1","port":%d,"users":[{"id":%q,"encryption":"none"}]}]}},
        {"tag":"fixture-echo","protocol":"freedom","settings":{"redirect":"127.0.0.1:%d","finalRules":[{"action":"allow"}]}}
      ],
      "routing":{"domainStrategy":"AsIs","rules":[
        {"type":"field","inboundTag":["warp-registration-in"],"domain":["full:api.cloudflareclient.com"],"port":"443","network":"tcp","outboundTag":"warp-registration-vless"},
        {"type":"field","inboundTag":["warp-registration-in"],"outboundTag":"warp-registration-deny"},
        {"type":"field","inboundTag":["fixture-peer"],"outboundTag":"fixture-echo"}
      ]}
    }`, inlet, peer, uuid, peer, uuid, echo)
    controller := NewCoreController(quiet{})
    if err := controller.StartLoop(cfg, 0); err != nil { t.Fatal(err) }
    defer controller.StopLoop()

    connect := func(target, password string) (net.Conn, int) {
        t.Helper()
        c, err := net.DialTimeout("tcp", fmt.Sprintf("127.0.0.1:%d", inlet), 3*time.Second)
        if err != nil { t.Fatal(err) }
        t.Cleanup(func(){c.Close()})
        c.SetDeadline(time.Now().Add(5*time.Second))
        auth := base64.StdEncoding.EncodeToString([]byte("warp:"+password))
        if _, err = fmt.Fprintf(c,"CONNECT %s HTTP/1.1\r\nHost: %s\r\nProxy-Authorization: Basic %s\r\n\r\n",target,target,auth); err != nil { t.Fatal(err) }
        response, err := http.ReadResponse(bufio.NewReader(c), &http.Request{Method:http.MethodConnect})
        if err != nil { t.Fatal(err) }
        return c, response.StatusCode
    }

    if c, code := connect("api.cloudflareclient.com:443", "incorrect"); code != 407 {
        c.Close()
        t.Fatalf("wrong credentials got %d, want 407", code)
    } else { c.Close() }
    if c, code := connect("api.cloudflareclient.com:443", "fixture-pass"); code != 200 || !alive(c) {
        c.Close()
        t.Fatalf("exact authenticated VLESS route failed, CONNECT %d",code)
    } else { c.Close() }
    for _, target := range []string{"api.cloudflareclient.com:80","other.invalid:443","sub.api.cloudflareclient.com:443"} {
        c, code := connect(target,"fixture-pass")
        if code == 200 && alive(c) {
            c.Close()
            t.Fatalf("forbidden target reached peer: %s",target)
        }
        c.Close()
    }
}
