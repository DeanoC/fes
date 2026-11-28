// SPDX-License-Identifier: GPL-3.0-or-later
#include "native/megadrive.hpp"
#include "native/video_recipe.hpp"
#include "native/diagnostic.hpp"
#include <algorithm>

namespace mister {
namespace native {
namespace {
Error Unidentified()
{
	return {ErrorCode::core_mismatch, "Mega Drive identity has not been verified"};
}
// Capture the upstream video_calc counters at lifecycle boundaries.
void ObserveVideo(Spi& spi, const char* phase, std::uint64_t deadline)
{
	std::vector<std::uint16_t> request(19), timing, frame, guest;
	request.front() = 0x23;
	if (!spi.Exchange(kUserIoTarget, request, &timing, deadline).ok() ||
		timing.size() != request.size() ||
		!spi.Exchange(kUserIoTarget, {0x42}, &frame, deadline).ok() || frame.size() != 1)
		return;
	if (!spi.Exchange(kUserIoTarget, {0x60, 0}, &guest, deadline).ok() || guest.size() != 2) return;
	auto pair = [&](unsigned i) { return timing[i] | (std::uint32_t(timing[i+1]) << 16); };
	EmitDiagnostic(kDiagnosticLayerFpga, "megadrive.video", "info",
		{DiagnosticString("phase", phase), DiagnosticInt("frame_word", frame[0]),
		DiagnosticInt("width", pair(2)), DiagnosticInt("height", pair(4)),
		DiagnosticInt("line_ticks", pair(6)), DiagnosticInt("frame_ticks", pair(8)),
		DiagnosticInt("hdmi_ticks", pair(12)), DiagnosticInt("mdplus_status", guest[0]),
		DiagnosticInt("mdplus_volume", guest[1])});
}

}

void MegaDriveDriver::BeginSession()
{
	std::lock_guard<std::mutex> lock(mutex_);
	identified_ = cartridge_loaded_ = transfer_failed_ = false;
}

Error MegaDriveDriver::Status(bool reset, std::uint64_t deadline)
{
	return spi_.Exchange(kUserIoTarget, {0x1e, std::uint16_t(reset), 0, 0, 0, 0, 0, 0, 0},
		nullptr, deadline);
}

CoreDriverResult MegaDriveDriver::Identify(const CoreDriverContext&, std::uint64_t deadline)
{
	std::lock_guard<std::mutex> lock(mutex_);
	identified_ = cartridge_loaded_ = transfer_failed_ = false;
	Error error = spi_.SynchronizeCore(deadline);
	std::vector<std::uint16_t> request(11), response;
	request[0] = 0x14;
	if (error.ok()) error = spi_.Exchange(kUserIoTarget, request, &response, deadline);
	if (!error.ok()) return {error, true, {}};
	const std::string name = "MegaDrive;";
	if (response.size() != request.size() || !std::equal(name.begin(), name.end(),
		response.begin() + 1, [](char ch, std::uint16_t word) { return ch == (word & 255); }))
		return {{ErrorCode::core_mismatch, "unexpected MiSTer configuration string"}, true, {}};
	identified_ = true;
	error = Status(true, deadline);
	if (error.ok()) error = spi_.Exchange(kUserIoTarget, Menu720p60Recipe().timing_words, nullptr, deadline);
	// sys_top clears cfg_set during SET_VIDEOMODE. SET_CONFIG latches the
	// PLL settings and enables scaler output. Audio powers up attenuated.
	if (error.ok()) error = spi_.Exchange(kUserIoTarget, {0x01, 0}, nullptr, deadline);
	if (error.ok()) error = spi_.Exchange(kUserIoTarget, {0x26, 0}, nullptr, deadline);
	if (!error.ok()) identified_ = false;
	return {error, true, "MegaDrive", true};
}

CoreDriverResult MegaDriveDriver::Quiesce(const CoreDriverContext&, std::uint64_t deadline)
{
	std::lock_guard<std::mutex> lock(mutex_);
	if (cartridge_loaded_) ObserveVideo(spi_, "stop", deadline);
	cartridge_loaded_ = false;
	if (!identified_) return {Unidentified(), false, {}};
	return {Status(true, deadline), true, {}};
}

CoreDriverResult MegaDriveDriver::NeutralizeButtons(const CoreDriverContext& context, std::uint64_t deadline)
{
	return SetButtons(context, 0, deadline);
}

CoreDriverResult MegaDriveDriver::SetButtons(const CoreDriverContext&, std::uint16_t map, std::uint64_t deadline)
{
	std::lock_guard<std::mutex> lock(mutex_);
	if (!identified_) return {Unidentified(), false, {}};
	return {spi_.Exchange(kUserIoTarget, {2, map}, nullptr, deadline), true, {}};
}

CoreDriverResult MegaDriveDriver::Start(const CoreDriverContext&, std::uint64_t)
{
	// The ordinary package lifecycle delivers cartridge media after activation.
	// Keep reset asserted until every word and the file-end command succeed.
	std::lock_guard<std::mutex> lock(mutex_);
	return {identified_ ? Error{} : Unidentified(), false, {}};
}

Error MegaDriveDriver::LoadMedia(const std::vector<std::uint8_t>& bytes, std::uint64_t deadline)
{
	std::lock_guard<std::mutex> lock(mutex_);
	if (!identified_) return Unidentified();
	if (transfer_failed_) return {ErrorCode::io_failed, "cartridge transfer requires a new session"};
	if (cartridge_loaded_) return {ErrorCode::invalid_request, "cartridge already loaded"};
	if (bytes.empty() || bytes.size() > 16384)
		return {ErrorCode::invalid_request, "expected a 1 to 16384 byte trial cartridge"};
	Error error = spi_.Exchange(kFileIoTarget, {0x55, 1}, nullptr, deadline);
	if (error.ok()) error = spi_.Exchange(kFileIoTarget, {0x53, 0xff}, nullptr, deadline);
	for (std::size_t offset = 0; error.ok() && offset < bytes.size();) {
		std::vector<std::uint16_t> words{0x54};
		const auto end = std::min(bytes.size(), offset + 4096);
		words.reserve(1 + (end - offset) / 2);
		for (; offset < end; offset += 2)
			words.push_back(bytes[offset] | (offset + 1 < end ? std::uint16_t(bytes[offset + 1]) << 8 : 0));
		error = spi_.Exchange(kFileIoTarget, words, nullptr, deadline);
	}
	if (error.ok()) error = spi_.Exchange(kFileIoTarget, {0x53, 0}, nullptr, deadline);
	if (error.ok()) ObserveVideo(spi_, "before_release", deadline);
	if (error.ok()) error = Status(false, deadline);
	cartridge_loaded_ = error.ok();
	transfer_failed_ = !error.ok();
	return error;
}

} // namespace native
} // namespace mister
