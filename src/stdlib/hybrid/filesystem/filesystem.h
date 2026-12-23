#pragma once
#include <string>
#include <fstream>
#include <sstream>
#include <filesystem>
#include <system_error>
#include <vector>
#include <cstdint>
#include "runtime/NativeRegistry.h"
#include <any>
#include <typeindex>
#include <unordered_map>
#include <utility>
#include <mutex>

//#define STR_BYTEVITE_INTERNAL_ERR "_$%@_Bytevite_Faced_Error_*&^#_"
typedef std::string NT_PATH;
typedef long long NT_INT;
#define STR_TO_NT_INT_CONV_METHOD std::stoll
typedef long long FPRVectorID;
#define APPLY_RECURSIVE_FILE_PROCESSING_MUTEX \
std::lock_guard<std::recursive_mutex> lock(fileProcessingMutex)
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
	Create,
	Read,
	Write,
	MoveOrCopy,
	Remove,
	CheckFileExistence,
	CheckFileRegularFile,
	FileSize
} FileProcessingTask, FPT, * PFileProcessingTask, * PFPT;


typedef struct _RequestMetaData {
	std::unordered_map<std::type_index, std::any> items;

	template <typename MDType>
	void Set(MDType data) {
		items[std::type_index(typeid(MDType))] = std::move(data);
	}

	template <typename MDType>
	const MDType* Get() const {
		const auto it = items.find(std::type_index(typeid(MDType)));
		return it == items.end() ? nullptr : std::any_cast<MDType>(&it->second);
	}
} RequestMetaData, RMD, * PRequestMetaData, * PRMD;

struct WriteOptions {
	bool trunc = false;
};

struct MoveOrCopyOptions {
	std::string dest; //src to be passed in FPRVectorType
	bool copy = false;
};

inline fs::path ToPath(const std::string& utf8) 
	// an embedded null would silently cut the path short
	if (utf8.find('\0') != std::string::npos)
		return {};
	try {
#if defined(__cpp_char8_t)
		return fs::path(std::u8string(utf8.begin(), utf8.end()));
#else
		return fs::u8path(utf8);
#endif
	}
	catch (...) {
		return {};
	}
}

typedef struct _FPRVectorType {
	FPRVectorID ID;
	FILESTATUS Status;
	FPT Task;
	std::string Path;
	std::string IOData /*Output/Input(if any)*/;
	RequestMetaData metaData;
} FPRVectorType, * PFPRVectorType;
inline std::vector<FPRVectorType> fileProcessingRequests{};

inline FPRVectorID FPRequestID = 10;

inline std::recursive_mutex fileProcessingMutex;

inline FPRVectorID FetchFreshFPRVectorID() {
	APPLY_RECURSIVE_FILE_PROCESSING_MUTEX;
	return FPRequestID++;
}

inline bool FileExists(const std::string& path) {
	std::error_code ec;
	return fs::is_regular_file(ToPath(path), ec);
}

inline FPRVectorID AddFileProcessingRequest(
	const FPT& task,
	const std::string& path,
	RequestMetaData metaData = {},
	const std::string& data = "")
{
	APPLY_RECURSIVE_FILE_PROCESSING_MUTEX;
	const FPRVectorID ID = FetchFreshFPRVectorID();
	// braces work in both C++17 and C++20
	fileProcessingRequests.push_back(
		{ ID, FILESTATUS::PENDING, task, path, data, std::move(metaData) }
	);
	return ID;
}

inline FILESTATUS CreateNewFile(const std::string& path) {
	APPLY_RECURSIVE_FILE_PROCESSING_MUTEX;
	try {
		const fs::path filePath(ToPath(path));

		if (path.empty() || filePath.filename().empty())
			return FILESTATUS::INVALID_PATH;

		if (fs::exists(filePath))
			return FILESTATUS::ALREADY_EXISTS;

		// app never truncates, even if the file appears in between
		std::ofstream file(filePath, std::ios::app);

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

inline FILESTATUS RemoveFile(const std::string& path) {
	APPLY_RECURSIVE_FILE_PROCESSING_MUTEX;
	namespace fs = std::filesystem;

	if (ToPath(path).empty())
		return FILESTATUS::INVALID_PATH;

	std::error_code ec;
	const fs::path filePath(ToPath(path));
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

inline FILESTATUS MoveOrCopyFile(
	const std::string& src,
	const std::string& dest,
	const bool copy = false
) {
	APPLY_RECURSIVE_FILE_PROCESSING_MUTEX;
	namespace fs = std::filesystem;

	if (src.empty() || dest.empty())
		return FILESTATUS::INVALID_PATH;

	const fs::path srcPath(ToPath(src));
	const fs::path destPath(ToPath(dest));

	if (srcPath.filename().empty() || destPath.filename().empty())
		return FILESTATUS::INVALID_PATH;

	std::error_code ec;

	if (fs::is_directory(srcPath, ec))
		return FILESTATUS::NOT_A_FILE;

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
		if (fs::exists(destPath, ec))
			return FILESTATUS::ALREADY_EXISTS;

		fs::rename(srcPath, destPath, ec);

		// fallback: rename cannot cross drives, so copy and then delete
		if (ec == std::errc::cross_device_link) {
			ec.clear();
			if (fs::copy_file(srcPath, destPath, ec) && !fs::remove(srcPath, ec)) {
				std::error_code cleanupError;
				fs::remove(destPath, cleanupError);
			}
		}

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

// could have used latest entry, however, an explicit ID was preferred to
// enforce a safeguard against accidental misidentification.
inline void ProcessFileProcessingRequest(const FPRVectorID ID) {
	APPLY_RECURSIVE_FILE_PROCESSING_MUTEX;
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
	// a finished request is never run twice
	if (req && req->Status == FILESTATUS::PENDING) {
		try {
			switch (req->Task)
			{
			case FileProcessingTask::Read: {
				const auto& path = req->Path;
				const fs::path filePath(ToPath(path));

				if (path.empty() || filePath.filename().empty()) {
					req->Status = FILESTATUS::INVALID_PATH;
					return;
				}

				if (!fs::exists(filePath)) {
					req->Status = FILESTATUS::NOT_FOUND;
					return;
				}

				if (fs::is_directory(filePath)) {
					req->Status = FILESTATUS::NOT_A_FILE;
					return;
				}

				std::ifstream file(filePath, std::ios::in | std::ios::binary);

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
				const fs::path filePath(ToPath(path));

				if (path.empty() || filePath.filename().empty()) {
					req->Status = FILESTATUS::INVALID_PATH;
					return;
				}

				if (!fs::exists(filePath)) {
					req->Status = FILESTATUS::NOT_FOUND;
					return;
				}
				if (fs::is_directory(filePath)) {
					req->Status = FILESTATUS::NOT_A_FILE;
					return;
				}
				const auto* options = req->metaData.Get<WriteOptions>();
				const bool trunc = options && options->trunc;
				const auto outModes = std::ios::out | std::ios::binary
					| (trunc ? std::ios::trunc : std::ios::app);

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

			case FPT::Create: {
				req->Status = CreateNewFile(req->Path);
				return;
			}
			case FPT::Remove: {
				req->Status = RemoveFile(req->Path);
				return;
			}
			case FPT::MoveOrCopy: {
				const auto* options = req->metaData.Get<MoveOrCopyOptions>();
				const bool copy = (options) ? options->copy : false;
				const std::string dest = (options) ? options->dest : "";
				req->Status = MoveOrCopyFile(req->Path, dest, copy);
				return;
			}
			case FPT::CheckFileExistence:
			case FPT::CheckFileRegularFile: {
				const fs::path filePath(ToPath(req->Path));

				if (filePath.empty()) {
					req->Status = FILESTATUS::INVALID_PATH;
					return;
				}

				const bool result = (req->Task == FPT::CheckFileExistence)
					? fs::exists(filePath)
					: fs::is_regular_file(filePath);
				req->IOData = result ? "1" : "0";
				req->Status = FILESTATUS::SUCCESS;
				return;
			}
			case FPT::FileSize: {
				const fs::path filePath(ToPath(req->Path));

				if (filePath.empty()) {
					req->Status = FILESTATUS::INVALID_PATH;
					return;
				}

				if (!fs::exists(filePath)) {
					req->Status = FILESTATUS::NOT_FOUND;
					return;
				}

				if (!fs::is_regular_file(filePath)) {
					req->Status = FILESTATUS::NOT_A_FILE;
					return;
				}

				req->IOData = std::to_string(fs::file_size(filePath));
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

inline bool RequestedFileProcessHasError(NT_INT requestID) {
	APPLY_RECURSIVE_FILE_PROCESSING_MUTEX;
	for (size_t i = fileProcessingRequests.size(); i-- > 0;) {
		if (fileProcessingRequests[i].ID == requestID) {
			if (fileProcessingRequests[i].Status == FILESTATUS::SUCCESS)
				return false;
		}
	}
	return true;
}

inline FILESTATUS RequestedFileProcessError(NT_INT requestID) {
	APPLY_RECURSIVE_FILE_PROCESSING_MUTEX;
	for (size_t i = fileProcessingRequests.size(); i-- > 0;) {
		if (fileProcessingRequests[i].ID == requestID) {
			return fileProcessingRequests[i].Status;
		}
	}
	return FILESTATUS::REQUEST_NOT_FOUND;
}


inline bool RequestedFileProcessCheckEvaluation_Bool(NT_INT requestID) {
	APPLY_RECURSIVE_FILE_PROCESSING_MUTEX;
	for (size_t i = fileProcessingRequests.size(); i-- > 0;) {
		const auto& request = fileProcessingRequests[i];
		if (request.ID == requestID) {
			// stoll throws on empty or non numeric data, so ensuring 
			// we dont fetch the wrong data 
			if (request.Status != FILESTATUS::SUCCESS
				|| (request.Task != FPT::CheckFileExistence
					&& request.Task != FPT::CheckFileRegularFile))
				return false;
			NT_INT value = STR_TO_NT_INT_CONV_METHOD(request.IOData);
			return (bool)(value);
		}
	}
	return (bool)(0);
}


inline NT_INT RequestFileRead(const std::string& path) {
	NT_INT ID = AddFileProcessingRequest(FPT::Read, path);
	ProcessFileProcessingRequest(ID);
	return ID;
}

// DEPRECATED : rather use the common RequestedFileProcessHasError and
// RequestedFileProcessError
// 
//bool RequestedFileReadHasError(NT_INT requestID) {
//	return RequestedFileProcessHasError(requestID);
//}
//
//FILESTATUS RequestedFileReadError(NT_INT requestID) {
//	return RequestedFileProcessError(requestID);
//}

inline std::string RequestedFileReadContent(NT_INT requestID) {
	APPLY_RECURSIVE_FILE_PROCESSING_MUTEX;
	for (size_t i = fileProcessingRequests.size(); i-- > 0;) {
		if (fileProcessingRequests[i].ID == requestID) {
			return fileProcessingRequests[i].IOData;
		}
	}
	return "";
}

inline NT_INT RequestFileWrite(
	const std::string& path,
	const std::string& data,
	const bool& trunc
) {
	RequestMetaData metaData;
	metaData.Set(WriteOptions{ trunc });
	NT_INT ID = AddFileProcessingRequest(
		FPT::Write,
		path,
		metaData,
		data
	);
	ProcessFileProcessingRequest(ID);
	return ID;
}

// DEPRECATED : rather use the common RequestedFileProcessHasError and
//bool RequestedFileWriteHasErrors(NT_INT requestID) {
//	return RequestedFileProcessHasError(requestID);
//
//}
//
//FILESTATUS RequestedFileWriteErrors(NT_INT requestID) {
//	return RequestedFileProcessError(requestID);
//}

inline NT_INT RequestFileCreation(const std::string& src) {
	NT_INT ID = AddFileProcessingRequest(FPT::Create, src);
	ProcessFileProcessingRequest(ID);
	return ID;
}

inline NT_INT RequestFileRemoval(const std::string& src) {
	NT_INT ID = AddFileProcessingRequest(FPT::Remove, src);
	ProcessFileProcessingRequest(ID);
	return ID;
}

inline NT_INT RequestFileCopyingOrMoving(
	const std::string& src,
	const std::string& dest,
	const bool& copy)
{
	MoveOrCopyOptions options;
	options.copy = copy;
	options.dest = dest;
	RequestMetaData metaData;
	metaData.Set(options);
	NT_INT ID = AddFileProcessingRequest(
		FPT::MoveOrCopy,
		src,
		metaData
	);
	ProcessFileProcessingRequest(ID);
	return ID;
}

inline NT_INT RequestFileExistenceCheck(const std::string& path) {
	NT_INT ID = AddFileProcessingRequest(
		FPT::CheckFileExistence,
		path
	);
	ProcessFileProcessingRequest(ID);
	return ID;
}

inline bool RequestedFileExistenceCheck(const NT_INT requestID) {
	return RequestedFileProcessCheckEvaluation_Bool(requestID);
}

//Size query returns no of bytes 
inline NT_INT RequestFileSize(const std::string& path) {
	NT_INT ID = AddFileProcessingRequest(
		FPT::FileSize,
		path
	);
	ProcessFileProcessingRequest(ID);
	return ID;
}

inline NT_INT RequestedFileSize(const NT_INT requestID) {
	APPLY_RECURSIVE_FILE_PROCESSING_MUTEX;
	for (size_t i = fileProcessingRequests.size(); i-- > 0;) {
		const auto& request = fileProcessingRequests[i];
		if (request.ID == requestID) {
			if (request.Status != FILESTATUS::SUCCESS
				|| request.Task != FPT::FileSize)
				return 0;
			return STR_TO_NT_INT_CONV_METHOD(request.IOData);
		}
	}
	return 0;
}


inline NT_INT RequestFileRegularFileCheck(const std::string& path) {
	NT_INT ID = AddFileProcessingRequest(
		FPT::CheckFileRegularFile,
		path
	);
	ProcessFileProcessingRequest(ID);
	return ID;
}

inline bool RequestedFileRegularFileCheck(const NT_INT requestID) {
	return RequestedFileProcessCheckEvaluation_Bool(requestID);
}

// Call when you want remove a specific record
inline void ReleaseFileProcessingRequest(NT_INT requestID) {
	APPLY_RECURSIVE_FILE_PROCESSING_MUTEX;
	for (size_t i = fileProcessingRequests.size(); i-- > 0;) {
		if (fileProcessingRequests[i].ID == requestID) {
			fileProcessingRequests.erase(fileProcessingRequests.begin() + i);
			return;
		}
	}
}