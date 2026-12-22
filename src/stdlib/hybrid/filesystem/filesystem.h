#pragma once
#include <string>
#include <fstream>
#include <sstream>
#include <filesystem>
#include <system_error>
#include <vector>
#include <cstdint>
#include "runtime/NativeRegistry.h"
#include <Windows.h>

#define STR_BYTEVITE_INTERNAL_ERR "_$%@_Bytevite_Faced_Error_*&^#_"
#define NT_PATH std::string
#define NT_INT long long
#define FPRVectorID long long 
namespace fs = std::filesystem;

typedef enum class _FILESTATUS : std::uint8_t {
	SUCCESS,
	PENDING,
	NOT_FOUND,
	REQUEST_NOT_FOUND,
	ALREADY_EXISTS,
	PERMISSION_DENIED,
	INVALID_PATH,
	NOT_A_FILE,
	NOT_A_DIRECTORY,
	IO_ERROR,
	UNKNOWN_ERROR
} FILESTATUS, * PFILESTATUS;

typedef enum _FileProcessingTask {
	Read,
	Write
} FileProcessingTask, FPT, * PFileProcessingTask, * PFPT;


typedef struct _FPRVectorType {
	FPRVectorID ID;
	FILESTATUS Status;
	FPT Task;
	std::string Path;
	std::string IOData /*Output/Input(if any)*/;
	void* metaData = nullptr;
} FPRVectorType, * PFPRVectorType;
std::vector<FPRVectorType> fileProcessingRequests{};

static FPRVectorID FPRequestID = 10;

FPRVectorID FetchFreshFPRVectorID() {
	return FPRequestID++;
}

std::vector<void*> metaDataRecordsVector{};

template <typename MDType>
void* CreateFPRVectorTypeMetaData(MDType data) {
	void* bytes = new MDType(data);
	metaDataRecordsVector.push_back(bytes);
	return bytes;
}

template <typename MDType>
MDType ConsumeFPRVectorTypeMetaData(void* data, bool& FoundNone) {
	FoundNone = false;

	for (
		auto it = metaDataRecordsVector.begin(); 
		 it != metaDataRecordsVector.end();
		 ++it
		)
	{
		if (*it && data == *it) {
			MDType metaData = *static_cast<MDType*>(*it);
			delete static_cast<MDType*>(*it);
			metaDataRecordsVector.erase(it);
			return metaData;
		}
	}

	FoundNone = true;
	return MDType();
}

bool FileExists(const std::string& path) {
	return std::filesystem::is_regular_file(path);
}

FPRVectorID AddFileProcessingRequest(
	const FPT& task,
	const std::string& path,
	void* metaData = nullptr)
{
	const FPRVectorID ID = FetchFreshFPRVectorID();
	fileProcessingRequests.emplace_back(
		ID,
		FILESTATUS::PENDING,
		task,
		path,
		"",
		metaData
	);
	return ID;
}

// could have used latest entry, however, an explicit ID was preferred to
// enforce a safeguard against accidental misidentification.
void ProcessFileProcessingRequest(const FPRVectorID ID) {
	PFPRVectorType req = nullptr;
	// Deprecated loop, replaced by a logically faster one
	//for (auto& request : fileProcessingRequests) {
	//	if (request.ID == ID) {
	//		req = &request;
	//		break;
	//	}
	//}
	for (size_t i = fileProcessingRequests.size(); i-- > 0;) {
		if (fileProcessingRequests[i].ID == ID) {
			req = &fileProcessingRequests[i];
			break;
		}
	}
	if (req) {
		try {
			switch (req->Task)
			{
			case FileProcessingTask::Read: {
				const auto& path = req->Path;
				const fs::path filePath(path);

				if (path.empty() || filePath.filename().empty()) {
					req->Status = FILESTATUS::INVALID_PATH;
					return;
				}

				if (!fs::exists(filePath)) {
					req->Status = FILESTATUS::NOT_FOUND;
					return;
				}

				std::ifstream file(filePath, std::ios::in);

				if (!file.is_open()) {
					req->Status = FILESTATUS::IO_ERROR;
					return;
				}

				std::stringstream corpus;
				corpus << file.rdbuf();
				req->IOData = corpus.str();
				file.close();

				if (file.fail()) {
					req->Status = FILESTATUS::IO_ERROR;
					return;
				}

				req->Status = FILESTATUS::SUCCESS;
				return;
			}

			case FileProcessingTask::Write: {
				const auto& path = req->Path;
				const fs::path filePath(path);

				if (path.empty() || filePath.filename().empty()) {
					req->Status = FILESTATUS::INVALID_PATH;
					return;
				}

				if (!fs::exists(filePath)) {
					req->Status = FILESTATUS::NOT_FOUND;
					return;
				}
				bool foundNone = false;
				bool trunc = ConsumeFPRVectorTypeMetaData<bool>(
					req->metaData,
					foundNone
				);
				if (foundNone)
					trunc = false;
				auto outModes = std::ios::out;
				if (trunc)
					outModes = outModes | std::ios::trunc;

				std::ofstream file(filePath, outModes);

				if (!file.is_open()) {
					req->Status = FILESTATUS::IO_ERROR;
					return;
				}

				file << req->IOData;
				file.close();

				if (file.fail()) {
					req->Status = FILESTATUS::IO_ERROR;
					return;
				}

				req->Status = FILESTATUS::SUCCESS;
				return;
			}
			default:
				req->Status = FILESTATUS::IO_ERROR;
				return;
			}
		}
		catch (const fs::filesystem_error& e) {
			if (e.code() == std::errc::permission_denied)
				req->Status = FILESTATUS::PERMISSION_DENIED;
			else
				req->Status = FILESTATUS::IO_ERROR;
		}
		catch (...) {
			req->Status = FILESTATUS::UNKNOWN_ERROR;
		}
	}
}

FILESTATUS CreateFile(const std::string& path) {
	try {
		const fs::path filePath(path);

		if (path.empty() || filePath.filename().empty())
			return FILESTATUS::INVALID_PATH;

		if (fs::exists(filePath))
			return FILESTATUS::ALREADY_EXISTS;

		std::ofstream file(filePath, std::ios::out);

		if (!file.is_open())
			return FILESTATUS::IO_ERROR;

		file.close();

		if (file.fail())
			return FILESTATUS::IO_ERROR;

		return FILESTATUS::SUCCESS;
	}
	catch (const fs::filesystem_error& e) {
		if (e.code() == std::errc::permission_denied)
			return FILESTATUS::PERMISSION_DENIED;

		return FILESTATUS::IO_ERROR;
	}
	catch (...) {
		return FILESTATUS::IO_ERROR;
	}
}

FILESTATUS RemoveFile(const std::string& path) {
	namespace fs = std::filesystem;

	if (path.empty())
		return FILESTATUS::INVALID_PATH;

	std::error_code ec;
	const fs::path filePath(path);
	const auto status = fs::symlink_status(filePath, ec);

	if (ec) {
		if (ec == std::errc::no_such_file_or_directory)
			return FILESTATUS::NOT_FOUND;

		if (ec == std::errc::permission_denied)
			return FILESTATUS::PERMISSION_DENIED;

		return FILESTATUS::IO_ERROR;
	}

	if (status.type() == fs::file_type::not_found)
		return FILESTATUS::NOT_FOUND;

	if (fs::is_directory(status))
		return FILESTATUS::NOT_A_FILE;

	if (!fs::remove(filePath, ec)) {
		if (ec == std::errc::permission_denied)
			return FILESTATUS::PERMISSION_DENIED;

		return FILESTATUS::IO_ERROR;
	}

	if (ec)
		return FILESTATUS::IO_ERROR;

	return FILESTATUS::SUCCESS;
}

FILESTATUS MoveOrCopyFile(
	const std::string& src,
	const std::string& dest,
	const bool copy = false
) {
	namespace fs = std::filesystem;

	if (src.empty() || dest.empty())
		return FILESTATUS::INVALID_PATH;

	const fs::path srcPath(src);
	const fs::path destPath(dest);

	if (srcPath.filename().empty() || destPath.filename().empty())
		return FILESTATUS::INVALID_PATH;

	std::error_code ec;

	if (!fs::is_regular_file(srcPath, ec)) {
		if (ec == std::errc::permission_denied)
			return FILESTATUS::PERMISSION_DENIED;

		if (ec)
			return FILESTATUS::IO_ERROR;

		return FILESTATUS::NOT_FOUND;
	}

	if (copy) {
		if (!fs::copy_file(srcPath, destPath, ec)) {
			if (ec == std::errc::no_such_file_or_directory)
				return FILESTATUS::NOT_FOUND;

			if (ec == std::errc::permission_denied)
				return FILESTATUS::PERMISSION_DENIED;

			if (ec == std::errc::file_exists)
				return FILESTATUS::ALREADY_EXISTS;

			return FILESTATUS::IO_ERROR;
		}
	}
	else {
		fs::rename(srcPath, destPath, ec);

		if (ec) {
			if (ec == std::errc::no_such_file_or_directory)
				return FILESTATUS::NOT_FOUND;

			if (ec == std::errc::permission_denied)
				return FILESTATUS::PERMISSION_DENIED;

			if (ec == std::errc::file_exists)
				return FILESTATUS::ALREADY_EXISTS;

			return FILESTATUS::IO_ERROR;
		}
	}

	return FILESTATUS::SUCCESS;
}

NT_INT RequestFileRead(const std::string& path) {
	NT_INT ID = AddFileProcessingRequest(FPT::Read, path);
	ProcessFileProcessingRequest(ID);
	return ID;
}

bool RequestedFileReadHasErrors(NT_INT requestID) {
	for (size_t i = fileProcessingRequests.size(); i-- > 0;) {
		if (fileProcessingRequests[i].ID == requestID) {
			if (fileProcessingRequests[i].Status == FILESTATUS::SUCCESS)
				return false;
		}
	}
	return true;
}

FILESTATUS RequestedFileReadErrors(NT_INT requestID) {
	for (size_t i = fileProcessingRequests.size(); i-- > 0;) {
		if (fileProcessingRequests[i].ID == requestID) {
			return fileProcessingRequests[i].Status;
		}
	}
	return FILESTATUS::REQUEST_NOT_FOUND;
}

std::string RequestedFileReadContent(NT_INT requestID) {
	for (size_t i = fileProcessingRequests.size(); i-- > 0;) {
		if (fileProcessingRequests[i].ID == requestID) {
			return fileProcessingRequests[i].IOData;
		}
	}
	return "";
}


NT_INT RequestFileWrite(const std::string& path, const bool& trunc) {
	NT_INT ID = AddFileProcessingRequest(
		FPT::Write,
		path,
		CreateFPRVectorTypeMetaData<bool>(trunc)
	);
	ProcessFileProcessingRequest(ID);
	return ID;
}

bool RequestedFileWriteHasErrors(NT_INT requestID) {
	for (size_t i = fileProcessingRequests.size(); i-- > 0;) {
		if (fileProcessingRequests[i].ID == requestID) {
			if (fileProcessingRequests[i].Status == FILESTATUS::SUCCESS)
				return false;
		}
	}
	return true;
}

FILESTATUS RequestedFileWriteErrors(NT_INT requestID) {
	for (size_t i = fileProcessingRequests.size(); i-- > 0;) {
		if (fileProcessingRequests[i].ID == requestID) {
			return fileProcessingRequests[i].Status;
		}
	}
	return FILESTATUS::REQUEST_NOT_FOUND;
}