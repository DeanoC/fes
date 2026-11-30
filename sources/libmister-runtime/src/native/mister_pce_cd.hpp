// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "native/linux/spi.hpp"

namespace mister {
namespace native {

constexpr std::size_t kPceCdBiosBytes = 256u << 10;
constexpr std::size_t kPceCdSectorBytes = 2048;
constexpr std::size_t kPceCdDiscOffset = 8 + kPceCdBiosBytes;

bool HasPceCdHeader(const std::vector<std::uint8_t>&);
bool IsPceCdMedia(const std::vector<std::uint8_t>&);

class MisterPceCd {
public:
	MisterPceCd(Spi& spi, const std::vector<std::uint8_t>& media);
	Error Poll(std::uint64_t now, std::uint64_t deadline);

private:
	Error Command(const std::vector<std::uint16_t>&, std::uint64_t now, std::uint64_t deadline);
	Error SendStatus(std::uint16_t, std::uint64_t, bool request_data = false);
	Error SendData(const std::uint8_t*, std::size_t, std::uint64_t);
	Error ReportSense(std::uint8_t key, std::uint8_t code, std::uint64_t);
	void Reset();
	const std::uint32_t sectors_;
	std::vector<std::uint8_t> disc_;
	Spi& spi_;
	std::uint32_t lba_ = 0;
	unsigned remaining_ = 0;
	std::uint64_t next_sector_ = 0;
	bool ready_for_sector_ = false;
	bool status_due_ = false;
	std::uint8_t request_ = 0;
	std::uint8_t sense_key_ = 0;
	std::uint8_t sense_code_ = 0;
};

} // namespace native
} // namespace mister
