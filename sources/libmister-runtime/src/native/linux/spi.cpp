// Copyright 2026 FogCast contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "native/linux/spi.hpp"

namespace mister {
namespace native {
namespace {

Error Deadline()
{
	return {ErrorCode::io_failed, "deadline exceeded"};
}

} // namespace

LinuxSpi::LinuxSpi(Mmio& mmio, Clock& clock) : mmio_(mmio), clock_(clock) {}

Error LinuxSpi::SynchronizeCore(std::uint64_t deadline)
{
	if (clock_.NowMs() >= deadline) return Deadline();
	std::uint32_t original = 0;
	Error error = mmio_.Read32(kSpiGpoAddress, &original);
	if (!error.ok()) return error;
	if (clock_.NowMs() >= deadline) return Deadline();
	const std::uint32_t strobe_low = original & ~kSpiCoreIdStrobeMask;
	error = mmio_.Write32(kSpiGpoAddress, strobe_low);
	if (!error.ok()) return error;
	if (clock_.NowMs() >= deadline) return Deadline();
	std::uint32_t magic = 0;
	error = mmio_.Read32(kSpiGpiAddress, &magic);
	if (!error.ok()) return error;
	if (clock_.NowMs() >= deadline) return Deadline();
	if (magic != 0x5ca623a4u)
		return {ErrorCode::core_mismatch, "expected MiSTer single-SDRAM core signature"};
	return mmio_.Write32(kSpiGpoAddress,
		strobe_low | kSpiCoreIdStrobeMask);
}

Error LinuxSpi::Exchange(std::uint8_t target,
	const std::vector<std::uint16_t>& request,
	std::vector<std::uint16_t>* output, std::uint64_t deadline)
{
	return ExchangeWords(target, request, output, deadline, false);
}

Error LinuxSpi::WriteFileBurst(const std::vector<std::uint16_t>& request, std::uint64_t deadline)
{
	return ExchangeWords(kFileIoTarget, request, nullptr, deadline, true);
}

Error LinuxSpi::ExchangeWords(std::uint8_t target,
	const std::vector<std::uint16_t>& request, std::vector<std::uint16_t>* output,
	std::uint64_t deadline, bool burst)
{
	if (request.empty()) return {ErrorCode::io_failed, "empty SPI request"};
	std::uint32_t select = 0;
	if (target == kFileIoTarget) select = kSpiFileSelectMask;
	else if (target == kUserIoTarget) select = kSpiUserSelectMask;
	else return {ErrorCode::unsupported_protocol, "unknown SPI target"};
	if (clock_.NowMs() >= deadline) return Deadline();
	std::uint32_t original = 0;
	Error error = mmio_.Read32(kSpiGpoAddress, &original);
	if (!error.ok()) return error;
	const std::uint32_t owned = kSpiStrobeMask | kSpiFileSelectMask |
		kSpiUserSelectMask;
	const std::uint32_t data_mask = 0x0000ffffu;
	const std::uint32_t selected = (original & ~(owned | data_mask)) | select;
	error = mmio_.Write32(kSpiGpoAddress, selected);
	if (!error.ok()) return error;
	std::vector<std::uint16_t> response;
	if (output) response.reserve(request.size());
	auto await_ack = [&](bool high, std::uint32_t* observed) -> Error {
		// In the burst path the first read often has the new ACK already.
		// Every retry still checks the clock, so a held ACK has its
		// original deadline.
		if (!burst && clock_.NowMs() >= deadline) return Deadline();
		for (;;) {
			Error read = mmio_.Read32(kSpiGpiAddress, observed);
			if (!read.ok() || bool(*observed & kSpiStrobeMask) == high) return read;
			if (clock_.NowMs() >= deadline) return Deadline();
		}
	};
	std::size_t index = 0;
	for (std::uint16_t word : request) {
		// Limit deadline-check amortization to 16 consecutive words.
		if ((!burst || (index & 15u) == 0) && clock_.NowMs() >= deadline) {
			error = Deadline();
			break;
		}
		++index;
		const std::uint32_t low = selected | word;
		error = mmio_.Write32(kSpiGpoAddress, low);
		if (!error.ok()) break;
		error = mmio_.Write32(kSpiGpoAddress, low | kSpiStrobeMask);
		if (!error.ok()) break;
		std::uint32_t observed = 0;
		error = await_ack(true, &observed);
		if (!error.ok()) break;
		if (output) response.push_back(static_cast<std::uint16_t>(observed));
		error = mmio_.Write32(kSpiGpoAddress, low);
		if (!error.ok()) break;
		error = await_ack(false, &observed);
		if (!error.ok()) break;
	}
	if (burst && error.ok() && clock_.NowMs() >= deadline) error = Deadline();
	const Error deselect = mmio_.Write32(kSpiGpoAddress, original & ~owned);
	if (error.ok() && !deselect.ok()) error = deselect;
	if (!error.ok()) return error;
	if (output != nullptr) *output = std::move(response);
	return {};
}

} // namespace native
} // namespace mister
