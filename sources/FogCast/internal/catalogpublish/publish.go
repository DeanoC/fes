package catalogpublish

import (
	"bytes"
	"context"
	"crypto/ed25519"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"io/fs"
	"net/url"
	"os"
	"path/filepath"
	"regexp"
	"sort"
	"strings"
	"time"

	"github.com/DeanoC/FogCast/appliance/software"
	"github.com/DeanoC/FogCast/corecatalog"
	"github.com/DeanoC/FogCast/corepackage"
	"github.com/DeanoC/FogCast/ui/rooms"
	"github.com/DeanoC/FogCast/ui/theme"
	"github.com/DeanoC/misteross/expansion"
)

const (
	maxIconBytes    = 4 << 20
	maxPreviewBytes = 8 << 20
	maxThemeBytes   = 1 << 20
	maxRoomZipBytes = 128 << 20
	maxSoftwareSize = 512 << 20
	maxOSImageSize  = 4 << 30
	maxSigBytes     = 4096
)

var blobExtRE = regexp.MustCompile(`^\.[a-z0-9]{1,8}$`)

// PublishOptions configures Catalog v2 validation, blob staging, and signing.
type PublishOptions struct {
	SpecPath      string
	BaseDir       string
	OutputDir     string
	PrivateKey    ed25519.PrivateKey
	PublishedAt   string
	BlobURLPrefix string
}

// PublishResult summarizes a published Catalog v2 feed.
type PublishResult struct {
	Index           corecatalog.IndexV2 `json:"index"`
	IndexPath       string              `json:"index_path"`
	SignaturePath   string              `json:"signature_path"`
	IndexSHA256     string              `json:"index_sha256"`
	SignatureBase64 string              `json:"signature_base64"`
	PublicKeyHex    string              `json:"public_key_hex"`
	BlobsWritten    int                 `json:"blobs_written"`
	BlobsReused     int                 `json:"blobs_reused"`
}

// VerifyOptions configures offline verification of a published Catalog v2 directory.
type VerifyOptions struct {
	Dir        string
	PublicKey  ed25519.PublicKey
	Channel    string
	CheckBlobs bool
}

// VerifyResult summarizes a verified Catalog v2 directory.
type VerifyResult struct {
	Index        corecatalog.IndexV2 `json:"index"`
	IndexSHA256  string              `json:"index_sha256"`
	PublicKeyHex string              `json:"public_key_hex"`
	BlobsChecked int                 `json:"blobs_checked"`
}

type stagedBlob struct {
	relPath string
	sha256  string
	size    int64
	data    []byte
	srcPath string
}

type publisher struct {
	ctx           context.Context
	baseDir       string
	blobURLPrefix string
	tempDir       string
	blobs         map[string]stagedBlob
}

// Publish validates a declarative Spec and its referenced artifacts, writes
// content-addressed blobs first, and atomically publishes canonical index.json
// and Ed25519 index.json.sig.
func Publish(ctx context.Context, opts PublishOptions) (PublishResult, error) {
	if ctx == nil {
		return PublishResult{}, errors.New("catalogpublish: context is required")
	}
	if err := ctx.Err(); err != nil {
		return PublishResult{}, err
	}
	if len(opts.PrivateKey) != ed25519.PrivateKeySize {
		return PublishResult{}, errors.New("catalogpublish: invalid ed25519 private key")
	}
	outDir := filepath.Clean(strings.TrimSpace(opts.OutputDir))
	if outDir == "" || outDir == "." || outDir == string(filepath.Separator) {
		return PublishResult{}, errors.New("catalogpublish: output directory must be a named path")
	}
	prefix, err := normalizeBlobURLPrefix(opts.BlobURLPrefix)
	if err != nil {
		return PublishResult{}, err
	}
	spec, err := LoadSpec(opts.SpecPath)
	if err != nil {
		return PublishResult{}, err
	}

	baseDir := strings.TrimSpace(opts.BaseDir)
	if baseDir == "" {
		baseDir = filepath.Dir(opts.SpecPath)
	}
	absBaseDir, err := filepath.Abs(baseDir)
	if err != nil {
		return PublishResult{}, err
	}

	publishedAt := strings.TrimSpace(opts.PublishedAt)
	if publishedAt == "" {
		publishedAt = strings.TrimSpace(spec.PublishedAt)
	}
	if publishedAt == "" {
		publishedAt = time.Now().UTC().Format(time.RFC3339)
	}
	if _, err := time.Parse(time.RFC3339, publishedAt); err != nil {
		return PublishResult{}, fmt.Errorf("catalogpublish: invalid published_at %q: %w", publishedAt, err)
	}

	tempDir, err := os.MkdirTemp("", "fes-catalog-publish-")
	if err != nil {
		return PublishResult{}, err
	}
	defer os.RemoveAll(tempDir)
	if resolved, evalErr := filepath.EvalSymlinks(tempDir); evalErr == nil {
		tempDir = resolved
	}

	p := &publisher{
		ctx:           ctx,
		baseDir:       absBaseDir,
		blobURLPrefix: prefix,
		tempDir:       tempDir,
		blobs:         make(map[string]stagedBlob),
	}

	idx, err := p.buildIndex(spec, publishedAt)
	if err != nil {
		return PublishResult{}, err
	}

	raw, err := json.Marshal(idx)
	if err != nil {
		return PublishResult{}, err
	}
	if _, err := corecatalog.DecodeIndexV2(raw); err != nil {
		return PublishResult{}, fmt.Errorf("catalogpublish: validate index: %w", err)
	}
	canonical, err := corecatalog.CanonicalizeIndexV2(raw)
	if err != nil {
		return PublishResult{}, fmt.Errorf("catalogpublish: canonicalize index: %w", err)
	}

	sig, err := corecatalog.SignIndexV2(canonical, opts.PrivateKey)
	if err != nil {
		return PublishResult{}, err
	}
	pub := opts.PrivateKey.Public().(ed25519.PublicKey)
	verifiedIdx, err := corecatalog.VerifyIndexV2(canonical, sig, pub)
	if err != nil {
		return PublishResult{}, fmt.Errorf("catalogpublish: verify signed index: %w", err)
	}

	indexSum := sha256.Sum256(canonical)
	indexSHA := hex.EncodeToString(indexSum[:])
	written, reused, err := p.publishGeneration(outDir, indexSHA, canonical, sig)
	if err != nil {
		return PublishResult{}, err
	}

	indexPath := filepath.Join(outDir, "index.json")
	sigPath := filepath.Join(outDir, "index.json.sig")
	return PublishResult{
		Index:           verifiedIdx,
		IndexPath:       indexPath,
		SignaturePath:   sigPath,
		IndexSHA256:     indexSHA,
		SignatureBase64: sig,
		PublicKeyHex:    hex.EncodeToString(pub),
		BlobsWritten:    written,
		BlobsReused:     reused,
	}, nil
}

func (p *publisher) buildIndex(spec Spec, publishedAt string) (corecatalog.IndexV2, error) {
	idx := corecatalog.IndexV2{
		SchemaVersion: corecatalog.SchemaVersionV2,
		PublisherID:   strings.TrimSpace(spec.PublisherID),
		Channel:       strings.TrimSpace(spec.Channel),
		PublishedAt:   publishedAt,
		Cores:         make([]corecatalog.CoreV2, 0, len(spec.Cores)),
		Rooms:         make([]corecatalog.RoomV2, 0, len(spec.Rooms)),
		Themes:        make([]corecatalog.ThemeV2, 0, len(spec.Themes)),
		KitSoftware:   make([]corecatalog.SoftwareV2, 0, len(spec.KitSoftware)),
		OSImages:      make([]corecatalog.OSImageV2, 0, len(spec.OSImages)),
	}

	for i, c := range spec.Cores {
		entry, err := p.buildCore(c)
		if err != nil {
			return corecatalog.IndexV2{}, fmt.Errorf("catalogpublish: cores[%d]: %w", i, err)
		}
		idx.Cores = append(idx.Cores, entry)
	}
	sort.Slice(idx.Cores, func(i, j int) bool {
		if idx.Cores[i].CoreID != idx.Cores[j].CoreID {
			return idx.Cores[i].CoreID < idx.Cores[j].CoreID
		}
		return idx.Cores[i].Compatibility.Platform < idx.Cores[j].Compatibility.Platform
	})

	for i, r := range spec.Rooms {
		entry, err := p.buildRoom(r)
		if err != nil {
			return corecatalog.IndexV2{}, fmt.Errorf("catalogpublish: rooms[%d]: %w", i, err)
		}
		idx.Rooms = append(idx.Rooms, entry)
	}
	sort.Slice(idx.Rooms, func(i, j int) bool { return idx.Rooms[i].ID < idx.Rooms[j].ID })

	for i, th := range spec.Themes {
		entry, err := p.buildTheme(th)
		if err != nil {
			return corecatalog.IndexV2{}, fmt.Errorf("catalogpublish: themes[%d]: %w", i, err)
		}
		idx.Themes = append(idx.Themes, entry)
	}
	sort.Slice(idx.Themes, func(i, j int) bool { return idx.Themes[i].ID < idx.Themes[j].ID })

	for i, sw := range spec.KitSoftware {
		entry, err := p.buildSoftware(sw, publishedAt)
		if err != nil {
			return corecatalog.IndexV2{}, fmt.Errorf("catalogpublish: kit_software[%d]: %w", i, err)
		}
		idx.KitSoftware = append(idx.KitSoftware, entry)
	}
	sort.Slice(idx.KitSoftware, func(i, j int) bool {
		if idx.KitSoftware[i].Platform != idx.KitSoftware[j].Platform {
			return idx.KitSoftware[i].Platform < idx.KitSoftware[j].Platform
		}
		return idx.KitSoftware[i].ID < idx.KitSoftware[j].ID
	})

	for i, img := range spec.OSImages {
		entry, err := p.buildOSImage(img, publishedAt)
		if err != nil {
			return corecatalog.IndexV2{}, fmt.Errorf("catalogpublish: os_images[%d]: %w", i, err)
		}
		idx.OSImages = append(idx.OSImages, entry)
	}
	sort.Slice(idx.OSImages, func(i, j int) bool {
		if idx.OSImages[i].Platform != idx.OSImages[j].Platform {
			return idx.OSImages[i].Platform < idx.OSImages[j].Platform
		}
		return idx.OSImages[i].ID < idx.OSImages[j].ID
	})

	return idx, nil
}

func (p *publisher) buildCore(c CoreSpec) (corecatalog.CoreV2, error) {
	kind := strings.TrimSpace(c.Kind)
	if kind == "" {
		switch {
		case strings.TrimSpace(c.Archive) != "":
			kind = string(corecatalog.ArtifactFCore)
		case strings.TrimSpace(c.UpstreamURL) != "":
			kind = string(corecatalog.ArtifactMiSTerRBFRecipe)
		default:
			return corecatalog.CoreV2{}, errors.New("missing artifact kind (set kind, archive, or upstream_url)")
		}
	}

	var iconRef *corecatalog.BlobRef
	if strings.TrimSpace(c.Icon) != "" {
		ref, err := p.stageSmallFileBlob(c.Icon, maxIconBytes, "")
		if err != nil {
			return corecatalog.CoreV2{}, fmt.Errorf("icon: %w", err)
		}
		iconRef = &ref
	}

	media := normalizeMediaProfile(c.MediaProfile)

	switch corecatalog.ArtifactKind(kind) {
	case corecatalog.ArtifactFCore:
		return p.buildFCore(c, iconRef, media)
	case corecatalog.ArtifactMiSTerRBFRecipe:
		return p.buildMiSTerRecipeCore(c, iconRef, media)
	default:
		return corecatalog.CoreV2{}, fmt.Errorf("unsupported core artifact kind %q", kind)
	}
}

func (p *publisher) buildFCore(c CoreSpec, iconRef *corecatalog.BlobRef, media corecatalog.MediaProfileV2) (corecatalog.CoreV2, error) {
	archivePath := p.resolvePath(c.Archive)
	data, err := readRegularBounded(archivePath, corepackage.MaxArchiveSize)
	if err != nil {
		return corecatalog.CoreV2{}, fmt.Errorf("archive: %w", err)
	}
	staged, err := corepackage.StageBytes(p.ctx, p.tempDir, data)
	if err != nil {
		return corecatalog.CoreV2{}, fmt.Errorf("stage fcore: %w", err)
	}
	defer staged.Cleanup()

	canonicalShell, err := corepackage.CanonicalArchive(staged.Directory)
	if err != nil {
		return corecatalog.CoreV2{}, fmt.Errorf("canonical fcore: %w", err)
	}
	d := staged.Descriptor

	coreID, err := matchOrDefault("core_id", c.CoreID, d.Core.ID)
	if err != nil {
		return corecatalog.CoreV2{}, err
	}
	version, err := matchOrDefault("version", c.Version, d.Core.Version)
	if err != nil {
		return corecatalog.CoreV2{}, err
	}
	system, err := matchOrDefault("system", c.System, d.Core.System)
	if err != nil {
		return corecatalog.CoreV2{}, err
	}
	if strings.TrimSpace(d.Core.System) == "" {
		return corecatalog.CoreV2{}, errors.New("fcore descriptor must declare core.system for catalog v2")
	}
	platform, err := matchOrDefault("compatibility.platform", c.Compatibility.Platform, d.Target.Platform)
	if err != nil {
		return corecatalog.CoreV2{}, err
	}
	profile, err := matchOrDefault("compatibility.programming_profile", c.Compatibility.ProgrammingProfile, d.Target.ProgrammingProfile)
	if err != nil {
		return corecatalog.CoreV2{}, err
	}
	if c.Compatibility.ABI != nil {
		if c.Compatibility.ABI.ID != d.ABI.ID || c.Compatibility.ABI.Major != d.ABI.Major || c.Compatibility.ABI.Minor != d.ABI.Minor {
			return corecatalog.CoreV2{}, fmt.Errorf("compatibility.abi %s %d.%d does not match fcore descriptor %s %d.%d",
				c.Compatibility.ABI.ID, c.Compatibility.ABI.Major, c.Compatibility.ABI.Minor,
				d.ABI.ID, d.ABI.Major, d.ABI.Minor)
		}
	}

	reqIfaces := extractRequiredInterfaces(d.Interfaces)
	if len(c.Compatibility.RequiredInterfaces) > 0 {
		if err := verifyContractSet(c.Compatibility.RequiredInterfaces, reqIfaces); err != nil {
			return corecatalog.CoreV2{}, err
		}
	}

	videoRefs := make([]corepackage.FactoryVideoReference, 0, len(c.VideoParts))
	for _, vp := range c.VideoParts {
		if vp.Profile != "direct" && vp.Profile != "scanlines" {
			return corecatalog.CoreV2{}, fmt.Errorf("video_parts profile %q must be direct or scanlines", vp.Profile)
		}
		partPath := p.resolvePath(vp.Archive)
		partBytes, err := readRegularBounded(partPath, corepackage.MaxFactoryVideoArchiveSize)
		if err != nil {
			return corecatalog.CoreV2{}, fmt.Errorf("video_parts[%s]: %w", vp.Profile, err)
		}
		asset, err := expansion.ReadAsset(bytes.NewReader(partBytes))
		if err != nil {
			return corecatalog.CoreV2{}, fmt.Errorf("video_parts[%s]: read asset: %w", vp.Profile, err)
		}
		blob := p.stageBytesBlob(partBytes, ".tar")
		// FactoryVideoReference.ArchivePath must remain relative even when BlobURLPrefix is set.
		ref := corepackage.FactoryVideoReference{
			ArchivePath:   blob.relPath,
			ArchiveSHA256: blob.sha256,
			ArchiveSize:   blob.size,
			PartID:        asset.ID,
			Profile:       vp.Profile,
		}
		if _, err := corepackage.AdmitFactoryVideoPart(p.ctx, staged.PackageID, ref, partBytes, canonicalShell); err != nil {
			return corecatalog.CoreV2{}, fmt.Errorf("video_parts[%s]: admit: %w", vp.Profile, err)
		}
		videoRefs = append(videoRefs, ref)
	}
	sort.Slice(videoRefs, func(i, j int) bool { return videoRefs[i].Profile < videoRefs[j].Profile })

	archiveBlob := p.stageBytesBlob(data, ".fcore")
	origin := corecatalog.CoreOrigin(strings.TrimSpace(c.Origin))
	if origin == "" {
		origin = corecatalog.OriginFESNative
	}
	familyID := strings.TrimSpace(c.FamilyID)
	if familyID == "" {
		familyID = system
	}
	label := strings.TrimSpace(c.Label)
	if label == "" {
		label = d.Core.Name
	}
	desc := strings.TrimSpace(c.Description)
	if desc == "" {
		desc = d.Core.Description
	}

	return corecatalog.CoreV2{
		CoreID:       coreID,
		System:       system,
		FamilyID:     familyID,
		Label:        label,
		Description:  desc,
		CoreClass:    corecatalog.CoreClass(strings.TrimSpace(c.CoreClass)),
		SystemGroup:  strings.TrimSpace(c.SystemGroup),
		Origin:       origin,
		Standing:     corecatalog.CoreStanding(strings.TrimSpace(c.Standing)),
		Version:      version,
		License:      strings.TrimSpace(c.License),
		Homepage:     strings.TrimSpace(c.Homepage),
		ReleaseNotes: c.ReleaseNotes,
		Icon:         iconRef,
		Compatibility: corecatalog.CompatibilityV2{
			Platform:           platform,
			ProgrammingProfile: profile,
			ABI: corecatalog.ABIContract{
				ID:    d.ABI.ID,
				Major: d.ABI.Major,
				Minor: d.ABI.Minor,
			},
			RequiredInterfaces: reqIfaces,
		},
		MediaProfile: media,
		Artifact: corecatalog.ArtifactV2{
			Kind:       corecatalog.ArtifactFCore,
			URL:        p.blobURL(archiveBlob.relPath),
			SHA256:     archiveBlob.sha256,
			Size:       archiveBlob.size,
			PackageID:  staged.PackageID,
			VideoParts: videoRefs,
		},
	}, nil
}

func (p *publisher) buildMiSTerRecipeCore(c CoreSpec, iconRef *corecatalog.BlobRef, media corecatalog.MediaProfileV2) (corecatalog.CoreV2, error) {
	if c.Compatibility.ABI == nil {
		return corecatalog.CoreV2{}, errors.New("compatibility.abi is required for mister-rbf-recipe")
	}
	origin := corecatalog.CoreOrigin(strings.TrimSpace(c.Origin))
	if origin == "" {
		origin = corecatalog.OriginMiSTerRBF
	}
	system := strings.TrimSpace(c.System)
	familyID := strings.TrimSpace(c.FamilyID)
	if familyID == "" {
		familyID = system
	}
	reqIfaces := make([]corecatalog.InterfaceContract, 0, len(c.Compatibility.RequiredInterfaces))
	for _, iface := range c.Compatibility.RequiredInterfaces {
		reqIfaces = append(reqIfaces, corecatalog.InterfaceContract{
			ID:    strings.TrimSpace(iface.ID),
			Major: iface.Major,
			Minor: iface.Minor,
		})
	}
	sort.Slice(reqIfaces, func(i, j int) bool { return reqIfaces[i].ID < reqIfaces[j].ID })

	rbfSHA := strings.TrimSpace(c.RBFSHA256)
	rbfSize := c.RBFSize
	var rbfBytes []byte
	if strings.TrimSpace(c.RBFFile) != "" {
		var err error
		rbfBytes, err = readRegularBounded(p.resolvePath(c.RBFFile), corepackage.MaxPayloadSize)
		if err != nil {
			return corecatalog.CoreV2{}, fmt.Errorf("rbf_file: %w", err)
		}
		sum := sha256.Sum256(rbfBytes)
		actualSHA := hex.EncodeToString(sum[:])
		actualSize := int64(len(rbfBytes))
		if rbfSHA != "" && rbfSHA != actualSHA {
			return corecatalog.CoreV2{}, fmt.Errorf("rbf_sha256 %s does not match %s (%s)", rbfSHA, c.RBFFile, actualSHA)
		}
		if rbfSize != 0 && rbfSize != actualSize {
			return corecatalog.CoreV2{}, fmt.Errorf("rbf_size %d does not match %s (%d)", rbfSize, c.RBFFile, actualSize)
		}
		rbfSHA = actualSHA
		rbfSize = actualSize
	}

	entry := corecatalog.CoreV2{
		CoreID:       strings.TrimSpace(c.CoreID),
		System:       system,
		FamilyID:     familyID,
		Label:        strings.TrimSpace(c.Label),
		Description:  strings.TrimSpace(c.Description),
		CoreClass:    corecatalog.CoreClass(strings.TrimSpace(c.CoreClass)),
		SystemGroup:  strings.TrimSpace(c.SystemGroup),
		Origin:       origin,
		Standing:     corecatalog.CoreStanding(strings.TrimSpace(c.Standing)),
		Version:      strings.TrimSpace(c.Version),
		License:      strings.TrimSpace(c.License),
		Homepage:     strings.TrimSpace(c.Homepage),
		ReleaseNotes: c.ReleaseNotes,
		Icon:         iconRef,
		Compatibility: corecatalog.CompatibilityV2{
			Platform:           strings.TrimSpace(c.Compatibility.Platform),
			ProgrammingProfile: strings.TrimSpace(c.Compatibility.ProgrammingProfile),
			ABI: corecatalog.ABIContract{
				ID:    strings.TrimSpace(c.Compatibility.ABI.ID),
				Major: c.Compatibility.ABI.Major,
				Minor: c.Compatibility.ABI.Minor,
			},
			RequiredInterfaces: reqIfaces,
		},
		MediaProfile: media,
		Artifact: corecatalog.ArtifactV2{
			Kind:            corecatalog.ArtifactMiSTerRBFRecipe,
			UpstreamURL:     strings.TrimSpace(c.UpstreamURL),
			MirrorURLs:      nonEmptyStrings(c.MirrorURLs),
			RBFSHA256:       rbfSHA,
			RBFSize:         rbfSize,
			TargetDevice:    strings.TrimSpace(c.TargetDevice),
			BuildRepository: strings.TrimSpace(c.BuildRepository),
			BuildRevision:   strings.TrimSpace(c.BuildRevision),
			Toolchain:       strings.TrimSpace(c.Toolchain),
		},
	}

	if rbfBytes != nil {
		if _, _, err := corecatalog.WrapMiSTerRBF(entry, rbfBytes); err != nil {
			return corecatalog.CoreV2{}, fmt.Errorf("verify mister-rbf-recipe wrap: %w", err)
		}
	}
	return entry, nil
}

func (p *publisher) buildRoom(r RoomSpec) (corecatalog.RoomV2, error) {
	hasArchive := strings.TrimSpace(r.Archive) != ""
	hasDir := strings.TrimSpace(r.Dir) != ""
	if hasArchive == hasDir {
		return corecatalog.RoomV2{}, errors.New("set exactly one of archive or dir")
	}

	var snapshotPath, shaHex string
	var size int64
	if hasDir {
		dirPath := p.resolvePath(r.Dir)
		info, err := os.Lstat(dirPath)
		if err != nil || info.Mode()&os.ModeSymlink != 0 || !info.IsDir() {
			return corecatalog.RoomV2{}, errors.New("dir must be a regular non-symlink directory")
		}
		tmpZip, err := os.CreateTemp(p.tempDir, "room-*.zip")
		if err != nil {
			return corecatalog.RoomV2{}, err
		}
		snapshotPath = tmpZip.Name()
		_ = tmpZip.Close()
		if err := rooms.Export(dirPath, snapshotPath); err != nil {
			return corecatalog.RoomV2{}, fmt.Errorf("export room dir: %w", err)
		}
		shaHex, size, err = hashFile(snapshotPath, maxRoomZipBytes)
		if err != nil {
			return corecatalog.RoomV2{}, err
		}
	} else {
		var err error
		// Snapshot the archive before validation and staging so concurrent edits
		// cannot split validated bytes from the published blob.
		snapshotPath, shaHex, size, err = snapshotRegularFile(p.resolvePath(r.Archive), p.tempDir, maxRoomZipBytes)
		if err != nil {
			return corecatalog.RoomV2{}, fmt.Errorf("archive: %w", err)
		}
	}

	installRoot, err := os.MkdirTemp(p.tempDir, "room-check-")
	if err != nil {
		return corecatalog.RoomV2{}, err
	}
	var pack rooms.Pack
	wantID := strings.TrimSpace(r.ID)
	if wantID != "" {
		pack, err = rooms.InstallExpected(installRoot, snapshotPath, wantID)
	} else {
		pack, err = rooms.Install(installRoot, snapshotPath)
	}
	if err != nil {
		return corecatalog.RoomV2{}, fmt.Errorf("validate room pack: %w", err)
	}

	blob := p.stageSnapshotBlob(snapshotPath, shaHex, size, ".zip")
	previews, err := p.stagePreviews(r.PreviewImages)
	if err != nil {
		return corecatalog.RoomV2{}, err
	}

	id := wantID
	if id == "" {
		id = pack.ID
	}
	title := strings.TrimSpace(r.Title)
	if title == "" {
		title = strings.TrimSpace(pack.Title)
	}
	author := strings.TrimSpace(r.Author)
	if author == "" {
		author = strings.TrimSpace(pack.Author)
	}
	desc := r.Description
	if strings.TrimSpace(desc) == "" {
		desc = pack.Description
	}
	minUI := r.MinUIAPI
	if minUI == 0 {
		minUI = 1
	}

	return corecatalog.RoomV2{
		ID:            id,
		Title:         title,
		Author:        author,
		Version:       strings.TrimSpace(r.Version),
		MinUIAPI:      minUI,
		Description:   desc,
		PreviewImages: previews,
		URL:           p.blobURL(blob.relPath),
		SHA256:        blob.sha256,
		Size:          blob.size,
	}, nil
}

func (p *publisher) buildTheme(th ThemeSpec) (corecatalog.ThemeV2, error) {
	filePath := p.resolvePath(th.File)
	ext := strings.ToLower(filepath.Ext(filePath))
	if ext != ".toml" && ext != ".json" {
		return corecatalog.ThemeV2{}, fmt.Errorf("theme file %q must have .toml or .json extension", th.File)
	}
	data, err := readRegularBounded(filePath, maxThemeBytes)
	if err != nil {
		return corecatalog.ThemeV2{}, fmt.Errorf("theme file: %w", err)
	}
	decoded, err := theme.Decode(bytes.NewReader(data), ext)
	if err != nil {
		return corecatalog.ThemeV2{}, fmt.Errorf("validate theme: %w", err)
	}

	// Keep the exact .toml/.json extension so RemoteClient/catalogmanager
	// picks the matching parser when installing the downloaded blob.
	blob := p.stageBytesBlob(data, ext)
	previews, err := p.stagePreviews(th.PreviewImages)
	if err != nil {
		return corecatalog.ThemeV2{}, err
	}

	title := strings.TrimSpace(th.Title)
	if title == "" {
		title = strings.TrimSpace(decoded.Name)
	}
	minUI := th.MinUIAPI
	if minUI == 0 {
		minUI = 1
	}

	return corecatalog.ThemeV2{
		ID:            strings.TrimSpace(th.ID),
		Title:         title,
		Author:        strings.TrimSpace(th.Author),
		Version:       strings.TrimSpace(th.Version),
		MinUIAPI:      minUI,
		Description:   th.Description,
		PreviewImages: previews,
		URL:           p.blobURL(blob.relPath),
		SHA256:        blob.sha256,
		Size:          blob.size,
	}, nil
}

func (p *publisher) buildSoftware(sw SoftwareSpec, defaultPublishedAt string) (corecatalog.SoftwareV2, error) {
	bundlePath := p.resolvePath(sw.Bundle)
	// Snapshot in a single pass while hashing so InspectBundle and final blob
	// staging operate on an immutable temp copy rather than a mutable source.
	snapshotPath, shaHex, size, err := snapshotRegularFile(bundlePath, p.tempDir, maxSoftwareSize)
	if err != nil {
		return corecatalog.SoftwareV2{}, fmt.Errorf("bundle: %w", err)
	}

	f, err := os.Open(snapshotPath)
	if err != nil {
		return corecatalog.SoftwareV2{}, err
	}
	rel, err := software.InspectBundle(io.LimitReader(f, maxSoftwareSize+1))
	closeErr := f.Close()
	if err != nil {
		return corecatalog.SoftwareV2{}, fmt.Errorf("inspect bundle: %w", err)
	}
	if closeErr != nil {
		return corecatalog.SoftwareV2{}, closeErr
	}

	id, err := matchOrDefault("id", sw.ID, rel.ID)
	if err != nil {
		return corecatalog.SoftwareV2{}, err
	}
	version, err := matchOrDefault("version", sw.Version, rel.Manifest.Version)
	if err != nil {
		return corecatalog.SoftwareV2{}, err
	}
	platform, err := matchOrDefault("platform", sw.Platform, rel.Manifest.Board)
	if err != nil {
		return corecatalog.SoftwareV2{}, err
	}
	publishedAt := strings.TrimSpace(sw.PublishedAt)
	if publishedAt == "" {
		publishedAt = defaultPublishedAt
	}

	blob := p.stageSnapshotBlob(snapshotPath, shaHex, size, ".tar")

	return corecatalog.SoftwareV2{
		ID:            id,
		Version:       version,
		Platform:      platform,
		PublishedAt:   publishedAt,
		ReleaseNotes:  sw.ReleaseNotes,
		AddedProfiles: nonEmptyStrings(sw.AddedProfiles),
		URL:           p.blobURL(blob.relPath),
		SHA256:        blob.sha256,
		Size:          blob.size,
	}, nil
}

func (p *publisher) buildOSImage(img OSImageSpec, defaultPublishedAt string) (corecatalog.OSImageV2, error) {
	publishedAt := strings.TrimSpace(img.PublishedAt)
	if publishedAt == "" {
		publishedAt = defaultPublishedAt
	}
	var artifactURL, artifactSHA string
	var artifactSize int64

	if strings.TrimSpace(img.File) != "" {
		if strings.TrimSpace(img.URL) != "" {
			return corecatalog.OSImageV2{}, errors.New("cannot set both file and url")
		}
		filePath := p.resolvePath(img.File)
		snapshotPath, shaHex, size, err := snapshotRegularFile(filePath, p.tempDir, maxOSImageSize)
		if err != nil {
			return corecatalog.OSImageV2{}, err
		}
		blob := p.stageSnapshotBlob(snapshotPath, shaHex, size, sanitizeBlobExt(filepath.Ext(filePath)))
		if strings.TrimSpace(img.SHA256) != "" && strings.TrimSpace(img.SHA256) != blob.sha256 {
			return corecatalog.OSImageV2{}, fmt.Errorf("sha256 %s does not match file digest %s", img.SHA256, blob.sha256)
		}
		if img.Size != 0 && img.Size != blob.size {
			return corecatalog.OSImageV2{}, fmt.Errorf("size %d does not match file size %d", img.Size, blob.size)
		}
		artifactURL = p.blobURL(blob.relPath)
		artifactSHA = blob.sha256
		artifactSize = blob.size
	} else {
		artifactURL = strings.TrimSpace(img.URL)
		artifactSHA = strings.TrimSpace(img.SHA256)
		artifactSize = img.Size
	}

	return corecatalog.OSImageV2{
		ID:           strings.TrimSpace(img.ID),
		Version:      strings.TrimSpace(img.Version),
		Platform:     strings.TrimSpace(img.Platform),
		PublishedAt:  publishedAt,
		ReleaseNotes: img.ReleaseNotes,
		URL:          artifactURL,
		SHA256:       artifactSHA,
		Size:         artifactSize,
	}, nil
}

func (p *publisher) stagePreviews(paths []string) ([]corecatalog.BlobRef, error) {
	if len(paths) == 0 {
		return nil, nil
	}
	refs := make([]corecatalog.BlobRef, 0, len(paths))
	for i, rawPath := range paths {
		ref, err := p.stageSmallFileBlob(rawPath, maxPreviewBytes, "")
		if err != nil {
			return nil, fmt.Errorf("preview_images[%d]: %w", i, err)
		}
		refs = append(refs, ref)
	}
	return refs, nil
}

func (p *publisher) stageSmallFileBlob(rawPath string, maxBytes int64, forcedExt string) (corecatalog.BlobRef, error) {
	resolved := p.resolvePath(rawPath)
	data, err := readRegularBounded(resolved, maxBytes)
	if err != nil {
		return corecatalog.BlobRef{}, err
	}
	ext := forcedExt
	if ext == "" {
		ext = sanitizeBlobExt(filepath.Ext(resolved))
	}
	blob := p.stageBytesBlob(data, ext)
	return corecatalog.BlobRef{
		URL:    p.blobURL(blob.relPath),
		SHA256: blob.sha256,
		Size:   blob.size,
	}, nil
}

func (p *publisher) stageBytesBlob(data []byte, ext string) stagedBlob {
	sum := sha256.Sum256(data)
	shaHex := hex.EncodeToString(sum[:])
	rel := blobRelativePath(shaHex, ext)
	if existing, ok := p.blobs[rel]; ok {
		return existing
	}
	b := stagedBlob{
		relPath: rel,
		sha256:  shaHex,
		size:    int64(len(data)),
		data:    data,
	}
	p.blobs[rel] = b
	return b
}

func (p *publisher) stageSnapshotBlob(snapshotPath, shaHex string, size int64, ext string) stagedBlob {
	rel := blobRelativePath(shaHex, ext)
	if existing, ok := p.blobs[rel]; ok {
		return existing
	}
	b := stagedBlob{
		relPath: rel,
		sha256:  shaHex,
		size:    size,
		srcPath: snapshotPath,
	}
	p.blobs[rel] = b
	return b
}

func (p *publisher) publishGeneration(outDir, indexSHA string, canonical []byte, sig string) (written, reused int, err error) {
	sigBytes := []byte(sig + "\n")

	if err := checkNonSymlinkOutDir(outDir); err != nil {
		if info, statErr := os.Lstat(outDir); statErr == nil && info.IsDir() && info.Mode()&os.ModeSymlink == 0 && p.feedMatchesExistingDir(outDir, canonical, sigBytes) {
			return 0, len(p.blobs), nil
		}
		return 0, 0, err
	}

	parentDir := filepath.Dir(outDir)
	if err := os.MkdirAll(parentDir, 0o755); err != nil {
		return 0, 0, err
	}
	genRootName := "." + filepath.Base(outDir) + ".generations"
	genRoot := filepath.Join(parentDir, genRootName)

	unlock, err := lockPublish(genRoot)
	if err != nil {
		return 0, 0, err
	}
	defer unlock()

	var prevDir string
	info, err := os.Lstat(outDir)
	switch {
	case err == nil && info.Mode()&os.ModeSymlink == 0:
		if info.IsDir() && p.feedMatchesExistingDir(outDir, canonical, sigBytes) {
			return 0, len(p.blobs), nil
		}
		return 0, 0, fmt.Errorf("catalogpublish: output path %s is an existing non-symlink directory; publish to a new or symlink-managed path for atomic index+signature updates", outDir)
	case err == nil && info.Mode()&os.ModeSymlink != 0:
		if resolved, evalErr := filepath.EvalSymlinks(outDir); evalErr == nil {
			if st, statErr := os.Stat(resolved); statErr == nil && st.IsDir() {
				prevDir = resolved
			}
		}
	case err != nil && !errors.Is(err, os.ErrNotExist):
		return 0, 0, err
	}

	if prevDir != "" && p.feedMatchesExistingDir(prevDir, canonical, sigBytes) {
		return 0, len(p.blobs), nil
	}

	// Keep an append-only content-addressed pool in genRoot/blobs so prior
	// blobs stay reachable at outDir/blobs/... even after newer generations
	// drop them from index.json.
	poolBlobs := filepath.Join(genRoot, "blobs")
	if prevDir != "" {
		if err := syncBlobTree(filepath.Join(prevDir, "blobs"), poolBlobs, false); err != nil {
			return 0, 0, err
		}
	}

	genDir, err := os.MkdirTemp(genRoot, "gen-"+indexSHA[:12]+"-")
	if err != nil {
		return 0, 0, err
	}
	cleanupGen := true
	defer func() {
		if cleanupGen {
			_ = os.RemoveAll(genDir)
		}
	}()
	if err := os.Chmod(genDir, 0o755); err != nil {
		return 0, 0, err
	}

	keys := make([]string, 0, len(p.blobs))
	for k := range p.blobs {
		keys = append(keys, k)
	}
	sort.Strings(keys)

	for _, rel := range keys {
		b := p.blobs[rel]
		poolDest := filepath.Join(genRoot, filepath.FromSlash(b.relPath))
		if err := os.MkdirAll(filepath.Dir(poolDest), 0o755); err != nil {
			return written, reused, err
		}
		if fileMatchesDigest(poolDest, b.sha256, b.size) {
			reused++
			continue
		}
		if b.srcPath != "" {
			if err := copyFileAtomic(b.srcPath, poolDest, b.sha256, b.size, 0o644); err != nil {
				return written, reused, err
			}
		} else {
			if err := writeFileAtomic(poolDest, b.data, 0o644); err != nil {
				return written, reused, err
			}
		}
		written++
	}

	if err := syncBlobTree(poolBlobs, filepath.Join(genDir, "blobs"), true); err != nil {
		return written, reused, err
	}

	if err := writeFileAtomic(filepath.Join(genDir, "index.json"), canonical, 0o644); err != nil {
		return written, reused, err
	}
	if err := writeFileAtomic(filepath.Join(genDir, "index.json.sig"), sigBytes, 0o644); err != nil {
		return written, reused, err
	}

	// Atomically swap the single directory symlink so readers never observe a
	// mismatched index.json and index.json.sig pair.
	relTarget := filepath.Join(genRootName, filepath.Base(genDir))
	tmpProbe, err := os.CreateTemp(parentDir, ".tmp-feed-link-*")
	if err != nil {
		return written, reused, err
	}
	tmpLink := tmpProbe.Name()
	_ = tmpProbe.Close()
	_ = os.Remove(tmpLink)
	defer os.Remove(tmpLink)

	if err := os.Symlink(relTarget, tmpLink); err != nil {
		return written, reused, err
	}
	if err := os.Rename(tmpLink, outDir); err != nil {
		return written, reused, err
	}
	cleanupGen = false

	pruneOldGenerations(genRoot, outDir, filepath.Base(genDir), filepath.Base(prevDir))
	return written, reused, nil
}

func checkNonSymlinkOutDir(outDir string) error {
	info, err := os.Lstat(outDir)
	if errors.Is(err, os.ErrNotExist) || (err == nil && info.Mode()&os.ModeSymlink != 0) {
		return nil
	}
	if err != nil {
		return err
	}
	return fmt.Errorf("catalogpublish: output path %s is an existing non-symlink directory; publish to a new or symlink-managed path for atomic index+signature updates", outDir)
}

func syncBlobTree(srcRoot, dstRoot string, overwrite bool) error {
	info, err := os.Lstat(srcRoot)
	if errors.Is(err, os.ErrNotExist) {
		return nil
	}
	if err != nil {
		return err
	}
	if info.Mode()&os.ModeSymlink != 0 || !info.IsDir() {
		return fmt.Errorf("catalogpublish: blob root %s is not a regular directory", srcRoot)
	}
	return filepath.WalkDir(srcRoot, func(path string, d fs.DirEntry, walkErr error) error {
		if walkErr != nil {
			return walkErr
		}
		if d.Type()&os.ModeSymlink != 0 {
			return nil
		}
		rel, err := filepath.Rel(srcRoot, path)
		if err != nil {
			return err
		}
		if d.IsDir() {
			return os.MkdirAll(filepath.Join(dstRoot, rel), 0o755)
		}
		st, err := d.Info()
		if err != nil || !st.Mode().IsRegular() {
			return err
		}
		dst := filepath.Join(dstRoot, rel)
		if !overwrite {
			if _, statErr := os.Lstat(dst); statErr == nil {
				return nil
			}
		}
		if err := os.MkdirAll(filepath.Dir(dst), 0o755); err != nil {
			return err
		}
		if linkErr := os.Link(path, dst); linkErr == nil {
			return nil
		}
		return copyFileAtomic(path, dst, "", st.Size(), 0o644)
	})
}

func (p *publisher) feedMatchesExistingDir(dir string, wantIndex, wantSig []byte) bool {
	gotIndex, err := readRegularBounded(filepath.Join(dir, "index.json"), corecatalog.MaxIndexV2Size)
	if err != nil || !bytes.Equal(gotIndex, wantIndex) {
		return false
	}
	gotSig, err := readRegularBounded(filepath.Join(dir, "index.json.sig"), maxSigBytes)
	if err != nil || !bytes.Equal(gotSig, wantSig) {
		return false
	}
	for _, b := range p.blobs {
		if !fileMatchesDigest(filepath.Join(dir, filepath.FromSlash(b.relPath)), b.sha256, b.size) {
			return false
		}
	}
	return true
}

func pruneOldGenerations(genRoot, outDir, keepCurrent, keepPrev string) {
	keepLive := ""
	if target, err := os.Readlink(outDir); err == nil {
		keepLive = filepath.Base(target)
	}
	entries, err := os.ReadDir(genRoot)
	if err != nil {
		return
	}
	for _, entry := range entries {
		name := entry.Name()
		if !entry.IsDir() || !strings.HasPrefix(name, "gen-") {
			continue
		}
		if name == keepCurrent || name == keepLive || (keepPrev != "" && name == keepPrev) {
			continue
		}
		_ = os.RemoveAll(filepath.Join(genRoot, name))
	}
}

func (p *publisher) resolvePath(raw string) string {
	s := strings.TrimSpace(raw)
	if filepath.IsAbs(s) {
		return s
	}
	return filepath.Join(p.baseDir, filepath.FromSlash(s))
}

func (p *publisher) blobURL(relPath string) string {
	if p.blobURLPrefix == "" {
		return relPath
	}
	return p.blobURLPrefix + "/" + relPath
}

// Verify checks a published directory's canonical index.json, Ed25519 signature,
// optional channel, and optionally every local relative blob referenced by the index.
func Verify(ctx context.Context, opts VerifyOptions) (VerifyResult, error) {
	if ctx == nil {
		return VerifyResult{}, errors.New("catalogpublish: context is required")
	}
	if err := ctx.Err(); err != nil {
		return VerifyResult{}, err
	}
	if len(opts.PublicKey) != ed25519.PublicKeySize {
		return VerifyResult{}, errors.New("catalogpublish: invalid ed25519 public key")
	}
	dir := strings.TrimSpace(opts.Dir)
	if dir == "" {
		return VerifyResult{}, errors.New("catalogpublish: catalog directory is required")
	}

	root, err := os.OpenRoot(dir)
	if err != nil {
		return VerifyResult{}, err
	}
	defer root.Close()

	raw, err := readRootRegularBounded(root, "index.json", corecatalog.MaxIndexV2Size)
	if err != nil {
		return VerifyResult{}, err
	}
	sig, err := readRootRegularBounded(root, "index.json.sig", maxSigBytes)
	if err != nil {
		return VerifyResult{}, err
	}

	idx, err := corecatalog.VerifyIndexV2(raw, string(sig), opts.PublicKey)
	if err != nil {
		return VerifyResult{}, err
	}
	canonical, err := corecatalog.CanonicalizeIndexV2(raw)
	if err != nil {
		return VerifyResult{}, err
	}
	if !bytes.Equal(bytes.TrimRight(raw, "\n"), canonical) {
		return VerifyResult{}, errors.New("catalogpublish: index.json is not canonical")
	}
	if wantCh := strings.TrimSpace(opts.Channel); wantCh != "" && idx.Channel != wantCh {
		return VerifyResult{}, fmt.Errorf("catalogpublish: index channel %q does not match expected %q", idx.Channel, wantCh)
	}

	blobsChecked := 0
	if opts.CheckBlobs {
		blobsChecked, err = verifyLocalBlobs(ctx, root, idx)
		if err != nil {
			return VerifyResult{}, err
		}
	}

	sum := sha256.Sum256(raw)
	return VerifyResult{
		Index:        idx,
		IndexSHA256:  hex.EncodeToString(sum[:]),
		PublicKeyHex: hex.EncodeToString(opts.PublicKey),
		BlobsChecked: blobsChecked,
	}, nil
}

func verifyLocalBlobs(ctx context.Context, root *os.Root, idx corecatalog.IndexV2) (int, error) {
	type checkedBlob struct {
		sha256 string
		size   int64
	}
	checked := make(map[string]checkedBlob)
	checkOne := func(rawURL, wantSHA string, wantSize int64) error {
		if err := ctx.Err(); err != nil {
			return err
		}
		if rawURL == "" || strings.HasPrefix(rawURL, "https://") {
			return nil
		}
		if prev, ok := checked[rawURL]; ok {
			if prev.sha256 != wantSHA || prev.size != wantSize {
				return fmt.Errorf("catalogpublish: blob %s referenced with conflicting digest or size", rawURL)
			}
			return nil
		}
		if err := verifyRootBlob(root, rawURL, wantSHA, wantSize); err != nil {
			return err
		}
		checked[rawURL] = checkedBlob{sha256: wantSHA, size: wantSize}
		return nil
	}
	checkPreview := func(previews []corecatalog.BlobRef) error {
		for _, pr := range previews {
			if err := checkOne(pr.URL, pr.SHA256, pr.Size); err != nil {
				return err
			}
		}
		return nil
	}

	for _, c := range idx.Cores {
		if c.Icon != nil {
			if err := checkOne(c.Icon.URL, c.Icon.SHA256, c.Icon.Size); err != nil {
				return 0, fmt.Errorf("core %s icon: %w", c.CoreID, err)
			}
		}
		if c.Artifact.Kind == corecatalog.ArtifactFCore {
			if err := checkOne(c.Artifact.URL, c.Artifact.SHA256, c.Artifact.Size); err != nil {
				return 0, fmt.Errorf("core %s artifact: %w", c.CoreID, err)
			}
			for _, vp := range c.Artifact.VideoParts {
				if err := checkOne(vp.ArchivePath, vp.ArchiveSHA256, vp.ArchiveSize); err != nil {
					return 0, fmt.Errorf("core %s video_part %s: %w", c.CoreID, vp.Profile, err)
				}
			}
		}
	}
	for _, r := range idx.Rooms {
		if err := checkPreview(r.PreviewImages); err != nil {
			return 0, fmt.Errorf("room %s preview: %w", r.ID, err)
		}
		if err := checkOne(r.URL, r.SHA256, r.Size); err != nil {
			return 0, fmt.Errorf("room %s: %w", r.ID, err)
		}
	}
	for _, th := range idx.Themes {
		if err := checkPreview(th.PreviewImages); err != nil {
			return 0, fmt.Errorf("theme %s preview: %w", th.ID, err)
		}
		if err := checkOne(th.URL, th.SHA256, th.Size); err != nil {
			return 0, fmt.Errorf("theme %s: %w", th.ID, err)
		}
	}
	for _, sw := range idx.KitSoftware {
		if err := checkOne(sw.URL, sw.SHA256, sw.Size); err != nil {
			return 0, fmt.Errorf("kit_software %s: %w", sw.ID, err)
		}
	}
	for _, img := range idx.OSImages {
		if err := checkOne(img.URL, img.SHA256, img.Size); err != nil {
			return 0, fmt.Errorf("os_image %s: %w", img.ID, err)
		}
	}
	return len(checked), nil
}

func verifyRootBlob(root *os.Root, rel, wantSHA string, wantSize int64) error {
	f, err := openRootRegular(root, rel)
	if err != nil {
		return err
	}
	defer f.Close()
	info, err := f.Stat()
	if err != nil || !info.Mode().IsRegular() || info.Size() != wantSize {
		return fmt.Errorf("catalogpublish: blob %s size mismatch or non-regular", rel)
	}
	h := sha256.New()
	if _, err := io.Copy(h, io.LimitReader(f, wantSize+1)); err != nil {
		return err
	}
	if hex.EncodeToString(h.Sum(nil)) != wantSHA {
		return fmt.Errorf("catalogpublish: blob %s sha256 mismatch", rel)
	}
	return nil
}

func readRootRegularBounded(root *os.Root, rel string, limit int64) ([]byte, error) {
	f, err := openRootRegular(root, rel)
	if err != nil {
		return nil, err
	}
	defer f.Close()
	data, err := io.ReadAll(io.LimitReader(f, limit+1))
	if err != nil {
		return nil, err
	}
	if int64(len(data)) > limit {
		return nil, fmt.Errorf("catalogpublish: %s exceeds %d byte limit", rel, limit)
	}
	return data, nil
}

func openRootRegular(root *os.Root, rel string) (*os.File, error) {
	components := strings.Split(rel, "/")
	for i := range components {
		sub := strings.Join(components[:i+1], "/")
		info, err := root.Lstat(sub)
		if err != nil {
			return nil, fmt.Errorf("catalogpublish: %s: %w", rel, err)
		}
		if info.Mode()&os.ModeSymlink != 0 {
			return nil, fmt.Errorf("catalogpublish: %s contains symlink component", rel)
		}
		if i < len(components)-1 && !info.IsDir() {
			return nil, fmt.Errorf("catalogpublish: %s parent is not a directory", rel)
		}
		if i == len(components)-1 && !info.Mode().IsRegular() {
			return nil, fmt.Errorf("catalogpublish: %s is not a regular file", rel)
		}
	}
	return root.Open(rel)
}

func readRegularBounded(path string, limit int64) ([]byte, error) {
	info, err := os.Lstat(path)
	if err != nil {
		return nil, err
	}
	if info.Mode()&os.ModeSymlink != 0 || !info.Mode().IsRegular() {
		return nil, fmt.Errorf("%s must be a regular non-symlink file", path)
	}
	if info.Size() > limit {
		return nil, fmt.Errorf("%s exceeds %d byte limit", path, limit)
	}
	f, err := os.Open(path)
	if err != nil {
		return nil, err
	}
	defer f.Close()
	data, err := io.ReadAll(io.LimitReader(f, limit+1))
	if err != nil {
		return nil, err
	}
	if int64(len(data)) > limit {
		return nil, fmt.Errorf("%s exceeds %d byte limit", path, limit)
	}
	return data, nil
}

func normalizeMediaProfile(m MediaProfileSpec) corecatalog.MediaProfileV2 {
	ext := make([]string, len(m.Extensions))
	copy(ext, m.Extensions)
	fw := make([]string, len(m.FirmwareRequired))
	copy(fw, m.FirmwareRequired)
	dirs := make([]string, len(m.SuggestedFolders))
	copy(dirs, m.SuggestedFolders)
	return corecatalog.MediaProfileV2{
		Extensions:       ext,
		RequiresMedia:    m.RequiresMedia,
		SystemMenuLabel:  strings.TrimSpace(m.SystemMenuLabel),
		SupportsSaves:    m.SupportsSaves,
		FirmwareRequired: fw,
		SuggestedFolders: dirs,
	}
}

func extractRequiredInterfaces(ifaces []corepackage.Interface) []corecatalog.InterfaceContract {
	out := make([]corecatalog.InterfaceContract, 0, len(ifaces))
	for _, iface := range ifaces {
		if iface.Required {
			out = append(out, corecatalog.InterfaceContract{
				ID:    iface.ID,
				Major: iface.Major,
				Minor: iface.Minor,
			})
		}
	}
	sort.Slice(out, func(i, j int) bool { return out[i].ID < out[j].ID })
	return out
}

func verifyContractSet(specIfaces []ContractSpec, descIfaces []corecatalog.InterfaceContract) error {
	want := make(map[corecatalog.InterfaceContract]bool, len(descIfaces))
	for _, iface := range descIfaces {
		want[iface] = true
	}
	seen := make(map[corecatalog.InterfaceContract]bool, len(specIfaces))
	for _, s := range specIfaces {
		c := corecatalog.InterfaceContract{ID: strings.TrimSpace(s.ID), Major: s.Major, Minor: s.Minor}
		if !want[c] {
			return fmt.Errorf("required_interface %s %d.%d does not match fcore descriptor", c.ID, c.Major, c.Minor)
		}
		seen[c] = true
	}
	if len(seen) != len(want) {
		return errors.New("required_interfaces set does not match fcore descriptor")
	}
	return nil
}

func matchOrDefault(field, specVal, actualVal string) (string, error) {
	s := strings.TrimSpace(specVal)
	a := strings.TrimSpace(actualVal)
	if s == "" {
		return a, nil
	}
	if a != "" && s != a {
		return "", fmt.Errorf("%s %q does not match artifact %q", field, s, a)
	}
	return s, nil
}

func normalizeBlobURLPrefix(raw string) (string, error) {
	s := strings.TrimSpace(raw)
	if s == "" {
		return "", nil
	}
	if strings.ContainsAny(s, "\x00\r\n\t ") || !strings.HasPrefix(s, "https://") {
		return "", errors.New("catalogpublish: blob_url_prefix must be an https:// URL")
	}
	u, err := url.Parse(s)
	if err != nil || u.Scheme != "https" || u.Host == "" || u.User != nil || u.RawQuery != "" || u.Fragment != "" {
		return "", errors.New("catalogpublish: invalid blob_url_prefix URL")
	}
	return strings.TrimRight(s, "/"), nil
}

func sanitizeBlobExt(ext string) string {
	lower := strings.ToLower(strings.TrimSpace(ext))
	if blobExtRE.MatchString(lower) {
		return lower
	}
	return ""
}

func blobRelativePath(shaHex, ext string) string {
	return "blobs/sha256/" + shaHex[:2] + "/" + shaHex + ext
}

func nonEmptyStrings(in []string) []string {
	if len(in) == 0 {
		return nil
	}
	out := make([]string, len(in))
	copy(out, in)
	return out
}

func hashFile(path string, maxBytes int64) (string, int64, error) {
	f, err := os.Open(path)
	if err != nil {
		return "", 0, err
	}
	defer f.Close()
	h := sha256.New()
	n, err := io.Copy(h, io.LimitReader(f, maxBytes+1))
	if err != nil {
		return "", 0, err
	}
	if n > maxBytes {
		return "", 0, fmt.Errorf("%s exceeds %d byte limit", path, maxBytes)
	}
	return hex.EncodeToString(h.Sum(nil)), n, nil
}

func fileMatchesDigest(path, wantSHA string, wantSize int64) bool {
	info, err := os.Lstat(path)
	if err != nil || info.Mode()&os.ModeSymlink != 0 || !info.Mode().IsRegular() || info.Size() != wantSize {
		return false
	}
	shaHex, n, err := hashFile(path, wantSize)
	return err == nil && n == wantSize && shaHex == wantSHA
}

func writeFileAtomic(dest string, data []byte, perm os.FileMode) error {
	return writeFileMode(dest, data, perm, false)
}

func writeFileExclusive(dest string, data []byte, perm os.FileMode) error {
	return writeFileMode(dest, data, perm, true)
}

func writeFileMode(dest string, data []byte, perm os.FileMode, exclusive bool) error {
	f, err := os.CreateTemp(filepath.Dir(dest), ".tmp-publish-*")
	if err != nil {
		return err
	}
	tmp := f.Name()
	removeTmp := true
	defer func() {
		if removeTmp {
			_ = os.Remove(tmp)
		}
	}()
	if _, err := f.Write(data); err != nil {
		_ = f.Close()
		return err
	}
	if err := f.Chmod(perm); err != nil {
		_ = f.Close()
		return err
	}
	if err := f.Sync(); err != nil {
		_ = f.Close()
		return err
	}
	if err := f.Close(); err != nil {
		return err
	}
	if exclusive {
		if err := os.Link(tmp, dest); err != nil {
			if errors.Is(err, os.ErrExist) {
				return fmt.Errorf("catalogpublish: refusing to overwrite existing file %s (pass --force to overwrite)", dest)
			}
			return err
		}
		// Keep removeTmp = true so the temporary link name is unlinked while dest stays.
		return nil
	}
	if err := os.Rename(tmp, dest); err != nil {
		return err
	}
	removeTmp = false
	return nil
}

func snapshotRegularFile(srcPath, tempDir string, maxBytes int64) (snapshotPath, shaHex string, size int64, err error) {
	info, err := os.Lstat(srcPath)
	if err != nil {
		return "", "", 0, err
	}
	if info.Mode()&os.ModeSymlink != 0 || !info.Mode().IsRegular() {
		return "", "", 0, fmt.Errorf("%s must be a regular non-symlink file", srcPath)
	}
	if info.Size() < 1 || info.Size() > maxBytes {
		return "", "", 0, fmt.Errorf("%s size %d exceeds 1..%d limit", srcPath, info.Size(), maxBytes)
	}
	in, err := os.Open(srcPath)
	if err != nil {
		return "", "", 0, err
	}
	defer in.Close()

	out, err := os.CreateTemp(tempDir, "snapshot-*")
	if err != nil {
		return "", "", 0, err
	}
	tmpPath := out.Name()
	cleanup := true
	defer func() {
		if cleanup {
			_ = os.Remove(tmpPath)
		}
	}()

	h := sha256.New()
	n, copyErr := io.Copy(io.MultiWriter(out, h), io.LimitReader(in, maxBytes+1))
	if copyErr == nil {
		copyErr = out.Sync()
	}
	closeErr := out.Close()
	if copyErr != nil {
		return "", "", 0, copyErr
	}
	if closeErr != nil {
		return "", "", 0, closeErr
	}
	if n < 1 || n > maxBytes {
		return "", "", 0, fmt.Errorf("%s size %d exceeds 1..%d limit", srcPath, n, maxBytes)
	}
	cleanup = false
	return tmpPath, hex.EncodeToString(h.Sum(nil)), n, nil
}

func copyFileAtomic(srcPath, dest, wantSHA string, wantSize int64, perm os.FileMode) error {
	in, err := os.Open(srcPath)
	if err != nil {
		return err
	}
	defer in.Close()
	out, err := os.CreateTemp(filepath.Dir(dest), ".tmp-blob-*")
	if err != nil {
		return err
	}
	tmp := out.Name()
	cleanup := true
	defer func() {
		if cleanup {
			_ = os.Remove(tmp)
		}
	}()
	h := sha256.New()
	n, err := io.Copy(io.MultiWriter(out, h), io.LimitReader(in, wantSize+1))
	if err != nil {
		_ = out.Close()
		return err
	}
	if n != wantSize || (wantSHA != "" && hex.EncodeToString(h.Sum(nil)) != wantSHA) {
		_ = out.Close()
		return fmt.Errorf("catalogpublish: copied blob %s digest or size changed during publish", srcPath)
	}
	if err := out.Chmod(perm); err != nil {
		_ = out.Close()
		return err
	}
	if err := out.Sync(); err != nil {
		_ = out.Close()
		return err
	}
	if err := out.Close(); err != nil {
		return err
	}
	if err := os.Rename(tmp, dest); err != nil {
		return err
	}
	cleanup = false
	return nil
}
