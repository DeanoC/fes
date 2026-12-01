//go:build !wasip1 && !tamago

package tenfoot

import (
	"context"
	"crypto/ed25519"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"net/http"
	"os"
	"path/filepath"
	"strings"
	"time"

	"github.com/DeanoC/FogCast/corecatalog"
	"github.com/DeanoC/FogCast/corepackage"
	"github.com/DeanoC/FogCast/hostclient"
	"github.com/DeanoC/FogCast/internal/catalogmanager"
	"github.com/DeanoC/FogCast/protocol"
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

func (h hostCoreInstaller) InstallAndSelect(ctx context.Context, coreID string, archive []byte, inspection corepackage.Inspection, videoParts []corepackage.FactoryVideoPart) error {
	if h.client == nil {
		return errors.New("host client unavailable")
	}
	parts := make([]hostclient.CoreVideoPartArchive, 0, len(videoParts))
	for _, vp := range videoParts {
		parts = append(parts, hostclient.CoreVideoPartArchive{
			Profile: vp.Reference.Profile,
			Archive: vp.Archive,
		})
	}
	installed, err := h.client.ImportCorePackageWithVideoParts(ctx, archive, parts)
	if err != nil {
		return err
	}
	if installed.PackageID != inspection.PackageID {
		return fmt.Errorf("catalog install: installed package %q does not match %q", installed.PackageID, inspection.PackageID)
	}
	_, err = h.client.SelectTargetCorePackage(ctx, coreID, installed.PackageID)
	return err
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
	transport := http.DefaultTransport.(*http.Transport).Clone()
	transport.ResponseHeaderTimeout = 15 * time.Second
	mgr, err := catalogmanager.New(catalogmanager.Config{
		Remote: &corecatalog.RemoteClient{
			HTTPClient:     &http.Client{Transport: transport, Timeout: 15 * time.Second},
			BlobHTTPClient: &http.Client{Transport: transport},
			CacheDir:       cacheDir,
		},
		Cores:     hostCoreInstaller{client: hc},
		RoomsDir:  opts.RoomsDir,
		ThemesDir: opts.ThemesDir,
		Sources:   sources,
	})
	if err != nil {
		fmt.Fprintf(os.Stderr, "tenfoot: catalog manager: %v\n", err)
		return
	}

	adapter := &catalogmanager.RoomsAdapter{
		Manager: mgr,
		Capabilities: func(ctx context.Context) (corecatalog.RuntimeCapabilities, error) {
			if a.client == nil {
				return corecatalog.RuntimeCapabilities{}, errors.New("host client unavailable")
			}
			live, err := a.client.TargetCapabilities(ctx)
			if err != nil {
				return corecatalog.RuntimeCapabilities{}, err
			}
			abis := make([]corecatalog.RuntimeABI, 0, len(live.ABIs))
			for _, abi := range live.ABIs {
				seenIfaces := make(map[corecatalog.InterfaceContract]bool, len(abi.Interfaces))
				ifaces := make([]corecatalog.InterfaceContract, 0, len(abi.Interfaces))
				for _, iface := range abi.Interfaces {
					if iface.ID == "" {
						continue
					}
					contract := corecatalog.InterfaceContract{
						ID:    iface.ID,
						Major: int64(iface.Major),
						Minor: int64(iface.Minor),
					}
					if !seenIfaces[contract] {
						seenIfaces[contract] = true
						ifaces = append(ifaces, contract)
					}
				}
				abis = append(abis, corecatalog.RuntimeABI{
					ID:         abi.ID,
					Major:      int64(abi.Major),
					Minor:      int64(abi.Minor),
					Interfaces: ifaces,
				})
			}
			return corecatalog.RuntimeCapabilities{
				Platform:            live.Platform,
				ProgrammingProfiles: live.ProgrammingProfiles,
				ABIs:                abis,
			}, nil
		},
		InstalledCores: func(ctx context.Context) (map[string]string, error) {
			out := map[string]string{}
			if a.client == nil {
				return out, nil
			}
			inv, err := a.client.TargetCorePackages(ctx)
			if err != nil {
				return nil, err
			}
			for _, pkg := range inv.Packages {
				if pkg.Descriptor.Core.ID != "" && pkg.PackageID != "" {
					out[pkg.Descriptor.Core.ID] = pkg.PackageID
				}
			}
			for _, sel := range inv.Selections {
				if sel.CoreID != "" && sel.PackageID != "" {
					out[sel.CoreID] = sel.PackageID
				}
			}
			return out, nil
		},
		RemoveCoreByID: func(ctx context.Context, coreID string) error {
			coreID = strings.TrimSpace(coreID)
			if coreID == "" {
				return errors.New("core ID is required")
			}
			if a.client == nil {
				return errors.New("host client unavailable")
			}
			inv, err := a.client.TargetCorePackages(ctx)
			if err != nil {
				return err
			}
			selectedPackageID := ""
			for _, sel := range inv.Selections {
				if sel.CoreID == coreID {
					selectedPackageID = sel.PackageID
					break
				}
			}
			seenPkgs := make(map[string]bool)
			pkgIDs := make([]string, 0)
			if selectedPackageID != "" {
				seenPkgs[selectedPackageID] = true
				pkgIDs = append(pkgIDs, selectedPackageID)
			}
			for _, pkg := range inv.Packages {
				if pkg.Descriptor.Core.ID == coreID && pkg.PackageID != "" && !seenPkgs[pkg.PackageID] {
					seenPkgs[pkg.PackageID] = true
					pkgIDs = append(pkgIDs, pkg.PackageID)
				}
			}
			if selectedPackageID == "" && len(pkgIDs) == 0 {
				return fmt.Errorf("core %q is not installed on target", coreID)
			}
			if selectedPackageID != "" {
				res, err := a.client.DeselectTargetCorePackage(ctx, coreID, selectedPackageID)
				if err != nil {
					return err
				}
				if !res.Removed {
					return fmt.Errorf("core %q was not deselected on target", coreID)
				}
			}
			var firstErr error
			for _, pkgID := range pkgIDs {
				err := a.client.RemoveTargetCorePackage(ctx, pkgID)
				if err == nil {
					continue
				}
				var httpErr *hostclient.HTTPStatusError
				if errors.As(err, &httpErr) {
					switch httpErr.Code {
					case string(protocol.CodeCorePackageNotFound):
						continue
					case string(protocol.CodeCorePackageInUse):
						if firstErr == nil {
							firstErr = fmt.Errorf("core deselected; stop the running core and retry removal: %w", err)
						}
						continue
					}
				}
				if firstErr == nil {
					firstErr = err
				}
			}
			return firstErr
		},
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
	chFallback := normalizeUpdateChannel(defaultChannel)
	official := corecatalog.DefaultOfficialSource(chFallback)
	if strings.TrimSpace(path) == "" {
		return []corecatalog.Source{official}, nil
	}
	raw, err := os.ReadFile(path)
	if err != nil {
		if errors.Is(err, os.ErrNotExist) {
			return []corecatalog.Source{official}, nil
		}
		return []corecatalog.Source{official}, err
	}
	var entries []catalogSourceFileEntry
	if err := json.Unmarshal(raw, &entries); err != nil {
		return []corecatalog.Source{official}, err
	}
	sources := make([]corecatalog.Source, 0, 1+len(entries))
	hasOfficial := false
	parsed := make([]corecatalog.Source, 0, len(entries))
	for _, entry := range entries {
		keyBytes, err := hex.DecodeString(strings.TrimSpace(entry.PublicKeyHex))
		if err != nil || len(keyBytes) != ed25519.PublicKeySize {
			continue
		}
		ch := strings.TrimSpace(entry.Channel)
		if ch == "" {
			ch = chFallback
		}
		src := corecatalog.Source{
			ID:          strings.TrimSpace(entry.ID),
			Label:       strings.TrimSpace(entry.Label),
			BaseURL:     strings.TrimSpace(entry.BaseURL),
			ChannelURLs: entry.ChannelURLs,
			Channel:     ch,
			PublicKey:   ed25519.PublicKey(keyBytes),
			Official:    entry.Official,
			Enabled:     entry.Enabled,
		}
		if src.ID == corecatalog.OfficialSourceID || src.Official {
			hasOfficial = true
		}
		parsed = append(parsed, src)
	}
	if !hasOfficial {
		sources = append(sources, official)
	}
	sources = append(sources, parsed...)
	return sources, nil
}
