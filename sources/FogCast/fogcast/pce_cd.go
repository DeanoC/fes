package fogcast

import (
	"context"
	"errors"

	"github.com/DeanoC/FogCast/catalog"
	"github.com/DeanoC/FogCast/protocol"
)

func (s *Service) pceCDEntry(ctx context.Context, game catalog.Game) (catalog.CoreEntry, error) {
	if s.pceCDSystemCard == "" {
		return catalog.CoreEntry{}, protocol.FirmwareAdmissionError("configure a Japanese PC Engine CD System Card")
	}
	if game.Kind != catalog.SourceKindRaw || game.State != catalog.SourceStateAvailable ||
		!game.RootOnline || !catalog.IsPceCDImage(game.RelativePath) {
		return catalog.CoreEntry{}, canonicalError(protocol.CodeROMNotFound, nil)
	}
	if s.corePackages == nil {
		return catalog.CoreEntry{}, canonicalError(protocol.CodeUnsupportedOperation, nil)
	}
	packages, err := s.corePackages.List(ctx)
	if err != nil {
		return catalog.CoreEntry{}, installedCoreError(err)
	}
	entry := catalog.CoreEntry{GameID: game.ID, Title: game.Title, CoreID: "mister.pce"}
	for _, p := range packages {
		d := p.Descriptor
		if d.Core.ID == entry.CoreID && d.Target.ProgrammingProfile == "mister-pce-v1" &&
			d.Format == 2 && protocol.RequiresCoreMedia(d) {
			if entry.PackageID != "" {
				return catalog.CoreEntry{}, pceCDPackageError("PC Engine CD requires a single installed MiSTer PC Engine package")
			}
			entry.PackageID = p.PackageID
		}
	}
	if entry.PackageID == "" {
		return catalog.CoreEntry{}, pceCDPackageError("install the MiSTer PC Engine package to launch this disc")
	}
	return entry, nil
}

func pceCDPackageError(message string) error {
	return &protocol.APIError{Code: protocol.CodeUnsupportedOperation, Phase: "prepare", Message: message}
}

func (s *Service) readPceCD(ctx context.Context, id string) (*coreEntryMedia, string, error) {
	game, err := s.Game(ctx, id)
	if err != nil {
		return nil, "", err
	}
	root, ok := s.libraryRoot(game.LibraryID)
	if !ok || root.System != protocol.PceCDPlatform || game.System != root.System ||
		game.Kind != catalog.SourceKindRaw || game.State != catalog.SourceStateAvailable ||
		!game.RootOnline || !catalog.IsPceCDImage(game.RelativePath) {
		return nil, "", canonicalError(protocol.CodeROMNotFound, nil)
	}
	image, err := catalog.OpenPceCD(ctx, root.Path, game.RelativePath, s.pceCDSystemCard)
	if errors.Is(err, catalog.ErrPceCHDUnavailable) {
		return nil, "", pceCDPackageError(err.Error())
	}
	if err != nil {
		return nil, "", &protocol.APIError{Code: protocol.CodeBadRequest, Phase: "prepare",
			Message: "could not prepare PC Engine CD disc and System Card", Cause: err}
	}
	return &coreEntryMedia{ReadCloser: image, size: image.Size, stream: true}, image.Digest, nil
}
