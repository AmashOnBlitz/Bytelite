#ifndef BUILDCACHE_H
#define BUILDCACHE_H

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

class BuildCache {
public:
	explicit BuildCache(std::filesystem::path root, bool fresh = false);

	bool Enabled() const { return !mRoot.empty(); }
	const std::filesystem::path& Root() const { return mRoot; }

	bool Find(const std::string& kind, const std::string& key, const std::string& ext,
			  std::filesystem::path& out) const;

	bool Store(const std::string& kind, const std::string& key, const std::string& ext,
			   const std::string& bytes, std::filesystem::path& out) const;

	void Clear() const;
	void CollectGarbage(std::uintmax_t maxBytes) const;
	long long Stores() const { return mStores.load(); }

	static std::string HashText(const std::string& text);
	static std::string HashFile(const std::filesystem::path& path, bool& ok);
	static std::string CombineHashes(const std::vector<std::string>& parts);

private:
	std::filesystem::path mRoot;
	bool mFresh = false;
	mutable std::atomic<long long> mStores{0};
};

#endif // !BUILDCACHE_H
