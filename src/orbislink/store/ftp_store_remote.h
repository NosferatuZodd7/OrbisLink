// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/ftp/ftp_client.h"
#include "orbislink/store/store_installer.h"

namespace orbislink::store {

// The PS5's FTP as the installer sees it.
class FtpStoreRemote : public StoreRemote
{
public:
	explicit FtpStoreRemote(FtpClient &ftp) : ftp_(ftp) {}

	bool list(const std::string &dir, std::vector<FtpEntry> *entries, std::string *error) override
	{
		return answer(ftp_.list(dir, entries), error);
	}
	bool download(const std::string &remote, const std::string &local, std::string *error) override
	{
		return answer(ftp_.download(remote, local), error);
	}
	bool upload(const std::string &local, const std::string &remote, std::string *error,
		const Transfer &progress) override
	{
		const FtpResult result = ftp_.upload(local, remote, progress);
		if(result.cancelled)
		{
			if(error)
				*error = "cancelled";
			return false;
		}
		return answer(result, error);
	}
	bool makeDirectory(const std::string &dir) override { return ftp_.makeDirectory(dir).ok; }
	bool rename(const std::string &from, const std::string &to, std::string *error) override
	{
		return answer(ftp_.rename(from, to), error);
	}
	bool removeFile(const std::string &path, std::string *error) override
	{
		return answer(ftp_.removeFile(path), error);
	}
	bool removeFolderOrLink(const std::string &path, std::string *error, bool *full, bool emptied) override
	{
		return answer(ftp_.removeFolderOrLink(path, full, emptied), error);
	}
	bool isRealFolder(const std::string &path) override
	{
		FtpResult why;
		return ftp_.askFolder(path, &why) == FtpClient::FolderIs::Full;
	}
	bool chmod(const std::string &path, const std::string &mode, std::string *error) override
	{
		return answer(ftp_.setPermissions(path, mode), error);
	}

private:
	static bool answer(const FtpResult &result, std::string *error)
	{
		if(!result.ok && error)
			*error = result.message;
		return result.ok;
	}
	FtpClient &ftp_;
};

} // namespace orbislink::store
