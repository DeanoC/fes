package protocol

// NativeCapturePackageID is the qualified DE10 pc386 package with the native VGA
// and PCM publication layout. Earlier pc386 packages share the machine ABI.
const NativeCapturePackageID = "c7a771ba32cc08b32c4a77da36cc922b59b536c1f7ad89a623ba2d344542357e"

type NativeCaptureRequest struct {
	Action         string `json:"action"`
	CaptureID      string `json:"capture_id"`
	PackageID      string `json:"package_id"`
	CoreGeneration uint64 `json:"core_generation"`
	Port           uint16 `json:"port,omitempty"`
	Ticket         string `json:"ticket,omitempty"`
}

func (r NativeCaptureRequest) Valid() bool {
	if ValidateDigest(r.CaptureID) != nil || r.PackageID != NativeCapturePackageID || r.CoreGeneration == 0 {
		return false
	}
	switch r.Action {
	case "start":
		return r.Port != 0 && ValidateDigest(r.Ticket) == nil
	case "status", "stop", "abort":
		return r.Port == 0 && r.Ticket == ""
	}
	return false
}

type NativeCaptureResult struct {
	CaptureID    string `json:"capture_id"`
	CaptureState string `json:"capture_state"`
	CaptureError string `json:"capture_error,omitempty"`
}

func (r NativeCaptureResult) Matches(id string) bool {
	if r.CaptureID != id || ValidateDigest(id) != nil {
		return false
	}
	switch r.CaptureState {
	case "complete", "running":
		return r.CaptureError == ""
	case "failed":
		return r.CaptureError != "" && len(r.CaptureError) <= 512
	}
	return false
}
