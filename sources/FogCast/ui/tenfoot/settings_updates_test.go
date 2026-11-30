package tenfoot

import (
	"path/filepath"
	"testing"
	"time"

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
