package tenfoot

import (
	"context"
	"crypto/ed25519"
	"crypto/rand"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"fmt"
	"io"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"sync/atomic"
	"testing"
	"time"

	"github.com/DeanoC/FogCast/corecatalog"
	"github.com/DeanoC/FogCast/corepackage"
	"github.com/DeanoC/FogCast/ui/rooms"
	"github.com/DeanoC/FogCast/ui/theme"
)

func TestSettingsUpdatesThemeChannelAndCatalogOpen(t *testing.T) {
	dir := t.TempDir()
	prefsPath := filepath.Join(dir, "tenfoot.json")
	themesDir := filepath.Join(dir, "themes")
	if _, err := theme.InstallTheme(themesDir, "amber", []byte("name = \"Amber\"\nbackground = \"#1a1004\"\nhighlight = \"#ffb000\"\n"), ".toml"); err != nil {
		t.Fatal(err)
	}

	app := NewApp(nil, 1280, 720, 10)
	app.SetPrefsPath(prefsPath)
	app.SetThemesDir(themesDir)
	app.SetRooms(rooms.NewIndex(rooms.Examples()), "")

	now := time.Now()
	app.mu.Lock()
	app.settingsOpen = true
	app.openSettingsSectionLocked(settingsSectionDisplay)
	app.focusSettingsRowLocked("theme")
	app.mu.Unlock()

	// Cycle default -> paper -> arcade -> night -> amber (installed).
	for _, want := range []string{theme.NamePaper, theme.NameArcade, theme.NameNight, "Amber"} {
		app.HandleCommand(CmdRight, now)
		if got := app.Snapshot().Theme.Name; got != want {
			t.Fatalf("after theme cycle got %q, want %q", got, want)
		}
	}

	prefs, err := loadTenfootPrefs(prefsPath)
	if err != nil || prefs.Theme != "amber" {
		t.Fatalf("persisted theme = %+v, err=%v", prefs.Theme, err)
	}

	// Open Updates section and verify channel cycling + Get More opening example.catalog.
	app.mu.Lock()
	app.openSettingsSectionLocked(settingsSectionUpdates)
	app.focusSettingsRowLocked("update-channel")
	app.mu.Unlock()

	app.HandleCommand(CmdRight, now)
	prefs, err = loadTenfootPrefs(prefsPath)
	if err != nil || prefs.UpdateChannel != "experimental" {
		t.Fatalf("persisted update_channel = %q, err=%v", prefs.UpdateChannel, err)
	}

	app.mu.Lock()
	app.focusSettingsRowLocked("get-more")
	app.mu.Unlock()
	app.HandleCommand(CmdSelect, now)

	snap := app.Snapshot()
	if snap.Settings.Open || !snap.Room.Open || snap.Room.ID != "example.catalog" {
		t.Fatalf("after Get More: settings=%v room=%v id=%q", snap.Settings.Open, snap.Room.Open, snap.Room.ID)
	}
}

func TestConfiguredAppWiresCatalogServiceAndAppliesTheme(t *testing.T) {
	dir := t.TempDir()
	feedDir := filepath.Join(dir, "feed")
	if err := os.MkdirAll(feedDir, 0o755); err != nil {
		t.Fatal(err)
	}

	payload := []byte("synthetic-pong-rbf")
	payloadSum := sha256.Sum256(payload)
	payloadHex := hex.EncodeToString(payloadSum[:])
	recipeSum := sha256.Sum256([]byte("fes.pong"))
	desc := corepackage.Descriptor{
		Format: 2,
		Core: corepackage.Core{
			ID:          "fes.pong",
			Name:        "Pong",
			Description: "Wiring test core",
			Version:     "1.0.0",
			System:      "pong",
		},
		Target: corepackage.Target{
			Platform:           "de10_nano",
			Device:             "5CSEBA6U23I7",
			ProgrammingProfile: "fes-gp-v1",
		},
		Payload: corepackage.Payload{File: "core.rbf", Size: int64(len(payload)), SHA256: payloadHex},
		ABI:     corepackage.Contract{ID: "fes.application", Major: 1, Minor: 0},
		Build: corepackage.Build{
			ID:           payloadHex[:32],
			Repository:   "https://github.com/DeanoC/fes",
			Revision:     "0123456789abcdef0123456789abcdef01234567",
			RecipeSHA256: hex.EncodeToString(recipeSum[:]),
			Toolchain:    "test-toolchain",
		},
	}
	fcoreArchive, fcoreIns, err := corepackage.BuildFormat2Archive(desc, payload)
	if err != nil {
		t.Fatal(err)
	}
	fcoreSum := sha256.Sum256(fcoreArchive)
	if err := os.WriteFile(filepath.Join(feedDir, "pong.fcore"), fcoreArchive, 0o644); err != nil {
		t.Fatal(err)
	}

	themeTOML := []byte("name = \"Sunset\"\nbackground = \"#201008\"\nhighlight = \"#ff8844\"\n")
	themeSum := sha256.Sum256(themeTOML)
	if err := os.WriteFile(filepath.Join(feedDir, "sunset.toml"), themeTOML, 0o644); err != nil {
		t.Fatal(err)
	}

	pub, priv, err := ed25519.GenerateKey(rand.Reader)
	if err != nil {
		t.Fatal(err)
	}
	idx := corecatalog.IndexV2{
		SchemaVersion: corecatalog.SchemaVersionV2,
		PublisherID:   "org.fes.official",
		Channel:       "stable",
		PublishedAt:   "2026-11-30T00:00:00Z",
		Cores: []corecatalog.CoreV2{{
			CoreID:      "fes.pong",
			System:      "pong",
			FamilyID:    "pong",
			Label:       "Pong",
			Description: "Wiring test core",
			CoreClass:   corecatalog.ClassConsole,
			Origin:      corecatalog.OriginFESNative,
			Standing:    corecatalog.StandingTier1,
			Version:     "1.0.0",
			License:     "BSD-2-Clause",
			Compatibility: corecatalog.CompatibilityV2{
				Platform:           "de10_nano",
				ProgrammingProfile: "fes-gp-v1",
				ABI:                corecatalog.ABIContract{ID: "fes.application", Major: 1, Minor: 0},
			},
			MediaProfile: corecatalog.MediaProfileV2{RequiresMedia: false},
			Artifact: corecatalog.ArtifactV2{
				Kind:      corecatalog.ArtifactFCore,
				URL:       "pong.fcore",
				SHA256:    hex.EncodeToString(fcoreSum[:]),
				Size:      int64(len(fcoreArchive)),
				PackageID: fcoreIns.PackageID,
			},
		}},
		Themes: []corecatalog.ThemeV2{{
			ID:          "sunset",
			Title:       "Sunset",
			Author:      "FES",
			Version:     "1.0.0",
			MinUIAPI:    1,
			Description: "Warm sunset theme",
			URL:         "sunset.toml",
			SHA256:      hex.EncodeToString(themeSum[:]),
			Size:        int64(len(themeTOML)),
		}},
	}
	rawIdx, err := json.Marshal(idx)
	if err != nil {
		t.Fatal(err)
	}
	sig, err := corecatalog.SignIndexV2(rawIdx, priv)
	if err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(feedDir, "index.json"), rawIdx, 0o644); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(feedDir, "index.json.sig"), []byte(sig), 0o644); err != nil {
		t.Fatal(err)
	}

	var uploaded, selected atomic.Bool
	hostSrv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		switch {
		case r.Method == http.MethodGet && r.URL.Path == "/api/v1/target/capabilities":
			_, _ = w.Write([]byte(`{"platform":"de10_nano","programming_profiles":["fes-gp-v1"],"abis":[{"id":"fes.application","major":1,"minor":0,"interfaces":[]}]}`))
		case r.Method == http.MethodGet && r.URL.Path == "/api/v1/target/core-selections":
			_, _ = w.Write([]byte(`{"selections":[]}`))
		case r.Method == http.MethodPut && r.URL.Path == "/api/v1/target/core-selections/fes.pong":
			var req struct {
				PackageID string `json:"package_id"`
			}
			if err := json.NewDecoder(r.Body).Decode(&req); err != nil || req.PackageID != fcoreIns.PackageID {
				t.Errorf("unexpected target selection body: err=%v pkg=%q", err, req.PackageID)
			}
			selected.Store(true)
			_, _ = fmt.Fprintf(w, `{"core_id":"fes.pong","package_id":%q}`, fcoreIns.PackageID)
		case r.Method == http.MethodGet && r.URL.Path == "/api/v1/core-packages":
			_, _ = w.Write([]byte(`{"packages":[]}`))
		case r.Method == http.MethodGet && r.URL.Path == "/api/v1/library/core-entries":
			_, _ = w.Write([]byte(`{"entries":[]}`))
		case r.Method == http.MethodPost && r.URL.Path == "/api/v1/core-packages":
			body, _ := io.ReadAll(r.Body)
			if string(body) != string(fcoreArchive) {
				t.Errorf("uploaded archive mismatch (%d vs %d bytes)", len(body), len(fcoreArchive))
			}
			uploaded.Store(true)
			w.WriteHeader(http.StatusCreated)
			_ = json.NewEncoder(w).Encode(fcoreIns)
		default:
			http.NotFound(w, r)
		}
	}))
	defer hostSrv.Close()

	prefsDir := filepath.Join(dir, "config")
	if err := os.MkdirAll(prefsDir, 0o755); err != nil {
		t.Fatal(err)
	}
	prefsPath := filepath.Join(prefsDir, "tenfoot.json")
	sourcesJSON, err := json.Marshal([]catalogSourceFileEntry{{
		ID:           "official",
		Label:        "FES Official",
		BaseURL:      feedDir,
		Channel:      "stable",
		PublicKeyHex: hex.EncodeToString(pub),
		Official:     true,
		Enabled:      true,
	}})
	if err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(prefsDir, "catalog-sources.json"), sourcesJSON, 0o644); err != nil {
		t.Fatal(err)
	}

	themesDir := filepath.Join(dir, "themes")
	app, err := configuredApp(Options{
		APIBase:         hostSrv.URL,
		PrefsPath:       prefsPath,
		ThemesDir:       themesDir,
		RoomsDir:        filepath.Join(dir, "rooms"),
		CatalogCacheDir: filepath.Join(dir, "cache"),
		NoAttract:       true,
		NoAttractSet:    true,
	})
	if err != nil {
		t.Fatal(err)
	}
	defer app.Stop()

	if app.catalogSvc == nil {
		t.Fatal("expected configuredApp to wire catalogSvc")
	}
	ctx := context.Background()
	snap, err := app.catalogSvc.Snapshot(ctx, true)
	if err != nil {
		t.Fatalf("Snapshot: %v", err)
	}
	if len(snap.Cores) != 1 || snap.Cores[0].CoreID != "fes.pong" || len(snap.Themes) != 1 || snap.Themes[0].ID != "sunset" {
		t.Fatalf("unexpected catalog snapshot: %+v", snap)
	}

	waitJob := func(jobID string) {
		t.Helper()
		deadline := time.Now().Add(3 * time.Second)
		for time.Now().Before(deadline) {
			cur, err := app.catalogSvc.Snapshot(ctx, false)
			if err != nil {
				t.Fatal(err)
			}
			for _, j := range cur.Jobs {
				if j.ID == jobID && j.Phase == "ready" {
					return
				}
				if j.ID == jobID && (j.Phase == "failed" || j.Phase == "canceled") {
					t.Fatalf("job %s failed: %+v", jobID, j)
				}
			}
			time.Sleep(15 * time.Millisecond)
		}
		t.Fatalf("timed out waiting for job %s", jobID)
	}

	themeJob, err := app.catalogSvc.InstallTheme(ctx, "official", "sunset")
	if err != nil {
		t.Fatalf("InstallTheme: %v", err)
	}
	waitJob(themeJob.ID)
	if err := app.catalogSvc.ApplyTheme(ctx, "sunset"); err != nil {
		t.Fatalf("ApplyTheme: %v", err)
	}
	if got := app.Snapshot().Theme.Name; got != "Sunset" {
		t.Fatalf("active theme = %q, want Sunset", got)
	}
	prefs, err := loadTenfootPrefs(prefsPath)
	if err != nil || prefs.Theme != "sunset" {
		t.Fatalf("persisted theme = %q, err=%v", prefs.Theme, err)
	}

	coreJob, err := app.catalogSvc.InstallCore(ctx, "official", "fes.pong")
	if err != nil {
		t.Fatalf("InstallCore: %v", err)
	}
	waitJob(coreJob.ID)
	if !uploaded.Load() {
		t.Fatal("expected core upload to POST /api/v1/core-packages")
	}
	if !selected.Load() {
		t.Fatal("expected target core selection via PUT /api/v1/target/core-selections/fes.pong")
	}
}
