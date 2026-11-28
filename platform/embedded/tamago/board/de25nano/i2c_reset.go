// SPDX-License-Identifier: GPL-3.0-or-later

package de25nano

import "github.com/DeanoC/fes/platform/embedded/tamago/i2c"

const (
	// I2C0_RESET..I2C4_RESET are reset IDs 72..76 -> PER1MODRST bits 8..12.
	agilex5I2C0ResetBit uint   = 8
	agilex5I2CCount     int    = 5
	agilex5I2C0IRQ      uint32 = 135 // SPI 103
)

func i2cControllerSpec(index int) (base uint64, irq uint32, resetMask uint32, ok bool) {
	if index < 0 || index >= agilex5I2CCount {
		return 0, 0, 0, false
	}
	return i2c.Agilex5I2C0Base + uint64(index)*0x100, agilex5I2C0IRQ + uint32(index), uint32(1) << (agilex5I2C0ResetBit + uint(index)), true
}

// releaseI2CReset deasserts only the selected I2C controller reset bit in the
// Agilex 5 PER1MODRST register while preserving all other peripheral resets.
func releaseI2CReset(index int, read32 func(uintptr) uint32, write32 func(uintptr, uint32)) bool {
	_, _, mask, ok := i2cControllerSpec(index)
	if !ok || read32 == nil || write32 == nil {
		return false
	}
	addr := agilex5RSTMGRBase + agilex5PER1MODRSTOffset
	write32(addr, read32(addr)&^mask)
	return true
}
