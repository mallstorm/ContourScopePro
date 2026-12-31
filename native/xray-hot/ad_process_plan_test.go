package libv2ray

import (
    "encoding/json"
    "fmt"
    "io"
    "os"
    "os/exec"
    "path/filepath"
    "strconv"
    "strings"
    "testing"
    "time"
)

// Owned loopback fixture. The pinned Xray router looks up the actual Linux
// process owning the SOCKS connection, not a mocked decision. On Android the
// identical process matcher receives Android's numeric UID instead.
func adPlanRequest(t *testing.T, socks, target int, host string) bool {
    t.Helper()
    conn := open(t, socks, target)
    defer conn.Close()
    _ = conn.SetDeadline(time.Now().Add(3*time.Second))
    request := "GET / HTTP/1.1\r\nHost: "+host+"\r\nConnection: close\r\n\r\n"
    if _, err := io.WriteString(conn, request); err != nil { return false }
    reply := make([]byte,len(request))
    _, err := io.ReadFull(conn,reply)
    return err==nil && string(reply)==request
}

func TestAdProcessPlanPeer(t *testing.T) {
    value := os.Getenv("CONTOUR_OWNED_AD_PLAN_PEER")
    if value=="" { return }
    // Only the two loopback ports supplied by this test, no external address.
    parts:=strings.Split(value,",")
    if len(parts)!=2 { t.Fatal("bad peer fixture") }
    socks,e1:=strconv.Atoi(parts[0]); target,e2:=strconv.Atoi(parts[1])
    if e1!=nil||e2!=nil||socks<1||socks>65535||target<1||target>65535 {t.Fatal("bad peer ports")}
    if !adPlanRequest(t,socks,target,"ads.example.test") { t.Fatal("other process incorrectly blocked") }
}

func TestAdProcessPlanIsolatesTwoActualProcesses(t *testing.T) {
    path,err:=os.Executable();must(t,err)
    actual,err:=os.Readlink("/proc/self/exe");must(t,err)
    if strings.HasSuffix(actual," (deleted)") {t.Fatal("cannot confirm own executable")}
    own:=strings.TrimSuffix(filepath.Base(actual),".exe")
    if own=="" {t.Fatal("own process name absent")}
    peer:=filepath.Join(t.TempDir(),"contour-owned-ad-peer")
    body,err:=os.ReadFile(path);must(t,err)
    must(t,os.WriteFile(peer,body,0700))
    target:=echoServer(t)
    socks:=freePort(t)
    base:=fmt.Sprintf(`{"log":{"loglevel":"warning"},"inbounds":[{"tag":"tun-fixture","listen":"127.0.0.1","port":%d,"protocol":"socks","settings":{"auth":"noauth"},"sniffing":{"enabled":true,"destOverride":["http","tls"],"routeOnly":true}}],"outbounds":[{"tag":"block","protocol":"blackhole"}],"routing":{"rules":[{"type":"field","network":"tcp,udp","outboundTag":"block"}]}}`,socks)
    core:=NewCoreController(quiet{});must(t,core.StartLoop(base,0));defer core.StopLoop()
    must(t,core.AddExit(exit("direct")))
    apply:=func(byIP bool){
        rule:=map[string]any{"type":"field","inboundTag":[]string{"tun-fixture"},"process":[]string{own},"outboundTag":"block"}
        if byIP {rule["ip"]=[]string{"127.0.0.1"}} else {rule["domain"]=[]string{"domain:ads.example.test"}}
        rules:=[]map[string]any{rule,{"type":"field","inboundTag":[]string{"tun-fixture"},"outboundTag":"direct"}}
        encoded,err:=json.Marshal(map[string]any{"domainStrategy":"AsIs","rules":rules});must(t,err)
        must(t,core.ReplaceRules(string(encoded)))
    }
    other:=func(){
        cmd:=exec.Command(peer,"-test.run=^TestAdProcessPlanPeer$","-test.v")
        cmd.Env=append(os.Environ(),fmt.Sprintf("CONTOUR_OWNED_AD_PLAN_PEER=%d,%d",socks,target))
        raw,err:=cmd.CombinedOutput(); if err!=nil {t.Fatalf("independent peer: %v %s",err,raw)}
    }
    apply(false)
    if adPlanRequest(t,socks,target,"ads.example.test") || adPlanRequest(t,socks,target,"sub.ads.example.test") {t.Fatal("configured domain survived blackhole")}
    if !adPlanRequest(t,socks,target,"notads.example.test") || !adPlanRequest(t,socks,target,"game.example.test") {t.Fatal("unrelated domain blocked")}
    other()
    apply(true)
    if adPlanRequest(t,socks,target,"ads.example.test") {t.Fatal("configured IP survived blackhole")}
    other()
    t.Log("owned actual Xray process/domain and IP blackhole: one process blocked, distinct executable still reached the same loopback endpoint")
}
