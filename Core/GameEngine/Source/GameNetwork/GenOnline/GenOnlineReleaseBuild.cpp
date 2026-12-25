/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2026 TheSuperHackers
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

///////////////////////////////////////////////////////////////////////////////

#include "PreRTS.h"

#include "GameNetwork/GenOnline/GenOnlineReleaseBuild.h"

#include "Common/file.h"
#include "Common/FileSystem.h"
#include "Common/GlobalData.h"
#include "Common/version.h"
#include "GameNetwork/GenOnline/GenOnlineDefines.h"
#include "GameNetwork/GenOnline/GenOnlineInclude.h"
#include "GameNetwork/GenOnline/GenOnlineInit.h"
#include "GameNetwork/GenOnline/HTTP/HTTPManager.h"
#include "GameNetwork/GenOnline/json.hpp"

#include <map>
#include <vector>

#if !defined(_WIN32)
// Adds bytes the way CRC::computeCRC does.
static uint32_t AddToCRC(uint32_t crc, const void* bytes, size_t length)
{
	const uint8_t* byte = static_cast<const uint8_t*>(bytes);
	for (size_t i = 0; i < length; ++i)
	{
		crc = (crc << 1) + byte[i] + (crc >> 31);
	}
	return crc;
}

static bool s_bApplied = false;

static uint32_t AddFileToCRC(uint32_t crc, const char* path)
{
	File* file = TheFileSystem->openFile(path, File::READ | File::BINARY);
	if (file == nullptr)
	{
		return crc;
	}
	std::vector<uint8_t> block(65536);
	Int read = 0;
	while ((read = file->read(block.data(), static_cast<Int>(block.size()))) > 0)
	{
		crc = AddToCRC(crc, block.data(), static_cast<size_t>(read));
	}
	file->close();
	return crc;
}

// The service sends the checksum of the executable bytes alone, and GlobalData::generateExeCRC adds the rest in this order.
static uint32_t ReleaseExeCRC(uint32_t executableCRC)
{
	uint32_t crc = executableCRC;
	if (TheVersion != nullptr)
	{
		const UnsignedInt version = TheVersion->getVersionNumber();
		crc = AddToCRC(crc, &version, sizeof(version));
	}
	crc = AddFileToCRC(crc, "Data\\Scripts\\SkirmishScripts.scb");
	crc = AddFileToCRC(crc, "Data\\Scripts\\MultiplayerScripts.scb");
	return crc;
}

// The executable CRC of GeneralsOnlineZH_60.exe from the current live Windows release (manifest 100126_QFE6A).
// The service normally names this CRC, but when it has no release build entry the game folder's own copy or
// this release can stand in, so a non-Windows build reports the same exe CRC as the Windows players.
static const uint32_t kKnownWindowsReleaseExecutableCRC = 0x808CB29E;

static bool ComputeLocalWindowsExecutableCRC(uint32_t& executableCRC)
{
	if (TheFileSystem == nullptr)
	{
		return false;
	}
	File* file = TheFileSystem->openFile("GeneralsOnlineZH_60.exe", File::READ | File::BINARY);
	if (file == nullptr)
	{
		return false;
	}
	uint32_t crc = 0;
	std::vector<uint8_t> block(65536);
	Int read = 0;
	while ((read = file->read(block.data(), static_cast<Int>(block.size()))) > 0)
	{
		crc = AddToCRC(crc, block.data(), static_cast<size_t>(read));
	}
	file->close();
	executableCRC = crc;
	return true;
}

static void ApplyWindowsReleaseFallback(int statusCode)
{
	if (s_bApplied)
	{
		return;
	}
	uint32_t executableCRC = kKnownWindowsReleaseExecutableCRC;
	const char* source = "the known 100126_QFE6A Windows release";
	if (ComputeLocalWindowsExecutableCRC(executableCRC))
	{
		source = "the game folder's GeneralsOnlineZH_60.exe";
	}
	const uint32_t ownCRC = TheGlobalData->m_exeCRC;
	TheWritableGlobalData->m_exeCRC = ReleaseExeCRC(executableCRC);
	s_bApplied = true;
	NetworkLog(ELogVerbosity::LOG_RELEASE,
		"[AUTH]: The service named no release build (status %d); using the exe CRC %08X from %s instead of %08X",
		statusCode, TheGlobalData->m_exeCRC, source, ownCRC);
}
#endif

void GenOnlineReleaseBuild::ApplyOnce(const std::string& origin, std::function<void()> next)
{
#if defined(_WIN32)
	next();
#else
	GenOnlineServicesManager* pManager = GenOnlineServicesManager::GetInstance();
	if (s_bApplied || origin.empty() || pManager == nullptr || pManager->GetHTTPManager() == nullptr)
	{
		next();
		return;
	}
	const std::string url = origin + "/api/v1/release_build?client=" GENONLINE_CLIENT_ID;
	std::map<std::string, std::string> headers;
	pManager->GetHTTPManager()->SendGETRequest(url.c_str(), EIPProtocolVersion::DONT_CARE, headers,
		[next](bool bSuccess, int statusCode, std::string strBody, HTTPRequest*)
		{
			if (!s_bApplied && bSuccess && statusCode == 200)
			{
				try
				{
					const uint32_t executableCRC = nlohmann::json::parse(strBody).at("crc").get<uint32_t>();
					const uint32_t ownCRC = TheGlobalData->m_exeCRC;
					TheWritableGlobalData->m_exeCRC = ReleaseExeCRC(executableCRC);
					s_bApplied = true;
					NetworkLog(ELogVerbosity::LOG_RELEASE, "[AUTH]: Using the exe CRC %08X of the Windows release instead of %08X", TheGlobalData->m_exeCRC, ownCRC);
				}
				catch (const std::exception&)
				{
					NetworkLog(ELogVerbosity::LOG_RELEASE, "[AUTH]: Malformed release build response");
					ApplyWindowsReleaseFallback(statusCode);
				}
			}
			else
			{
				ApplyWindowsReleaseFallback(statusCode);
			}
			next();
		}, nullptr, 10000);
#endif
}
