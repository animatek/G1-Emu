// The OS reader: the Micro Modular's OS out of Clavia's updater, byte for byte what the extraction
// script gives, and the rejections. Needs the updater, which G1-Emu does not ship, so without it
// the test reports itself skipped.

#include "osimage.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace
{
	void check(const bool _ok, const char* _message)
	{
		if(!_ok)
		{
			std::fprintf(stderr, "FAIL: %s\n", _message);
			std::exit(1);
		}
	}

	// A bare image names no model: the rack's is told by its count of DSPs, 8 or 4, written to one byte.
	void bareImages()
	{
		const auto path = std::filesystem::temp_directory_path() / "g1-osimagetest-bare.bin";
		const auto reads = [&](const std::vector<uint8_t>& _bytes, std::string& _why)
		{
			std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(_bytes.data()), static_cast<std::streamsize>(_bytes.size()));
			g1app::OsImage os;
			return g1app::readMicroOs(path.string(), os, _why);
		};
		const auto put = [](std::vector<uint8_t>& _bytes, const size_t _at, const uint8_t _count, const uint8_t _address)
		{
			const uint8_t move[] = {0x13, 0xfc, 0x00, _count, 0x00, 0x1a, 0xb9, _address};
			std::copy(std::begin(move), std::end(move), _bytes.begin() + static_cast<std::ptrdiff_t>(_at));
		};
		std::vector<uint8_t> os(0x20000);
		std::string why;
		put(os, 0x50e4, 1, 0x3c);
		check(reads(os, why), "one DSP: a Micro's OS is taken");
		put(os, 0xbb12, 8, 0x3c);
		check(reads(os, why), "an 8 alone says nothing");
		put(os, 0xbb20, 4, 0x3e);
		check(reads(os, why), "nor an 8 and a 4 to two places");
		put(os, 0xbb20, 4, 0x3c);
		check(!reads(os, why) && why.find("not the Micro") != std::string::npos, "8 or 4 DSPs: the rack's OS is refused, and it says so");
		std::filesystem::remove(path);
	}

	// g1osimagetest file...: whether the Micro takes each one, and why not.
	int look(const int _count, char** _paths)
	{
		for(int i = 0; i < _count; ++i)
		{
			g1app::OsImage os;
			std::string why;
			const bool ok = g1app::readMicroOs(_paths[i], os, why);
			std::printf("%s: %s\n", _paths[i], ok ? "fits the Micro" : why.c_str());
		}
		return 0;
	}
}

int main(int _argc, char** _argv)
{
	if(_argc > 1)
		return look(_argc - 1, _argv + 1);
	bareImages();
	g1app::OsImage micro;
	std::string note;
	if(!g1app::findMicroOs("", micro, note))
	{
		std::printf("skipped: %s\n", note.c_str());
		return 77;
	}
	std::printf("%s\n", note.c_str());
	check(micro.bytes.size() >= 0x10000 && micro.bytes.size() <= 0x6ffe0 && (micro.bytes.size() & 3) == 0, "the OS has a plausible size");
	if(micro.fromUpdater)
	{
		check(micro.isMicro(), "the updater says Micro Modular");
		check(micro.major == 3, "OS 3.x");
	}

	// The same updater read through the explicit setting finds the same image.
	const auto path = note.substr(note.find(": ") + 2);
	g1app::OsImage again;
	std::string why;
	check(g1app::readOsFile(path, again, why), "readOsFile reads what findMicroOs found");
	check(again.bytes == micro.bytes, "the same bytes");

	// A bare image next to it, if there is one (Roms/Micro/micro-os.bin, made by extract-os.py), is the same OS.
	const auto bare = std::filesystem::path(path).parent_path() / "micro-os.bin";
	if(micro.fromUpdater && std::filesystem::exists(bare))
	{
		g1app::OsImage image;
		check(g1app::readOsFile(bare.string(), image, why), "the bare image reads");
		check(!image.fromUpdater, "a bare image is not an updater");
		check(image.bytes == micro.bytes, "the updater gives the script's image");
	}

	// Rejections: a file that is nothing, and one that is a Windows program with no OS inside.
	const auto tmp = std::filesystem::temp_directory_path() / "g1-osimagetest.bin";
	{
		std::ofstream f(tmp, std::ios::binary);
		f << "MZ this is not an updater";
	}
	check(!g1app::readOsFile(tmp.string(), again, why), "a program with no OS is refused");
	{
		std::ofstream f(tmp, std::ios::binary);
		f << "tiny";
	}
	check(!g1app::readOsFile(tmp.string(), again, why), "a tiny file is refused");
	std::filesystem::remove(tmp);
	check(!g1app::readOsFile((std::filesystem::temp_directory_path() / "g1-no-such-file").string(), again, why), "a missing file is refused");

	std::printf("osimagetest: ok\n");
	return 0;
}
