package corecatalog

import (
	"bytes"
	"context"
	"crypto/ed25519"
	"crypto/rand"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"sync/atomic"
	"testing"
	"time"

	"github.com/DeanoC/FogCast/corepackage"
)

func buildRemoteTestFCore(t *testing.T, coreID string, payload []byte) ([]byte, corepackage.Inspection, string) {
	t.Helper()
	sum := sha256.Sum256(payload)
	hexSum := hex.EncodeToString(sum[:])
	recipeSum := sha256.Sum256([]byte(coreID))
	desc := corepackage.Descriptor{
		Format: 2,
		Core: corepackage.Core{
			ID:          coreID,
			Name:        "Pong",
			Description: "Remote test core",
			Version:     "1.0.0",
			System:      "pong",
		},
		Target: corepackage.Target{
			Platform:           "de10_nano",
			Device:             "5CSEBA6U23I7",
			ProgrammingProfile: "fes-gp-v1",
		},
		Payload: corepackage.Payload{File: "core.rbf", Size: int64(len(payload)), SHA256: hexSum},
		ABI:     corepackage.Contract{ID: "fes.application", Major: 1, Minor: 0},
		Interfaces: []corepackage.Interface{
			{ID: "fes.gamepad", Major: 1, Minor: 0, Required: true},
		},
		Build: corepackage.Build{
			ID:           hexSum[:32],
			Repository:   "https://github.com/DeanoC/fes",
			Revision:     "0123456789abcdef0123456789abcdef01234567",
			RecipeSHA256: hex.EncodeToString(recipeSum[:]),
			Toolchain:    "test-toolchain",
		},
	}
	archive, ins, err := corepackage.BuildFormat2Archive(desc, payload)
	if err != nil {
		t.Fatal(err)
	}
	archSum := sha256.Sum256(archive)
	return archive, ins, hex.EncodeToString(archSum[:])
}

func TestRemoteFetchIndexCacheAndTamperRejection(t *testing.T) {
	pub, priv, err := ed25519.GenerateKey(rand.Reader)
	if err != nil {
		t.Fatal(err)
	}
	raw, _ := sampleIndexV2JSON(t)
	sig, err := SignIndexV2(raw, priv)
	if err != nil {
		t.Fatal(err)
	}

	var mode atomic.Int32 // 0 = ok, 1 = offline/503, 2 = tampered
	srv := httptest.NewTLSServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		switch mode.Load() {
		case 1:
			w.WriteHeader(http.StatusServiceUnavailable)
			return
		case 2:
			if r.URL.Path == "/index.json" {
				_, _ = w.Write(bytes.Replace(raw, []byte(`"Game Boy"`), []byte(`"Tampered"`), 1))
				return
			}
		}
		switch r.URL.Path {
		case "/index.json":
			_, _ = w.Write(raw)
		case "/index.json.sig":
			_, _ = w.Write([]byte(sig))
		default:
			w.WriteHeader(http.StatusNotFound)
		}
	}))
	defer srv.Close()

	cacheDir := t.TempDir()
	client := &RemoteClient{HTTPClient: srv.Client(), CacheDir: cacheDir}
	src := Source{ID: "official", Label: "FES", BaseURL: srv.URL, Channel: "stable", PublicKey: pub, Official: true, Enabled: true}

	idx, fromCache, err := client.FetchIndex(context.Background(), src)
	if err != nil || fromCache || len(idx.Cores) != 4 {
		t.Fatalf("FetchIndex(online) = %v, fromCache=%v, cores=%d", err, fromCache, len(idx.Cores))
	}

	// Transport/503 error falls back cleanly to re-verified cache.
	mode.Store(1)
	idx, fromCache, err = client.FetchIndex(context.Background(), src)
	if err != nil || !fromCache || len(idx.Cores) != 4 {
		t.Fatalf("FetchIndex(offline fallback) = %v, fromCache=%v", err, fromCache)
	}

	// Signature failure MUST NOT silently fall back to cache.
	mode.Store(2)
	_, _, err = client.FetchIndex(context.Background(), src)
	if !errors.Is(err, ErrSignatureInvalid) {
		t.Fatalf("FetchIndex(tampered) = %v, want ErrSignatureInvalid", err)
	}

	// Local mirror directory fetch works identically.
	localDir := t.TempDir()
	if err := os.WriteFile(filepath.Join(localDir, "index.json"), raw, 0o600); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(localDir, "index.json.sig"), []byte(sig), 0o600); err != nil {
		t.Fatal(err)
	}
	localSrc := Source{ID: "usb", Label: "USB", BaseURL: localDir, Channel: "stable", PublicKey: pub, Enabled: true}
	idx, fromCache, err = (&RemoteClient{}).FetchIndex(context.Background(), localSrc)
	if err != nil || fromCache || len(idx.Cores) != 4 {
		t.Fatalf("FetchIndex(local dir) = %v, fromCache=%v", err, fromCache)
	}
}

func TestDownloadBlobRangeResumeAndFallback(t *testing.T) {
	blob := bytes.Repeat([]byte("0123456789abcdef"), 512)
	sum := sha256.Sum256(blob)
	hexSum := hex.EncodeToString(sum[:])

	var force200 atomic.Bool
	var sawRange atomic.Bool
	srv := httptest.NewTLSServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if rng := r.Header.Get("Range"); strings.HasPrefix(rng, "bytes=") && !force200.Load() {
			sawRange.Store(true)
			offStr := strings.TrimSuffix(strings.TrimPrefix(rng, "bytes="), "-")
			off, err := strconv.Atoi(offStr)
			if err != nil || off < 0 || off >= len(blob) {
				w.WriteHeader(http.StatusRequestedRangeNotSatisfiable)
				return
			}
			w.Header().Set("Content-Range", fmt.Sprintf("bytes %d-%d/%d", off, len(blob)-1, len(blob)))
			w.WriteHeader(http.StatusPartialContent)
			_, _ = w.Write(blob[off:])
			return
		}
		_, _ = w.Write(blob)
	}))
	defer srv.Close()

	client := &RemoteClient{HTTPClient: srv.Client()}
	dest := filepath.Join(t.TempDir(), "blob.bin")
	// Seed partial download with exact first 1000 bytes.
	if err := os.WriteFile(dest+".part", blob[:1000], 0o600); err != nil {
		t.Fatal(err)
	}
	var lastProgress int64
	err := client.DownloadBlob(context.Background(), srv.URL, "blobs/blob.bin", hexSum, int64(len(blob)), dest, func(d, tot int64) {
		lastProgress = d
	})
	if err != nil {
		t.Fatalf("DownloadBlob(resume): %v", err)
	}
	if !sawRange.Load() || lastProgress != int64(len(blob)) {
		t.Fatalf("sawRange=%v, lastProgress=%d", sawRange.Load(), lastProgress)
	}
	got, err := os.ReadFile(dest)
	if err != nil || !bytes.Equal(got, blob) {
		t.Fatalf("downloaded bytes mismatch: err=%v, len=%d", err, len(got))
	}

	// Server ignoring Range (200 OK) restarts cleanly from offset 0.
	force200.Store(true)
	dest2 := filepath.Join(t.TempDir(), "blob2.bin")
	if err := os.WriteFile(dest2+".part", []byte("stale-partial-data"), 0o600); err != nil {
		t.Fatal(err)
	}
	if err := client.DownloadBlob(context.Background(), srv.URL, "blobs/blob.bin", hexSum, int64(len(blob)), dest2, nil); err != nil {
		t.Fatalf("DownloadBlob(200 restart): %v", err)
	}
	got2, err := os.ReadFile(dest2)
	if err != nil || !bytes.Equal(got2, blob) {
		t.Fatalf("restarted blob mismatch: err=%v", err)
	}
}

func TestFetchAndWrapCoreAndPruneCache(t *testing.T) {
	fcoreBytes, fcoreIns, fcoreArchiveSHA := buildRemoteTestFCore(t, "fes.pong", []byte("pong-rbf"))
	rbf := bytes.Repeat([]byte{0xaa, 0x55, 0x11, 0x22}, 128)
	rbfSum := sha256.Sum256(rbf)
	rbfSHA := hex.EncodeToString(rbfSum[:])

	srv := httptest.NewTLSServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		switch r.URL.Path {
		case "/blobs/pong.fcore":
			_, _ = w.Write(fcoreBytes)
		case "/mirror/Gameboy.rbf":
			_, _ = w.Write(rbf)
		default:
			w.WriteHeader(http.StatusNotFound)
		}
	}))
	defer srv.Close()

	client := &RemoteClient{HTTPClient: srv.Client()}
	src := Source{ID: "official", BaseURL: srv.URL}

	// 1. Sealed .fcore fetch & verification.
	fcoreEntry := CoreV2{
		CoreID:  "fes.pong",
		System:  "pong",
		Label:   "Pong",
		Version: "1.0.0",
		Artifact: ArtifactV2{
			Kind:      ArtifactFCore,
			URL:       "blobs/pong.fcore",
			SHA256:    fcoreArchiveSHA,
			Size:      int64(len(fcoreBytes)),
			PackageID: fcoreIns.PackageID,
		},
	}
	gotArchive, gotIns, err := client.FetchAndWrapCore(context.Background(), src, fcoreEntry, t.TempDir(), nil)
	if err != nil || gotIns.PackageID != fcoreIns.PackageID || !bytes.Equal(gotArchive, fcoreBytes) {
		t.Fatalf("FetchAndWrapCore(fcore) = %v, %v", gotIns.PackageID, err)
	}

	// 2. MiSTer RBF recipe with primary 404 falling back to mirror URL.
	rbfEntry := CoreV2{
		CoreID:      "mister.gameboy",
		System:      "gb",
		FamilyID:    "gb",
		Label:       "MiSTer Game Boy",
		Description: "Upstream GB",
		CoreClass:   ClassHandheld,
		Origin:      OriginMiSTerRBF,
		Standing:    StandingSupported,
		Version:     "2026.6.3",
		License:     "GPL-2.0-or-later",
		Compatibility: CompatibilityV2{
			Platform:           "de10_nano",
			ProgrammingProfile: "mister-gameboy-v1",
			ABI:                ABIContract{ID: "fes.application", Major: 1, Minor: 0},
			RequiredInterfaces: []string{"fes.gamepad"},
		},
		Artifact: ArtifactV2{
			Kind:            ArtifactMiSTerRBFRecipe,
			UpstreamURL:     srv.URL + "/missing/Gameboy.rbf",
			MirrorURLs:      []string{srv.URL + "/mirror/Gameboy.rbf"},
			RBFSHA256:       rbfSHA,
			RBFSize:         int64(len(rbf)),
			TargetDevice:    "5CSEBA6U23I7",
			BuildRepository: "https://github.com/MiSTer-devel/Gameboy_MiSTer",
			BuildRevision:   "fcc79c8772bb5d29996f6ebf6947b1809acd4732",
			Toolchain:       "upstream published RBF 2026.6.3",
		},
	}
	wrapped, wrappedIns, err := client.FetchAndWrapCore(context.Background(), src, rbfEntry, t.TempDir(), nil)
	if err != nil || wrappedIns.Descriptor.Core.ID != "mister.gameboy" || len(wrapped) == 0 {
		t.Fatalf("FetchAndWrapCore(mister-rbf-recipe) = %v, %+v", err, wrappedIns)
	}

	// 3. PruneCache evicts oldest files first.
	cacheDir := t.TempDir()
	blobsDir := filepath.Join(cacheDir, "blobs")
	thumbsDir := filepath.Join(cacheDir, "thumbnails")
	_ = os.MkdirAll(blobsDir, 0o755)
	_ = os.MkdirAll(thumbsDir, 0o755)
	oldFile := filepath.Join(blobsDir, "old.bin")
	newFile := filepath.Join(thumbsDir, "new.png")
	_ = os.WriteFile(oldFile, bytes.Repeat([]byte{1}, 100), 0o600)
	_ = os.WriteFile(newFile, bytes.Repeat([]byte{2}, 60), 0o600)
	past := time.Now().Add(-time.Hour)
	_ = os.Chtimes(oldFile, past, past)

	reclaimed, err := PruneCache(cacheDir, 80)
	if err != nil || reclaimed != 100 {
		t.Fatalf("PruneCache = %d, %v", reclaimed, err)
	}
	if _, err := os.Stat(oldFile); !os.IsNotExist(err) {
		t.Fatal("expected oldFile to be pruned")
	}
	if _, err := os.Stat(newFile); err != nil {
		t.Fatalf("expected newFile to remain: %v", err)
	}
	// Ensure json import stays used if sampleIndexV2JSON changes.
	_ = json.Valid
}

func TestRemoteClientRejectsWrongChannelAndIsolatesChannelCache(t *testing.T) {
	pub, priv, err := ed25519.GenerateKey(rand.Reader)
	if err != nil {
		t.Fatal(err)
	}
	stableRaw, _ := sampleIndexV2JSON(t)
	stableSig, err := SignIndexV2(stableRaw, priv)
	if err != nil {
		t.Fatal(err)
	}
	nightlyRaw := bytes.Replace(stableRaw, []byte(`"channel": "stable"`), []byte(`"channel": "nightly"`), 1)
	nightlySig, err := SignIndexV2(nightlyRaw, priv)
	if err != nil {
		t.Fatal(err)
	}

	var serveNightly atomic.Bool
	var offline atomic.Bool
	srv := httptest.NewTLSServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if offline.Load() {
			w.WriteHeader(http.StatusServiceUnavailable)
			return
		}
		raw, sig := stableRaw, stableSig
		if serveNightly.Load() {
			raw, sig = nightlyRaw, nightlySig
		}
		switch r.URL.Path {
		case "/index.json":
			_, _ = w.Write(raw)
		case "/index.json.sig":
			_, _ = w.Write([]byte(sig))
		}
	}))
	defer srv.Close()

	client := &RemoteClient{HTTPClient: srv.Client(), CacheDir: t.TempDir()}
	stableSrc := Source{ID: "official", BaseURL: srv.URL, Channel: "stable", PublicKey: pub}
	nightlySrc := Source{ID: "official", BaseURL: srv.URL, Channel: "nightly", PublicKey: pub}

	// Cache stable index cleanly.
	if idx, fromCache, err := client.FetchIndex(context.Background(), stableSrc); err != nil || fromCache || idx.Channel != "stable" {
		t.Fatalf("stable FetchIndex = %v, fromCache=%v", err, fromCache)
	}

	// Serving a signed nightly index at a stable source must fail (even though signature is valid),
	// and must not overwrite stable's cache.
	serveNightly.Store(true)
	if _, _, err := client.FetchIndex(context.Background(), stableSrc); err == nil {
		t.Fatal("expected channel mismatch error when server returns nightly for stable source")
	}

	// Switching source to nightly caches nightly separately; going offline never leaks stable's cache into nightly.
	offline.Store(true)
	if _, _, err := client.FetchIndex(context.Background(), nightlySrc); err == nil {
		t.Fatal("expected nightly offline fetch to miss rather than reusing stable cache")
	}
	if idx, fromCache, err := client.FetchIndex(context.Background(), stableSrc); err != nil || !fromCache || idx.Channel != "stable" {
		t.Fatalf("stable offline cache = %v, fromCache=%v", err, fromCache)
	}
}

func TestRemoteClientRejectsMismatchedFCoreMetadata(t *testing.T) {
	fcoreBytes, fcoreIns, fcoreArchiveSHA := buildRemoteTestFCore(t, "fes.pong", []byte("pong-rbf"))
	srv := httptest.NewTLSServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		_, _ = w.Write(fcoreBytes)
	}))
	defer srv.Close()

	client := &RemoteClient{HTTPClient: srv.Client()}
	src := Source{ID: "official", BaseURL: srv.URL}
	valid := CoreV2{
		CoreID:  "fes.pong",
		System:  "pong",
		Version: "1.0.0",
		Compatibility: CompatibilityV2{
			Platform:           "de10_nano",
			ProgrammingProfile: "fes-gp-v1",
			ABI:                ABIContract{ID: "fes.application", Major: 1, Minor: 0},
			RequiredInterfaces: []string{"fes.gamepad"},
		},
		Artifact: ArtifactV2{
			Kind:      ArtifactFCore,
			URL:       "blobs/pong.fcore",
			SHA256:    fcoreArchiveSHA,
			Size:      int64(len(fcoreBytes)),
			PackageID: fcoreIns.PackageID,
		},
	}
	if _, _, err := client.FetchAndWrapCore(context.Background(), src, valid, t.TempDir(), nil); err != nil {
		t.Fatalf("expected valid metadata to pass, got %v", err)
	}

	cases := []struct {
		name   string
		mutate func(*CoreV2)
	}{
		{"platform", func(c *CoreV2) { c.Compatibility.Platform = "de25_nano" }},
		{"profile", func(c *CoreV2) { c.Compatibility.ProgrammingProfile = "other-profile" }},
		{"abi", func(c *CoreV2) { c.Compatibility.ABI.Minor = 1 }},
		{"version", func(c *CoreV2) { c.Version = "9.9.9" }},
		{"system", func(c *CoreV2) { c.System = "sms" }},
		{"interfaces", func(c *CoreV2) { c.Compatibility.RequiredInterfaces = []string{"fes.gamepad", "fes.extra"} }},
	}
	for _, tc := range cases {
		t.Run(tc.name, func(t *testing.T) {
			entry := valid
			tc.mutate(&entry)
			if _, _, err := client.FetchAndWrapCore(context.Background(), src, entry, t.TempDir(), nil); err == nil {
				t.Fatalf("expected metadata mismatch error for %s", tc.name)
			}
		})
	}
}
