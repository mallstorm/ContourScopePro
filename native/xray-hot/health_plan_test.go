package libv2ray

import (
    "context"
    "encoding/json"
    "io"
    "net"
    "strconv"
    "testing"
    "time"

    xnet "github.com/xtls/xray-core/common/net"
    "github.com/xtls/xray-core/common/session"
    "github.com/xtls/xray-core/features/routing"
    routingsession "github.com/xtls/xray-core/features/routing/session"
)

// Mirrors the generated private inlet; no external connection is made.
func TestHealthPlanPrivateInletAuthAndExactSelectedExit(t *testing.T) {
    port := freePort(t)
    inlet := "contour-health-probe"
    config := map[string]any{
        "log": map[string]any{"loglevel":"warning"},
        "inbounds": []any{map[string]any{"tag":inlet,"listen":"127.0.0.1","port":port,"protocol":"socks",
            "settings":map[string]any{"auth":"password","udp":false,
                "accounts":[]any{map[string]any{"user":"fixture-user","pass":"fixture-pass"}}}}},
        "outbounds":[]any{
            map[string]any{"tag":"selected","protocol":"freedom"},
            map[string]any{"tag":"ordinary","protocol":"freedom"},
            map[string]any{"tag":"contour-health-deny","protocol":"blackhole"},
        },
        "routing":map[string]any{"domainStrategy":"AsIs","rules":[]any{
            map[string]any{"type":"field","inboundTag":[]string{inlet},"domain":[]string{"full:www.gstatic.com","full:cp.cloudflare.com"},"port":"443","network":"tcp","outboundTag":"selected"},
            map[string]any{"type":"field","inboundTag":[]string{inlet},"outboundTag":"contour-health-deny"},
            map[string]any{"type":"field","network":"tcp,udp","outboundTag":"ordinary"},
        }},
    }
    raw,err:=json.Marshal(config);must(t,err)
    controller:=NewCoreController(quiet{});must(t,controller.StartLoop(string(raw),0));defer controller.StopLoop()
    router:=controller.coreInstance.GetFeature(routing.RouterType()).(routing.Router)
    for _,c:=range []struct{ ingress,domain string; port xnet.Port; expected string }{
        {inlet,"www.gstatic.com",443,"selected"},
        {inlet,"cp.cloudflare.com",443,"selected"},
        {inlet,"www.gstatic.com",80,"contour-health-deny"},
        {inlet,"sub.www.gstatic.com",443,"contour-health-deny"},
        {inlet,"other.example.test",443,"contour-health-deny"},
        {"contour-socks","www.gstatic.com",443,"ordinary"},
    }{
        ctx:=session.ContextWithInbound(context.Background(),&session.Inbound{Tag:c.ingress})
        ctx=session.ContextWithOutbounds(ctx,[]*session.Outbound{{Target:xnet.TCPDestination(xnet.DomainAddress(c.domain),c.port)}})
        route,err:=router.PickRoute(routingsession.AsRoutingContext(ctx));must(t,err)
        if route.GetOutboundTag()!=c.expected{t.Fatalf("%s %s:%d -> %s; want %s",c.ingress,c.domain,c.port,route.GetOutboundTag(),c.expected)}
    }
    dial:=func() net.Conn{
        t.Helper()
        conn,err:=net.DialTimeout("tcp",net.JoinHostPort("127.0.0.1",strconv.Itoa(port)),2*time.Second);must(t,err)
        must(t,conn.SetDeadline(time.Now().Add(2*time.Second)));return conn
    }
    for _,valid:=range []bool{false,true}{
        conn:=dial()
        _,err:=conn.Write([]byte{5,1,2});must(t,err)
        response:=make([]byte,2);_,err=io.ReadFull(conn,response);must(t,err)
        if response[0]!=5||response[1]!=2{t.Fatalf("auth method: %v",response)}
        u,p:="fixture-user","wrong-pass";if valid{p="fixture-pass"}
        auth:=append([]byte{1,byte(len(u))},[]byte(u)...);auth=append(auth,byte(len(p)));auth=append(auth,[]byte(p)...)
        _,err=conn.Write(auth);must(t,err);_,err=io.ReadFull(conn,response);must(t,err)
        if response[0]!=1||(response[1]==0)!=valid{t.Fatalf("auth valid=%t -> %v",valid,response)}
        _=conn.Close()
    }
}
