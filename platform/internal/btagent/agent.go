package btagent

import (
	"context"
	"errors"
	"fmt"
	"io"
	"log"
	"net"
	"path"
	"strings"
	"sync"
	"time"
)

const (
	systemSocket = "/var/run/dbus/system_bus_socket"
	agentPath    = "/org/fes/bluetooth/agent"
	agentCap     = "NoInputNoOutput"
	dbusDest     = "org.freedesktop.DBus"
	dbusPath     = "/org/freedesktop/DBus"
	dbusIface    = "org.freedesktop.DBus"
	bluezDest    = "org.bluez"
	adapterIface = "org.bluez.Adapter1"
	deviceIface  = "org.bluez.Device1"
	agentIface   = "org.bluez.Agent1"
	propsIface   = "org.freedesktop.DBus.Properties"
	objectsIface = "org.freedesktop.DBus.ObjectManager"
	flagNoReply  = 1
	// staleBondRemovalMax bounds recovery attempts for one device during this
	// agent lifetime, including attempts whose RemoveDevice call fails.
	staleBondRemovalMax = 3
	pairCallTimeout     = 35 * time.Second
	pairCleanupTimeout  = 10 * time.Second
	maxReconnects       = 4
	maxPairs            = 4
)

type dbusError struct {
	Name    string
	Message string
}

func (e *dbusError) Error() string {
	if e.Name == "" {
		return "dbus error"
	}
	if e.Message != "" {
		return e.Name + ": " + e.Message
	}
	return e.Name
}

func isName(err error, name string) bool {
	var de *dbusError
	return errors.As(err, &de) && de.Name == name
}

type devInfo struct {
	Path             string
	Address          string
	AddressType      string
	Name             string
	UUIDs            []string
	Class            uint32
	Appearance       uint16
	Modalias         string
	ManufacturerData map[uint16][]byte
	Paired           bool
	Connected        bool
	Trusted          bool
}

type adapterInfo struct {
	Path        string
	Name        string
	Alias       string
	Address     string
	Powered     bool
	Discovering bool
}

// ServeWithControl dials the system bus and pairs/reconnects controllers
// until ctx is cancelled or the bus connection fails. If ctrl is non-nil, it
// also handles pairing-window and device-removal commands from the local UI.
func ServeWithControl(ctx context.Context, ctrl *ControlServer) error {
	conn, err := net.DialTimeout("unix", systemSocket, 2*time.Second)
	if err != nil {
		return err
	}
	return RunWithControl(ctx, conn, ctrl)
}

// RunWithControl pairs and reconnects Bluetooth controllers until ctx is
// cancelled or the bus connection fails. The caller redials.
func RunWithControl(ctx context.Context, raw io.ReadWriteCloser, ctrl *ControlServer) error {
	defer raw.Close()
	stop := make(chan struct{})
	defer close(stop)
	go func() {
		select {
		case <-ctx.Done():
			raw.Close()
		case <-stop:
		}
	}()
	bus, err := handshake(raw)
	if err != nil {
		return err
	}
	a := &agent{
		bus:                      bus,
		attempts:                 newAttempts(),
		devices:                  map[string]devInfo{},
		adapters:                 map[string]adapterInfo{},
		configuredAdapters:       map[string]struct{}{},
		pendingPairingCancel:     map[string]struct{}{},
		logged:                   map[string]time.Time{},
		staleBondRemoved:         map[string]struct{}{},
		staleBondRemovalAttempts: map[string]int{},
		reconnectDone:            make(chan reconnectResult, maxReconnects),
		pairDone:                 make(chan pairResult, maxPairs),
		activePairAdapters:       map[string]struct{}{},
		deviceGeneration:         map[string]uint64{},
		forgotten:                map[string]struct{}{},
		controlCh:                make(chan controlRequest, 8),
	}
	a.initSwitch2()
	bus.onCall = a.handleCall
	go bus.readLoop()
	if ctrl != nil {
		ctrl.attach(a)
		defer ctrl.detach(a)
	}
	if err := a.run(ctx); err != nil {
		if ctx.Err() != nil {
			return ctx.Err()
		}
		return err
	}
	return nil
}

type agent struct {
	bus                      *bus
	attempts                 *attempts
	devices                  map[string]devInfo
	adapters                 map[string]adapterInfo
	logged                   map[string]time.Time
	bluezOwner               string
	registeredOwner          string
	configuredAdapters       map[string]struct{}
	pendingPairingCancel     map[string]struct{}
	staleBondMu              sync.Mutex
	staleBondRemoved         map[string]struct{}
	staleBondRemovalAttempts map[string]int
	reconnectDone            chan reconnectResult
	reconnects               int
	reconnectCtx             context.Context
	reconnectCancel          context.CancelFunc
	pairDone                 chan pairResult
	pairs                    int
	activePairAdapters       map[string]struct{}
	pairingCtx               context.Context
	pairingCancel            context.CancelFunc
	deviceGeneration         map[string]uint64

	pairingUntil           time.Time
	pairingTimer           *time.Timer
	forgotten              map[string]struct{}
	controlCh              chan controlRequest
	now                    func() time.Time
	switch2                *switch2Manager
	switch2Events          chan switch2Event
	switch2PausedDiscovery map[string]bool

	statusMu           sync.RWMutex
	cachedStatus       Status
	cachedPairingUntil time.Time
}

func (a *agent) initSwitch2() {
	if a.switch2Events == nil {
		a.switch2Events = make(chan switch2Event, 16)
	}
	if a.switch2PausedDiscovery == nil {
		a.switch2PausedDiscovery = map[string]bool{}
	}
	if a.switch2 == nil {
		a.switch2 = newSwitch2Manager(newSwitch2Store(""), a.switch2Events)
	}
}

type reconnectResult struct {
	dev        devInfo
	owner      string
	trustErr   error
	err        error
	generation uint64
}

type pairResult struct {
	dev                    devInfo
	owner                  string
	generation             uint64
	pairErr                error
	pendingCancel          bool
	restoreFailedAfterPair bool
	restoreErr             error
	trustErr               error
	connectErr             error
}

func (a *agent) clock() time.Time {
	if a.now != nil {
		return a.now()
	}
	return time.Now()
}

func (a *agent) pairingActive(now time.Time) bool {
	return !a.pairingUntil.IsZero() && now.Before(a.pairingUntil)
}

func (a *agent) resetPairingTimer(d time.Duration) {
	if a.pairingTimer == nil {
		a.pairingTimer = time.NewTimer(d)
		return
	}
	if !a.pairingTimer.Stop() {
		select {
		case <-a.pairingTimer.C:
		default:
		}
	}
	a.pairingTimer.Reset(d)
}

func (a *agent) stopPairingTimer() {
	if a.pairingTimer == nil {
		return
	}
	if !a.pairingTimer.Stop() {
		select {
		case <-a.pairingTimer.C:
		default:
		}
	}
}

func (a *agent) pairingTimerChan() <-chan time.Time {
	if a.pairingTimer == nil {
		return nil
	}
	return a.pairingTimer.C
}

func (a *agent) run(ctx context.Context) error {
	a.resetReconnectContext(ctx)
	a.resetPairingContext(ctx)
	defer func() {
		a.reconnectCancel()
		a.pairingCancel()
		a.stopPairingTimer()
		a.switch2.CloseAll()
	}()
	if _, err := a.call(ctx, dbusDest, dbusPath, dbusIface, "Hello", "", nil, 10*time.Second); err != nil {
		return err
	}
	if err := a.addSignalMatches(ctx); err != nil {
		return err
	}
	owner, err := a.nameOwner(ctx, bluezDest)
	if err != nil {
		if isName(err, "org.freedesktop.DBus.Error.NameHasNoOwner") {
			log.Printf("bluetooth: waiting for %s to acquire its D-Bus name", bluezDest)
		} else {
			return fmt.Errorf("D-Bus GetNameOwner for %s: %w", bluezDest, err)
		}
	} else {
		a.bluezOwner = owner
		if err := a.setupBlueZ(ctx); err != nil {
			log.Printf("bluetooth: setup failed for org.bluez owner %s: %v", owner, err)
		}
	}
	a.publishSnapshot()
	ticker := time.NewTicker(15 * time.Second)
	defer ticker.Stop()
	switch2Ticker := time.NewTicker(4 * time.Second)
	defer switch2Ticker.Stop()
	for {
		select {
		case <-ctx.Done():
			return ctx.Err()
		case <-a.bus.done:
			a.bus.mu.Lock()
			err := a.bus.err
			a.bus.mu.Unlock()
			if err == nil {
				err = io.ErrClosedPipe
			}
			return err
		case <-a.bus.kick:
			if err := a.handleSignals(ctx); err != nil {
				return err
			}
		case result := <-a.reconnectDone:
			if err := a.handleReconnectResult(ctx, result); err != nil {
				return err
			}
		case result := <-a.pairDone:
			if err := a.handlePairResult(ctx, result); err != nil {
				return err
			}
		case ev := <-a.switch2Events:
			a.handleSwitch2Event(ctx, ev)
		case req := <-a.controlCh:
			a.handleControl(ctx, req)
		case <-a.pairingTimerChan():
			if !a.pairingUntil.IsZero() && !a.clock().Before(a.pairingUntil) {
				a.pairingUntil = time.Time{}
				clear(a.switch2PausedDiscovery)
				a.resetPairingContext(ctx)
				a.stopDiscoveryAll(ctx)
				a.publishSnapshot()
			}
		case <-switch2Ticker.C:
			a.trySwitch2Reconnect(ctx)
		case <-ticker.C:
			if a.bluezOwner == "" {
				continue
			}
			if a.registeredOwner != a.bluezOwner {
				if err := a.setupBlueZ(ctx); err != nil {
					log.Printf("bluetooth: setup failed for org.bluez owner %s: %v", a.bluezOwner, err)
				}
				continue
			}
			if err := a.refresh(ctx); err != nil {
				if ctx.Err() != nil {
					return ctx.Err()
				}
				a.logf("refresh", "bluetooth: %v", err)
			}
		}
	}
}

func (a *agent) nameOwner(ctx context.Context, name string) (string, error) {
	reply, err := a.call(ctx, dbusDest, dbusPath, dbusIface, "GetNameOwner", "s", bodyString(name), 10*time.Second)
	if err != nil {
		return "", err
	}
	d := &decoder{b: reply.Body}
	owner, rest, err := d.readComplete("s")
	if err != nil || rest != "" {
		return "", errors.New("D-Bus GetNameOwner returned an invalid owner")
	}
	value, ok := owner.(string)
	if !ok || value == "" {
		return "", errors.New("D-Bus GetNameOwner returned an empty owner")
	}
	return value, nil
}

func (a *agent) setupBlueZ(ctx context.Context) error {
	if a.bluezOwner == "" {
		return nil
	}
	if a.registeredOwner != a.bluezOwner {
		err := a.callVoid(ctx, bluezDest, "/org/bluez", "org.bluez.AgentManager1", "RegisterAgent", "os", bodyPathString(agentPath, agentCap), 10*time.Second)
		if err != nil && !isName(err, "org.bluez.Error.AlreadyExists") {
			return fmt.Errorf("RegisterAgent: %w", err)
		}
		if err := a.callVoid(ctx, bluezDest, "/org/bluez", "org.bluez.AgentManager1", "RequestDefaultAgent", "o", bodyPath(agentPath), 10*time.Second); err != nil {
			return fmt.Errorf("RequestDefaultAgent: %w", err)
		}
		a.registeredOwner = a.bluezOwner
		log.Printf("bluetooth: agent registered as default for org.bluez owner %s", a.bluezOwner)
	}
	if err := a.refresh(ctx); err != nil {
		return fmt.Errorf("refresh BlueZ adapters: %w", err)
	}
	return nil
}

func (a *agent) handleSignals(ctx context.Context) error {
	for {
		batch := a.bus.drain()
		if len(batch) == 0 {
			return nil
		}
		for _, msg := range batch {
			if err := a.onSignal(ctx, msg); err != nil {
				return err
			}
		}
	}
}

func (a *agent) refresh(ctx context.Context) error {
	reply, err := a.call(ctx, bluezDest, "/", objectsIface, "GetManagedObjects", "", nil, 10*time.Second)
	if err != nil {
		return err
	}
	devices, adapters, err := decodeObjects(reply.Body)
	if err != nil {
		return err
	}
	for devicePath, next := range devices {
		if old, ok := a.devices[devicePath]; !ok || old.Paired != next.Paired {
			a.invalidateDevice(devicePath)
		}
	}
	for devicePath := range a.devices {
		if _, ok := devices[devicePath]; !ok {
			a.invalidateDevice(devicePath)
		}
	}
	a.devices = devices
	a.retryPendingPairingCleanup()
	a.adapters = adapters
	for path := range a.configuredAdapters {
		if _, ok := a.adapters[path]; !ok {
			delete(a.configuredAdapters, path)
		}
	}
	for path := range adapters {
		a.configure(ctx, path)
	}
	a.publishSnapshot()
	for _, dev := range devices {
		a.act(ctx, dev)
	}
	return nil
}

func (a *agent) addSignalMatches(ctx context.Context) error {
	rules := []string{
		"type='signal',sender='org.bluez',path='/',interface='org.freedesktop.DBus.ObjectManager',member='InterfacesAdded'",
		"type='signal',sender='org.bluez',path='/',interface='org.freedesktop.DBus.ObjectManager',member='InterfacesRemoved'",
		"type='signal',sender='org.bluez',path_namespace='/org/bluez',interface='org.freedesktop.DBus.Properties',member='PropertiesChanged'",
		"type='signal',sender='org.freedesktop.DBus',path='/org/freedesktop/DBus',interface='org.freedesktop.DBus',member='NameOwnerChanged',arg0='org.bluez'",
	}
	for _, rule := range rules {
		if err := a.callVoid(ctx, dbusDest, dbusPath, dbusIface, "AddMatch", "s", bodyString(rule), 10*time.Second); err != nil {
			return fmt.Errorf("dbus AddMatch: %w", err)
		}
	}
	return nil
}

func (a *agent) onSignal(ctx context.Context, msg *Message) error {
	switch msg.Member {
	case "NameOwnerChanged":
		name, _, newOwner, err := decodeNameOwnerChanged(msg.Body)
		if err != nil {
			a.logf("owner", "bluetooth: NameOwnerChanged: %v", err)
			return nil
		}
		if name != bluezDest || newOwner == a.bluezOwner {
			return nil
		}
		previousOwner := a.bluezOwner
		a.resetReconnectContext(ctx)
		a.resetPairingContext(ctx)
		a.bluezOwner = newOwner
		a.registeredOwner = ""
		a.adapters = map[string]adapterInfo{}
		a.devices = map[string]devInfo{}
		a.configuredAdapters = map[string]struct{}{}
		a.pendingPairingCancel = map[string]struct{}{}
		a.switch2PausedDiscovery = map[string]bool{}
		a.stopPairingTimer()
		a.pairingUntil = time.Time{}
		a.resetStaleBondRemovalClaims()
		a.publishSnapshot()
		if newOwner == "" {
			log.Printf("bluetooth: org.bluez owner disappeared from %s", previousOwner)
			return nil
		}
		log.Printf("bluetooth: org.bluez owner changed from %s to %s; restoring agent and adapters", previousOwner, newOwner)
		if err := a.setupBlueZ(ctx); err != nil {
			log.Printf("bluetooth: setup failed for org.bluez owner %s: %v", newOwner, err)
		}
	case "InterfacesAdded":
		path, ifaces, err := decodeAdded(msg.Body)
		if err != nil {
			a.logf("added", "bluetooth: InterfacesAdded: %v", err)
			return nil
		}
		if props, ok := ifaces[adapterIface]; ok {
			a.mergeAdapter(path, props)
			a.configure(ctx, path)
			a.publishSnapshot()
		}
		if props, ok := ifaces[deviceIface]; ok {
			if _, exists := a.devices[path]; !exists {
				a.invalidateDevice(path)
			}
			a.merge(path, props)
			a.publishSnapshot()
			a.act(ctx, a.devices[path])
		}
	case "InterfacesRemoved":
		path, names, err := decodeRemoved(msg.Body)
		if err != nil {
			return nil
		}
		for _, name := range names {
			switch name {
			case deviceIface:
				a.invalidateDevice(path)
				delete(a.devices, path)
			case adapterIface:
				delete(a.adapters, path)
				delete(a.configuredAdapters, path)
			}
		}
		a.publishSnapshot()
	case "PropertiesChanged":
		iface, props, err := decodeChanged(msg.Body)
		if err != nil {
			a.logf("changed", "bluetooth: PropertiesChanged: %v", err)
			return nil
		}
		if iface == deviceIface && msg.Path != "" {
			if paired, ok := props["Paired"].(bool); ok && a.devices[msg.Path].Paired != paired {
				a.invalidateDevice(msg.Path)
			}
			a.merge(msg.Path, props)
			a.publishSnapshot()
			a.act(ctx, a.devices[msg.Path])
		}
		if iface == adapterIface && msg.Path != "" {
			a.mergeAdapter(msg.Path, props)
			if adapterNeedsSetup(props, a.wantAdapterDiscovery(msg.Path)) {
				delete(a.configuredAdapters, msg.Path)
			}
			a.configure(ctx, msg.Path)
			a.publishSnapshot()
		}
	}
	return nil
}

func (a *agent) configure(ctx context.Context, path string) {
	if _, ok := a.configuredAdapters[path]; ok {
		return
	}
	if a.configuredAdapters == nil {
		a.configuredAdapters = map[string]struct{}{}
	}
	sets := []struct {
		name string
		body []byte
	}{
		{"Powered", bodyProp(adapterIface, "Powered", "b", true, 0)},
	}
	pairingPending := a.adapterHasPendingPairing(path)
	if !pairingPending {
		// Keep BlueZ bondability off while idle. Pairable is BlueZ's controller
		// bondable setting, so pairing enables it only for Pair.
		sets = append(sets, struct {
			name string
			body []byte
		}{"Pairable", bodyProp(adapterIface, "Pairable", "b", false, 0)})
	}
	sets = append(sets, struct {
		name string
		body []byte
	}{"Discoverable", bodyProp(adapterIface, "Discoverable", "b", false, 0)})
	configured := true
	for _, set := range sets {
		if ctx.Err() != nil {
			return
		}
		if err := a.callVoid(ctx, bluezDest, path, propsIface, "Set", "ssv", set.body, 10*time.Second); err != nil {
			configured = false
			log.Printf("bluetooth: adapter setup failed %s set %s: %v", path, set.name, err)
			if ctx.Err() != nil {
				return
			}
		}
	}
	wantDiscovery := a.wantAdapterDiscovery(path)
	info := a.adapters[path]
	if wantDiscovery {
		err := a.callVoid(ctx, bluezDest, path, adapterIface, "StartDiscovery", "", nil, 10*time.Second)
		if err != nil && !isName(err, "org.bluez.Error.InProgress") {
			configured = false
			log.Printf("bluetooth: adapter setup failed %s start discovery: %v", path, err)
			if ctx.Err() != nil {
				// The request may have reached BlueZ before cancellation interrupted
				// waiting for its reply. Keep the state conservative so the caller's
				// cancellation cleanup attempts StopDiscovery.
				info.Discovering = true
				a.adapters[path] = info
				return
			}
		} else {
			info.Discovering = true
			a.adapters[path] = info
		}
	} else if info.Discovering {
		err := a.callVoid(ctx, bluezDest, path, adapterIface, "StopDiscovery", "", nil, 10*time.Second)
		if err != nil && !isStopDiscoveryBenign(err) {
			configured = false
			log.Printf("bluetooth: adapter setup failed %s stop discovery: %v", path, err)
		} else {
			info.Discovering = false
			a.adapters[path] = info
		}
	}
	if configured {
		a.configuredAdapters[path] = struct{}{}
		stateDesc := "discovery idle"
		if wantDiscovery {
			stateDesc = "discovery active"
		}
		if pairingPending {
			log.Printf("bluetooth: adapter setup succeeded %s (Pairable restoration pending, %s)", path, stateDesc)
		} else {
			log.Printf("bluetooth: adapter setup succeeded %s (Powered=true Pairable=false Discoverable=false, %s)", path, stateDesc)
		}
	}
}

func isStopDiscoveryBenign(err error) bool {
	var de *dbusError
	if !errors.As(err, &de) {
		return false
	}
	if de.Name == "org.bluez.Error.NotReady" || de.Name == "org.bluez.Error.DoesNotExist" {
		return true
	}
	return de.Name == "org.bluez.Error.Failed" && strings.Contains(strings.ToLower(de.Message), "no discovery")
}

func (a *agent) adapterHasPendingPairing(adapterPath string) bool {
	if _, active := a.activePairAdapters[adapterPath]; active {
		return true
	}
	for devicePath := range a.pendingPairingCancel {
		if path.Dir(devicePath) == adapterPath {
			return true
		}
	}
	return false
}

func (a *agent) retryPendingPairingCleanup() {
	for devicePath := range a.pendingPairingCancel {
		if err := a.cancelPairing(devicePath); err != nil {
			a.logf("cancel-pairing:"+devicePath, "bluetooth: cancel pending pairing %s: %v", devicePath, err)
			continue
		}
		adapterPath := path.Dir(devicePath)
		if err := a.restoreAdapterPairable(adapterPath); err != nil {
			a.logf("restore-pairable:"+adapterPath, "bluetooth: restore adapter pairability %s after pairing cancellation: %v", adapterPath, err)
			continue
		}
		delete(a.pendingPairingCancel, devicePath)
		delete(a.configuredAdapters, adapterPath)
	}
}

func adapterNeedsSetup(props map[string]any, pairingActive bool) bool {
	if powered, ok := props["Powered"].(bool); ok && !powered {
		return true
	}
	if pairable, ok := props["Pairable"].(bool); ok && pairable {
		return true
	}
	if discoverable, ok := props["Discoverable"].(bool); ok && discoverable {
		return true
	}
	if discovering, ok := props["Discovering"].(bool); ok && discovering != pairingActive {
		return true
	}
	return false
}

func (a *agent) act(ctx context.Context, dev devInfo) {
	if adv, isSwitch2 := parseSwitch2Adv(dev.ManufacturerData); isSwitch2 {
		a.actSwitch2(ctx, dev, adv)
		return
	}
	what := decide(dev)
	if what == actionIgnore {
		return
	}
	if what == actionPair && (!a.pairingActive(a.clock()) || a.isForgotten(dev) || a.adapterHasPendingPairing(path.Dir(dev.Path)) || a.pairs >= maxPairs || a.bluezOwner == "") {
		return
	}
	if what == actionConnect && (a.reconnects >= maxReconnects || a.bluezOwner == "") {
		return
	}
	if !a.attempts.Start(dev, time.Now(), what) {
		return
	}
	if what == actionConnect {
		// Keep the event loop free to observe other devices while BlueZ waits
		// for a sleeping controller. Pin calls to the current unique owner so
		// an old attempt cannot mutate a replacement BlueZ instance.
		a.reconnects++
		workerCtx := a.reconnectCtx
		if workerCtx == nil {
			workerCtx = ctx
		}
		go a.reconnect(workerCtx, dev, a.bluezOwner, a.deviceGeneration[dev.Path])
		return
	}
	// Keep the event loop free to serve control requests (including
	// POST /pairing/stop) and timer expiry while BlueZ waits on Pair.
	a.pairs++
	if a.activePairAdapters == nil {
		a.activePairAdapters = map[string]struct{}{}
	}
	a.activePairAdapters[path.Dir(dev.Path)] = struct{}{}
	workerCtx := a.pairingCtx
	if workerCtx == nil {
		workerCtx = ctx
	}
	log.Printf("bluetooth: pairing %s %s", dev.Path, dev.Name)
	go a.pairAndConnect(workerCtx, dev, a.bluezOwner, a.deviceGeneration[dev.Path])
}

func (a *agent) merge(path string, props map[string]any) {
	dev := a.devices[path]
	dev.Path = path
	applyProps(&dev, props)
	a.devices[path] = dev
}

func (a *agent) mergeAdapter(adapterPath string, props map[string]any) {
	info := a.adapters[adapterPath]
	info.Path = adapterPath
	applyAdapterProps(&info, props)
	a.adapters[adapterPath] = info
}

func applyAdapterProps(info *adapterInfo, props map[string]any) {
	if s, ok := props["Name"].(string); ok {
		info.Name = s
	}
	if s, ok := props["Alias"].(string); ok && s != "" {
		info.Alias = s
	}
	if s, ok := props["Address"].(string); ok && s != "" {
		info.Address = strings.ToUpper(s)
	}
	if b, ok := props["Powered"].(bool); ok {
		info.Powered = b
	}
	if b, ok := props["Discovering"].(bool); ok {
		info.Discovering = b
	}
}

func (a *agent) logf(key, format string, args ...any) {
	now := time.Now()
	if t, ok := a.logged[key]; ok && now.Sub(t) < 30*time.Second {
		return
	}
	a.logged[key] = now
	log.Printf(format, args...)
}

func (a *agent) wantAdapterDiscovery(adapterPath string) bool {
	if !a.pairingActive(a.clock()) {
		return false
	}
	return !a.switch2PausedDiscovery[adapterPath]
}

func (a *agent) anyAdapterDiscoveringOrPairing() bool {
	if a.pairs > 0 || len(a.pendingPairingCancel) > 0 {
		return true
	}
	for _, info := range a.adapters {
		if info.Discovering {
			return true
		}
	}
	return false
}

func (a *agent) connectedClassicGamepadCount() int {
	n := 0
	for _, dev := range a.devices {
		if _, isSw2 := parseSwitch2Adv(dev.ManufacturerData); isSw2 {
			continue
		}
		if dev.Connected && isGamepad(dev) {
			n++
		}
	}
	return n
}

func (a *agent) pauseDiscoveryForSwitch2(ctx context.Context, adapterPath string) bool {
	info, ok := a.adapters[adapterPath]
	if !ok || !info.Discovering || a.bluezOwner == "" {
		return true
	}
	if err := a.callVoid(ctx, a.bluezOwner, adapterPath, adapterIface, "StopDiscovery", "", nil, 10*time.Second); err != nil && !isStopDiscoveryBenign(err) {
		a.logf("sw2-stop-disc:"+adapterPath, "bluetooth: pause discovery for switch2 %s: %v", adapterPath, err)
		return false
	}
	info.Discovering = false
	a.adapters[adapterPath] = info
	if a.switch2PausedDiscovery == nil {
		a.switch2PausedDiscovery = map[string]bool{}
	}
	a.switch2PausedDiscovery[adapterPath] = true
	delete(a.configuredAdapters, adapterPath)
	return true
}

func (a *agent) actSwitch2(ctx context.Context, dev devInfo, adv switch2Adv) {
	if a.switch2 == nil || a.isForgotten(dev) {
		return
	}
	addr := deviceAddress(dev)
	if addr == "" || a.switch2.IsConnected(addr) || a.switch2.IsConnecting(addr) {
		return
	}
	rec, bonded := a.switch2.BondedRecord(addr)
	wantBond := adv.PairingMode || !bonded
	if wantBond && (!adv.PairingMode || !a.pairingActive(a.clock())) {
		return
	}
	adapterPath := path.Dir(dev.Path)
	adapter, ok := a.adapters[adapterPath]
	if !ok || adapter.Address == "" {
		return
	}
	if !wantBond {
		if !strings.EqualFold(adv.ReconnectMAC, adapter.Address) {
			return
		}
		if rec.AdapterAddress != "" && !strings.EqualFold(rec.AdapterAddress, adapter.Address) {
			return
		}
	}
	if !a.pauseDiscoveryForSwitch2(ctx, adapterPath) {
		return
	}
	workerCtx := a.reconnectCtx
	if workerCtx == nil {
		workerCtx = ctx
	}
	var pairCtx context.Context
	if wantBond {
		pairCtx = a.pairingCtx
	}
	started := a.switch2.StartConnect(workerCtx, switch2ConnectTarget{
		Address:     addr,
		AddressType: dev.AddressType,
		AdapterMAC:  adapter.Address,
		AdapterPath: adapterPath,
		Bond:        wantBond,
		DialTimeout: 5 * time.Second,
		PairCtx:     pairCtx,
	}, a.connectedClassicGamepadCount())
	if !started && a.switch2PausedDiscovery[adapterPath] {
		delete(a.switch2PausedDiscovery, adapterPath)
		if a.pairingActive(a.clock()) {
			delete(a.configuredAdapters, adapterPath)
			a.configure(ctx, adapterPath)
		}
	}
}

func (a *agent) handleSwitch2Event(ctx context.Context, ev switch2Event) {
	if ev.Kind == switch2EventAttemptFailed && ev.Err != nil && !errors.Is(ev.Err, context.Canceled) && !errors.Is(ev.Err, context.DeadlineExceeded) {
		a.logf("sw2:"+ev.Address, "bluetooth: switch2 %s: %v", ev.Address, ev.Err)
	}
	if ev.AdapterPath != "" && a.switch2PausedDiscovery[ev.AdapterPath] && a.switch2.ConnectingCountForAdapter(ev.AdapterPath) == 0 {
		delete(a.switch2PausedDiscovery, ev.AdapterPath)
		if a.pairingActive(a.clock()) {
			delete(a.configuredAdapters, ev.AdapterPath)
			a.configure(ctx, ev.AdapterPath)
		}
	}
	a.publishSnapshot()
}

func (a *agent) trySwitch2Reconnect(ctx context.Context) {
	if a.switch2 == nil || a.bluezOwner == "" || a.pairingActive(a.clock()) || a.anyAdapterDiscoveringOrPairing() || a.switch2.ConnectingCount() > 0 {
		return
	}
	rec, ok := a.switch2.NextReconnectTarget()
	if !ok {
		return
	}
	var chosen adapterInfo
	found := false
	for _, info := range a.adapters {
		if info.Address == "" || !info.Powered {
			continue
		}
		if rec.AdapterAddress != "" && !strings.EqualFold(info.Address, rec.AdapterAddress) {
			continue
		}
		chosen = info
		found = true
		break
	}
	if !found {
		return
	}
	workerCtx := a.reconnectCtx
	if workerCtx == nil {
		workerCtx = ctx
	}
	a.switch2.StartConnect(workerCtx, switch2ConnectTarget{
		Address:     rec.Address,
		AddressType: rec.AddressType,
		AdapterMAC:  chosen.Address,
		AdapterPath: chosen.Path,
		Bond:        false,
		DialTimeout: 2500 * time.Millisecond,
	}, a.connectedClassicGamepadCount())
}
