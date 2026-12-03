package rooms

import (
	"context"
	"net/http"
	"strings"
	"sync"
	"testing"

	"github.com/DeanoC/FogCast/hostclient"
)

type fakeFolderServices struct {
	fakeServices
	mu             sync.Mutex
	settings       hostclient.LibrarySettings
	suggestions    []hostclient.LibraryFolderSuggestion
	scan           hostclient.LibraryScanStatus
	startScan      *hostclient.LibraryScanStatus
	saveScan       *hostclient.LibraryScanStatus
	settingsErr    error
	suggestionsErr error
	scanStatusErr  error
	startScanErr   error
	saveErr        error
	savedRoots     [][]hostclient.LibraryRoot
	startCalls     int
}

func (f *fakeFolderServices) LibrarySettings(context.Context) (hostclient.LibrarySettings, error) {
	f.mu.Lock()
	defer f.mu.Unlock()
	if f.settingsErr != nil {
		return hostclient.LibrarySettings{}, f.settingsErr
	}
	return f.settings, nil
}

func (f *fakeFolderServices) SaveLibraryRoots(_ context.Context, roots []hostclient.LibraryRoot) (hostclient.LibrarySettings, error) {
	f.mu.Lock()
	defer f.mu.Unlock()
	if f.saveErr != nil {
		return hostclient.LibrarySettings{}, f.saveErr
	}
	cp := append([]hostclient.LibraryRoot(nil), roots...)
	f.savedRoots = append(f.savedRoots, cp)
	f.settings.Libraries = cp
	if f.saveScan != nil {
		f.scan = *f.saveScan
	}
	return f.settings, nil
}

func (f *fakeFolderServices) LibrarySuggestions(context.Context) ([]hostclient.LibraryFolderSuggestion, error) {
	f.mu.Lock()
	defer f.mu.Unlock()
	if f.suggestionsErr != nil {
		return nil, f.suggestionsErr
	}
	return append([]hostclient.LibraryFolderSuggestion(nil), f.suggestions...), nil
}

func (f *fakeFolderServices) StartLibraryScan(context.Context) (hostclient.LibraryScanStatus, error) {
	f.mu.Lock()
	defer f.mu.Unlock()
	f.startCalls++
	if f.startScanErr != nil {
		return hostclient.LibraryScanStatus{}, f.startScanErr
	}
	if f.startScan != nil {
		f.scan = *f.startScan
	}
	return f.scan, nil
}

func (f *fakeFolderServices) LibraryScanStatus(context.Context) (hostclient.LibraryScanStatus, error) {
	f.mu.Lock()
	defer f.mu.Unlock()
	if f.scanStatusErr != nil {
		return hostclient.LibraryScanStatus{}, f.scanStatusErr
	}
	return f.scan, nil
}

func TestGamesFoldersLauncherActionAllowed(t *testing.T) {
	if !LauncherActionAllowed("games_folders") {
		t.Fatal("LauncherActionAllowed(games_folders) = false, want true")
	}
	d := Destination{Kind: KindAction, LauncherAction: "games_folders"}
	d.FillCopy()
	if d.Status == "" || d.Action == "" || strings.Contains(d.Status, "not available") {
		t.Fatalf("FillCopy for games_folders = %+v", d)
	}
}

func TestLibraryFoldersUnavailableReturnsError(t *testing.T) {
	script := `
done = false
err_msg = ""
function load()
  library.folders_state(function(state, err)
    done = true
    err_msg = err or ""
  end)
end
function draw()
  gfx.text(done and err_msg or "waiting", 10, 10, { size = 18 })
end
`
	r := newRoom(t, memPack(t, "folders.unavailable", script, nil), Options{Services: &fakeServices{}})
	if err := r.Load(); err != nil {
		t.Fatal(err)
	}
	t.Cleanup(r.Close)
	f := stepUntil(t, r, func(f Frame) bool { return strings.Contains(frameText(f), "not available") })
	if !strings.Contains(frameText(f), "not available") {
		t.Fatalf("unexpected frame: %s", frameText(f))
	}
}

func TestLibraryFoldersStateSaveAndScanRoundTrip(t *testing.T) {
	svc := &fakeFolderServices{
		settings: hostclient.LibrarySettings{
			Libraries: []hostclient.LibraryRoot{
				{ID: "zx81-main", System: "zx81", Root: "/media/fat/games/ZX81"},
			},
		},
		suggestions: []hostclient.LibraryFolderSuggestion{
			{System: "spectrum", Label: "games/Spectrum", Path: "/media/fat/games/Spectrum", RelPath: "games/Spectrum", GameCount: 14},
		},
		scan: hostclient.LibraryScanStatus{
			Generation: 2,
			Running:    true,
			Roots: []hostclient.LibraryScanRoot{
				{RootID: "zx81-main", System: "zx81", State: "scanning", Checked: 7, Games: 3, Unrecognised: 1},
			},
		},
	}
	script := `
status = "init"
function load()
  library.folders_state(function(state, err)
    if err then status = "err:" .. err return end
    local sug = state.suggestions[1]
    local sc = state.scan.by_system.zx81
    status = string.format("lib=%s sug=%s:%d scan=%s:%d:%d",
      state.libraries[1].system, sug.path, sug.game_count, sc.state, sc.checked, sc.unrecognised)
    library.save_folders({
      { id = state.libraries[1].id, system = state.libraries[1].system, root = state.libraries[1].root },
      { system = sug.system, root = sug.path },
    }, function(saved, save_err)
      if save_err then status = "save_err:" .. save_err return end
      library.start_scan(function(scan, scan_err)
        if scan_err then status = "scan_err:" .. scan_err return end
        status = status .. " saved=" .. #saved.libraries .. " running=" .. tostring(scan.running)
      end)
    end)
  end)
end
function draw()
  gfx.text(status, 10, 10, { size = 18 })
end
`
	r := newRoom(t, memPack(t, "folders.roundtrip", script, nil), Options{Services: svc})
	if err := r.Load(); err != nil {
		t.Fatal(err)
	}
	t.Cleanup(r.Close)
	f := stepUntil(t, r, func(f Frame) bool { return strings.Contains(frameText(f), "running=true") })
	text := frameText(f)
	for _, want := range []string{
		"lib=zx81",
		"sug=/media/fat/games/Spectrum:14",
		"scan=scanning:7:1",
		"saved=2",
		"running=true",
	} {
		if !strings.Contains(text, want) {
			t.Fatalf("missing %q in %q", want, text)
		}
	}
	if len(svc.savedRoots) != 1 || len(svc.savedRoots[0]) != 2 || svc.startCalls != 1 {
		t.Fatalf("savedRoots=%+v startCalls=%d", svc.savedRoots, svc.startCalls)
	}
}

func TestLibraryFoldersStateToleratesOptional404AndValidatesSave(t *testing.T) {
	svc := &fakeFolderServices{
		settings: hostclient.LibrarySettings{
			Libraries: []hostclient.LibraryRoot{{ID: "c64", System: "c64", Root: "/games/c64"}},
		},
		suggestionsErr: hostclient.APIStatusError(http.StatusNotFound, nil),
		scanStatusErr:  hostclient.APIStatusError(http.StatusNotFound, nil),
	}
	script := `
msg = "waiting"
function load()
  library.folders_state(function(state, err)
    if err then msg = "err:" .. err return end
    library.save_folders({ { system = "spectrum", root = "" } }, function(_, save_err)
      msg = "libs=" .. #state.libraries .. " sugs=" .. #state.suggestions .. " save=" .. tostring(save_err)
    end)
  end)
end
function draw()
  gfx.text(msg, 10, 10, { size = 18 })
end
`
	r := newRoom(t, memPack(t, "folders.validate", script, nil), Options{Services: svc})
	if err := r.Load(); err != nil {
		t.Fatal(err)
	}
	t.Cleanup(r.Close)
	f := stepUntil(t, r, func(f Frame) bool { return strings.Contains(frameText(f), "libs=1") })
	text := frameText(f)
	if !strings.Contains(text, "libs=1 sugs=0 save=") || !strings.Contains(text, "requires system and root") {
		t.Fatalf("unexpected validation output: %s", text)
	}
}
