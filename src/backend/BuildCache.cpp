#include "BuildCache.h"
#include <algorithm>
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

	constexpr const char* kCacheEntries[] = { "module", "shim", "exe", "thinlto" };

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

BuildCache::BuildCache(std::filesystem::path root, bool fresh)
	: mRoot(std::move(root)), mFresh(fresh)
{
}

bool BuildCache::Find(const std::string& kind, const std::string& key, const std::string& ext,
					  std::filesystem::path& out) const
{
	if (!Enabled() || mFresh)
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
		if (!std::filesystem::exists(finalPath, ignored))
			return false;
	}
	mStores.fetch_add(1, std::memory_order_relaxed);
	out = finalPath;
	return true;
}

void BuildCache::Clear() const
{
	if (!Enabled())
		return;
	std::error_code ignored;
	for (const char* entry : kCacheEntries) {
		std::filesystem::remove_all(mRoot / entry, ignored);
	}
}

void BuildCache::CollectGarbage(std::uintmax_t maxBytes) const
{
	if (!Enabled())
		return;

	struct Entry {
		std::filesystem::path path;
		std::uintmax_t size;
		std::filesystem::file_time_type mtime;
	};

	std::vector<Entry> entries;
	std::uintmax_t total = 0;

	for (const char* name : kCacheEntries) {
		std::error_code ec;
		for (std::filesystem::recursive_directory_iterator it(mRoot / name, ec), end;
			 !ec && it != end;
			 it.increment(ec)) {
			std::error_code statEc;
			if (!it->is_regular_file(statEc) || statEc)
				continue;
			const std::uintmax_t size = it->file_size(statEc);
			if (statEc)
				continue;
			const std::filesystem::file_time_type mtime = it->last_write_time(statEc);
			if (statEc)
				continue;
			entries.push_back({ it->path(), size, mtime });
			total += size;
		}
	}

	if (total <= maxBytes)
		return;

	std::sort(entries.begin(), entries.end(),
			  [](const Entry& left, const Entry& right) { return left.mtime < right.mtime; });

	std::uintmax_t removed = 0;
	std::error_code ignored;
	for (const Entry& entry : entries) {
		if (total - removed <= maxBytes)
			break;
		if (std::filesystem::remove(entry.path, ignored))
			removed += entry.size;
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
