// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "native/core_driver.hpp"
#include "native/linux/spi.hpp"
#include <mutex>

namespace mister {
namespace native {

// The upstream shell serializes file and user I/O on the same HPS pins.
class MegaDriveDriver final : public CoreDriver {
public:
	explicit MegaDriveDriver(Spi& spi) : spi_(spi) {}
	void BeginSession() override;
	CoreDriverResult Identify(const CoreDriverContext&, std::uint64_t) override;
	CoreDriverResult Quiesce(const CoreDriverContext&, std::uint64_t) override;
	CoreDriverResult NeutralizeButtons(const CoreDriverContext&, std::uint64_t) override;
	CoreDriverResult SetButtons(const CoreDriverContext&, std::uint16_t, std::uint64_t) override;
	CoreDriverResult Start(const CoreDriverContext&, std::uint64_t) override;
	Error LoadMedia(const std::vector<std::uint8_t>&, std::uint64_t) override;
private:
	Spi& spi_;
	std::mutex mutex_;
	bool identified_ = false;
	bool transfer_failed_ = false;
	bool cartridge_loaded_ = false;
	Error Status(bool reset, std::uint64_t deadline);
};

} // namespace native
} // namespace mister
