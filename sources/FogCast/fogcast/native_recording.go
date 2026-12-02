package fogcast

import (
	"context"

	"github.com/DeanoC/FogCast/protocol"
	"github.com/DeanoC/FogCast/targetclient"
)

// RecordingControl addresses the already-held kit that owns a single play.
type RecordingControl func(context.Context, protocol.NativeCaptureRequest) (protocol.NativeCaptureResult, error)

// NativeRecordingTarget returns the actual connected agent host (which may
// have moved through discovery), with control bound to this exact kit grant.
func (s *Service) NativeRecordingTarget(ctx context.Context, b protocol.DevelopmentMediaBinding) (string, RecordingControl, error) {
	stale := &protocol.APIError{Code: protocol.CodeBusy, Message: "recording requires the current host-owned pc386 play"}
	if !b.Valid() || b.Target == "" || b.PackageID != protocol.NativeCapturePackageID {
		return "", nil, stale
	}
	s.targetMu.RLock()
	defer s.targetMu.RUnlock()
	client, ok := s.targetClients[b.Target].(*targetclient.Client)
	if !ok || client.KitLease() == nil {
		return "", nil, stale
	}
	owned, grant := client.KitLease().Ownership()
	if !owned {
		return "", nil, stale
	}
	endpoint := client.EndpointURL().String()
	valid := func() bool { // caller holds targetMu
		config := targetByName(s.targets, b.Target)
		held, currentGrant := client.KitLease().Ownership()
		if !config.Enabled || config.TargetID != b.TargetID || s.targetClients[b.Target] != client ||
			!held || currentGrant != grant || client.EndpointURL().String() != endpoint {
			return false
		}
		s.executionMu.Lock()
		defer s.executionMu.Unlock()
		play := s.plays[b.Target]
		return play.gameID != "" && play.execution == ExecutionFPGANative && play.packageRejection == nil &&
			play.packageID == b.PackageID && play.packageGeneration == b.Generation
	}
	if !valid() {
		return "", nil, stale
	}
	status, err := client.Status(ctx)
	if err != nil {
		return "", nil, preserveCorePackageError(err)
	}
	if status.State != protocol.StateActive || status.Recovery != "" || status.LastError != nil ||
		status.CorePackage == nil || (status.CorePackage.CoreID != "" && status.CorePackage.CoreID != "fes.pc386") || status.CorePackage.PackageID != b.PackageID ||
		status.CorePackage.Generation != b.Generation || !valid() {
		return "", nil, stale
	}
	control := func(ctx context.Context, req protocol.NativeCaptureRequest) (protocol.NativeCaptureResult, error) {
		s.targetMu.RLock()
		defer s.targetMu.RUnlock()
		if !valid() || req.PackageID != b.PackageID || req.CoreGeneration != b.Generation {
			return protocol.NativeCaptureResult{}, stale
		}
		return client.NativeCapture(ctx, req)
	}
	return client.EndpointURL().Hostname(), control, nil
}
