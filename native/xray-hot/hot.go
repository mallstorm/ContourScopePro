// Добавки ContourScope к AndroidLibXrayLite: выходы и правила меняются без перезапуска ядра,
// а обрываются только соединения заменяемого выхода или одного приложения.
package libv2ray

import (
	"context"
	"encoding/json"
	"errors"
	"strconv"
	"sync"

	"github.com/xtls/xray-core/common"
	corenet "github.com/xtls/xray-core/common/net"
	"github.com/xtls/xray-core/common/serial"
	"github.com/xtls/xray-core/common/session"
	core "github.com/xtls/xray-core/core"
	"github.com/xtls/xray-core/features/inbound"
	"github.com/xtls/xray-core/features/outbound"
	"github.com/xtls/xray-core/features/routing"
	"github.com/xtls/xray-core/infra/conf"
	"github.com/xtls/xray-core/transport"
)

const anyUID = -2

type liveConn struct {
	uid    int
	cancel context.CancelFunc
	link   *transport.Link
}

func (c *liveConn) abort() {
	common.Interrupt(c.link.Reader)
	common.Interrupt(c.link.Writer)
	c.cancel()
}

// trackedExit помнит открытые через выход соединения, чтобы их можно было оборвать избирательно.
type trackedExit struct {
	outbound.Handler
	mu     sync.Mutex
	live   map[*liveConn]struct{}
	closed bool
}

// uidOfConnection заменяется в тестах: на сборщике нет Android.
var uidOfConnection = func(ctx context.Context) int {
	inbound := session.InboundFromContext(ctx)
	outbounds := session.OutboundsFromContext(ctx)
	if inbound == nil || len(outbounds) == 0 || !inbound.Source.IsValid() {
		return -1
	}
	target := outbounds[len(outbounds)-1].OriginalTarget
	if !target.IsValid() || !target.Address.Family().IsIP() || !inbound.Source.Address.Family().IsIP() ||
		inbound.Source.Address.IP().IsLoopback() {
		return -1
	}
	network := "tcp"
	if target.Network == corenet.Network_UDP {
		network = "udp"
	}
	_, name, _, err := corenet.FindProcess(network, inbound.Source.Address.IP().String(), uint16(inbound.Source.Port),
		target.Address.IP().String(), uint16(target.Port))
	if err != nil {
		return -1
	}
	uid, err := strconv.Atoi(name)
	if err != nil {
		return -1
	}
	return uid
}

func (e *trackedExit) Dispatch(ctx context.Context, link *transport.Link) {
	inner, cancel := context.WithCancel(ctx)
	defer cancel()
	conn := &liveConn{uid: uidOfConnection(ctx), cancel: cancel, link: link}
	e.mu.Lock()
	if e.closed {
		e.mu.Unlock()
		conn.abort()
		return
	}
	e.live[conn] = struct{}{}
	e.mu.Unlock()
	defer func() {
		e.mu.Lock()
		delete(e.live, conn)
		e.mu.Unlock()
	}()
	e.Handler.Dispatch(inner, link)
}

func (e *trackedExit) abortWhere(uid int, closing bool) int {
	e.mu.Lock()
	if closing {
		e.closed = true
	}
	var doomed []*liveConn
	for conn := range e.live {
		if uid == anyUID || conn.uid == uid {
			doomed = append(doomed, conn)
		}
	}
	e.mu.Unlock()
	for _, conn := range doomed {
		conn.abort()
	}
	return len(doomed)
}

func (x *CoreController) running() (*core.Instance, error) {
	if !x.IsRunning || x.coreInstance == nil {
		return nil, errors.New("core is not running")
	}
	return x.coreInstance, nil
}

func (x *CoreController) tracked(manager outbound.Manager, tag string) (*trackedExit, error) {
	exit, ok := manager.GetHandler(tag).(*trackedExit)
	if !ok {
		return nil, errors.New("no such exit: " + tag)
	}
	return exit, nil
}

// AddExit добавляет выход из JSON одного outbound. Метка должна быть новой.
func (x *CoreController) AddExit(outboundJSON string) error {
	x.coreMutex.Lock()
	defer x.coreMutex.Unlock()
	instance, err := x.running()
	if err != nil {
		return err
	}
	var detour conf.OutboundDetourConfig
	if err := json.Unmarshal([]byte(outboundJSON), &detour); err != nil {
		return err
	}
	if detour.Tag == "" {
		return errors.New("exit needs a tag")
	}
	config, err := detour.Build()
	if err != nil {
		return err
	}
	raw, err := core.CreateObject(instance, config)
	if err != nil {
		return err
	}
	handler, ok := raw.(outbound.Handler)
	if !ok {
		return errors.New("not an outbound")
	}
	manager := instance.GetFeature(outbound.ManagerType()).(outbound.Manager)
	return manager.AddHandler(context.Background(), &trackedExit{Handler: handler, live: map[*liveConn]struct{}{}})
}

// RemoveExit убирает выход и обрывает только его соединения.
func (x *CoreController) RemoveExit(tag string) error {
	x.coreMutex.Lock()
	defer x.coreMutex.Unlock()
	instance, err := x.running()
	if err != nil {
		return err
	}
	manager := instance.GetFeature(outbound.ManagerType()).(outbound.Manager)
	exit, err := x.tracked(manager, tag)
	if err != nil {
		return err
	}
	if err := manager.RemoveHandler(context.Background(), tag); err != nil {
		return err
	}
	exit.abortWhere(anyUID, true)
	return exit.Handler.Close()
}

// CloseUidConnections обрывает соединения одного приложения через выход, который остаётся для других.
func (x *CoreController) CloseUidConnections(tag string, uid int) (int, error) {
	x.coreMutex.Lock()
	defer x.coreMutex.Unlock()
	instance, err := x.running()
	if err != nil {
		return 0, err
	}
	exit, err := x.tracked(instance.GetFeature(outbound.ManagerType()).(outbound.Manager), tag)
	if err != nil {
		return 0, err
	}
	return exit.abortWhere(uid, false), nil
}

// AddEntry добавляет локальный вход (самопроверка, расшифровка) из JSON одного inbound.
func (x *CoreController) AddEntry(inboundJSON string) error {
	x.coreMutex.Lock()
	defer x.coreMutex.Unlock()
	instance, err := x.running()
	if err != nil {
		return err
	}
	var detour conf.InboundDetourConfig
	if err := json.Unmarshal([]byte(inboundJSON), &detour); err != nil {
		return err
	}
	if detour.Tag == "" {
		return errors.New("entry needs a tag")
	}
	config, err := detour.Build()
	if err != nil {
		return err
	}
	return core.AddInboundHandler(instance, config)
}

// RemoveEntry закрывает локальный вход.
func (x *CoreController) RemoveEntry(tag string) error {
	x.coreMutex.Lock()
	defer x.coreMutex.Unlock()
	instance, err := x.running()
	if err != nil {
		return err
	}
	return instance.GetFeature(inbound.ManagerType()).(inbound.Manager).RemoveHandler(context.Background(), tag)
}

type ruleReloader interface {
	AddRule(*serial.TypedMessage, bool) error
}

// ReplaceRules заменяет все правила маршрутизации. Уже открытые соединения не пересматриваются.
// Первым выходом начальной конфигурации должен быть закрытый: он получает всё, для чего в этот миг нет правила.
func (x *CoreController) ReplaceRules(routingJSON string) error {
	x.coreMutex.Lock()
	defer x.coreMutex.Unlock()
	instance, err := x.running()
	if err != nil {
		return err
	}
	var source conf.RouterConfig
	if err := json.Unmarshal([]byte(routingJSON), &source); err != nil {
		return err
	}
	config, err := source.Build()
	if err != nil {
		return err
	}
	reloader, ok := instance.GetFeature(routing.RouterType()).(ruleReloader)
	if !ok {
		return errors.New("router cannot be reloaded")
	}
	return reloader.AddRule(serial.ToTypedMessage(config), false)
}
