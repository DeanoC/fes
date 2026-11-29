// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "native/core_driver.hpp"
#include "native/linux/spi.hpp"
#include <mutex>

namespace mister {
namespace native {

// The upstream shell serializes file and user I/O on the same HPS pins.
enum class MisterCartridge { megadrive, master_system, gameboy };

class MisterCartridgeDriver final : public CoreDriver {
public:
	explicit MisterCartridgeDriver(Spi& spi, MisterCartridge cartridge) : spi_(spi), cartridge_(cartridge) {}
	void BeginSession() override;
	CoreDriverResult Identify(const CoreDriverContext&, std::uint64_t) override;
	CoreDriverResult Quiesce(const CoreDriverContext&, std::uint64_t) override;
	CoreDriverResult NeutralizeButtons(const CoreDriverContext&, std::uint64_t) override;
	CoreDriverResult SetButtons(const CoreDriverContext&, std::uint16_t, std::uint64_t) override;
	CoreDriverResult Start(const CoreDriverContext&, std::uint64_t) override;
	Error LoadMedia(const std::vector<std::uint8_t>&, std::uint64_t) override;
	// Each image is the fixed-width virtual SD disk exported by this core.
	static constexpr std::size_t BackupBytes = 128 * 512;
	Error LoadCartridge(const std::vector<std::uint8_t>&, std::vector<std::uint8_t>* backup,
		std::uint64_t deadline);
	Error ReadBackup(std::vector<std::uint8_t>*, std::uint64_t deadline);
private:
	Error TransferBackup(bool load, std::vector<std::uint8_t>&, std::uint64_t deadline);
	Spi& spi_;
	const MisterCartridge cartridge_;
	std::mutex mutex_;
	bool identified_ = false;
	bool transfer_failed_ = false;
	bool cartridge_loaded_ = false;
	const char* CoreName() const;
	Error Status(bool reset, std::uint64_t deadline);
};

} // namespace native
} // namespace mister
