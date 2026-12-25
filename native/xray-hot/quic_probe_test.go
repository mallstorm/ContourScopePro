package libv2ray

import (
    "context"
    "crypto/ecdsa"
    "crypto/elliptic"
    "crypto/rand"
    "crypto/tls"
    "crypto/x509"
    "math/big"
    "net"
    "testing"
    "time"

    "github.com/apernet/quic-go"
)

func TestHotQuicProbeUsesExactOutboundAndValidatesCertificate(t *testing.T) {
    key, err := ecdsa.GenerateKey(elliptic.P256(), rand.Reader)
    must(t, err)
    leaf := &x509.Certificate{SerialNumber: big.NewInt(1), DNSNames: []string{"quic.test"},
        NotBefore: time.Now().Add(-time.Hour), NotAfter: time.Now().Add(time.Hour),
        KeyUsage: x509.KeyUsageDigitalSignature | x509.KeyUsageCertSign,
        ExtKeyUsage: []x509.ExtKeyUsage{x509.ExtKeyUsageServerAuth}, IsCA: true, BasicConstraintsValid: true}
    raw, err := x509.CreateCertificate(rand.Reader, leaf, leaf, &key.PublicKey, key)
    must(t, err)
    cert, err := x509.ParseCertificate(raw)
    must(t, err)
    roots := x509.NewCertPool(); roots.AddCert(cert)
    server, err := quic.ListenAddr("127.0.0.1:0", &tls.Config{
        Certificates: []tls.Certificate{{Certificate: [][]byte{raw}, PrivateKey: key}},
        NextProtos: []string{"h3"}, MinVersion: tls.VersionTLS13,
    }, nil)
    must(t, err)
    t.Cleanup(func(){server.Close()})
    go func() {
        for {
            conn, err := server.Accept(context.Background())
            if err != nil { return }
            go func(){ <-conn.Context().Done() }()
        }
    }()
    controller, _, _ := start(t)
    must(t, controller.AddExit(exit("app-exit-pass")))
    must(t, controller.AddExit(`{"tag":"app-exit-block","protocol":"blackhole"}`))
    // Router is still default blackhole, therefore success proves forced dispatch.
    remote := server.Addr().(*net.UDPAddr)
    config := &tls.Config{ServerName:"quic.test", RootCAs:roots, NextProtos:[]string{"h3"}, MinVersion:tls.VersionTLS13}
    check := func(tag string, config *tls.Config) error {
        ctx, cancel := context.WithTimeout(context.Background(), 3*time.Second)
        defer cancel()
        return probeQuicAt(ctx, controller.coreInstance, tag, remote, config)
    }
    must(t, check("app-exit-pass", config))
    if check("app-exit-block", config) == nil { t.Fatal("blocked exit verified") }
    wrong := config.Clone(); wrong.ServerName = "wrong.test"
    if check("app-exit-pass", wrong) == nil { t.Fatal("wrong TLS hostname verified") }
    if check("missing", config) == nil { t.Fatal("missing exit verified") }
}
