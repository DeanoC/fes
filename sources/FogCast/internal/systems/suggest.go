package systems

import (
	"fmt"
	"os"
	"path/filepath"
	"strings"

	"github.com/DeanoC/FogCast/protocol"
)

var extraFolderAliases = map[protocol.System][]string{
	protocol.SystemMegaDrive:       {"Genesis", "MegaDrive", "MD"},
	protocol.SystemSNES:            {"SNES", "SFC"},
	protocol.SystemNES:             {"NES", "FC"},
	protocol.SystemGameBoy:         {"GB", "GameBoy"},
	protocol.SystemGameBoyColor:    {"GBC", "Game Boy Color"},
	protocol.SystemGBA:             {"GBA", "Game Boy Advance"},
	protocol.SystemSMS:             {"SMS", "MasterSystem"},
	protocol.SystemGameGear:        {"GameGear", "GG"},
	protocol.SystemPCE:             {"TGFX16", "PCE", "PC Engine"},
	protocol.SystemAtari2600:       {"Atari2600", "A2600"},
	protocol.SystemAtari7800:       {"Atari7800", "A7800"},
	protocol.SystemColecoVision:    {"ColecoVision", "Coleco"},
	protocol.SystemAtariLynx:       {"AtariLynx", "Lynx"},
	protocol.SystemWonderSwan:      {"WonderSwan", "WS"},
	protocol.SystemWonderSwanColor: {"WonderSwan Color", "WSC"},
	protocol.SystemIntellivision:   {"Intellivision"},
	"saturn":                       {"Saturn"},
	"psx":                          {"PSX", "PlayStation"},
	"arcade":                       {"Arcade", "_Arcade"},
}

// SuggestedFolders returns deduplicated folder names (case-insensitively)
// ordered with any primary FolderAlias from the system table first, followed
// by canonical MiSTer/FES aliases and caller-supplied catalog suggestions.
func SuggestedFolders(system protocol.System, extra []string) []string {
	var out []string
	seen := make(map[string]struct{})
	add := func(name string) {
		trimmed := strings.TrimSpace(name)
		if trimmed == "" {
			return
		}
		key := strings.ToLower(trimmed)
		if _, ok := seen[key]; ok {
			return
		}
		seen[key] = struct{}{}
		out = append(out, trimmed)
	}
	if row, ok := Lookup(system); ok && row.FolderAlias != "" {
		add(row.FolderAlias)
	}
	for _, alias := range extraFolderAliases[system] {
		add(alias)
	}
	for _, s := range extra {
		add(s)
	}
	return out
}

// MatchExistingFolders inspects immediate subdirectories under rootDir and
// returns full paths whose names match SuggestedFolders(system, extra)
// case-insensitively. Missing or unreadable roots return nil.
func MatchExistingFolders(rootDir string, system protocol.System, extra []string) []string {
	entries, err := os.ReadDir(rootDir)
	if err != nil {
		return nil
	}
	suggestions := SuggestedFolders(system, extra)
	if len(suggestions) == 0 {
		return nil
	}
	byLower := make(map[string]string, len(entries))
	for _, e := range entries {
		if !e.IsDir() {
			continue
		}
		lower := strings.ToLower(e.Name())
		if _, exists := byLower[lower]; !exists {
			byLower[lower] = filepath.Join(rootDir, e.Name())
		}
	}
	var matched []string
	for _, s := range suggestions {
		if path, ok := byLower[strings.ToLower(s)]; ok {
			matched = append(matched, path)
		}
	}
	return matched
}

// SaveDir binds battery SRAM / save-memory storage to the logical system ID,
// never to an individual core_id so swapping e.g. mister.gameboy -> fes.gameboy
// preserves every save file automatically.
func SaveDir(savesRoot string, system protocol.System) (string, error) {
	if strings.TrimSpace(savesRoot) == "" {
		return "", fmt.Errorf("saves root is required")
	}
	sys := strings.TrimSpace(string(system))
	if !safeSegment(sys) {
		return "", fmt.Errorf("invalid system id %q", system)
	}
	return filepath.Join(filepath.Clean(savesRoot), sys), nil
}

// SavePath returns the system-bound battery SRAM file path for gameID.
func SavePath(savesRoot string, system protocol.System, gameID string) (string, error) {
	dir, err := SaveDir(savesRoot, system)
	if err != nil {
		return "", err
	}
	gid := strings.TrimSpace(gameID)
	if !safeSegment(gid) {
		return "", fmt.Errorf("invalid game id %q", gameID)
	}
	return filepath.Join(dir, gid+".sav"), nil
}

func safeSegment(v string) bool {
	if v == "" || v == "." || v == ".." {
		return false
	}
	return !strings.ContainsAny(v, `/\`) && !strings.Contains(v, "..")
}
