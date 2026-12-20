#pragma once
#include <stdexcept>
#include <string>

// C++ side of native_user.byt and native_user_throw.byt.
// Only long long, double, bool and std::string cross the border.

inline long long twice(long long a) { return a * 2; }

inline double halve(double x) { return x / 2.0; }

inline bool isEven(long long n) { return n % 2 == 0; }

inline std::string shout(const std::string& s) { return s + "!"; }

inline long long checkedDiv(long long a, long long b)
{
	if (b == 0)
		throw std::runtime_error("checkedDiv: divide by zero");
	return a / b;
}
