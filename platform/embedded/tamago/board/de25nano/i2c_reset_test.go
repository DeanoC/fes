// SPDX-License-Identifier: GPL-3.0-or-later

package de25nano

import (
	"testing"

	"github.com/DeanoC/fes/platform/embedded/tamago/i2c"
)

func TestReleaseI2CResetSelectsOnlyRequestedController(t *testing.T) {
	const initial = uint32(0xffffffff)
	expectedBases := []uint64{
		i2c.Agilex5I2C0Base,
		i2c.Agilex5I2C1Base,
		i2c.Agilex5I2C2Base,
		i2c.Agilex5I2C3Base,
		i2c.Agilex5I2C4Base,
	}

	for index := range agilex5I2CCount {
		base, irq, mask, ok := i2cControllerSpec(index)
		if !ok || base != expectedBases[index] || irq != 135+uint32(index) || mask != uint32(1)<<(8+index) {
			t.Fatalf("i2cControllerSpec(%d) = (%#x, %d, %#x, %v)", index, base, irq, mask, ok)
		}
		addr := agilex5RSTMGRBase + agilex5PER1MODRSTOffset
		var reads, writes int
		var writtenAddr uintptr
		var writtenValue uint32
		if !releaseI2CReset(index, func(got uintptr) uint32 {
			reads++
			if got != addr {
				t.Fatalf("read addr=%#x, want %#x", got, addr)
			}
			return initial
		}, func(got uintptr, value uint32) {
			writes++
			writtenAddr, writtenValue = got, value
		}) {
			t.Fatalf("releaseI2CReset(%d) returned false", index)
		}
		if reads != 1 || writes != 1 {
			t.Fatalf("reads=%d writes=%d, want 1 and 1", reads, writes)
		}
		if writtenAddr != addr || writtenValue != initial&^mask {
			t.Fatalf("write=(%#x, %#x), want (%#x, %#x)", writtenAddr, writtenValue, addr, initial&^mask)
		}
	}
}

func TestReleaseI2CResetRejectsInvalidInputsWithoutMMIO(t *testing.T) {
	for _, index := range []int{-1, 5, 99} {
		if _, _, _, ok := i2cControllerSpec(index); ok {
			t.Fatalf("i2cControllerSpec(%d) succeeded unexpectedly", index)
		}
		if releaseI2CReset(index, func(uintptr) uint32 {
			t.Fatal("unexpected MMIO read")
			return 0
		}, func(uintptr, uint32) {
			t.Fatal("unexpected MMIO write")
		}) {
			t.Fatalf("releaseI2CReset(%d) succeeded unexpectedly", index)
		}
	}
	if releaseI2CReset(0, nil, func(uintptr, uint32) {}) || releaseI2CReset(0, func(uintptr) uint32 { return 0 }, nil) {
		t.Fatal("nil MMIO callbacks accepted")
	}
}
