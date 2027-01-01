package libv2ray

import (
	"context"
	"encoding/json"
	"fmt"
	"io"
	"net"
	"testing"
	"time"

	"github.com/xtls/xray-core/common/session"
)

type quiet struct{}

func (quiet) Startup() int                { return 0 }
func (quiet) Shutdown() int               { return 0 }
func (quiet) OnEmitStatus(int, string) int { return 0 }

// Reserve every requested port at the same time. Sequential listen/close
// can return the same ephemeral port twice, joining two supposed app inlets.
func freePorts(t *testing.T, n int) []int {
	t.Helper()
	listeners := make([]net.Listener, 0, n)
	defer func() { for _, l := range listeners { _ = l.Close() } }()
	ports := make([]int, 0, n)
	for i := 0; i < n; i++ {
		l, err := net.Listen("tcp", "127.0.0.1:0")
		if err != nil { t.Fatal(err) }
		listeners = append(listeners, l)
		ports = append(ports, l.Addr().(*net.TCPAddr).Port)
	}
	return ports
}

func freePort(t *testing.T) int { return freePorts(t, 1)[0] }

func TestHotFixtureAllocatesDistinctPorts(t *testing.T) {
	for i := 0; i < 100; i++ {
		p := freePorts(t, 2)
		if p[0] == p[1] { t.Fatal("fixture inlets share a port") }
	}
}

func echoServer(t *testing.T) int {
	l, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { l.Close() })
	go func() {
		for {
			c, err := l.Accept()
			if err != nil {
				return
			}
			go func() { io.Copy(c, c); c.Close() }()
		}
	}()
	return l.Addr().(*net.TCPAddr).Port
}

// open подключается через SOCKS-вход ядра к эхо-серверу.
func open(t *testing.T, socks, target int) net.Conn {
	c, err := net.DialTimeout("tcp", fmt.Sprintf("127.0.0.1:%d", socks), 3*time.Second)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { c.Close() })
	c.SetDeadline(time.Now().Add(5 * time.Second))
	c.Write([]byte{5, 1, 0})
	if _, err := io.ReadFull(c, make([]byte, 2)); err != nil {
		t.Fatal(err)
	}
	c.Write([]byte{5, 1, 0, 1, 127, 0, 0, 1, byte(target >> 8), byte(target)})
	if _, err := io.ReadFull(c, make([]byte, 10)); err != nil {
		t.Fatal(err)
	}
	return c
}

func alive(c net.Conn) bool {
	c.SetDeadline(time.Now().Add(2 * time.Second))
	if _, err := c.Write([]byte("ping")); err != nil {
		return false
	}
	buffer := make([]byte, 4)
	_, err := io.ReadFull(c, buffer)
	return err == nil && string(buffer) == "ping"
}

func exit(tag string) string {
	return fmt.Sprintf(`{"tag":%q,"protocol":"freedom","settings":{"finalRules":[{"action":"allow"}]}}`, tag)
}

func rules(pairs ...string) string {
	var list []map[string]any
	for i := 0; i+1 < len(pairs); i += 2 {
		list = append(list, map[string]any{"type": "field", "inboundTag": []string{pairs[i]}, "outboundTag": pairs[i+1]})
	}
	list = append(list, map[string]any{"type": "field", "network": "tcp,udp", "outboundTag": "block"})
	out, _ := json.Marshal(map[string]any{"rules": list})
	return string(out)
}

func start(t *testing.T) (*CoreController, int, int) {
	ports := freePorts(t, 2)
	a, b := ports[0], ports[1]
	inbound := func(tag string, port int) string {
		return fmt.Sprintf(`{"tag":%q,"listen":"127.0.0.1","port":%d,"protocol":"socks","settings":{"auth":"noauth"}}`, tag, port)
	}
	config := fmt.Sprintf(`{"log":{"loglevel":"warning"},"inbounds":[%s,%s],"outbounds":[{"tag":"block","protocol":"blackhole"}],"routing":{"rules":[{"type":"field","network":"tcp,udp","outboundTag":"block"}]}}`,
		inbound("in-a", a), inbound("in-b", b))
	controller := NewCoreController(quiet{})
	if err := controller.StartLoop(config, 0); err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { controller.StopLoop() })
	return controller, a, b
}

func must(t *testing.T, err error) {
	t.Helper()
	if err != nil {
		t.Fatal(err)
	}
}

func TestHotChangesLeaveOtherConnectionsAlone(t *testing.T) {
	echo := echoServer(t)
	controller, a, b := start(t)

	if alive(open(t, a, echo)) {
		t.Fatal("without a rule the connection must not get out")
	}
	must(t, controller.AddExit(exit("a1")))
	must(t, controller.ReplaceRules(rules("in-a", "a1")))
	first := open(t, a, echo)
	if !alive(first) {
		t.Fatal("the first app has no network")
	}

	// Появилось второе приложение.
	must(t, controller.AddExit(exit("b1")))
	must(t, controller.ReplaceRules(rules("in-a", "a1", "in-b", "b1")))
	second := open(t, b, echo)
	if !alive(first) || !alive(second) {
		t.Fatal("adding an app broke a connection")
	}

	// Первому сменили сервер.
	must(t, controller.AddExit(exit("a2")))
	must(t, controller.ReplaceRules(rules("in-a", "a2", "in-b", "b1")))
	if !alive(first) {
		t.Fatal("rules alone must not touch open connections")
	}
	must(t, controller.RemoveExit("a1"))
	if alive(first) {
		t.Fatal("the connection through the removed exit survived")
	}
	if !alive(second) {
		t.Fatal("changing one app broke another")
	}
	moved := open(t, a, echo)
	if !alive(moved) {
		t.Fatal("the changed app did not come back")
	}

	// Второе приложение выключили.
	must(t, controller.ReplaceRules(rules("in-a", "a2")))
	must(t, controller.RemoveExit("b1"))
	if alive(second) {
		t.Fatal("removed app connection survived")
	}
	if !alive(moved) {
		t.Fatal("removing an app interrupted the other app")
	}
	if alive(open(t, b, echo)) {
		t.Fatal("a removed app must not get out")
	}
	if controller.RemoveExit("b1") == nil {
		t.Fatal("removing twice must report an error")
	}
}

func TestConnectionsOfOneAppOnASharedExit(t *testing.T) {
	previous := uidOfConnection
	defer func() { uidOfConnection = previous }()
	uidOfConnection = func(ctx context.Context) int {
		if inbound := session.InboundFromContext(ctx); inbound != nil && inbound.Tag == "in-a" {
			return 10101
		}
		return 10202
	}
	echo := echoServer(t)
	controller, a, b := start(t)
	must(t, controller.AddExit(exit("shared")))
	must(t, controller.ReplaceRules(rules("in-a", "shared", "in-b", "shared")))
	first, second := open(t, a, echo), open(t, b, echo)
	if !alive(first) || !alive(second) {
		t.Fatal("no network")
	}
	count, err := controller.CloseUidConnections("shared", 10101)
	must(t, err)
	if count != 1 || alive(first) || !alive(second) {
		t.Fatalf("only the first app must be closed, closed %d", count)
	}
	if !alive(open(t, a, echo)) {
		t.Fatal("the exit must keep working")
	}
}

func TestHotEntries(t *testing.T) {
	echo := echoServer(t)
	controller, _, _ := start(t)
	port := freePort(t)
	must(t, controller.AddExit(exit("e1")))
	must(t, controller.AddEntry(fmt.Sprintf(`{"tag":"probe","listen":"127.0.0.1","port":%d,"protocol":"socks","settings":{"auth":"noauth"}}`, port)))
	must(t, controller.ReplaceRules(rules("probe", "e1")))
	if !alive(open(t, port, echo)) {
		t.Fatal("the added entry does not work")
	}
	must(t, controller.RemoveEntry("probe"))
	if c, err := net.DialTimeout("tcp", fmt.Sprintf("127.0.0.1:%d", port), time.Second); err == nil {
		c.Close()
		t.Fatal("the removed entry still listens")
	}
}
