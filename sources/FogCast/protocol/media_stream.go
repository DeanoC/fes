package protocol

import "github.com/DeanoC/FogCast/protocol/internal/generated"

const MaxDeclaredMediaStreamBytes int64 = int64(generated.FesSimpleComputerMediaStreamGuaranteedMaxBytes)

func MediaStreamInterface() RuntimeContract {
	return RuntimeContract{ID: generated.FesSimpleComputerInterfaceMediaBlobStreamID, Major: generated.FesSimpleComputerInterfaceMediaBlobStreamMajor, Minor: generated.FesSimpleComputerInterfaceMediaBlobStreamMinor}
}

const MaxMediaStreamBytes int64 = int64(generated.FesSimpleComputerMediaStreamMaxBytes)

const maxLargeCartridgeStreamBytes int64 = 4 << 20

type MediaStreamCapability struct {
	Interface  RuntimeContract `json:"interface"`
	MinBytes   uint32          `json:"min_bytes"`
	MaxBytes   uint32          `json:"max_bytes"`
	ChunkBytes uint32          `json:"chunk_bytes"`
}

func (c *MediaStreamCapability) Valid() bool {
	return c != nil && c.Interface == MediaStreamInterface() &&
		c.MinBytes == generated.FesSimpleComputerMediaStreamMinBytes &&
		c.MaxBytes >= generated.FesSimpleComputerMediaStreamGuaranteedMaxBytes && c.MaxBytes <= generated.FesSimpleComputerMediaStreamMaxBytes &&
		c.ChunkBytes == generated.FesSimpleComputerMediaStreamChunkMaxBytes
}

func (b DevelopmentMediaBinding) AcceptsSize(s Status, size int64) bool {
	if !b.Matches(s) || size < 1 {
		return false
	}
	if !b.Stream {
		return size <= MaxDevelopmentMediaBytes
	}
	c := s.CorePackage.MediaStream
	maxBytes := int64(c.MaxBytes)
	if declaredMax := mediaStreamProfileMaximum(s.CorePackage.ProgrammingProfile); maxBytes > declaredMax {
		maxBytes = declaredMax
	}
	return size >= int64(c.MinBytes) && size <= maxBytes
}

func MediaStreamCapable(p *CorePackageStatus) bool {
	if !DevelopmentMediaCapable(p) || !p.MediaStream.Valid() {
		return false
	}
	for _, i := range p.ActiveInterfaces {
		if (RuntimeContract{ID: i.ID, Major: i.Major, Minor: i.Minor}) == MediaStreamInterface() {
			return true
		}
	}
	return false
}

func mediaStreamProfileMaximum(profile string) int64 {
	if profile == "mister-megadrive-v1" || profile == "mister-snes-v1" {
		return maxLargeCartridgeStreamBytes
	}
	if profile == "mister-gameboy-v1" {
		return 64 << 10
	}
	if profile == "mister-pce-v1" {
		return 1 << 20
	}
	if profile == "mister-nes-v1" {
		return 16 + 40*1024
	}
	if profile == "mister-sms-v1" {
		return 512 << 10
	}
	return MaxDeclaredMediaStreamBytes
}
