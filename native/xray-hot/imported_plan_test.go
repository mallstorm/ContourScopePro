package libv2ray

import (
	"context"
	"encoding/json"
	"os"
	"testing"

	xnet "github.com/xtls/xray-core/common/net"
	"github.com/xtls/xray-core/common/session"
	"github.com/xtls/xray-core/features/routing"
	routingsession "github.com/xtls/xray-core/features/routing/session"
)

// The fixture is emitted by the application's XrayConfigHarness.
// Real Xray route decisions are checked without contacting the fixture destinations.
func TestPlanImportedGeneralVpn(t *testing.T) {
	raw, err := os.ReadFile("testdata/imported-general-plan.json")
	must(t, err)
	var config map[string]any
	must(t, json.Unmarshal(raw, &config))
	config["inbounds"].([]any)[0].(map[string]any)["port"] = freePort(t)
	config["routing"].(map[string]any)["domainStrategy"] = "AsIs"
	encoded, err := json.Marshal(config)
	must(t, err)
	controller := NewCoreController(quiet{})
	must(t, controller.StartLoop(string(encoded), 0))
	defer controller.StopLoop()
	router := controller.coreInstance.GetFeature(routing.RouterType()).(routing.Router)
	cases := []struct {
		ingress, domain string
		port            xnet.Port
		expected        string
	}{
		{"contour-socks", "deny.example.test", 443, "deny"},
		{"contour-socks", "other.example.test", 443, "other"},
		{"contour-socks", "direct.example.test", 443, "proxy-main"},
		{"contour-socks", "unmatched.example.test", 443, "proxy-main"},
		{"contour-socks", "deny.example.test", 53, "contour-dns"},
		{"contour-dns-resolver", "resolver.example.test", 443, "proxy-main"},
	}
	for _, c := range cases {
		ctx := session.ContextWithInbound(context.Background(), &session.Inbound{Tag: c.ingress})
		ctx = session.ContextWithOutbounds(ctx, []*session.Outbound{{Target: xnet.TCPDestination(xnet.DomainAddress(c.domain), c.port)}})
		route, err := router.PickRoute(routingsession.AsRoutingContext(ctx))
		must(t, err)
		if actual := route.GetOutboundTag(); actual != c.expected {
			t.Fatalf("%s %s:%d: got %q; want %q", c.ingress, c.domain, c.port, actual, c.expected)
		}
		t.Logf("%s %s:%d -> %s", c.ingress, c.domain, c.port, c.expected)
	}
}

// TLS migration keeps the native Xray validator enabled; no network request is performed.
func TestPlanPinnedTLSAccepted(t *testing.T) {
	raw, err := os.ReadFile("testdata/imported-general-plan.json")
	must(t, err)
	var config map[string]any
	must(t, json.Unmarshal(raw, &config))
	config["inbounds"].([]any)[0].(map[string]any)["port"] = freePort(t)
	primary := config["outbounds"].([]any)[0].(map[string]any)
	primary["streamSettings"] = map[string]any{"network": "tcp", "security": "tls", "tlsSettings": map[string]any{
		"serverName": "primary.example", "allowInsecure": false,
		"pinnedPeerCertSha256": "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",
	}}
	encoded, err := json.Marshal(config)
	must(t, err)
	controller := NewCoreController(quiet{})
	must(t, controller.StartLoop(string(encoded), 0))
	defer controller.StopLoop()
}
