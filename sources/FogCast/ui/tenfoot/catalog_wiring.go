//go:build !wasip1 && !tamago

package tenfoot

import (
	"context"
	"crypto/ed25519"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"strings"

	"github.com/DeanoC/FogCast/corecatalog"
	"github.com/DeanoC/FogCast/corepackage"
	"github.com/DeanoC/FogCast/hostclient"
	"github.com/DeanoC/FogCast/internal/catalogmanager"
	"github.com/DeanoC/FogCast/ui/theme"
)

type catalogSourceFileEntry struct {
	ID           string            `json:"id"`
	Label        string            `json:"label"`
	BaseURL      string            `json:"base_url"`
	ChannelURLs  map[string]string `json:"channel_urls,omitempty"`
	Channel      string            `json:"channel"`
	PublicKeyHex string            `json:"public_key_hex"`
	Official     bool              `json:"official"`
	Enabled      bool              `json:"enabled"`
}

type hostCoreInstaller struct {
	client *hostclient.Client
}

func (h hostCoreInstaller) InstallAndSelect(ctx context.Context, _ string, archive []byte, inspection corepackage.Inspection) error {
	if h.client == nil {
		return errors.New("host client unavailable")
	}
	installed, err := h.client.ImportCorePackage(ctx, archive)
	if err != nil {
		return err
	}
	if installed.PackageID != inspection.PackageID {
		return fmt.Errorf("catalog install: installed package %q does not match %q", installed.PackageID, inspection.PackageID)
	}
	return nil
}

func (a *App) configureCatalogService(opts Options) {
	if a == nil {
		return
	}
	prefs := strings.TrimSpace(opts.prefsPath())
	sourcesPath := strings.TrimSpace(opts.CatalogSourcesPath)
	if sourcesPath == "" {
		sourcesPath = strings.TrimSpace(os.Getenv("FOGCAST_CATALOG_SOURCES"))
	}
	if sourcesPath == "" && prefs != "" {
		sourcesPath = filepath.Join(filepath.Dir(prefs), "catalog-sources.json")
	}
	cacheDir := strings.TrimSpace(opts.CatalogCacheDir)
	if cacheDir == "" {
		cacheDir = strings.TrimSpace(os.Getenv("FOGCAST_CATALOG_CACHE"))
	}
	if cacheDir == "" && prefs != "" {
		cacheDir = filepath.Join(filepath.Dir(prefs), "catalog-cache")
	}
	sources, err := loadCatalogSources(sourcesPath, opts.UpdateChannel)
	if err != nil {
		fmt.Fprintf(os.Stderr, "tenfoot: catalog sources %s: %v\n", sourcesPath, err)
	}
	var hc *hostclient.Client
	if a.client != nil {
		hc = a.client.Client
	}
	mgr, err := catalogmanager.New(catalogmanager.Config{
		Remote:    &corecatalog.RemoteClient{CacheDir: cacheDir},
		Cores:     hostCoreInstaller{client: hc},
		RoomsDir:  opts.RoomsDir,
		ThemesDir: opts.ThemesDir,
		Sources:   sources,
	})
	if err != nil {
		fmt.Fprintf(os.Stderr, "tenfoot: catalog manager: %v\n", err)
		return
	}

	platform := strings.TrimSpace(os.Getenv("FOGCAST_PLATFORM"))
	if platform == "" {
		platform = "de10_nano"
	}

	adapter := &catalogmanager.RoomsAdapter{
		Manager: mgr,
		Capabilities: func(context.Context) (corecatalog.RuntimeCapabilities, error) {
			return corecatalog.RuntimeCapabilities{
				Platform: platform,
				ProgrammingProfiles: []string{
					"fes-gp-v1",
					"mister-gameboy-v1",
					"mister-sms-v1",
					"mister-megadrive-v1",
					"mister-arcade-v1",
				},
				ABIs: []corecatalog.ABIContract{
					{ID: "fes.application", Major: 1, Minor: 0},
					{ID: "fes.computer", Major: 1, Minor: 1},
					{ID: "fes.simple-computer", Major: 1, Minor: 0},
					{ID: "fes.simple-game", Major: 1, Minor: 0},
				},
				Interfaces: []string{
					"fes.audio.pcm-s16-stereo-48k",
					"fes.gamepad",
					"fes.gamepad.ports",
					"fes.keyboard",
					"fes.keyboard.hid",
					"fes.media.blob",
					"fes.media.blob-stream",
					"fes.memory.hps-ddr",
					"fes.persistence.words",
					"fes.video.fixed-720p60",
				},
			}, nil
		},
		InstalledCores: func(ctx context.Context) (map[string]string, error) {
			out := map[string]string{}
			if a.client == nil {
				return out, nil
			}
			lib, err := a.client.CoreLibrary(ctx)
			if err != nil {
				return nil, err
			}
			for _, pkg := range lib.Packages {
				if pkg.CoreID != "" && pkg.PackageID != "" {
					out[pkg.CoreID] = pkg.PackageID
				}
			}
			for _, entry := range lib.Entries {
				if entry.CoreID != "" && entry.PackageID != "" {
					out[entry.CoreID] = entry.PackageID
				}
			}
			return out, nil
		},
		RemoveCoreByID: nil,
		ActiveThemeName: func() string {
			a.mu.Lock()
			defer a.mu.Unlock()
			if spec := strings.TrimSpace(a.themeSpec); spec != "" {
				return spec
			}
			return a.theme.Name
		},
		ApplyThemeByName: func(name string) error {
			spec := strings.TrimSpace(name)
			if spec == "" {
				return errors.New("theme name is required")
			}
			a.mu.Lock()
			themesDir := a.themesDir
			a.mu.Unlock()
			th, err := theme.ResolveWithDir(themesDir, spec)
			if err != nil {
				return err
			}
			a.mu.Lock()
			a.theme = th.Complete()
			a.themeSpec = spec
			a.persistPrefsLocked("theme")
			a.status = "theme " + a.settingsThemeValueLocked()
			if a.room != nil && a.roomsIndex != nil {
				a.openRoomLocked(a.room.ID())
			}
			a.mu.Unlock()
			return nil
		},
		ActiveRoomID: func() string {
			a.mu.Lock()
			defer a.mu.Unlock()
			if a.room == nil {
				return ""
			}
			return a.room.ID()
		},
	}

	a.SetCatalogService(adapter)
	a.mu.Lock()
	a.catalogClose = mgr.Close
	a.catalogSetChannel = mgr.SetChannel
	a.mu.Unlock()
}

func loadCatalogSources(path, defaultChannel string) ([]corecatalog.Source, error) {
	if strings.TrimSpace(path) == "" {
		return nil, nil
	}
	raw, err := os.ReadFile(path)
	if err != nil {
		if errors.Is(err, os.ErrNotExist) {
			return nil, nil
		}
		return nil, err
	}
	var entries []catalogSourceFileEntry
	if err := json.Unmarshal(raw, &entries); err != nil {
		return nil, err
	}
	chFallback := normalizeUpdateChannel(defaultChannel)
	sources := make([]corecatalog.Source, 0, len(entries))
	for _, entry := range entries {
		keyBytes, err := hex.DecodeString(strings.TrimSpace(entry.PublicKeyHex))
		if err != nil || len(keyBytes) != ed25519.PublicKeySize {
			continue
		}
		ch := strings.TrimSpace(entry.Channel)
		if ch == "" {
			ch = chFallback
		}
		sources = append(sources, corecatalog.Source{
			ID:          strings.TrimSpace(entry.ID),
			Label:       strings.TrimSpace(entry.Label),
			BaseURL:     strings.TrimSpace(entry.BaseURL),
			ChannelURLs: entry.ChannelURLs,
			Channel:     ch,
			PublicKey:   ed25519.PublicKey(keyBytes),
			Official:    entry.Official,
			Enabled:     entry.Enabled,
		})
	}
	return sources, nil
}
