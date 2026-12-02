package systems

import (
	"os"
	"path/filepath"
	"reflect"
	"testing"

	"github.com/DeanoC/FogCast/protocol"
)

func TestSuggestedFoldersDeduplicatesAndPreservesOrder(t *testing.T) {
	got := SuggestedFolders(protocol.SystemMegaDrive, []string{"megadrive", "HomebrewMD", "MD"})
	want := []string{"Genesis", "MegaDrive", "MD", "HomebrewMD"}
	if !reflect.DeepEqual(got, want) {
		t.Fatalf("SuggestedFolders = %v, want %v", got, want)
	}
}

func TestMatchExistingFoldersCaseInsensitive(t *testing.T) {
	root := t.TempDir()
	for _, name := range []string{"megadrive", "SNES", "docs"} {
		if err := os.Mkdir(filepath.Join(root, name), 0o755); err != nil {
			t.Fatal(err)
		}
	}
	matched := MatchExistingFolders(root, protocol.SystemMegaDrive, nil)
	want := []string{filepath.Join(root, "megadrive")}
	if !reflect.DeepEqual(matched, want) {
		t.Fatalf("MatchExistingFolders = %v, want %v", matched, want)
	}
	if none := MatchExistingFolders(filepath.Join(root, "missing"), protocol.SystemGameBoy, nil); len(none) != 0 {
		t.Fatalf("expected empty slice for missing root, got %v", none)
	}
}

func TestMatchSuggestedFoldersNestedExtensionsCapAndSecurity(t *testing.T) {
	root := t.TempDir()
	// Immediate alias with 1 matching file in a nested subfolder (depth 1).
	gbImmediate := filepath.Join(root, "gb")
	if err := os.MkdirAll(filepath.Join(gbImmediate, "USA"), 0o755); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(gbImmediate, "USA", "tetris.gb"), []byte("rom"), 0o644); err != nil {
		t.Fatal(err)
	}
	// Hidden file should be ignored.
	if err := os.WriteFile(filepath.Join(gbImmediate, ".hidden.gb"), []byte("rom"), 0o644); err != nil {
		t.Fatal(err)
	}
	// Wrong extension should be ignored when extensions are provided.
	if err := os.WriteFile(filepath.Join(gbImmediate, "readme.txt"), []byte("doc"), 0o644); err != nil {
		t.Fatal(err)
	}

	// Nested games/Gameboy folder with 3 matching files (2 .gb, 1 .gbc).
	gbNested := filepath.Join(root, "games", "Gameboy")
	if err := os.MkdirAll(gbNested, 0o755); err != nil {
		t.Fatal(err)
	}
	for _, f := range []string{"mario.gb", "zelda.GB", "links_awakening.gbc"} {
		if err := os.WriteFile(filepath.Join(gbNested, f), []byte("rom"), 0o644); err != nil {
			t.Fatal(err)
		}
	}

	// Symlink directory should be ignored.
	outside := t.TempDir()
	if err := os.WriteFile(filepath.Join(outside, "evil.gb"), []byte("rom"), 0o644); err != nil {
		t.Fatal(err)
	}
	_ = os.Symlink(outside, filepath.Join(root, "GameBoy"))

	extra := []string{"../escape", "/abs/path", "games/gameboy", "GB"}
	got := MatchSuggestedFolders(root, protocol.SystemGameBoy, extra, []string{".gb", "gbc"}, 2)
	if len(got) != 2 {
		t.Fatalf("MatchSuggestedFolders len = %d (%+v), want 2", len(got), got)
	}
	// Sorted by GameCount desc: games/Gameboy capped at 2, then gb with 1.
	if got[0].Path != filepath.Clean(gbNested) || got[0].RelPath != "games/Gameboy" || got[0].GameCount != 2 {
		t.Fatalf("got[0] = %+v, want path=%q rel=%q count=2", got[0], gbNested, "games/Gameboy")
	}
	if got[1].Path != filepath.Clean(gbImmediate) || got[1].RelPath != "gb" || got[1].GameCount != 1 {
		t.Fatalf("got[1] = %+v, want path=%q rel=%q count=1", got[1], gbImmediate, "gb")
	}

	if none := MatchSuggestedFolders(filepath.Join(root, "missing"), protocol.SystemGameBoy, nil, nil, 0); len(none) != 0 {
		t.Fatalf("expected nil for missing root, got %+v", none)
	}
}
