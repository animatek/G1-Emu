// g1banksavetest: SharedBanks::sync when the file is in use or cannot be written. No ROM needed.
//
// The standalone saves from the loop that keeps the audio going, so it must not wait there for a
// plugin that holds the file while it replays its Stores. And a save that failed must be possible
// again, with nothing changed in the flash since.

#include "engine.h"
#include "filelock.h"
#include "sharedbanks.h"

#include <cstdio>
#include <filesystem>
#include <memory>
#include <random>
#include <string>
#include <vector>

int main()
{
	using Sync = g1app::SharedBanks::Sync;
	int failures = 0;
	const auto check = [&](const bool _ok, const char* _what)
	{
		std::printf("%s %s\n", _ok ? "ok  " : "FAIL", _what);
		failures += _ok ? 0 : 1;
	};

	const auto dir = std::filesystem::temp_directory_path() / ("g1banksavetest-" + std::to_string(std::random_device{}()));
	std::filesystem::create_directories(dir);
	const auto path = (dir / "flash.bin").string();
	std::vector<uint8_t> flash(g1::Flash::Size, 0xff);
	std::string note;
	g1app::SharedBanks banks;
	banks.setPath(path);
	check(banks.sync(flash, true, note) == Sync::Written, "the first save makes the file");

	flash.back() = 1;
	{
		auto other = std::make_unique<g1app::FileLock>(path + ".lock");
		check(other->locked(), "another G1 has the file");
		check(banks.sync(flash, true, note, false) == Sync::Busy, "a save that may not wait says it is busy");
	}
	check(banks.sync(flash, true, note, false) == Sync::Written, "and goes in once the file is free");

	flash.back() = 2;
	std::filesystem::create_directory(path + ".tmp");	// in the way of the new file
	check(banks.sync(flash, true, note) == Sync::Failed && !note.empty(), "a save that cannot be written fails and says so");
	std::filesystem::remove(path + ".tmp");
	check(banks.sync(flash, true, note) == Sync::Written, "the same flash can be saved again");

	std::error_code ec;
	std::filesystem::remove_all(dir, ec);
	return failures ? 1 : 0;
}
