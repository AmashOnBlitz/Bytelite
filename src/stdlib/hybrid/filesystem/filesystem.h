#pragma once
#include <string>
#include <fstream>
#include <sstream>
#include <filesystem>
#include <system_error>
#include "runtime/NativeRegistry.h"

inline bool fileExists(const std::string& path) {
	std::error_code ec;
	return std::filesystem::exists(std::filesystem::path(path), ec);
}

inline bool isDirectory(const std::string& path) {
	std::error_code ec;
	return std::filesystem::is_directory(path, ec);
}

inline long long fileSize(const std::string& path)
{
	std::error_code ec;
	auto size = std::filesystem::file_size(path, ec);
	if (ec)
		throw NativeError{ "fileSize: " + ec.message() + " ('" + path + "')" };
	return static_cast<long long>(size);
}

inline std::string readFile(const std::string& path) {
	std::ifstream file(path, std::ios::binary);
	if (!file) {
		throw NativeError{ "readFile: cannot open '" + path + "'" };
	}
	std::stringstream buffer;
	buffer << file.rdbuf();
	return buffer.str();
}

inline bool writeFile(const std::string& path, const std::string& text) {
	std::ofstream file(path, std::ios::binary | std::ios::trunc);
	if (!file)
		return false;
	file << text;
	return static_cast<bool>(file);
}

inline bool appendFile(const std::string& path, const std::string& text)
{
	std::ofstream file(path, std::ios::binary | std::ios::app);
	if (!file) return false;
	file << text;
	return static_cast<bool>(file);
}

inline bool removeFile(const std::string& path) {
	std::error_code ec;
	return std::filesystem::remove(path, ec);
}

inline bool makeDirectory(const std::string& path) {
	std::error_code ec;
	std::filesystem::create_directories(path, ec);
	if (ec)
		return false;
	return std::filesystem::is_directory(path, ec);
}

inline std::string currentDirectory() {
	std::error_code ec;
	return std::filesystem::current_path(ec).string();
}
