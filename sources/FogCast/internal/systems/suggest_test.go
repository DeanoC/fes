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
