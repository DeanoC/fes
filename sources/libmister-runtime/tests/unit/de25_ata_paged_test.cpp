// Copyright 2026 FogCast contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "native/de25_ata_paged.hpp"
#include "native/generated/fes_de25_ata_paged.hpp"
#include "native/sha256.hpp"

#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <limits.h>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

using namespace mister;
using namespace mister::native;
using namespace mister::native::generated;

class FakeWindow final : public MenuWindowOperations {
public:
	std::vector<unsigned char> backing = std::vector<unsigned char>(FesDe25AtaPagedWindowBytes, 0xaa);
	std::uint64_t granted_offset = 0;
	std::uint64_t granted_bytes = 0;
	bool active_grant = false;
	bool mapped = false;
	bool revoked = false;
	bool closed = false;

	Error Grant(std::uint64_t offset, std::uint64_t bytes, int* fd) override
	{
		if (active_grant || offset != FesDe25AtaPagedWindowOffset || bytes != FesDe25AtaPagedWindowBytes)
			return {ErrorCode::invalid_request, "unexpected grant", "input"};
		granted_offset = offset;
		granted_bytes = bytes;
		active_grant = true;
		revoked = false;
		closed = false;
		*fd = 42;
		return {};
	}
	Error Map(int fd, std::size_t bytes, void** mapping) override
	{
		if (fd != 42 || bytes != backing.size()) return {ErrorCode::invalid_request, "unexpected map", "input"};
		mapped = true;
		*mapping = backing.data();
		return {};
	}
	void Unmap(void* mapping, std::size_t bytes) override
	{
		assert(mapping == backing.data() && bytes == backing.size());
		mapped = false;
	}
	Error Clean(int, std::uint64_t, std::uint32_t, std::uint32_t, std::uint32_t) override { return {}; }
	Error Revoke(int fd) override
	{
		assert(fd == 42);
		revoked = true;
		return {};
	}
	Error Duplicate(int, int*) override { return {ErrorCode::unsupported_interface, "no dup", "input"}; }
	void Close(int fd) override
	{
		assert(fd == 42);
		active_grant = false;
		closed = true;
	}
};

std::uint64_t SendRpc(FakeWindow& window, std::uint32_t op, std::uint32_t lba, std::uint32_t seq)
{
	auto* const req = reinterpret_cast<std::uint64_t*>(window.backing.data() + FesDe25AtaPagedRequestOffset);
	auto* const rsp = reinterpret_cast<std::uint64_t*>(window.backing.data() + FesDe25AtaPagedResponseOffset);
	const std::uint64_t word = (static_cast<std::uint64_t>(lba) << 36) |
		(static_cast<std::uint64_t>(op) << 32) | static_cast<std::uint64_t>(seq);
	__atomic_store_n(req, word, __ATOMIC_RELEASE);
	for (unsigned attempt = 0; attempt < 50000; ++attempt) {
		const std::uint64_t observed = __atomic_load_n(rsp, __ATOMIC_ACQUIRE);
		if (static_cast<std::uint32_t>(observed & 0xffffffffu) == seq)
			return observed;
		std::this_thread::sleep_for(std::chrono::microseconds(100));
	}
	assert(false && "paged ATA RPC timed out");
	return 0;
}

void MakeSparseImage(const std::string& path, std::uint32_t size,
	std::uint32_t high_lba, const unsigned char* high_sector)
{
	const int fd = open(path.c_str(), O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
	assert(fd >= 0);
	assert(ftruncate(fd, static_cast<off_t>(size)) == 0);
	unsigned char sector0[512];
	std::memset(sector0, 0x11, sizeof(sector0));
	sector0[510] = 0x55;
	sector0[511] = 0xaa;
	assert(pwrite(fd, sector0, sizeof(sector0), 0) == 512);
	assert(pwrite(fd, high_sector, 512, static_cast<off_t>(std::uint64_t(high_lba) * 512u)) == 512);
	close(fd);
}

void RemoveDirectory(const std::string& path)
{
	const std::string cmd = "rm -rf -- \"" + path + "\"";
	(void)cmd;
}

} // namespace

int main()
{
	char tmpl[] = "/tmp/de25-ata-paged-test-XXXXXX";
	char* dir = mkdtemp(tmpl);
	assert(dir != nullptr);
	char resolved[PATH_MAX];
	assert(realpath(dir, resolved) != nullptr);
	const std::string root(resolved);
	const std::string img_path = root + "/disk2g.img";
	const std::string data_root = root + "/data";
	assert(mkdir(data_root.c_str(), 0700) == 0);

	// 2 GiB sparse base image (4,194,304 sectors).
	const std::uint32_t disk_size = FesDe25AtaPagedMaxBytes;
	const std::uint32_t last_lba = FesDe25AtaPagedMaxSectors - 1u;
	unsigned char last_sector_init[512];
	for (unsigned i = 0; i < 512; ++i) last_sector_init[i] = static_cast<unsigned char>((i * 7 + 3) & 0xff);
	MakeSparseImage(img_path, disk_size, last_lba, last_sector_init);

	assert(ValidAtaDiskSize(disk_size, FesDe25AtaPagedMaxBytes));
	assert(!ValidAtaDiskSize(disk_size, FesComputerAtaDiskMaxBytes));
	assert(ValidAtaDiskGeometry(disk_size, 4161, 16, 63, FesDe25AtaPagedMaxBytes, FesDe25AtaPagedTranslationLarge));
	assert(!ValidAtaDiskGeometry(disk_size, 4161, 16, 63, FesComputerAtaDiskMaxBytes, 0));
	assert(!ValidAtaDiskGeometry(2u << 20, 4, 16, 63, FesComputerAtaDiskMaxBytes, FesDe25AtaPagedTranslationLba));
	assert(ValidAtaDiskGeometry(2u << 20, 4, 16, 63, FesDe25AtaPagedMaxBytes, FesDe25AtaPagedTranslationLba));

	const MediaDataIdentity id{"fes.pc386", "dos-2g",
		"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef", 0};
	std::unique_ptr<AtaBaseImage> base;
	assert(AtaBaseImage::Open(img_path, disk_size, &base, FesDe25AtaPagedMaxBytes).ok());
	std::unique_ptr<AtaDeltaFile> delta_file;
	assert(AtaDeltaFile::Open(data_root, id, disk_size, &delta_file, FesDe25AtaPagedMaxBytes).ok());
	AtaDiskDelta initial;
	assert(delta_file->Read(&initial).ok());

	FakeWindow window;
	De25PagedAtaServer server;
	assert(server.Start(window, std::move(base), delta_file.get(), initial, disk_size).ok());

	// Magic + version published at +0x10.
	const std::uint64_t magic = __atomic_load_n(
		reinterpret_cast<const std::uint64_t*>(window.backing.data() + FesDe25AtaPagedMagicOffset),
		__ATOMIC_ACQUIRE);
	assert(magic == ((static_cast<std::uint64_t>(FesDe25AtaPagedMagic) << 32) | FesDe25AtaPagedVersion));

	// Read sector 0 and last sector of 2 GiB disk.
	std::uint64_t rsp = SendRpc(window, FesDe25AtaPagedOpRead, 0, 1);
	assert((rsp >> 32) == FesDe25AtaPagedStatusOk);
	assert(window.backing[FesDe25AtaPagedDataOffset + 510] == 0x55);
	assert(window.backing[FesDe25AtaPagedDataOffset + 511] == 0xaa);

	rsp = SendRpc(window, FesDe25AtaPagedOpRead, last_lba, 2);
	assert((rsp >> 32) == FesDe25AtaPagedStatusOk);
	assert(std::memcmp(window.backing.data() + FesDe25AtaPagedDataOffset, last_sector_init, 512) == 0);

	// Out-of-range LBA returns OUT_OF_RANGE without hanging or latching an I/O error.
	rsp = SendRpc(window, FesDe25AtaPagedOpRead, FesDe25AtaPagedMaxSectors, 3);
	assert((rsp >> 32) == FesDe25AtaPagedStatusOutOfRange);
	assert(server.CheckError().ok());

	// Write a modified sector at last_lba (chunk 32767) and verify immediate readback.
	unsigned char updated[512];
	for (unsigned i = 0; i < 512; ++i) updated[i] = static_cast<unsigned char>(0xa5 ^ i);
	std::memcpy(window.backing.data() + FesDe25AtaPagedDataOffset, updated, 512);
	rsp = SendRpc(window, FesDe25AtaPagedOpWrite, last_lba, 4);
	assert((rsp >> 32) == FesDe25AtaPagedStatusOk);

	std::memset(window.backing.data() + FesDe25AtaPagedDataOffset, 0, 512);
	rsp = SendRpc(window, FesDe25AtaPagedOpRead, last_lba, 5);
	assert((rsp >> 32) == FesDe25AtaPagedStatusOk);
	assert(std::memcmp(window.backing.data() + FesDe25AtaPagedDataOffset, updated, 512) == 0);

	// Flush dirty chunks and publish delta manifest.
	std::vector<AtaDeltaChunk> changed;
	assert(server.FlushDirty(&changed).ok());
	assert(changed.size() == 1 && changed[0].index == FesDe25AtaPagedMaxChunks - 1u);
	AtaDiskDelta published;
	assert(delta_file->Publish(MergeAtaDelta(initial, changed), initial.revision, &published).ok());
	server.CommitPublished(published);

	assert(server.Stop().ok());
	assert(!window.mapped && window.revoked && window.closed && !window.active_grant);

	// Restart server from the persisted 2 GiB delta and confirm high LBA persisted!
	std::unique_ptr<AtaBaseImage> base2;
	assert(AtaBaseImage::Open(img_path, disk_size, &base2, FesDe25AtaPagedMaxBytes).ok());
	AtaDiskDelta reloaded;
	assert(delta_file->Read(&reloaded).ok());
	assert(reloaded.chunks.size() == 1 && reloaded.chunks[0].index == FesDe25AtaPagedMaxChunks - 1u);

	De25PagedAtaServer server2;
	assert(server2.Start(window, std::move(base2), delta_file.get(), reloaded, disk_size).ok());
	rsp = SendRpc(window, FesDe25AtaPagedOpRead, last_lba, 1);
	assert((rsp >> 32) == FesDe25AtaPagedStatusOk);
	assert(std::memcmp(window.backing.data() + FesDe25AtaPagedDataOffset, updated, 512) == 0);
	assert(server2.Stop().ok());

	(void)unlink(img_path.c_str());
	RemoveDirectory(root);
	std::puts("de25_ata_paged_test: passed");
	return 0;
}
