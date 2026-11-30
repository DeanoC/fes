// Package catalogmanager coordinates remote Catalog v2 refreshes and
// non-blocking background installations of cores, rooms, and themes.
package catalogmanager

import (
	"bytes"
	"context"
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"sort"
	"strings"
	"sync"
	"sync/atomic"
	"time"

	"github.com/DeanoC/FogCast/corecatalog"
	"github.com/DeanoC/FogCast/corepackage"
	"github.com/DeanoC/FogCast/internal/kitpackages"
	"github.com/DeanoC/FogCast/ui/rooms"
	"github.com/DeanoC/FogCast/ui/theme"
)

type JobKind string

const (
	JobCore  JobKind = "core"
	JobRoom  JobKind = "room"
	JobTheme JobKind = "theme"
)

type JobPhase string

const (
	PhaseQueued      JobPhase = "queued"
	PhaseDownloading JobPhase = "downloading"
	PhaseVerifying   JobPhase = "verifying"
	PhaseWrapping    JobPhase = "wrapping"
	PhaseInstalling  JobPhase = "installing"
	PhaseReady       JobPhase = "ready"
	PhaseFailed      JobPhase = "failed"
	PhaseCanceled    JobPhase = "canceled"
)

type JobSnapshot struct {
	ID         string    `json:"id"`
	Kind       JobKind   `json:"kind"`
	SourceID   string    `json:"source_id,omitempty"`
	TargetID   string    `json:"target_id"`
	Label      string    `json:"label"`
	Phase      JobPhase  `json:"phase"`
	Downloaded int64     `json:"downloaded"`
	Total      int64     `json:"total"`
	Error      string    `json:"error,omitempty"`
	PackageID  string    `json:"package_id,omitempty"`
	CreatedAt  time.Time `json:"created_at"`
	UpdatedAt  time.Time `json:"updated_at"`
}

type SourceState struct {
	Source    corecatalog.Source
	Index     *corecatalog.IndexV2
	FromCache bool
	Error     string
	UpdatedAt time.Time
}

type CoreInstaller interface {
	InstallAndSelect(ctx context.Context, coreID string, archive []byte, inspection corepackage.Inspection) error
}

// KitStoreInstaller installs and selects verified archives in a kitpackages.Store.
type KitStoreInstaller struct {
	Store *kitpackages.Store
}

func (k KitStoreInstaller) InstallAndSelect(ctx context.Context, coreID string, archive []byte, inspection corepackage.Inspection) error {
	if k.Store == nil {
		return errors.New("catalog manager: missing core package store")
	}
	installed, _, err := k.Store.Install(ctx, int64(len(archive)), bytes.NewReader(archive))
	if err != nil {
		return err
	}
	if installed.PackageID != inspection.PackageID {
		return errors.New("catalog manager: installed package identity mismatch")
	}
	selections, err := k.Store.Selections(ctx)
	if err != nil {
		return err
	}
	expectedID := ""
	for _, sel := range selections {
		if sel.CoreID == coreID {
			expectedID = sel.PackageID
			break
		}
	}
	_, err = k.Store.Select(ctx, coreID, expectedID, installed.PackageID)
	return err
}

type Config struct {
	Remote      *corecatalog.RemoteClient
	Cores       CoreInstaller
	RoomsDir    string
	ThemesDir   string
	WorkDir     string
	Sources     []corecatalog.Source
	Concurrency int
}

type jobEntry struct {
	snap   JobSnapshot
	cancel context.CancelFunc
}

type Manager struct {
	remote      *corecatalog.RemoteClient
	cores       CoreInstaller
	roomsDir    string
	themesDir   string
	workDir     string
	ownsWorkDir bool

	ctx    context.Context
	cancel context.CancelFunc
	wg     sync.WaitGroup
	sem    chan struct{}

	nextID atomic.Uint64

	mu      sync.RWMutex
	sources []SourceState
	jobs    map[string]*jobEntry
	closed  bool
}

func New(cfg Config) (*Manager, error) {
	remote := cfg.Remote
	if remote == nil {
		remote = &corecatalog.RemoteClient{}
	}
	workDir := strings.TrimSpace(cfg.WorkDir)
	ownsWorkDir := false
	if workDir == "" {
		dir, err := os.MkdirTemp("", "fogcast-catalog-*")
		if err != nil {
			return nil, err
		}
		workDir = dir
		ownsWorkDir = true
	} else if err := os.MkdirAll(workDir, 0o755); err != nil {
		return nil, err
	}
	conc := cfg.Concurrency
	if conc < 1 {
		conc = 2
	}
	states := make([]SourceState, 0, len(cfg.Sources))
	for _, src := range cfg.Sources {
		states = append(states, SourceState{Source: src})
	}
	ctx, cancel := context.WithCancel(context.Background())
	return &Manager{
		remote:      remote,
		cores:       cfg.Cores,
		roomsDir:    strings.TrimSpace(cfg.RoomsDir),
		themesDir:   strings.TrimSpace(cfg.ThemesDir),
		workDir:     workDir,
		ownsWorkDir: ownsWorkDir,
		ctx:         ctx,
		cancel:      cancel,
		sem:         make(chan struct{}, conc),
		sources:     states,
		jobs:        make(map[string]*jobEntry),
	}, nil
}

// RefreshSources fetches and verifies every enabled catalog source, updating
// the manager's in-memory index snapshot.
func (m *Manager) RefreshSources(ctx context.Context) []SourceState {
	m.mu.RLock()
	snapshot := make([]SourceState, len(m.sources))
	copy(snapshot, m.sources)
	m.mu.RUnlock()

	for i := range snapshot {
		st := &snapshot[i]
		if !st.Source.Enabled {
			continue
		}
		idx, fromCache, err := m.remote.FetchIndex(ctx, st.Source)
		st.UpdatedAt = time.Now()
		if err != nil {
			st.Error = err.Error()
			st.FromCache = false
			continue
		}
		idxCopy := idx
		st.Index = &idxCopy
		st.FromCache = fromCache
		st.Error = ""
	}

	m.mu.Lock()
	for i := range m.sources {
		for _, updated := range snapshot {
			if m.sources[i].Source.ID == updated.Source.ID {
				m.sources[i] = updated
				break
			}
		}
	}
	out := m.copySourcesLocked()
	m.mu.Unlock()
	return out
}

func (m *Manager) Sources() []SourceState {
	m.mu.RLock()
	defer m.mu.RUnlock()
	return m.copySourcesLocked()
}

// SetChannel updates the active release channel across configured catalog sources.
func (m *Manager) SetChannel(channel string) {
	if m == nil {
		return
	}
	ch := strings.ToLower(strings.TrimSpace(channel))
	switch ch {
	case "experimental", "nightly":
	default:
		ch = "stable"
	}
	m.mu.Lock()
	for i := range m.sources {
		m.sources[i].Source.Channel = ch
	}
	m.mu.Unlock()
}

func (m *Manager) copySourcesLocked() []SourceState {
	out := make([]SourceState, len(m.sources))
	copy(out, m.sources)
	return out
}

func (m *Manager) IndexFor(sourceID string) (corecatalog.IndexV2, bool) {
	m.mu.RLock()
	defer m.mu.RUnlock()
	for _, st := range m.sources {
		if st.Source.ID == sourceID && st.Index != nil {
			return *st.Index, true
		}
	}
	return corecatalog.IndexV2{}, false
}

func (m *Manager) sourceByID(sourceID string) (corecatalog.Source, bool) {
	m.mu.RLock()
	defer m.mu.RUnlock()
	for _, st := range m.sources {
		if st.Source.ID == sourceID {
			return st.Source, true
		}
	}
	return corecatalog.Source{}, false
}

// EnqueueCore schedules a background download/verify/wrap/install for entry.
func (m *Manager) EnqueueCore(sourceID string, entry corecatalog.CoreV2) (JobSnapshot, error) {
	if m.cores == nil {
		return JobSnapshot{}, errors.New("catalog manager: core installer is not configured")
	}
	src, ok := m.sourceByID(sourceID)
	if !ok {
		return JobSnapshot{}, fmt.Errorf("catalog manager: unknown source %q", sourceID)
	}
	return m.startJob(JobCore, sourceID, entry.CoreID, entry.Label, func(ctx context.Context, id string) error {
		tmpDir, err := os.MkdirTemp(m.workDir, "core-*")
		if err != nil {
			return err
		}
		defer os.RemoveAll(tmpDir)

		archive, ins, err := m.remote.FetchAndWrapCore(ctx, src, entry, tmpDir, func(stage string, d, tot int64) {
			phase := PhaseDownloading
			switch stage {
			case "verifying":
				phase = PhaseVerifying
			case "wrapping":
				phase = PhaseWrapping
			}
			m.updateJobProgress(id, phase, d, tot)
		})
		if err != nil {
			return err
		}
		m.updateJobProgress(id, PhaseInstalling, ins.Descriptor.Payload.Size, ins.Descriptor.Payload.Size)
		if err := m.cores.InstallAndSelect(ctx, entry.CoreID, archive, ins); err != nil {
			return err
		}
		m.setJobPackageID(id, ins.PackageID)
		return nil
	})
}

// EnqueueLocalRBF matches raw .rbf bytes against known mister-rbf-recipe
// entries across loaded catalog sources, wraps them, and installs the core.
func (m *Manager) EnqueueLocalRBF(platform string, rbf []byte) (JobSnapshot, error) {
	if m.cores == nil {
		return JobSnapshot{}, errors.New("catalog manager: core installer is not configured")
	}
	var matched *corecatalog.CoreV2
	var sourceID string
	m.mu.RLock()
	for _, st := range m.sources {
		if st.Index == nil {
			continue
		}
		if entry, ok := corecatalog.MatchLocalRBF(*st.Index, platform, rbf); ok {
			matched = &entry
			sourceID = st.Source.ID
			break
		}
	}
	m.mu.RUnlock()
	if matched == nil {
		return JobSnapshot{}, errors.New("catalog manager: local rbf did not match any known catalog recipe")
	}
	rbfCopy := bytes.Clone(rbf)
	entry := *matched
	return m.startJob(JobCore, sourceID, entry.CoreID, entry.Label, func(ctx context.Context, id string) error {
		m.updateJobProgress(id, PhaseWrapping, int64(len(rbfCopy)), int64(len(rbfCopy)))
		archive, ins, err := corecatalog.WrapMiSTerRBF(entry, rbfCopy)
		if err != nil {
			return err
		}
		m.updateJobProgress(id, PhaseInstalling, int64(len(rbfCopy)), int64(len(rbfCopy)))
		if err := m.cores.InstallAndSelect(ctx, entry.CoreID, archive, ins); err != nil {
			return err
		}
		m.setJobPackageID(id, ins.PackageID)
		return nil
	})
}

// EnqueueRoom schedules a background room pack download and atomic installation.
func (m *Manager) EnqueueRoom(sourceID string, room corecatalog.RoomV2) (JobSnapshot, error) {
	if m.roomsDir == "" {
		return JobSnapshot{}, errors.New("catalog manager: rooms directory is not configured")
	}
	src, ok := m.sourceByID(sourceID)
	if !ok {
		return JobSnapshot{}, fmt.Errorf("catalog manager: unknown source %q", sourceID)
	}
	return m.startJob(JobRoom, sourceID, room.ID, room.Title, func(ctx context.Context, id string) error {
		tmpDir, err := os.MkdirTemp(m.workDir, "room-*")
		if err != nil {
			return err
		}
		defer os.RemoveAll(tmpDir)

		zipPath := filepath.Join(tmpDir, room.ID+".zip")
		err = m.remote.DownloadBlob(ctx, src.BaseURL, room.URL, room.SHA256, room.Size, zipPath, func(d, tot int64) {
			m.updateJobProgress(id, PhaseDownloading, d, tot)
		})
		if err != nil {
			return err
		}
		m.updateJobProgress(id, PhaseInstalling, room.Size, room.Size)
		_, err = rooms.Install(m.roomsDir, zipPath)
		return err
	})
}

// EnqueueTheme schedules a background theme pack download and installation.
func (m *Manager) EnqueueTheme(sourceID string, th corecatalog.ThemeV2) (JobSnapshot, error) {
	if m.themesDir == "" {
		return JobSnapshot{}, errors.New("catalog manager: themes directory is not configured")
	}
	src, ok := m.sourceByID(sourceID)
	if !ok {
		return JobSnapshot{}, fmt.Errorf("catalog manager: unknown source %q", sourceID)
	}
	return m.startJob(JobTheme, sourceID, th.ID, th.Title, func(ctx context.Context, id string) error {
		tmpDir, err := os.MkdirTemp(m.workDir, "theme-*")
		if err != nil {
			return err
		}
		defer os.RemoveAll(tmpDir)

		ext := strings.ToLower(filepath.Ext(th.URL))
		if ext != ".json" {
			ext = ".toml"
		}
		themePath := filepath.Join(tmpDir, th.ID+ext)
		err = m.remote.DownloadBlob(ctx, src.BaseURL, th.URL, th.SHA256, th.Size, themePath, func(d, tot int64) {
			m.updateJobProgress(id, PhaseDownloading, d, tot)
		})
		if err != nil {
			return err
		}
		m.updateJobProgress(id, PhaseInstalling, th.Size, th.Size)
		data, err := os.ReadFile(themePath)
		if err != nil {
			return err
		}
		_, err = theme.InstallTheme(m.themesDir, th.ID, data, ext)
		return err
	})
}

func (m *Manager) startJob(kind JobKind, sourceID, targetID, label string, run func(context.Context, string) error) (JobSnapshot, error) {
	id := fmt.Sprintf("job-%d", m.nextID.Add(1))
	now := time.Now()
	jobCtx, jobCancel := context.WithCancel(m.ctx)

	m.mu.Lock()
	if m.closed {
		m.mu.Unlock()
		jobCancel()
		return JobSnapshot{}, errors.New("catalog manager: closed")
	}
	entry := &jobEntry{
		snap: JobSnapshot{
			ID:        id,
			Kind:      kind,
			SourceID:  sourceID,
			TargetID:  targetID,
			Label:     label,
			Phase:     PhaseQueued,
			CreatedAt: now,
			UpdatedAt: now,
		},
		cancel: jobCancel,
	}
	m.jobs[id] = entry
	snap := entry.snap
	m.wg.Add(1)
	m.mu.Unlock()

	go func() {
		defer m.wg.Done()
		defer jobCancel()
		select {
		case m.sem <- struct{}{}:
		case <-jobCtx.Done():
			m.finishJob(id, PhaseCanceled, jobCtx.Err())
			return
		}
		defer func() { <-m.sem }()

		if err := jobCtx.Err(); err != nil {
			m.finishJob(id, PhaseCanceled, err)
			return
		}
		err := run(jobCtx, id)
		if err != nil {
			if errors.Is(err, context.Canceled) || jobCtx.Err() != nil {
				m.finishJob(id, PhaseCanceled, err)
				return
			}
			m.finishJob(id, PhaseFailed, err)
			return
		}
		m.finishJob(id, PhaseReady, nil)
	}()

	return snap, nil
}

func (m *Manager) updateJobProgress(id string, phase JobPhase, downloaded, total int64) {
	m.mu.Lock()
	defer m.mu.Unlock()
	if j, ok := m.jobs[id]; ok {
		j.snap.Phase = phase
		j.snap.Downloaded = downloaded
		j.snap.Total = total
		j.snap.UpdatedAt = time.Now()
	}
}

func (m *Manager) setJobPackageID(id, packageID string) {
	m.mu.Lock()
	defer m.mu.Unlock()
	if j, ok := m.jobs[id]; ok {
		j.snap.PackageID = packageID
		j.snap.UpdatedAt = time.Now()
	}
}

func (m *Manager) finishJob(id string, phase JobPhase, err error) {
	m.mu.Lock()
	defer m.mu.Unlock()
	if j, ok := m.jobs[id]; ok {
		j.snap.Phase = phase
		if err != nil {
			j.snap.Error = err.Error()
		}
		j.snap.UpdatedAt = time.Now()
	}
}

func (m *Manager) Cancel(jobID string) bool {
	m.mu.RLock()
	j, ok := m.jobs[jobID]
	m.mu.RUnlock()
	if !ok {
		return false
	}
	j.cancel()
	return true
}

func (m *Manager) Job(jobID string) (JobSnapshot, bool) {
	m.mu.RLock()
	defer m.mu.RUnlock()
	j, ok := m.jobs[jobID]
	if !ok {
		return JobSnapshot{}, false
	}
	return j.snap, true
}

func (m *Manager) Jobs() []JobSnapshot {
	m.mu.RLock()
	out := make([]JobSnapshot, 0, len(m.jobs))
	for _, j := range m.jobs {
		out = append(out, j.snap)
	}
	m.mu.RUnlock()
	sort.Slice(out, func(i, j int) bool {
		if !out[i].CreatedAt.Equal(out[j].CreatedAt) {
			return out[i].CreatedAt.Before(out[j].CreatedAt)
		}
		return out[i].ID < out[j].ID
	})
	return out
}

func (m *Manager) Close() error {
	m.mu.Lock()
	if m.closed {
		m.mu.Unlock()
		return nil
	}
	m.closed = true
	m.cancel()
	m.mu.Unlock()
	m.wg.Wait()
	if m.ownsWorkDir {
		return os.RemoveAll(m.workDir)
	}
	return nil
}
