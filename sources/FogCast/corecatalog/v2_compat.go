package corecatalog

import "fmt"

type RuntimeCapabilities struct {
	Platform            string
	ProgrammingProfiles []string
	ABIs                []ABIContract
	Interfaces          []string
}

type CompatibilityStatus string

const (
	CompatReady               CompatibilityStatus = "ready"
	CompatNeedsSoftwareUpdate CompatibilityStatus = "needs-software-update"
	CompatUnsupportedBoard    CompatibilityStatus = "unsupported-board"
	CompatIncompatibleRuntime CompatibilityStatus = "incompatible-runtime"
)

type CoreCompatibility struct {
	Core             CoreV2
	Status           CompatibilityStatus
	Reason           string
	RequiredSoftware *SoftwareV2
}

// EvaluateCoreCompatibility classifies each catalog core against the kit's
// live board, programming profiles, ABIs, and advertised interfaces.
func EvaluateCoreCompatibility(idx IndexV2, caps RuntimeCapabilities) []CoreCompatibility {
	profiles := make(map[string]bool, len(caps.ProgrammingProfiles))
	for _, p := range caps.ProgrammingProfiles {
		profiles[p] = true
	}
	ifaces := make(map[string]bool, len(caps.Interfaces))
	for _, id := range caps.Interfaces {
		ifaces[id] = true
	}

	out := make([]CoreCompatibility, 0, len(idx.Cores))
	for _, c := range idx.Cores {
		out = append(out, evaluateCore(c, idx.KitSoftware, caps, profiles, ifaces))
	}
	return out
}

// FilterCoresForRuntime evaluates catalog cores and optionally excludes entries
// targeting a different board platform.
func FilterCoresForRuntime(idx IndexV2, caps RuntimeCapabilities, includeOtherBoards bool) []CoreCompatibility {
	evaluated := EvaluateCoreCompatibility(idx, caps)
	if includeOtherBoards {
		return evaluated
	}
	filtered := make([]CoreCompatibility, 0, len(evaluated))
	for _, item := range evaluated {
		if item.Status == CompatUnsupportedBoard {
			continue
		}
		filtered = append(filtered, item)
	}
	return filtered
}

func evaluateCore(c CoreV2, software []SoftwareV2, caps RuntimeCapabilities, profiles, ifaces map[string]bool) CoreCompatibility {
	if c.Compatibility.Platform != caps.Platform {
		return CoreCompatibility{
			Core:   c,
			Status: CompatUnsupportedBoard,
			Reason: fmt.Sprintf("targets %s (kit is %s)", c.Compatibility.Platform, caps.Platform),
		}
	}

	abiOK := false
	for _, supported := range caps.ABIs {
		if supported.ID == c.Compatibility.ABI.ID &&
			supported.Major == c.Compatibility.ABI.Major &&
			supported.Minor >= c.Compatibility.ABI.Minor {
			abiOK = true
			break
		}
	}
	if !abiOK {
		return CoreCompatibility{
			Core:   c,
			Status: CompatIncompatibleRuntime,
			Reason: fmt.Sprintf("requires ABI %s %d.%d", c.Compatibility.ABI.ID, c.Compatibility.ABI.Major, c.Compatibility.ABI.Minor),
		}
	}

	if len(caps.Interfaces) > 0 {
		for _, req := range c.Compatibility.RequiredInterfaces {
			if !ifaces[req] {
				return CoreCompatibility{
					Core:   c,
					Status: CompatIncompatibleRuntime,
					Reason: fmt.Sprintf("missing runtime interface %s", req),
				}
			}
		}
	}

	if !profiles[c.Compatibility.ProgrammingProfile] {
		if sw := findSoftwareAddingProfile(software, caps.Platform, c.Compatibility.ProgrammingProfile); sw != nil {
			swCopy := *sw
			return CoreCompatibility{
				Core:             c,
				Status:           CompatNeedsSoftwareUpdate,
				Reason:           fmt.Sprintf("requires kit software update (%s) for %s", sw.Version, c.Compatibility.ProgrammingProfile),
				RequiredSoftware: &swCopy,
			}
		}
		return CoreCompatibility{
			Core:   c,
			Status: CompatIncompatibleRuntime,
			Reason: fmt.Sprintf("unsupported programming profile %s", c.Compatibility.ProgrammingProfile),
		}
	}

	return CoreCompatibility{
		Core:   c,
		Status: CompatReady,
	}
}

func findSoftwareAddingProfile(software []SoftwareV2, platform, profile string) *SoftwareV2 {
	for i := range software {
		if software[i].Platform != platform {
			continue
		}
		for _, added := range software[i].AddedProfiles {
			if added == profile {
				return &software[i]
			}
		}
	}
	return nil
}
