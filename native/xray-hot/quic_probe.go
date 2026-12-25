package libv2ray

import (
    "context"
    "crypto/tls"
    "errors"
    "net"
    "strings"
    "sync"
    "time"

    "github.com/apernet/quic-go"
    corenet "github.com/xtls/xray-core/common/net"
    "github.com/xtls/xray-core/common/session"
    core "github.com/xtls/xray-core/core"
    "github.com/xtls/xray-core/features/outbound"
)

// The connection has exactly one UDP destination and goes through Xray's
// forced outbound, not a system UDP socket or an unauthenticated SOCKS relay.
type quicProbePacketConn struct {
    net.Conn
    remote *net.UDPAddr
    once sync.Once
}

func (p *quicProbePacketConn) ReadFrom(b []byte) (int, net.Addr, error) {
    n, err := p.Conn.Read(b)
    return n, p.remote, err
}
func (p *quicProbePacketConn) WriteTo(b []byte, addr net.Addr) (int, error) {
    target, ok := addr.(*net.UDPAddr)
    if !ok || !target.IP.Equal(p.remote.IP) || target.Port != p.remote.Port {
        return 0, errors.New("QUIC probe target changed")
    }
    return p.Conn.Write(b)
}
func (p *quicProbePacketConn) LocalAddr() net.Addr {
    return &net.UDPAddr{IP: net.IPv4zero, Port: 0}
}
func (p *quicProbePacketConn) Close() error {
    var err error
    p.once.Do(func() { err = p.Conn.Close() })
    return err
}

func probeQuicAt(ctx context.Context, instance *core.Instance, tag string, remote *net.UDPAddr, tlsConfig *tls.Config) error {
    manager := instance.GetFeature(outbound.ManagerType()).(outbound.Manager)
    if _, ok := manager.GetHandler(tag).(*trackedExit); !ok {
        return errors.New("QUIC probe exit not found")
    }
    ctx = session.SetForcedOutboundTagToContext(ctx, tag)
    raw, err := core.Dial(ctx, instance, corenet.UDPDestination(corenet.IPAddress(remote.IP), corenet.Port(remote.Port)))
    if err != nil { return err }
    pc := &quicProbePacketConn{Conn: raw, remote: remote}
    // The Xray pipe does not implement socket deadlines. Closing it on timeout
    // is necessary to unblock the QUIC reader, including when the relay drops UDP.
    stop := context.AfterFunc(ctx, func() { _ = pc.Close() })
    tr := &quic.Transport{Conn: pc}
    defer func() { stop(); _ = pc.Close(); _ = tr.Close() }()
    connection, err := tr.Dial(ctx, remote, tlsConfig, &quic.Config{
        HandshakeIdleTimeout: 4*time.Second, MaxIdleTimeout: 4*time.Second,
        InitialPacketSize: 1200,
    })
    if err != nil { return err }
    defer connection.CloseWithError(0, "")
    if connection.ConnectionState().TLS.NegotiatedProtocol != "h3" {
        return errors.New("HTTP/3 ALPN not negotiated")
    }
    return nil
}

// ProbeQuicOutbound verifies an authenticated TLS 1.3 QUIC handshake to the
// documented Cloudflare public HTTP/3 endpoint on UDP/443. Only a currently
// installed app exit can be tested. No arbitrary external target or direct fallback.
func (x *CoreController) ProbeQuicOutbound(tag string) (int64, error) {
    if !strings.HasPrefix(tag, "app-exit-") { return -1, errors.New("not an app exit") }
    x.coreMutex.Lock()
    instance, err := x.running()
    if err != nil { x.coreMutex.Unlock(); return -1, err }
    manager := instance.GetFeature(outbound.ManagerType()).(outbound.Manager)
    selected, err := x.tracked(manager, tag)
    x.coreMutex.Unlock()
    if err != nil { return -1, err }
    ctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
    defer cancel()
    start := time.Now()
    err = probeQuicAt(ctx, instance, tag, &net.UDPAddr{IP: net.ParseIP("1.1.1.1"), Port: 443},
        &tls.Config{ServerName: "cloudflare-dns.com", MinVersion: tls.VersionTLS13, NextProtos: []string{"h3"}})
    if err != nil { return -1, err }
    x.coreMutex.Lock()
    defer x.coreMutex.Unlock()
    current, err := x.running()
    if err != nil || current != instance || manager.GetHandler(tag) != selected {
        return -1, errors.New("QUIC probe exit changed")
    }
    return time.Since(start).Milliseconds(), nil
}
