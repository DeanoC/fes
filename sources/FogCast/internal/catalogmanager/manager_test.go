package catalogmanager

import (
	"archive/zip"
	"bytes"
	"context"
	"crypto/ed25519"
	"crypto/rand"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"

	"github.com/DeanoC/FogCast/corecatalog"
	"github.com/DeanoC/FogCast/corepackage"
	"github.com/DeanoC/FogCast/internal/catalogmanager/kitinstaller"
	"github.com/DeanoC/FogCast/internal/kitpackages"
	"github.com/DeanoC/FogCast/ui/gfx"
	"github.com/DeanoC/FogCast/ui/rooms"
	"github.com/DeanoC/FogCast/ui/theme"
)

func buildRoomZip(t *testing.T, id, title string) ([]byte, string) {
	t.Helper()
	var buf bytes.Buffer
	zw := zip.NewWriter(&buf)
	files := map[string]string{
		"room.toml": "id = \"" + id + "\"\ntitle = \"" + title + "\"\nauthor = \"FogCast\"\ndescription = \"Test room\"\nversion = 1\nmain = \"main.lua\"\n",
		"main.lua":  "function draw() gfx.clear(\"#101018\") end\n",
	}
	for name, content := range files {
		w, err := zw.Create(name)
		if err != nil {
			t.Fatal(err)
		}
		if _, err := w.Write([]byte(content)); err != nil {
			t.Fatal(err)
		}
	}
	if err := zw.Close(); err != nil {
		t.Fatal(err)
	}
	data := buf.Bytes()
	sum := sha256.Sum256(data)
	return data, hex.EncodeToString(sum[:])
}

func buildFCoreFixture(t *testing.T, coreID string, payload []byte) ([]byte, corepackage.Inspection, string) {
	t.Helper()
	sum := sha256.Sum256(payload)
	hexSum := hex.EncodeToString(sum[:])
	recipeSum := sha256.Sum256([]byte(coreID))
	desc := corepackage.Descriptor{
		Format: 2,
		Core: corepackage.Core{
			ID:          coreID,
			Name:        "Pong",
			Description: "FES test core",
			Version:     "1.0.0",
			System:      "pong",
		},
		Target: corepackage.Target{
			Platform:           "de10_nano",
			Device:             "5CSEBA6U23I7",
			ProgrammingProfile: "fes-gp-v1",
		},
		Payload: corepackage.Payload{File: "core.rbf", Size: int64(len(payload)), SHA256: hexSum},
		ABI:     corepackage.Contract{ID: "fes.application", Major: 1, Minor: 0},
		Interfaces: []corepackage.Interface{
			{ID: "fes.gamepad", Major: 1, Minor: 0, Required: true},
		},
		Build: corepackage.Build{
			ID:           hexSum[:32],
			Repository:   "https://github.com/DeanoC/fes",
			Revision:     "0123456789abcdef0123456789abcdef01234567",
			RecipeSHA256: hex.EncodeToString(recipeSum[:]),
			Toolchain:    "test-toolchain",
		},
	}
	archive, ins, err := corepackage.BuildFormat2Archive(desc, payload)
	if err != nil {
		t.Fatal(err)
	}
	archSum := sha256.Sum256(archive)
	return archive, ins, hex.EncodeToString(archSum[:])
}

func waitForJob(t *testing.T, m *Manager, id string) JobSnapshot {
	t.Helper()
	deadline := time.Now().Add(10 * time.Second)
	for time.Now().Before(deadline) {
		snap, ok := m.Job(id)
		if !ok {
			t.Fatalf("missing job %s", id)
		}
		if snap.Phase == PhaseReady || snap.Phase == PhaseFailed || snap.Phase == PhaseCanceled {
			return snap
		}
		time.Sleep(15 * time.Millisecond)
	}
	snap, _ := m.Job(id)
	t.Fatalf("timed out waiting for job %s (last phase=%s err=%s)", id, snap.Phase, snap.Error)
	return JobSnapshot{}
}

func TestManagerEndToEndCoresRoomsThemesAndCancel(t *testing.T) {
	pub, priv, err := ed25519.GenerateKey(rand.Reader)
	if err != nil {
		t.Fatal(err)
	}

	fcoreBytes, fcoreIns, fcoreSHA := buildFCoreFixture(t, "fes.pong", []byte("pong-rbf"))
	gbRBF := bytes.Repeat([]byte{0x47, 0x42, 0x11, 0x22}, 256)
	gbSum := sha256.Sum256(gbRBF)
	gbSHA := hex.EncodeToString(gbSum[:])

	roomBytes, roomSHA := buildRoomZip(t, "example.console", "Console Shelf")
	themeBytes := []byte("name = \"Paper Light\"\nbackground = \"#f4f0e8\"\nhighlight = \"#235a46\"\n")
	themeSum := sha256.Sum256(themeBytes)
	themeSHA := hex.EncodeToString(themeSum[:])

	slowGate := make(chan struct{})
	var rawIdx []byte
	var sig string
	srv := httptest.NewTLSServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		switch r.URL.Path {
		case "/index.json":
			_, _ = w.Write(rawIdx)
		case "/index.json.sig":
			_, _ = w.Write([]byte(sig))
		case "/blobs/pong.fcore":
			_, _ = w.Write(fcoreBytes)
		case "/upstream/Gameboy.rbf":
			_, _ = w.Write(gbRBF)
		case "/blobs/slow.rbf":
			select {
			case <-slowGate:
			case <-r.Context().Done():
				return
			}
			_, _ = w.Write(gbRBF)
		case "/blobs/console.zip":
			_, _ = w.Write(roomBytes)
		case "/blobs/paper-light.toml":
			_, _ = w.Write(themeBytes)
		default:
			w.WriteHeader(http.StatusNotFound)
		}
	}))
	defer srv.Close()
	srvURL := srv.URL

	idx := corecatalog.IndexV2{
		SchemaVersion: 2,
		PublisherID:   "org.fes.official",
		Channel:       "stable",
		PublishedAt:   "2026-11-29T22:00:00Z",
		Cores: []corecatalog.CoreV2{
			{
				CoreID:    "fes.pong",
				System:    "pong",
				FamilyID:  "pong",
				Label:     "Pong",
				CoreClass: corecatalog.ClassConsole,
				Origin:    corecatalog.OriginFESNative,
				Standing:  corecatalog.StandingTier1,
				Version:   "1.0.0",
				License:   "MIT",
				Compatibility: corecatalog.CompatibilityV2{
					Platform:           "de10_nano",
					ProgrammingProfile: "fes-gp-v1",
					ABI:                corecatalog.ABIContract{ID: "fes.application", Major: 1, Minor: 0},
					RequiredInterfaces: []string{"fes.gamepad"},
				},
				MediaProfile: corecatalog.MediaProfileV2{RequiresMedia: false},
				Artifact: corecatalog.ArtifactV2{
					Kind:      corecatalog.ArtifactFCore,
					URL:       "blobs/pong.fcore",
					SHA256:    fcoreSHA,
					Size:      int64(len(fcoreBytes)),
					PackageID: fcoreIns.PackageID,
				},
			},
			{
				CoreID:    "mister.gameboy",
				System:    "gb",
				FamilyID:  "gb",
				Label:     "Game Boy",
				CoreClass: corecatalog.ClassHandheld,
				Origin:    corecatalog.OriginMiSTerRBF,
				Standing:  corecatalog.StandingSupported,
				Version:   "2026.6.3",
				License:   "GPL-2.0-or-later",
				Compatibility: corecatalog.CompatibilityV2{
					Platform:           "de10_nano",
					ProgrammingProfile: "mister-gameboy-v1",
					ABI:                corecatalog.ABIContract{ID: "fes.application", Major: 1, Minor: 0},
					RequiredInterfaces: []string{"fes.gamepad"},
				},
				MediaProfile: corecatalog.MediaProfileV2{Extensions: []string{".gb"}, RequiresMedia: true, SupportsSaves: true},
				Artifact: corecatalog.ArtifactV2{
					Kind:            corecatalog.ArtifactMiSTerRBFRecipe,
					UpstreamURL:     srvURL + "/upstream/Gameboy.rbf",
					RBFSHA256:       gbSHA,
					RBFSize:         int64(len(gbRBF)),
					TargetDevice:    "5CSEBA6U23I7",
					BuildRepository: "https://github.com/MiSTer-devel/Gameboy_MiSTer",
					BuildRevision:   "fcc79c8772bb5d29996f6ebf6947b1809acd4732",
					Toolchain:       "upstream published RBF 2026.6.3",
				},
			},
		},
		Rooms: []corecatalog.RoomV2{{
			ID:          "example.console",
			Title:       "Console Shelf",
			Author:      "FogCast",
			Version:     "1.0.0",
			MinUIAPI:    1,
			Description: "Console game shelf",
			URL:         "blobs/console.zip",
			SHA256:      roomSHA,
			Size:        int64(len(roomBytes)),
		}},
		Themes: []corecatalog.ThemeV2{{
			ID:          "paper-light",
			Title:       "Paper Light",
			Author:      "FogCast",
			Version:     "1.0.0",
			MinUIAPI:    1,
			Description: "Warm paper theme",
			URL:         "blobs/paper-light.toml",
			SHA256:      themeSHA,
			Size:        int64(len(themeBytes)),
		}},
	}
	rawIdx, err = json.Marshal(idx)
	if err != nil {
		t.Fatal(err)
	}
	sig, err = corecatalog.SignIndexV2(rawIdx, priv)
	if err != nil {
		t.Fatal(err)
	}

	tmpBase := t.TempDir()
	t.Cleanup(func() {
		_ = filepath.WalkDir(tmpBase, func(path string, entry os.DirEntry, err error) error {
			if err == nil && entry.IsDir() {
				return os.Chmod(path, 0o700)
			}
			return nil
		})
	})

	kitStore, err := kitpackages.New(filepath.Join(tmpBase, "core-library"))
	if err != nil {
		t.Fatal(err)
	}
	roomsDir := filepath.Join(tmpBase, "rooms")
	themesDir := filepath.Join(tmpBase, "themes")

	mgr, err := New(Config{
		Remote: &corecatalog.RemoteClient{
			HTTPClient: srv.Client(),
			CacheDir:   filepath.Join(tmpBase, "cache"),
		},
		Cores:     kitinstaller.KitStoreInstaller{Store: kitStore},
		RoomsDir:  roomsDir,
		ThemesDir: themesDir,
		Sources: []corecatalog.Source{{
			ID:        "official",
			Label:     "FES Official",
			BaseURL:   srv.URL,
			Channel:   "stable",
			PublicKey: pub,
			Official:  true,
			Enabled:   true,
		}},
	})
	if err != nil {
		t.Fatal(err)
	}
	defer mgr.Close()

	states := mgr.RefreshSources(context.Background())
	if len(states) != 1 || states[0].Error != "" || states[0].Index == nil {
		t.Fatalf("RefreshSources = %+v", states)
	}
	loadedIdx, ok := mgr.IndexFor("official")
	if !ok || len(loadedIdx.Cores) != 2 {
		t.Fatalf("IndexFor(official) = %v", ok)
	}

	// 1. Sealed .fcore install.
	jCore, err := mgr.EnqueueCore("official", loadedIdx.Cores[0])
	if err != nil {
		t.Fatal(err)
	}
	if snap := waitForJob(t, mgr, jCore.ID); snap.Phase != PhaseReady || snap.PackageID != fcoreIns.PackageID {
		t.Fatalf("fcore job = %+v", snap)
	}

	// 2. Local RBF match -> wrap -> install.
	jLocal, err := mgr.EnqueueLocalRBF("de10_nano", gbRBF)
	if err != nil {
		t.Fatal(err)
	}
	if snap := waitForJob(t, mgr, jLocal.ID); snap.Phase != PhaseReady || snap.PackageID == "" {
		t.Fatalf("local rbf job = %+v", snap)
	}

	sels, err := kitStore.Selections(context.Background())
	if err != nil || len(sels) != 2 {
		t.Fatalf("kitStore selections = %#v, %v", sels, err)
	}

	// 3. Room install.
	jRoom, err := mgr.EnqueueRoom("official", loadedIdx.Rooms[0])
	if err != nil {
		t.Fatal(err)
	}
	if snap := waitForJob(t, mgr, jRoom.ID); snap.Phase != PhaseReady {
		t.Fatalf("room job = %+v", snap)
	}
	packs, err := rooms.LoadDir(roomsDir)
	if err != nil || len(packs) != 1 || packs[0].ID != "example.console" || !packs[0].Valid() {
		t.Fatalf("rooms.LoadDir = %#v, %v", packs, err)
	}

	// 4. Theme install.
	jTheme, err := mgr.EnqueueTheme("official", loadedIdx.Themes[0])
	if err != nil {
		t.Fatal(err)
	}
	if snap := waitForJob(t, mgr, jTheme.ID); snap.Phase != PhaseReady {
		t.Fatalf("theme job = %+v", snap)
	}
	resolved, err := theme.ResolveWithDir(themesDir, "paper-light")
	if err != nil || resolved.Highlight != gfx.RGB(0x23, 0x5a, 0x46) {
		t.Fatalf("ResolveWithDir = %+v, %v", resolved, err)
	}

	// 5. Cancel a slow in-flight download cleanly.
	slowEntry := loadedIdx.Cores[1]
	slowEntry.CoreID = "mister.slowtest"
	slowEntry.Artifact.UpstreamURL = srv.URL + "/blobs/slow.rbf"
	jSlow, err := mgr.EnqueueCore("official", slowEntry)
	if err != nil {
		t.Fatal(err)
	}
	if !mgr.Cancel(jSlow.ID) {
		t.Fatal("expected Cancel to return true")
	}
	if snap := waitForJob(t, mgr, jSlow.ID); snap.Phase != PhaseCanceled {
		t.Fatalf("slow job after cancel = %+v, want PhaseCanceled", snap)
	}
	close(slowGate)

	if len(mgr.Jobs()) != 5 || strings.TrimSpace(mgr.Jobs()[0].ID) == "" {
		t.Fatalf("unexpected Jobs() list: %+v", mgr.Jobs())
	}
}

func TestManagerSetChannelSwitchesEndpointsAndClearsStaleIndex(t *testing.T) {
	pub, priv, err := ed25519.GenerateKey(rand.Reader)
	if err != nil {
		t.Fatal(err)
	}
	makeSigned := func(channel, coreID, label string) ([]byte, string) {
		idx := corecatalog.IndexV2{
			SchemaVersion: corecatalog.SchemaVersionV2,
			PublisherID:   "org.fes.official",
			Channel:       channel,
			PublishedAt:   "2026-11-30T00:00:00Z",
			Cores: []corecatalog.CoreV2{{
				CoreID:    coreID,
				System:    "pong",
				FamilyID:  "pong",
				Label:     label,
				CoreClass: corecatalog.ClassConsole,
				Origin:    corecatalog.OriginFESNative,
				Standing:  corecatalog.StandingTier1,
				Version:   "1.0.0",
				License:   "MIT",
				Compatibility: corecatalog.CompatibilityV2{
					Platform:           "de10_nano",
					ProgrammingProfile: "fes-gp-v1",
					ABI:                corecatalog.ABIContract{ID: "fes.application", Major: 1, Minor: 0},
				},
				Artifact: corecatalog.ArtifactV2{
					Kind:      corecatalog.ArtifactFCore,
					URL:       "blobs/pong.fcore",
					SHA256:    strings.Repeat("a", 64),
					Size:      16,
					PackageID: strings.Repeat("b", 64),
				},
			}},
		}
		raw, _ := json.Marshal(idx)
		sig, signErr := corecatalog.SignIndexV2(raw, priv)
		if signErr != nil {
			t.Fatal(signErr)
		}
		return raw, sig
	}

	stableRaw, stableSig := makeSigned("stable", "fes.pong", "Pong Stable")
	nightlyRaw, nightlySig := makeSigned("nightly", "fes.pong", "Pong Nightly")
	serveBetaError := true
	srv := httptest.NewTLSServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		switch r.URL.Path {
		case "/stable/index.json":
			_, _ = w.Write(stableRaw)
		case "/stable/index.json.sig":
			_, _ = w.Write([]byte(stableSig))
		case "/nightly/index.json":
			_, _ = w.Write(nightlyRaw)
		case "/nightly/index.json.sig":
			_, _ = w.Write([]byte(nightlySig))
		case "/experimental/index.json":
			if serveBetaError {
				http.Error(w, "unavailable", http.StatusServiceUnavailable)
				return
			}
			http.NotFound(w, r)
		default:
			http.NotFound(w, r)
		}
	}))
	defer srv.Close()

	mgr, err := New(Config{
		Remote: &corecatalog.RemoteClient{HTTPClient: srv.Client(), CacheDir: t.TempDir()},
		Sources: []corecatalog.Source{{
			ID:      "official",
			Label:   "FES",
			BaseURL: srv.URL + "/{channel}",
			ChannelURLs: map[string]string{
				"nightly": srv.URL + "/nightly",
			},
			Channel:   "stable",
			PublicKey: pub,
			Official:  true,
			Enabled:   true,
		}},
	})
	if err != nil {
		t.Fatal(err)
	}
	defer mgr.Close()

	st := mgr.RefreshSources(context.Background())
	if len(st) != 1 || st[0].Index == nil || st[0].Index.Cores[0].Label != "Pong Stable" {
		t.Fatalf("stable refresh = %+v", st)
	}

	mgr.SetChannel("nightly")
	if _, ok := mgr.IndexFor("official"); ok {
		t.Fatal("expected SetChannel to clear cached in-memory index immediately")
	}
	st = mgr.RefreshSources(context.Background())
	if len(st) != 1 || st[0].Index == nil || st[0].Index.Cores[0].Label != "Pong Nightly" {
		t.Fatalf("nightly refresh = %+v", st)
	}

	// Switch to failing channel: old nightly index must not reappear on refresh failure.
	mgr.SetChannel("experimental")
	st = mgr.RefreshSources(context.Background())
	if len(st) != 1 || st[0].Index != nil || st[0].Error == "" {
		t.Fatalf("failing experimental refresh = %+v, want nil Index and Error", st)
	}
}
