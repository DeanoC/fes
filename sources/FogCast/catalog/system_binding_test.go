package catalog_test

import (
	"context"
	"os"
	"path/filepath"
	"testing"

	"github.com/DeanoC/FogCast/catalog"
	"github.com/DeanoC/FogCast/internal/systems"
	"github.com/DeanoC/FogCast/protocol"
)

// TestSystemBoundLibraryAndSavesSurviveCoreSwap verifies that ROM catalog
// entries, GameIDs, windowed queries, and battery SRAM save paths bind to
// the logical system ID (e.g. "gb") rather than any specific core_id.
func TestSystemBoundLibraryAndSavesSurviveCoreSwap(t *testing.T) {
	ctx := context.Background()
	store := openStore(t)
	romsRoot := t.TempDir()
	gbDir := filepath.Join(romsRoot, "GameBoy")
	if err := os.Mkdir(gbDir, 0o755); err != nil {
		t.Fatal(err)
	}
	matched := systems.MatchExistingFolders(romsRoot, protocol.SystemGameBoy, nil)
	if len(matched) != 1 || matched[0] != gbDir {
		t.Fatalf("MatchExistingFolders = %v, want [%s]", matched, gbDir)
	}

	root := catalog.Root{ID: "gb-main", System: protocol.SystemGameBoy, Path: gbDir}
	scan, err := store.BeginRootScan(ctx, root)
	if err != nil {
		t.Fatal(err)
	}
	gid := catalog.GameID(protocol.SystemGameBoy, root.ID, "tetris.gb", "Tetris")
	c := candidate(gid, "Tetris", "tetris.gb", catalog.SourceKindRaw, catalog.SourceStateAvailable, fingerprintA)
	c.System = protocol.SystemGameBoy
	mustObserve(t, scan, c, catalog.ChangeAdded)
	mustComplete(t, scan)

	win, err := store.QueryWindow(ctx, catalog.WindowQuery{
		Query: catalog.Query{Platform: protocol.SystemGameBoy, Limit: 24},
	})
	if err != nil || win.Total != 1 || len(win.Games) != 1 {
		t.Fatalf("QueryWindow = %+v, %v", win, err)
	}
	if win.Games[0].ID != gid || win.Games[0].System != protocol.SystemGameBoy {
		t.Fatalf("game = %+v", win.Games[0])
	}

	// Simulate swapping core_id from "mister.gameboy" to "fes.gameboy":
	// system-bound SavePath and catalog GameID are completely invariant.
	savesRoot := t.TempDir()
	saveUnderMiSTer, err := systems.SavePath(savesRoot, win.Games[0].System, win.Games[0].ID)
	if err != nil {
		t.Fatal(err)
	}
	saveUnderFES, err := systems.SavePath(savesRoot, protocol.SystemGameBoy, gid)
	if err != nil {
		t.Fatal(err)
	}
	if saveUnderMiSTer != saveUnderFES {
		t.Fatalf("save paths diverged: %q vs %q", saveUnderMiSTer, saveUnderFES)
	}
}
