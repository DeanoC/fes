package misterruntime

import (
	"testing"

	"github.com/DeanoC/FogCast/corepackage"
	"github.com/DeanoC/FogCast/protocol"
)

func TestCorePackageStatusCarriesProgrammingProfile(t *testing.T) {
	const profile = "mister-megadrive-v1"
	status := corePackageStatus(CoreActivation{Descriptor: corepackage.Descriptor{
		Target: corepackage.Target{ProgrammingProfile: profile},
	}})
	if status.ProgrammingProfile != profile {
		t.Fatalf("programming profile = %q, want %q", status.ProgrammingProfile, profile)
	}
}

func TestApplicationDecoderConsumesRuntimeSerializerFixtures(t *testing.T) {
	lines := fixtureLines(t, "protocol-v2-application-responses.jsonl")
	if len(lines) != 6 {
		t.Fatalf("application fixture rows=%d", len(lines))
	}
	for mode, line := range lines {
		response, err := decodeProtocol2Response([]byte(line))
		if err != nil {
			t.Fatalf("mode %d: %v", mode, err)
		}
		p := response.ActivePackage
		activation := activationFromProtocol2(p.PackageID, p.Descriptor, response)
		status := corePackageStatus(activation)
		if status.CoreID != p.Descriptor.Core.ID {
			t.Fatalf("mode %d package identity projection = %q, want descriptor core %q",
				mode, status.CoreID, p.Descriptor.Core.ID)
		}
		ports, keypad := protocol.ControllerPorts(status)
		if ports != (mode >= 4) || keypad != (mode >= 4) {
			t.Fatalf("mode %d ports projection %+v", mode, status)
		}
		media := mode == 1 || mode == 2 || mode == 5
		if activation.Gamepad != (mode > 0) || protocol.DevelopmentMediaCapable(status) != media || protocol.MediaStreamCapable(status) != (mode == 2 || mode == 5) {
			t.Fatalf("mode %d capability projection: %+v", mode, status)
		}
		audio := false
		for _, contract := range status.ActiveInterfaces {
			if contract.ID == "fes.audio.pcm-s16-stereo-48k" {
				audio = true
			}
			if contract.ID == "fes.keyboard" {
				t.Fatal("application controller misrepresented as keyboard")
			}
		}
		if audio != (mode == 3) {
			t.Fatalf("mode %d audio interface propagation: %+v", mode, status)
		}
		binding := protocol.DevelopmentMediaBinding{PackageID: p.PackageID, Generation: activation.Generation, Stream: mode == 2 || mode == 5}
		if mediaResponseMatches(response, binding) != media {
			t.Fatalf("mode %d media binding mismatch", mode)
		}
		binding.Generation++
		if mediaResponseMatches(response, binding) {
			t.Fatal("stale application media binding accepted")
		}
	}
}
