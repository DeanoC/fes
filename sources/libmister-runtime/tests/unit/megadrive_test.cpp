// SPDX-License-Identifier: GPL-3.0-or-later
#include "native/megadrive.hpp"
#include <cassert>
#include <cstdio>

using namespace mister;
using namespace mister::native;
namespace {
class Wire final : public Spi {
public:
	bool match = true, fail_data = false;
	std::vector<std::vector<std::uint16_t>> requests;
	std::vector<std::uint16_t> ram = std::vector<std::uint16_t>(32768);
	unsigned sector = 0, direction = 1;
	Error SynchronizeCore(std::uint64_t) override { return {}; }
	Error Exchange(std::uint8_t target, const std::vector<std::uint16_t>& words,
		std::vector<std::uint16_t>* response, std::uint64_t) override
	{
		requests.push_back(words);
		assert(target == (words[0] >= 0x53 && words[0] <= 0x55 ? kFileIoTarget : kUserIoTarget));
		if (response && words[0] != 0x14) {
			response->assign(words.size(), 0);
		} else if (response) {
			const std::string name = match ? "MegaDrive;" : "OtherCore;";
			response->assign(1, 0);
			response->insert(response->end(), name.begin(), name.end());
		}
		if (words[0] == 0x1e && words.size() > 2 && words[2] == 2) {
			direction = 2;
			sector = 0;
		}
		if (words[0] == 0x16) {
			assert(response && sector < 128);
			*response = {std::uint16_t(0x8000 | direction), 0, std::uint16_t(sector), 0};
		}
		if (words[0] == 0x17 || words[0] == 0x18) {
			assert(words.size() == 257 && sector < 128);
			auto data = ram.begin() + 256 * sector++;
			if (words[0] == 0x17) std::copy(words.begin()+1, words.end(), data);
			else std::copy(data, data+256, response->begin()+1);
		}
		if (fail_data && words.front() == 0x54) return {ErrorCode::io_failed, "timeout"};
		return {};
	}
};
}

int main()
{
	Wire wire;
	MegaDriveDriver driver(wire);
	CoreDriverContext context;
	wire.match = false;
	assert(!driver.Identify(context, 100).error.ok());
	assert(!driver.SetButtons(context, 1, 100).error.ok());
	assert(wire.requests.size() == 1);
	wire.match = true;
	driver.BeginSession();
	assert(driver.Identify(context, 100).error.ok());
	assert(wire.requests[wire.requests.size() - 3].front() == 0x20);
	assert((wire.requests[wire.requests.size() - 2] == std::vector<std::uint16_t>{1, 0}));
	assert((wire.requests.back() == std::vector<std::uint16_t>{0x26, 0}));
	assert(driver.Start(context, 100).error.ok());
	wire.fail_data = true;
	assert(!driver.LoadMedia({0, 1}, 100).ok());
	assert(wire.requests.back().front() == 0x54);
	assert(!driver.LoadMedia({2, 3}, 100).ok());
	assert(driver.Quiesce(context, 100).error.ok());
	assert(wire.requests.back()[1] == 1);
	driver.BeginSession();
	wire.fail_data = false;
	assert(driver.Identify(context, 100).error.ok());
	wire.requests.clear();
	assert(driver.LoadMedia({0x12, 0x34, 0xab}, 100).ok());
	assert(wire.requests.size() == 7);
	assert((wire.requests[0] == std::vector<std::uint16_t>{0x55, 1}));
	assert((wire.requests[2] == std::vector<std::uint16_t>{0x54, 0x3412, 0xab}));
	assert((wire.requests[3] == std::vector<std::uint16_t>{0x53, 0}));
	assert(wire.requests[4].front() == 0x23 && wire.requests[5].front() == 0x42);
	assert(wire.requests[6][0] == 0x1e && wire.requests[6][1] == 0);
	assert(driver.SetButtons(context, 1, 100).error.ok());
	assert((wire.requests.back() == std::vector<std::uint16_t>{2, 1}));
	assert(!driver.LoadMedia({1, 2}, 100).ok());
	driver.BeginSession();
	assert(driver.Identify(context, 100).error.ok());
	std::vector<std::uint8_t> image(MegaDriveDriver::BackupBytes);
	for (unsigned i = 0; i < image.size(); ++i) image[i] = (i >> 8) ^ i;
	assert(driver.LoadCartridge({0,1}, &image, 100).ok());
	assert(wire.sector == 128);
	wire.ram[19413] = 0x95ab;
	image[38826] = 0xab;
	image[38827] = 0x95;
	std::vector<std::uint8_t> saved;
	assert(driver.ReadBackup(&saved, 100).ok());
	assert(saved == image && wire.sector == 128);
	puts("Mega Drive identity, transfer, input and interrupted transfer passed");
}
