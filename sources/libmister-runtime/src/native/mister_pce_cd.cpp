// SPDX-License-Identifier: GPL-3.0-or-later
#include "native/mister_pce_cd.hpp"
#include "native/diagnostic.hpp"

#include <algorithm>
#include <array>

namespace mister {
namespace native {
namespace {

constexpr std::array<std::uint8_t, 8> kHeader{{'F', 'E', 'S', 'P', 'C', 'D', '1', 0}};
constexpr std::uint16_t kCdReadRequest = 0x34;
constexpr std::uint16_t kCdSendStatus = 0x35;
constexpr std::uint16_t kCdDataIndex = 2;
constexpr std::uint16_t kCheckCondition = 1;
constexpr std::uint64_t kReadTickMs = 16;

std::uint8_t Bcd(unsigned value)
{
	return ((value / 10) << 4) | (value % 10);
}

void SetMsf(unsigned lba, std::uint8_t* out)
{
	out[0] = Bcd(lba / (60 * 75));
	out[1] = Bcd((lba / 75) % 60);
	out[2] = Bcd(lba % 75);
}

}

bool HasPceCdHeader(const std::vector<std::uint8_t>& media)
{
	return media.size() >= kHeader.size() &&
		std::equal(kHeader.begin(), kHeader.end(), media.begin());
}

bool IsPceCdMedia(const std::vector<std::uint8_t>& media)
{
	return HasPceCdHeader(media) && media.size() > kPceCdDiscOffset &&
		(media.size() - kPceCdDiscOffset) % kPceCdSectorBytes == 0;
}

MisterPceCd::MisterPceCd(Spi& spi, const std::vector<std::uint8_t>& media)
	: sectors_((media.size() - kPceCdDiscOffset) / kPceCdSectorBytes),
	  disc_(media.begin() + kPceCdDiscOffset, media.end()), spi_(spi)
{
}

void MisterPceCd::Reset()
{
	lba_ = remaining_ = sense_key_ = sense_code_ = 0;
	next_sector_ = 0;
	ready_for_sector_ = status_due_ = false;
}

Error MisterPceCd::SendStatus(std::uint16_t value, std::uint64_t deadline, bool request_data)
{
	// The envelope uses a Japanese System Card. Bit 1 would select US.
	return spi_.Exchange(kUserIoTarget, {kCdSendStatus, value, std::uint16_t(request_data)},
		nullptr, deadline);
}

Error MisterPceCd::ReportSense(std::uint8_t key, std::uint8_t code, std::uint64_t deadline)
{
	remaining_ = 0;
	status_due_ = ready_for_sector_ = false;
	sense_key_ = key;
	sense_code_ = code;
	return SendStatus(kCheckCondition, deadline);
}

Error MisterPceCd::SendData(const std::uint8_t* bytes, std::size_t length, std::uint64_t deadline)
{
	// The first word contains the byte count and the RTL's data-mode flag.
	std::vector<std::uint16_t> words{0x54, std::uint16_t(length | 0x8000)};
	words.reserve(2 + (length + 1) / 2);
	for (std::size_t offset = 0; offset < length; offset += 2) {
		std::uint16_t word = bytes[offset];
		if (offset + 1 < length) word |= std::uint16_t(bytes[offset + 1]) << 8;
		words.push_back(word);
	}
	Error error = spi_.Exchange(kFileIoTarget, {0x55, kCdDataIndex}, nullptr, deadline);
	if (error.ok()) error = spi_.Exchange(kFileIoTarget, {0x53, 0xff}, nullptr, deadline);
	if (!error.ok()) return error;
	error = length >= kPceCdSectorBytes ? spi_.WriteFileBurst(words, deadline) :
		spi_.Exchange(kFileIoTarget, words, nullptr, deadline);
	const Error ended = spi_.Exchange(kFileIoTarget, {0x53, 0}, nullptr, deadline);
	return error.ok() ? ended : error;
}

Error MisterPceCd::Command(const std::vector<std::uint16_t>& words, std::uint64_t now, std::uint64_t deadline)
{
	const std::uint8_t op = words[1] & 0xff;
	const std::uint8_t arg = words[1] >> 8;
	const std::uint8_t track = words[2] & 0xff;
	EmitDiagnostic(kDiagnosticLayerFpga, "mister_pce.cd.command", "info",
		{DiagnosticInt("opcode", op), DiagnosticInt("argument", arg),
		 DiagnosticInt("sector_low", words[2]), DiagnosticInt("count", words[3] & 0xff)});
	std::array<std::uint8_t, 18> response{};
	std::size_t length = 0;
	switch (op) {
	case 0x00: // TEST UNIT READY
		break;
	case 0x03: // REQUEST SENSE
		response[0] = 0x70;
		response[2] = sense_key_;
		response[7] = 0x0a;
		response[12] = sense_code_;
		sense_key_ = sense_code_ = 0;
		length = response.size();
		break;
	case 0x08: { // READ(6)
		const std::uint32_t address = (std::uint32_t(arg & 0x1f) << 16) | (track << 8) | (words[2] >> 8);
		const unsigned count = (words[3] & 0xff) ? (words[3] & 0xff) : 256;
		if (address >= sectors_ || count > sectors_ - address)
			return ReportSense(5, 0x21, deadline);
		lba_ = address;
		remaining_ = count;
		// The stock host first services a read on its next disc tick.
		next_sector_ = now + kReadTickMs;
		ready_for_sector_ = true;
		status_due_ = false;
		return {};
	}
	case 0x15: // MODE SELECT(6)
		return SendStatus(0, deadline, (words[3] & 0xff) != 0);
	case 0xdd: // READ SUBCHANNEL Q
		response[0] = 3; // Idle.
		response[2] = 1;
		response[3] = 1;
		SetMsf(lba_, response.data() + 4);
		SetMsf(lba_ + 150, response.data() + 7);
		length = 10;
		break;
	case 0xde: // READ DIRECTORY INFORMATION
		switch (arg) {
		case 0:
			response[0] = response[1] = 1;
			break;
		case 1:
			SetMsf(sectors_ + 150, response.data());
			break;
		case 2:
			if (track != 1) return ReportSense(5, 0x22, deadline);
			SetMsf(150, response.data());
			response[3] = 4; // Mode 1 data track.
			break;
		default:
			return ReportSense(5, 0x22, deadline);
		}
		length = 4;
		break;
	default:
		return ReportSense(5, 0x20, deadline);
	}
	if (length) {
		Error error = SendData(response.data(), length, deadline);
		if (!error.ok()) return error;
	}
	return SendStatus(0, deadline);
}

Error MisterPceCd::Poll(std::uint64_t now, std::uint64_t deadline)
{
	std::vector<std::uint16_t> response;
	Error error = spi_.Exchange(kUserIoTarget, {kCdReadRequest, 0, 0, 0, 0, 0, 0, 0},
		&response, deadline);
	if (!error.ok()) return error;
	if (response.size() != 8) return {ErrorCode::io_failed, "incomplete PC Engine CD request"};
	const std::uint8_t request = response[0] & 0xff;
	if (request != request_) {
		request_ = request;
		switch (response[7] & 0xff) {
		case 0:
			error = Command(response, now, deadline);
			break;
		case 1:
			error = SendStatus(0, deadline);
			break;
		case 2:
			ready_for_sector_ = true;
			break;
		default:
			Reset();
			break;
		}
	}
	if (!error.ok() || now < next_sector_) return error;
	if (status_due_) {
		// CD_SET takes priority over an unread FIFO in the stock SCSI
		// state machine. Return completion after the guest drains the
		// final sector and the FPGA reports the same event as between
		// sectors.
		if (!ready_for_sector_) return {};
		status_due_ = ready_for_sector_ = false;
		EmitDiagnostic(kDiagnosticLayerFpga, "mister_pce.cd.read_complete", "info",
			{DiagnosticInt("next_lba", lba_)});
		return SendStatus(0, deadline);
	}
	if (!remaining_ || !ready_for_sector_) return {};
	// The stock core's SCSI FIFO holds 4096 bytes. Keep the two boot
	// sectors in one data phase, with no host scheduling gap between them.
	const unsigned sectors = std::min(remaining_, 2u);
	error = SendData(disc_.data() + std::size_t(lba_) * kPceCdSectorBytes,
		sectors * kPceCdSectorBytes, deadline);
	if (!error.ok()) return error;
	EmitDiagnostic(kDiagnosticLayerFpga, "mister_pce.cd.read_data", "info",
		{DiagnosticInt("lba", lba_), DiagnosticInt("sectors", sectors)});
	lba_ += sectors;
	remaining_ -= sectors;
	ready_for_sector_ = false;
	status_due_ = remaining_ == 0;
	next_sector_ = now + kReadTickMs;
	return {};
}

} // namespace native
} // namespace mister
