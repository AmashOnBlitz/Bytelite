#include "BuildCache.h"
#include <array>
#include <llvm/Support/SHA256.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/raw_ostream.h>
#include <fstream>
#ifdef _WIN32
#include <process.h>
#define GETPID() _getpid()
#else
#include <unistd.h>
#define GETPID() getpid()
#endif

namespace {

	std::string ToHex(const std::array<uint8_t, 32>& digest)
	{
		static const char* digits = "0123456789abcdef";
		std::string out;
		out.reserve(digest.size() * 2);
		for (uint8_t byte : digest) {
			out += digits[byte >> 4];
			out += digits[byte & 0xF];
		}
		return out;
	}

}

BuildCache::BuildCache(std::filesystem::path root)
	: mRoot(std::move(root))
{
}

bool BuildCache::Find(const std::string& kind, const std::string& key, const std::string& ext,
					  std::filesystem::path& out) const
{
	if (!Enabled())
		return false;
	out = mRoot / kind / (key + ext);
	std::error_code ec;
	return std::filesystem::exists(out, ec) && !ec;
}

bool BuildCache::Store(const std::string& kind, const std::string& key, const std::string& ext,
					   const std::string& bytes, std::filesystem::path& out) const
{
	if (!Enabled())
		return false;
	const std::filesystem::path dir = mRoot / kind;
	const std::filesystem::path finalPath = dir / (key + ext);

	std::error_code ec;
	std::filesystem::create_directories(dir, ec);
	if (ec)
		return false;

	std::filesystem::path temp = dir / (key + ".tmp" + std::to_string(GETPID()) + "-"
										+ std::to_string(reinterpret_cast<uintptr_t>(&bytes)) + ext);
	{
		std::ofstream file(temp, std::ios::binary | std::ios::trunc);
		if (!file)
			return false;
		file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
		if (!file)
			return false;
	}
	std::filesystem::rename(temp, finalPath, ec);
	if (ec) {
		std::error_code ignored;
		std::filesystem::remove(temp, ignored);
	}
	out = finalPath;
	return true;
}

void BuildCache::Clear() const
{
	if (!Enabled())
		return;
	std::error_code ignored;
	for (const char* entry : { "module", "shim", "exe", "thinlto" }) {
		std::filesystem::remove_all(mRoot / entry, ignored);
	}
}

std::string BuildCache::HashText(const std::string& text)
{
	return ToHex(llvm::SHA256::hash(
		llvm::ArrayRef(reinterpret_cast<const uint8_t*>(text.data()), text.size())));
}

std::string BuildCache::HashFile(const std::filesystem::path& path, bool& ok)
{
	ok = false;
	llvm::ErrorOr<std::unique_ptr<llvm::MemoryBuffer>> buffer =
		llvm::MemoryBuffer::getFileOrSTDIN(path.string(), -1);
	if (!buffer)
		return {};
	llvm::StringRef data = buffer.get()->getBuffer();
	ok = true;
	return HashText(data.str());
}

std::string BuildCache::CombineHashes(const std::vector<std::string>& parts)
{
	std::string joined;
	joined.reserve(parts.size() * 68);
	for (const std::string& part : parts) {
		joined += part;
		joined += '\n';
	}
	return HashText(joined);
}
