package libv2ray

import (
	"encoding/json"
	"os"
	"path/filepath"
	"strings"
	"testing"

	"github.com/xtls/xray-core/common/protocol/tls/cert"
)

// Образец строит само приложение (UceAppRoutesTest.sampleForTheLibraryCheckIsWritten).
func TestPlanBuiltByTheAppIsAccepted(t *testing.T) {
	raw, err := os.ReadFile("testdata/xray-plan.json")
	if err != nil {
		t.Fatal(err)
	}
	folder := t.TempDir()
	authority, _ := cert.MustGenerate(nil, cert.Authority(true))
	certificate, key := authority.ToPEM()
	paths := map[string]string{"CERT": filepath.Join(folder, "ca.crt"), "KEY": filepath.Join(folder, "ca.key"), "KEYLOG": filepath.Join(folder, "keys.log")}
	must(t, os.WriteFile(paths["CERT"], certificate, 0o600))
	must(t, os.WriteFile(paths["KEY"], key, 0o600))
	text := string(raw)
	for name, path := range paths {
		text = strings.ReplaceAll(text, `"`+name+`"`, `"`+path+`"`)
	}
	var sample struct {
		Base      map[string]any    `json:"base"`
		Outbounds []json.RawMessage `json:"outbounds"`
		Inbounds  []json.RawMessage `json:"inbounds"`
		Routing   json.RawMessage   `json:"routing"`
	}
	must(t, json.Unmarshal([]byte(text), &sample))
	// Туннеля Android на сборщике нет: всё остальное берётся как есть.
	sample.Base["inbounds"] = []any{}
	base, err := json.Marshal(sample.Base)
	must(t, err)

	controller := NewCoreController(quiet{})
	must(t, controller.StartLoop(string(base), 0))
	defer controller.StopLoop()
	apply := func() {
		for _, item := range sample.Outbounds {
			if err := controller.AddExit(string(item)); err != nil {
				t.Fatalf("exit refused: %v: %s", err, item)
			}
		}
		for _, item := range sample.Inbounds {
			if err := controller.AddEntry(string(item)); err != nil {
				t.Fatalf("entry refused: %v: %s", err, item)
			}
		}
		must(t, controller.ReplaceRules(string(sample.Routing)))
	}
	remove := func() {
		for _, group := range []struct {
			items []json.RawMessage
			drop  func(string) error
		}{{sample.Outbounds, controller.RemoveExit}, {sample.Inbounds, controller.RemoveEntry}} {
			for _, item := range group.items {
				var tagged struct{ Tag string }
				must(t, json.Unmarshal(item, &tagged))
				must(t, group.drop(tagged.Tag))
			}
		}
	}
	// Дважды: убранное добавляется снова под теми же метками.
	apply()
	remove()
	apply()
	if len(sample.Outbounds) < 8 || len(sample.Inbounds) < 6 {
		t.Fatalf("the sample is too small: %d exits, %d entries", len(sample.Outbounds), len(sample.Inbounds))
	}
}
