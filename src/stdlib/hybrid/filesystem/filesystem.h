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
#include <cstdio>
#include <cerrno>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#else
#include <ctime>
#include <fcntl.h>
#include <sys/stat.h>
#endif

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
	UNKNOWN_ERROR,
	IN_PROGRESS,
	NOT_SUPPORTED,
	DIRECTORY_NOT_EMPTY,
	NO_SPACE,
	READ_ONLY_FILESYSTEM,
	NAME_TOO_LONG,
	RESOURCE_BUSY
} FILESTATUS, * PFILESTATUS;

typedef enum _FileProcessingTask {
	Create,
	Read,
	Write,
	MoveOrCopy,
	Remove,
	CheckFileExistence,
	CheckFileRegularFile,
	FileSize,
	LastModified,
	CreationTimestamp,
	Permissions,
	CheckReadOnly,
	CheckSymobilcLink,
	SetPermissions,
	FileType,
	Directrory_Create,
	Directory_Exists,
	Directory_Delete,
	Directory_Delete_Recursive,
	Directory_List,
	Directory_List_Recursive,
	Directory_Is // IsDirectory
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

typedef struct _FilePermissions {
	bool ownerRead = false;
	bool ownerWrite = false;
	bool ownerExec = false;
	bool groupRead = false;
	bool groupWrite = false;
	bool groupExec = false;
	bool othersRead = false;
	bool othersWrite = false;
	bool othersExec = false;
} FilePermissions, * PFilePermissions;

struct PermissionOptions {
	FilePermissions permissions;
};

typedef struct _FileTimestamp {
	int ms = 0;
	int ss = 0;
	int min = 0;
	int hh = 0;
	int dd = 0;
	int mm = 0;
	int yyyy = 0;

	std::string ToString() const {
		char buffer[96];
		std::snprintf(
			buffer,
			sizeof(buffer),
			"%03d/%02d/%02d/%02d/%02d/%02d/%04d",
			ms, ss, min, hh, dd, mm, yyyy
		);
		return buffer;
	}
} FileTimestamp, * PFileTimestamp;

inline FilePermissions ToFilePermissions(const fs::perms perms) {
	FilePermissions permissions;

	permissions.ownerRead = (perms & fs::perms::owner_read) != fs::perms::none;
	permissions.ownerWrite = (perms & fs::perms::owner_write) != fs::perms::none;
	permissions.ownerExec = (perms & fs::perms::owner_exec) != fs::perms::none;
	permissions.groupRead = (perms & fs::perms::group_read) != fs::perms::none;
	permissions.groupWrite = (perms & fs::perms::group_write) != fs::perms::none;
	permissions.groupExec = (perms & fs::perms::group_exec) != fs::perms::none;
	permissions.othersRead = (perms & fs::perms::others_read) != fs::perms::none;
	permissions.othersWrite = (perms & fs::perms::others_write) != fs::perms::none;
	permissions.othersExec = (perms & fs::perms::others_exec) != fs::perms::none;

	return permissions;
}

inline fs::perms ToPerms(const FilePermissions& permissions) {
	fs::perms perms = fs::perms::none;

	if (permissions.ownerRead)
		perms |= fs::perms::owner_read;

	if (permissions.ownerWrite)
		perms |= fs::perms::owner_write;

	if (permissions.ownerExec)
		perms |= fs::perms::owner_exec;

	if (permissions.groupRead)
		perms |= fs::perms::group_read;

	if (permissions.groupWrite)
		perms |= fs::perms::group_write;

	if (permissions.groupExec)
		perms |= fs::perms::group_exec;

	if (permissions.othersRead)
		perms |= fs::perms::others_read;

	if (permissions.othersWrite)
		perms |= fs::perms::others_write;

	if (permissions.othersExec)
		perms |= fs::perms::others_exec;

	return perms;
}

inline FILESTATUS ToFileStatus(const std::error_code& ec) {
	if (ec == std::errc::no_such_file_or_directory)
		return FILESTATUS::NOT_FOUND;

	if (ec == std::errc::file_exists)
		return FILESTATUS::ALREADY_EXISTS;

	if (ec == std::errc::permission_denied)
		return FILESTATUS::PERMISSION_DENIED;

	if (ec == std::errc::operation_not_permitted)
		return FILESTATUS::PERMISSION_DENIED;

	if (ec == std::errc::invalid_argument)
		return FILESTATUS::INVALID_PATH;

	if (ec == std::errc::is_a_directory)
		return FILESTATUS::NOT_A_FILE;

	if (ec == std::errc::not_a_directory)
		return FILESTATUS::NOT_A_DIRECTORY;

	if (ec == std::errc::directory_not_empty)
		return FILESTATUS::DIRECTORY_NOT_EMPTY;

	if (ec == std::errc::no_space_on_device)
		return FILESTATUS::NO_SPACE;

	if (ec == std::errc::read_only_file_system)
		return FILESTATUS::READ_ONLY_FILESYSTEM;

	if (ec == std::errc::filename_too_long)
		return FILESTATUS::NAME_TOO_LONG;

	if (ec == std::errc::device_or_resource_busy)
		return FILESTATUS::RESOURCE_BUSY;

	if (ec == std::errc::not_supported)
		return FILESTATUS::NOT_SUPPORTED;

	return FILESTATUS::IO_ERROR;
}

inline FILESTATUS ToFileStatus(const int error) {
	return ToFileStatus(std::error_code(error, std::generic_category()));
}

inline fs::path ToPath(const std::string& utf8) {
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

inline std::string FromPath(const fs::path& path) {
	const auto utf8 = path.generic_u8string();
	return std::string(utf8.begin(), utf8.end());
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
inline std::mutex fileMoveMutex;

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
	fileProcessingRequests.push_back(
		{ ID, FILESTATUS::PENDING, task, path, data, std::move(metaData) }
	);
	return ID;
}

inline FILESTATUS CreateNewFile(const std::string& path) {
	try {
		const fs::path filePath(ToPath(path));

		if (path.empty() || filePath.filename().empty())
			return FILESTATUS::INVALID_PATH;

		if (fs::exists(filePath))
			return FILESTATUS::ALREADY_EXISTS;

		errno = 0;
		std::ofstream file(filePath, std::ios::app);

		if (!file.is_open())
			return ToFileStatus(errno);

		file.close();

		if (file.fail())
			return ToFileStatus(errno);

		return FILESTATUS::SUCCESS;
	}
	catch (const fs::filesystem_error& e) {
		return ToFileStatus(e.code());
	}
	catch (...) {
		return FILESTATUS::IO_ERROR;
	}
}

inline FILESTATUS RemoveFile(const std::string& path) {
	namespace fs = std::filesystem;

	if (ToPath(path).empty())
		return FILESTATUS::INVALID_PATH;

	std::error_code ec;
	const fs::path filePath(ToPath(path));
	const auto status = fs::symlink_status(filePath, ec);

	if (ec)
		return ToFileStatus(ec);

	if (status.type() == fs::file_type::not_found)
		return FILESTATUS::NOT_FOUND;

	if (fs::is_directory(status))
		return FILESTATUS::NOT_A_FILE;

	const bool removed = fs::remove(filePath, ec);

	if (ec)
		return ToFileStatus(ec);

	if (!removed)
		return FILESTATUS::NOT_FOUND;

	return FILESTATUS::SUCCESS;
}

inline FILESTATUS MoveOrCopyFile(
	const std::string& src,
	const std::string& dest,
	const bool copy = false
) {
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
		if (ec)
			return ToFileStatus(ec);

		return FILESTATUS::NOT_A_FILE;
	}

	if (copy) {
		if (!fs::copy_file(srcPath, destPath, ec))
			return ToFileStatus(ec);
	}
	else {
		{
			std::lock_guard<std::mutex> moveLock(fileMoveMutex);
			if (fs::exists(destPath, ec))
				return FILESTATUS::ALREADY_EXISTS;

			fs::rename(srcPath, destPath, ec);
		}

		if (ec == std::errc::cross_device_link) {
			ec.clear();
			if (fs::copy_file(srcPath, destPath, ec) && !fs::remove(srcPath, ec)) {
				std::error_code cleanupError;
				fs::remove(destPath, cleanupError);
			}
		}

		if (ec)
			return ToFileStatus(ec);
	}

	return FILESTATUS::SUCCESS;
}

inline FILESTATUS QueryFileTimestamp(
	const fs::path& filePath,
	const bool creation,
	FileTimestamp& out
) {
#ifdef _WIN32
	WIN32_FILE_ATTRIBUTE_DATA info{};

	if (!GetFileAttributesExW(filePath.c_str(), GetFileExInfoStandard, &info)) {
		const DWORD error = GetLastError();

		if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
			return FILESTATUS::NOT_FOUND;

		if (error == ERROR_ACCESS_DENIED)
			return FILESTATUS::PERMISSION_DENIED;

		return ToFileStatus(std::error_code(static_cast<int>(error), std::system_category()));
	}

	const FILETIME fileTime = (creation) ? info.ftCreationTime : info.ftLastWriteTime;
	SYSTEMTIME time{};

	if (!FileTimeToSystemTime(&fileTime, &time))
		return FILESTATUS::IO_ERROR;

	out.ms = time.wMilliseconds;
	out.ss = time.wSecond;
	out.min = time.wMinute;
	out.hh = time.wHour;
	out.dd = time.wDay;
	out.mm = time.wMonth;
	out.yyyy = time.wYear;
#else
#ifdef __APPLE__
	struct stat info {};
	const int result = stat(filePath.c_str(), &info);
#else
	struct statx info {};
	const int result = statx(
		AT_FDCWD,
		filePath.c_str(),
		0,
		STATX_BASIC_STATS | STATX_BTIME,
		&info
	);
#endif

	if (result != 0)
		return ToFileStatus(errno);

#ifdef __APPLE__
	const auto stamp = (creation) ? info.st_birthtimespec :
		info.st_mtimespec;
#else
	if (creation && !(info.stx_mask & STATX_BTIME))
		return FILESTATUS::NOT_SUPPORTED;

	const auto stamp = (creation) ? info.stx_btime : info.stx_mtime;
#endif
	const std::time_t seconds = stamp.tv_sec;
	std::tm time{};

	if (!gmtime_r(&seconds, &time))
		return FILESTATUS::IO_ERROR;

	out.ms = static_cast<int>(stamp.tv_nsec / 1000000);
	out.ss = time.tm_sec;
	out.min = time.tm_min;
	out.hh = time.tm_hour;
	out.dd = time.tm_mday;
	out.mm = time.tm_mon + 1;
	out.yyyy = time.tm_year + 1900;
#endif

	return FILESTATUS::SUCCESS;
}

inline void ExecuteFileProcessingRequest(PFPRVectorType req) {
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

			errno = 0;
			std::ifstream file(filePath, std::ios::in | std::ios::binary);

			if (!file.is_open()) {
				req->Status = ToFileStatus(errno);
				return;
			}

			std::stringstream corpus;
			corpus << file.rdbuf();
			req->IOData = corpus.str();
			file.close();

			if (file.fail()) {
				req->Status = ToFileStatus(errno);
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

			errno = 0;
			std::ofstream file(filePath, outModes);

			if (!file.is_open()) {
				req->Status = ToFileStatus(errno);
				return;
			}

			file << req->IOData;
			file.close();

			if (file.fail()) {
				req->Status = ToFileStatus(errno);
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
		case FPT::LastModified:
		case FPT::CreationTimestamp: {
			const fs::path filePath(ToPath(req->Path));

			if (filePath.empty()) {
				req->Status = FILESTATUS::INVALID_PATH;
				return;
			}

			FileTimestamp stamp;
			req->Status = QueryFileTimestamp(
				filePath,
				req->Task == FPT::CreationTimestamp,
				stamp
			);

			if (req->Status == FILESTATUS::SUCCESS) {
				req->IOData = stamp.ToString();
				req->metaData.Set(stamp);
			}
			return;
		}
		case FPT::Permissions:
		case FPT::CheckReadOnly:
		case FPT::FileType:
		case FPT::SetPermissions:
		case FPT::CheckSymobilcLink: {
			const fs::path filePath(ToPath(req->Path));

			if (filePath.empty()) {
				req->Status = FILESTATUS::INVALID_PATH;
				return;
			}

			if (req->Task == FPT::CheckSymobilcLink) {
				req->IOData = fs::is_symlink(fs::symlink_status(filePath)) ?
					"1" : "0";
				req->Status = FILESTATUS::SUCCESS;
				return;
			}

			const auto status = (req->Task == FPT::FileType)
				? fs::symlink_status(filePath)
				: fs::status(filePath);

			if (status.type() == fs::file_type::not_found) {
				req->Status = FILESTATUS::NOT_FOUND;
				return;
			}

			if (req->Task == FPT::SetPermissions) {
				const auto* options = req->metaData.Get<PermissionOptions>();

				if (!options) {
					req->Status = FILESTATUS::UNKNOWN_ERROR;
					return;
				}

				fs::permissions(
					filePath,
					(status.permissions() & ~fs::perms::all) |
					ToPerms(options->permissions)
				);
			}
			else if (req->Task == FPT::FileType) {
				req->IOData = std::to_string(static_cast<int>(status.type()));
			}
			else if (req->Task == FPT::Permissions) {
				req->metaData.Set(ToFilePermissions(status.permissions()));
			}
			else {
				const auto writeBits = fs::perms::owner_write |
					fs::perms::group_write |
					fs::perms::others_write;
				req->IOData = (status.permissions() & writeBits) == fs::perms::none ?
					"1" : "0";
			}

			req->Status = FILESTATUS::SUCCESS;
			return;
		}
		case FPT::Directrory_Create: {
			const fs::path dirPath(ToPath(req->Path));

			if (dirPath.empty()) {
				req->Status = FILESTATUS::INVALID_PATH;
				return;
			}

			if (fs::exists(dirPath)) {
				req->Status = FILESTATUS::ALREADY_EXISTS;
				return;
			}

			std::error_code ec;
			fs::create_directory(dirPath, ec);

			req->Status = (ec) ? ToFileStatus(ec) : FILESTATUS::SUCCESS;
			return;
		}
		case FPT::Directory_Exists:
		case FPT::Directory_Is: {
			const fs::path dirPath(ToPath(req->Path));

			if (dirPath.empty()) {
				req->Status = FILESTATUS::INVALID_PATH;
				return;
			}

			req->IOData = fs::is_directory(dirPath) ? "1" : "0";
			req->Status = FILESTATUS::SUCCESS;
			return;
		}
		case FPT::Directory_Delete:
		case FPT::Directory_Delete_Recursive: {
			const fs::path dirPath(ToPath(req->Path));

			if (dirPath.empty()) {
				req->Status = FILESTATUS::INVALID_PATH;
				return;
			}

			const auto status = fs::symlink_status(dirPath);

			if (status.type() == fs::file_type::not_found) {
				req->Status = FILESTATUS::NOT_FOUND;
				return;
			}

			if (!fs::is_directory(status)) {
				req->Status = FILESTATUS::NOT_A_DIRECTORY;
				return;
			}

			if (req->Task == FPT::Directory_Delete_Recursive)
				fs::remove_all(dirPath);
			else
				fs::remove(dirPath);

			req->Status = FILESTATUS::SUCCESS;
			return;
		}
		case FPT::Directory_List:
		case FPT::Directory_List_Recursive: {
			const fs::path dirPath(ToPath(req->Path));

			if (dirPath.empty()) {
				req->Status = FILESTATUS::INVALID_PATH;
				return;
			}

			if (!fs::exists(dirPath)) {
				req->Status = FILESTATUS::NOT_FOUND;
				return;
			}

			if (!fs::is_directory(dirPath)) {
				req->Status = FILESTATUS::NOT_A_DIRECTORY;
				return;
			}

			std::vector<std::string> entries;

			if (req->Task == FPT::Directory_List_Recursive) {
				for (const auto& entry : fs::recursive_directory_iterator(dirPath))
					entries.push_back(FromPath(entry.path().lexically_relative(dirPath)));
			}
			else {
				for (const auto& entry : fs::directory_iterator(dirPath))
					entries.push_back(FromPath(entry.path().filename()));
			}

			req->metaData.Set(entries);
			req->Status = FILESTATUS::SUCCESS;
			return;
		}
		default:
			req->Status = FILESTATUS::NOT_SUPPORTED;
			return;
		}
	}
	catch (const fs::filesystem_error& e) {
		req->Status = ToFileStatus(e.code());
	}
	catch (...) {
		req->Status = FILESTATUS::UNKNOWN_ERROR;
	}
}

// could have used latest entry, however, an explicit ID was preferred to
// enforce a safeguard against accidental misidentification.
inline void ProcessFileProcessingRequest(const FPRVectorID ID) {
	FPRVectorType request{};
	bool found = false;
	{
		APPLY_RECURSIVE_FILE_PROCESSING_MUTEX;
		// Deprecated loop, replaced by a logically faster one
		//for (auto& request : fileProcessingRequests) {
		//	if (request.ID == ID) {
		//		req = &request;
		//		break;
		//	}
		//}
		for (size_t i = fileProcessingRequests.size(); i-- > 0;) {
			if (fileProcessingRequests[i].ID == ID) {
				if (fileProcessingRequests[i].Status == FILESTATUS::PENDING) {
					fileProcessingRequests[i].Status = FILESTATUS::IN_PROGRESS;
					request = fileProcessingRequests[i];
					found = true;
				}
				break;
			}
		}
	}
	if (!found)
		return;

	ExecuteFileProcessingRequest(&request);

	APPLY_RECURSIVE_FILE_PROCESSING_MUTEX;
	for (size_t i = fileProcessingRequests.size(); i-- > 0;) {
		if (fileProcessingRequests[i].ID == ID) {
			fileProcessingRequests[i] = std::move(request);
			break;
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
					&& request.Task != FPT::CheckFileRegularFile
					&& request.Task != FPT::CheckReadOnly
					&& request.Task != FPT::CheckSymobilcLink
					&& request.Task != FPT::Directory_Exists
					&& request.Task != FPT::Directory_Is))
				return false;
			NT_INT value = STR_TO_NT_INT_CONV_METHOD(request.IOData);
			return (bool)(value);
		}
	}
	return (bool)(0);
}


inline std::string ReadFileProcessOutput(NT_INT requestID) {
	APPLY_RECURSIVE_FILE_PROCESSING_MUTEX;
	for (size_t i = fileProcessingRequests.size(); i-- > 0;) {
		if (fileProcessingRequests[i].ID == requestID) {
			return fileProcessingRequests[i].IOData;
		}
	}
	return "";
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

// timestamps follow this convection --> ms/ss/minmin/hh/dd/mm/yyyy
inline NT_INT RequesteFileLastModifiedTime(const std::string& path) {
	NT_INT ID = AddFileProcessingRequest(
		FPT::LastModified,
		path
	);
	ProcessFileProcessingRequest(ID);
	return ID;
}

inline std::string RequestedFileLastModifiedTime(const NT_INT& requestID) {
	return ReadFileProcessOutput(requestID);
}

inline FileTimestamp RequestedFileLastModifiedTimestamp(const NT_INT requestID) {
	APPLY_RECURSIVE_FILE_PROCESSING_MUTEX;
	for (size_t i = fileProcessingRequests.size(); i-- > 0;) {
		if (fileProcessingRequests[i].ID == requestID) {
			if (fileProcessingRequests[i].Status == FILESTATUS::SUCCESS
				&& fileProcessingRequests[i].Task == FPT::LastModified) {
				const auto* result = fileProcessingRequests[i].metaData.Get<FileTimestamp>();

				if (result)
					return *result;
			}
		}
	}
	return FileTimestamp{};
}

inline NT_INT RequestFileCreationTime(const std::string& path) {
	NT_INT ID = AddFileProcessingRequest(
		FPT::CreationTimestamp,
		path
	);
	ProcessFileProcessingRequest(ID);
	return ID;
}

inline std::string RequestedFileCreationTime(const NT_INT& requestID) {
	return ReadFileProcessOutput(requestID);
}

inline FileTimestamp RequestedFileCreationTimestamp(const NT_INT requestID) {
	APPLY_RECURSIVE_FILE_PROCESSING_MUTEX;
	for (size_t i = fileProcessingRequests.size(); i-- > 0;) {
		if (fileProcessingRequests[i].ID == requestID) {
			if (fileProcessingRequests[i].Status == FILESTATUS::SUCCESS
				&& fileProcessingRequests[i].Task == FPT::CreationTimestamp) {
				const auto* result = fileProcessingRequests[i].metaData.Get<FileTimestamp>();

				if (result)
					return *result;
			}
		}
	}
	return FileTimestamp{};
}

inline NT_INT RequestFilePermissions(const std::string& path) {
	NT_INT ID = AddFileProcessingRequest(
		FPT::Permissions,
		path
	);
	ProcessFileProcessingRequest(ID);
	return ID;
}

inline FilePermissions RequestedFilePermissions(const NT_INT requestID) {
	APPLY_RECURSIVE_FILE_PROCESSING_MUTEX;
	for (size_t i = fileProcessingRequests.size(); i-- > 0;) {
		if (fileProcessingRequests[i].ID == requestID) {
			if (fileProcessingRequests[i].Status == FILESTATUS::SUCCESS
				&& fileProcessingRequests[i].Task == FPT::Permissions) {
				const auto* result = fileProcessingRequests[i].metaData.Get<FilePermissions>();

				if (result)
					return *result;
			}
		}
	}
	return FilePermissions{};
}

inline NT_INT RequestFilePermissionsChange(
	const std::string& path,
	const FilePermissions& permissions
) {
	RequestMetaData metaData;
	metaData.Set(PermissionOptions{ permissions });
	NT_INT ID = AddFileProcessingRequest(
		FPT::SetPermissions,
		path,
		metaData
	);
	ProcessFileProcessingRequest(ID);
	return ID;
}

inline NT_INT RequestFileSymbolicLinkCheck(const std::string& path) {
	NT_INT ID = AddFileProcessingRequest(
		FPT::CheckSymobilcLink,
		path
	);
	ProcessFileProcessingRequest(ID);
	return ID;
}

inline bool RequestedFileSymbolicLinkCheck(const NT_INT requestID) {
	return RequestedFileProcessCheckEvaluation_Bool(requestID);
}

inline NT_INT RequestFileReadOnlyCheck(const std::string& path) {
	NT_INT ID = AddFileProcessingRequest(
		FPT::CheckReadOnly,
		path
	);
	ProcessFileProcessingRequest(ID);
	return ID;
}

inline bool RequestedFileReadOnlyCheck(const NT_INT requestID) {
	return RequestedFileProcessCheckEvaluation_Bool(requestID);
}

inline NT_INT RequestFileType(const std::string& path) {
	NT_INT ID = AddFileProcessingRequest(
		FPT::FileType,
		path
	);
	ProcessFileProcessingRequest(ID);
	return ID;
}

inline fs::file_type RequestedFileType(const NT_INT requestID) {
	APPLY_RECURSIVE_FILE_PROCESSING_MUTEX;
	for (size_t i = fileProcessingRequests.size(); i-- > 0;) {
		if (fileProcessingRequests[i].ID == requestID) {
			if (fileProcessingRequests[i].Status == FILESTATUS::SUCCESS
				&& fileProcessingRequests[i].Task == FPT::FileType) {
				return static_cast<fs::file_type>(
					STR_TO_NT_INT_CONV_METHOD(fileProcessingRequests[i].IOData)
					);
			}
		}
	}
	return fs::file_type::none;
}

inline NT_INT RequestDirectoryCreate(const std::string& path) {
	NT_INT ID = AddFileProcessingRequest(FPT::Directrory_Create, path);
	ProcessFileProcessingRequest(ID);
	return ID;
}

inline NT_INT RequestDirectoryExistenceCheck(const std::string& path) {
	NT_INT ID = AddFileProcessingRequest(FPT::Directory_Exists, path);
	ProcessFileProcessingRequest(ID);
	return ID;
}

inline bool RequestedDirectoryExistenceCheck(NT_INT ID) {
	return RequestedFileProcessCheckEvaluation_Bool(ID);
}

inline NT_INT AddGenericDirectoryDeletionRequest(const std::string& path, bool recursive) {
	NT_INT ID = AddFileProcessingRequest(
		(recursive) ? FPT::Directory_Delete_Recursive : FPT::Directory_Delete,
		path
	);
	ProcessFileProcessingRequest(ID);
	return ID;
}

inline NT_INT RequestDirectoryDelete(const std::string& path) {
	return AddGenericDirectoryDeletionRequest(path, false);
}

//inline bool RequestedDirectoryDelete(NT_INT ID) {
//	return RequestedFileProcessCheckEvaluation_Bool(ID);
//}

inline NT_INT RequestDirectoryDeleteRecursive(const std::string& path) {
	return AddGenericDirectoryDeletionRequest(path, true);
}

//inline bool RequestedDirectoryDeleteRecursive(NT_INT ID) {
//	return RequestedFileProcessCheckEvaluation_Bool(ID);
//}

inline NT_INT RequestDirectoryListing(const std::string& path) {
	NT_INT ID = AddFileProcessingRequest(FPT::Directory_List, path);
	ProcessFileProcessingRequest(ID);
	return ID;
}

inline std::vector<std::string> RequestedDirectoryListing(NT_INT ID) {
	APPLY_RECURSIVE_FILE_PROCESSING_MUTEX;
	for (size_t i = fileProcessingRequests.size(); i-- > 0;) {
		if (fileProcessingRequests[i].ID == ID) {
			if (fileProcessingRequests[i].Status == FILESTATUS::SUCCESS
				&& (fileProcessingRequests[i].Task == FPT::Directory_List
					|| fileProcessingRequests[i].Task == FPT::Directory_List_Recursive)) {
				const auto* result = fileProcessingRequests[i].metaData.Get<std::vector<std::string>>();

				if (result)
					return *result;
			}
		}
	}
	return {};
}

inline NT_INT RequestDirectoryListingRecursive(const std::string& path) {
	NT_INT ID = AddFileProcessingRequest(FPT::Directory_List_Recursive, path);
	ProcessFileProcessingRequest(ID);
	return ID;
}

inline std::vector<std::string> RequestedDirectoryListingRecursive(NT_INT ID) {
	return RequestedDirectoryListing(ID);
}

inline NT_INT RequestDirectoryIsCheck(const std::string& path) {
	NT_INT ID = AddFileProcessingRequest(FPT::Directory_Is, path);
	ProcessFileProcessingRequest(ID);
	return ID;
}

inline bool RequestedDirectoryIsCheck(NT_INT ID) {
	return RequestedFileProcessCheckEvaluation_Bool(ID);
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