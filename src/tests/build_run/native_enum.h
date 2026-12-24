#pragma once
#include <string>

enum class FILESTATUS : int {
	SUCCESS = 0,
	PENDING = 1,
	NOT_FOUND = 2,
	IO_ERROR = 3
};

struct Size {
	long long width;
	double height;
};

inline FILESTATUS check(const std::string& path)
{
	if (path.empty()) return FILESTATUS::NOT_FOUND;
	return FILESTATUS::SUCCESS;
}

inline long long codeOf(FILESTATUS status)
{
	return static_cast<long long>(status);
}

inline Size make(long long width, double height)
{
	return Size{ width, height };
}

inline double area(const Size& s)
{
	return static_cast<double>(s.width) * s.height;
}

inline Size grow(const Size& s, long long by)
{
	return Size{ s.width + by, s.height };
}
