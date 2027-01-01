#ifndef TOML_NATIVE_CPP_LIBRARY
#define TOML_NATIVE_CPP_LIBRARY
#include "../BVNativeTypes.h"
#include <unordered_map>
#include <string>
#include <vector>
#include <algorithm>
#include <memory>
#include <mutex>
#include <toml.hpp>
#include "../filesystem/filesystem.h"

#define RUN_IS_INIT_CHECK  if (!mIsInit) { \
	mLastErr = "TOML interface is not initialised"; \
	return false; } \
	ClearError()

#define LOCK_INSTANCE std::lock_guard<std::recursive_mutex> lock(mMutex)

class TOMLInterface {
public:
	explicit TOMLInterface() = delete;

	static std::shared_ptr<TOMLInterface> Instance(const BV_INT& ID, const BV_STR& filepath) {
		std::lock_guard<std::mutex> lock(mInstancesMutex);
		auto instance = mInstances.find(ID);
		if (instance != mInstances.end())
			return instance->second;
		std::shared_ptr<TOMLInterface> out(new TOMLInterface(ID, filepath));
		mInstances.insert({ ID, out });
		out->Init();
		return out;
	}

	static BV_BOOL CloseFileSesssion(const BV_INT& ID) {
		std::lock_guard<std::mutex> lock(mInstancesMutex);
		return mInstances.erase(ID) > 0;
	}

	std::unique_lock<std::recursive_mutex> Lock() {
		return std::unique_lock<std::recursive_mutex>(mMutex);
	}

	BV_BOOL IsInit() {
		LOCK_INSTANCE;
		return mIsInit;
	}

	BV_BOOL CreateDoc() {
		LOCK_INSTANCE;
		RUN_IS_INIT_CHECK;
		mDocument = toml::value{ toml::table{} };
		return true;
	}

	BV_BOOL ReadFile() {
		LOCK_INSTANCE;
		RUN_IS_INIT_CHECK;
		std::unique_lock<std::mutex> fileLock(mFileMutex);
		BV_INT id = RequestFileRead(mFilePath);
		BV_BOOL ok = Collect(id);
		BV_STR content = RequestedFileReadContent(id);
		ReleaseFileProcessingRequest(id);
		fileLock.unlock();
		if (!ok)
			return false;
		try {
			mDocument = toml::parse_str(FillEmptyValues(content));
			return true;
		}
		catch (const std::exception& Error) {
			mLastErr = Error.what();
			return false;
		}
	}

	BV_BOOL ReadOrCreateIfNotExists() {
		LOCK_INSTANCE;
		RUN_IS_INIT_CHECK;
		BV_INT id = RequestFileExistenceCheck(mFilePath);
		BV_BOOL ok = Collect(id);
		BV_BOOL exists = RequestedFileExistenceCheck(id);
		ReleaseFileProcessingRequest(id);
		if (!ok)
			return false;
		return exists ? ReadFile() : CreateDoc();
	}

	BV_BOOL SaveFile() {
		LOCK_INSTANCE;
		RUN_IS_INIT_CHECK;
		try {
			BV_STR content = toml::format(mDocument);
			std::lock_guard<std::mutex> fileLock(mFileMutex);
			BV_INT id = RequestFileCreation(mFilePath);
			const FILESTATUS status = RequestedFileProcessError(id);
			ReleaseFileProcessingRequest(id);
			if (status != FILESTATUS::SUCCESS && status != FILESTATUS::ALREADY_EXISTS) {
				mLastErr = FileStatusToStatusString(status);
				return false;
			}
			id = RequestFileWrite(mFilePath, content, true);
			BV_BOOL ok = Collect(id);
			ReleaseFileProcessingRequest(id);
			return ok;
		}
		catch (const std::exception& Error) {
			mLastErr = Error.what();
			return false;
		}
	}

	BV_STR GetString(const BV_STR& key, const BV_STR& fallback = "") {
		LOCK_INSTANCE;
		toml::value* node = nullptr;
		if (!Resolve(key, node, false))
			return fallback;
		if (!node->is_string()) {
			mLastErr = "Value is not a string: " + key;
			return fallback;
		}
		return node->as_string();
	}

	BV_INT GetInt(const BV_STR& key, const BV_INT& fallback = 0) {
		LOCK_INSTANCE;
		toml::value* node = nullptr;
		if (!Resolve(key, node, false) || IsBlank(*node))
			return fallback;
		if (!node->is_integer()) {
			mLastErr = "Value is not an integer: " + key;
			return fallback;
		}
		return node->as_integer();
	}

	BV_FLOAT GetFloat(const BV_STR& key, const BV_FLOAT& fallback = 0.0) {
		LOCK_INSTANCE;
		toml::value* node = nullptr;
		if (!Resolve(key, node, false) || IsBlank(*node))
			return fallback;
		if (node->is_integer())
			return static_cast<BV_FLOAT>(node->as_integer());
		if (!node->is_floating()) {
			mLastErr = "Value is not a number: " + key;
			return fallback;
		}
		return node->as_floating();
	}

	BV_BOOL GetBool(const BV_STR& key, const BV_BOOL& fallback = false) {
		LOCK_INSTANCE;
		toml::value* node = nullptr;
		if (!Resolve(key, node, false) || IsBlank(*node))
			return fallback;
		if (!node->is_boolean()) {
			mLastErr = "Value is not a boolean: " + key;
			return fallback;
		}
		return node->as_boolean();
	}

	BV_STR GetArray(const BV_STR& key, const BV_STR& delim = ";") {
		LOCK_INSTANCE;
		toml::value* node = nullptr;
		if (!Resolve(key, node, false) || IsBlank(*node))
			return "";
		if (!node->is_array() || delim.empty()) {
			mLastErr = "Not an array or empty delimiter: " + key;
			return "";
		}
		BV_STR result;
		BV_BOOL first = true;
		for (const auto& item : node->as_array()) {
			if (item.is_table() || item.is_array()) {
				mLastErr = "Nested arrays and tables are not supported: " + key;
				return "";
			}
			BV_STR text = item.is_string() ? BV_STR(item.as_string()) : toml::format(item);
			if (text.find(delim) != BV_STR::npos) {
				mLastErr = "Array item contains the delimiter: " + key;
				return "";
			}
			if (!first)
				result += delim;
			result += text;
			first = false;
		}
		return result;
	}

	BV_BOOL SetString(const BV_STR& key, const BV_STR& value) {
		LOCK_INSTANCE;
		return Set(key, toml::value(value));
	}

	BV_BOOL SetInt(const BV_STR& key, const BV_INT& value) {
		LOCK_INSTANCE;
		return Set(key, toml::value(value));
	}

	BV_BOOL SetFloat(const BV_STR& key, const BV_FLOAT& value) {
		LOCK_INSTANCE;
		return Set(key, toml::value(value));
	}

	BV_BOOL SetBool(const BV_STR& key, const BV_BOOL& value) {
		LOCK_INSTANCE;
		return Set(key, toml::value(value));
	}

	BV_BOOL SetArray(const BV_STR& key, const BV_STR& data, const BV_STR& delim = ";") {
		LOCK_INSTANCE;
		std::vector<BV_STR> parts;
		if (delim.empty()) {
			mLastErr = "Delimiter cannot be empty";
			return false;
		}
		if (!data.empty())
			Split(data, delim, parts);
		toml::array items;
		for (const auto& part : parts)
			items.push_back(toml::value(part));
		return Set(key, toml::value(items));
	}

	BV_BOOL SetComment(const BV_STR& key, const BV_STR& comment) {
		LOCK_INSTANCE;
		toml::value* node = nullptr;
		if (!Resolve(key, node, false))
			return false;
		std::vector<BV_STR> lines;
		if (!comment.empty())
			Split(comment, "\n", lines);
		for (auto& line : lines)
			line.insert(0, " ");
		node->comments() = lines;
		return true;
	}

	BV_BOOL Has(const BV_STR& key) {
		LOCK_INSTANCE;
		toml::value* node = nullptr;
		return Resolve(key, node, false);
	}

	BV_BOOL IsEmpty(const BV_STR& key) {
		LOCK_INSTANCE;
		toml::value* node = nullptr;
		return Resolve(key, node, false) && IsBlank(*node);
	}

	BV_BOOL Remove(const BV_STR& key) {
		LOCK_INSTANCE;
		const auto dot = key.rfind('.');
		const BV_STR parent = dot == BV_STR::npos ? "" : key.substr(0, dot);
		const BV_STR name = dot == BV_STR::npos ? key : key.substr(dot + 1);
		toml::value* node = nullptr;
		if (!Has(key) || !Resolve(parent, node, false))
			return false;
		return node->as_table().erase(name) > 0;
	}

	BV_STR GetKeys(const BV_STR& key = "", const BV_STR& delim = ";") {
		LOCK_INSTANCE;
		toml::value* node = nullptr;
		if (!Resolve(key, node, false))
			return "";
		if (!node->is_table()) {
			mLastErr = "Value is not a table: " + key;
			return "";
		}
		std::vector<BV_STR> keys;
		for (const auto& entry : node->as_table())
			keys.push_back(entry.first);
		std::sort(keys.begin(), keys.end());
		BV_STR result;
		for (size_t i = 0; i < keys.size(); i++)
			result += (i ? delim : "") + keys[i];
		return result;
	}

	BV_STR Error() {
		LOCK_INSTANCE;
		return mLastErr;
	}

	BV_BOOL ErrorFaced() {
		LOCK_INSTANCE;
		return !mLastErr.empty();
	}

	BV_BOOL ClearError() {
		LOCK_INSTANCE;
		mLastErr.clear();
		return true;
	}

private:
	toml::value mDocument{ toml::table{} };
	BV_STR mFilePath;
	BV_STR mLastErr = "";
	BV_INT mCurrentInstanceID = 0;
	BV_BOOL mIsInit = false;
	static inline std::unordered_map<BV_INT, std::shared_ptr<TOMLInterface>> mInstances;
	static inline std::mutex mInstancesMutex;
	static inline std::mutex mFileMutex;
	std::recursive_mutex mMutex;

	explicit TOMLInterface(const BV_INT& ID, const BV_STR& filepath)
		: mFilePath(filepath), mCurrentInstanceID(ID) {
	}

	BV_BOOL Init() {
		BV_INT id = RequestFilePathValidation(mFilePath);
		BV_BOOL ok = Collect(id);
		ReleaseFileProcessingRequest(id);
		if (!ok)
			return false;
		id = RequestDirectoryExistenceCheck(mFilePath);
		ok = Collect(id);
		BV_BOOL isDirectory = RequestedDirectoryExistenceCheck(id);
		ReleaseFileProcessingRequest(id);
		if (ok && isDirectory)
			mLastErr = "Path is a directory: " + mFilePath;
		mIsInit = ok && !isDirectory;
		return mIsInit;
	}

	BV_BOOL Collect(const BV_INT& id) {
		if (!RequestedFileProcessHasError(id))
			return true;
		mLastErr = FileStatusToStatusString(RequestedFileProcessError(id));
		return false;
	}

	BV_BOOL Split(const BV_STR& text, const BV_STR& delim, std::vector<BV_STR>& out) {
		if (delim.empty())
			return false;
		size_t start = 0;
		size_t end = 0;
		while ((end = text.find(delim, start)) != BV_STR::npos) {
			out.push_back(text.substr(start, end - start));
			start = end + delim.size();
		}
		out.push_back(text.substr(start));
		return true;
	}

	BV_BOOL Resolve(const BV_STR& key, toml::value*& out, const BV_BOOL create) {
		RUN_IS_INIT_CHECK;
		out = &mDocument;
		if (key.empty() && !create)
			return true;
		std::vector<BV_STR> parts;
		Split(key, ".", parts);
		if (std::find(parts.begin(), parts.end(), "") != parts.end()) {
			mLastErr = "Invalid key: " + key;
			return false;
		}
		for (size_t i = 0; i < parts.size(); i++) {
			if (!out->is_table()) {
				mLastErr = "Invalid key: " + key;
				return false;
			}
			auto& table = out->as_table();
			if (!create && !table.count(parts[i])) {
				mLastErr = "Key not found: " + key;
				return false;
			}
			out = &table[parts[i]];
			if (create && out->is_empty() && i + 1 < parts.size())
				*out = toml::value{ toml::table{} };
		}
		return true;
	}

	BV_BOOL Set(const BV_STR& key, const toml::value& value) {
		toml::value* node = nullptr;
		if (!Resolve(key, node, true))
			return false;
		const auto comments = node->comments();
		*node = value;
		node->comments() = comments;
		return true;
	}

	BV_BOOL IsBlank(const toml::value& node) {
		return node.is_string() && node.as_string().empty();
	}

	BV_STR FillEmptyValues(BV_STR text) {
		if (text.rfind("\xEF\xBB\xBF", 0) == 0)
			text.erase(0, 3);
		BV_STR result, quote;
		int depth = 0;
		std::vector<BV_STR> lines;
		Split(text, "\n", lines);
		for (auto& line : lines) {
			const BV_BOOL top = depth == 0 && quote.empty();
			size_t end = line.size();
			BV_BOOL hasEquals = false;
			for (size_t i = 0; i < line.size(); i++) {
				const char c = line[i];
				if (!quote.empty()) {
					if (c == '\\' && quote[0] == '"')
						i++;
					else if (line.compare(i, quote.size(), quote) == 0) {
						i += quote.size() - 1;
						quote.clear();
					}
				}
				else if (c == '"' || c == '\'') {
					quote = BV_STR(line.compare(i, 3, BV_STR(3, c)) == 0 ? 3 : 1, c);
					i += quote.size() - 1;
				}
				else if (c == '#') {
					end = i;
					break;
				}
				else if (c == '[' || c == '{')
					depth++;
				else if (c == ']' || c == '}')
					depth--;
				else if (c == '=')
					hasEquals = true;
			}
			const size_t first = line.find_first_not_of(" \t\r");
			if (top && quote.empty() && first < end && line[first] != '[') {
				const size_t last = line.find_last_not_of(" \t\r", end - 1);
				if (!hasEquals)
					line.insert(last + 1, " = \"\"");
				else if (line[last] == '=')
					line.insert(last + 1, " \"\"");
			}
			result += line + "\n";
		}
		return result;
	}
};

#endif
