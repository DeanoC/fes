//go:build !linux || android

package catalog

import "context"

func openPceCHD(context.Context, string, string, string) (*PceCDImage, error) {
	return nil, ErrPceCHDUnavailable
}
