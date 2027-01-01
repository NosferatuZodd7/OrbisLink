// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/common/disk.h"

#include <filesystem>
#include <fstream>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <winioctl.h>
#elif defined(__linux__)
#include <sys/stat.h>
#include <sys/sysmacros.h>
#endif

namespace fs = std::filesystem;

namespace orbislink {

Disk diskOf(const std::string &path, [[maybe_unused]] const std::string &sys)
{
	Disk disk;
#ifdef _WIN32
	wchar_t mount[MAX_PATH], volume[64];
	if(!GetVolumePathNameW(fs::u8path(path).make_preferred().c_str(), mount, MAX_PATH)
		|| !GetVolumeNameForVolumeMountPointW(mount, volume, 64))
		return disk;
	// Without its last backslash it is the volume, not its root folder.
	volume[std::wstring(volume).size() - 1] = L'\0';
	// No access rights asked for: nothing is read or written through it.
	const HANDLE handle = CreateFileW(volume, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
	if(handle == INVALID_HANDLE_VALUE)
		return disk;
	DWORD got = 0;
	STORAGE_DEVICE_NUMBER number {};
	if(DeviceIoControl(handle, IOCTL_STORAGE_GET_DEVICE_NUMBER, nullptr, 0, &number, sizeof(number), &got, nullptr))
		disk.id = std::to_string(number.DeviceType) + ":" + std::to_string(number.DeviceNumber);
	STORAGE_PROPERTY_QUERY query {};
	query.PropertyId = StorageDeviceSeekPenaltyProperty;
	query.QueryType = PropertyStandardQuery;
	DEVICE_SEEK_PENALTY_DESCRIPTOR seek {};
	if(DeviceIoControl(handle, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query), &seek, sizeof(seek), &got, nullptr)
		&& got >= sizeof(seek))
		disk.kind = seek.IncursSeekPenalty ? Disk::Kind::Mechanical : Disk::Kind::Fast;
	CloseHandle(handle);
#elif defined(__linux__)
	struct stat st {};
	if(::stat(path.c_str(), &st) != 0)
		return disk;
	std::error_code ec;
	fs::path device = fs::canonical(fs::path(sys) / "dev/block"
		/ (std::to_string(major(st.st_dev)) + ":" + std::to_string(minor(st.st_dev))), ec);
	while(!ec)
	{
		if(fs::exists(device / "partition", ec))
			device = device.parent_path();
		// An encrypted or LVM volume: the disk under it.
		std::vector<fs::path> under;
		for(fs::directory_iterator it(device / "slaves", ec), end; !ec && it != end; it.increment(ec))
			under.push_back(it->path());
		if(under.empty())
		{
			int rotational = -1;
			std::ifstream(device / "queue/rotational") >> rotational;
			disk.id = device.string();
			disk.kind = rotational == 1 ? Disk::Kind::Mechanical
				: rotational == 0 ? Disk::Kind::Fast : Disk::Kind::Unknown;
			return disk;
		}
		if(under.size() > 1)
			return disk;
		device = fs::canonical(under.front(), ec);
	}
#else
	(void)path;
#endif
	return disk;
}

bool sameMechanicalDisk(const Disk &from, const Disk &to)
{
	return !from.id.empty() && from.id == to.id && from.kind == Disk::Kind::Mechanical;
}

std::string disksInWords(const Disk &from, const Disk &to)
{
	auto kind = [](const Disk &disk) {
		return std::string(disk.kind == Disk::Kind::Mechanical ? "mechanical"
				: disk.kind == Disk::Kind::Fast ? "fast" : "unknown");
	};
	if(!from.id.empty() && from.id == to.id)
		return "same disk: yes (" + kind(from) + ")";
	return std::string("same disk: ") + (from.id.empty() || to.id.empty() ? "unknown" : "no") + " (" + kind(from)
		+ " to " + kind(to) + ")";
}

} // namespace orbislink
