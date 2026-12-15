#ifndef MATHNATIVE_H
#define MATHNATIVE_H
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>
#include "../../runtime/NativeRegistry.h"

namespace bytevite::math {

	inline long long Abs(long long x) {
		if (x == std::numeric_limits<long long>::min())
			throw NativeError{ "abs: integer overflow" };
		return x < 0 ? -x : x;
	}

	inline double Abs(double x) {
		return std::fabs(x);
	}

	inline long long RoundToInt(double x) {
		if (std::isnan(x) || std::isinf(x))
			throw NativeError{ "roundToInt: argument must be finite" };
		double r = std::round(x);
		if (r < static_cast<double>(std::numeric_limits<long long>::min()) ||
			r > static_cast<double>(std::numeric_limits<long long>::max()))
			throw NativeError{ "roundToInt: result out of range" };
		return static_cast<long long>(r);
	}

	inline long long RintToInt(double x) {
		if (std::isnan(x) || std::isinf(x))
			throw NativeError{ "rintToInt: argument must be finite" };
		double r = std::rint(x);
		if (r < static_cast<double>(std::numeric_limits<long long>::min()) ||
			r > static_cast<double>(std::numeric_limits<long long>::max()))
			throw NativeError{ "rintToInt: result out of range" };
		return static_cast<long long>(r);
	}

	inline double Ldexp(double x, long long exp) {
		if (exp < std::numeric_limits<int>::min() ||
			exp > std::numeric_limits<int>::max())
			throw NativeError{ "ldexp: exponent out of range" };
		return std::ldexp(x, static_cast<int>(exp));
	}

	inline long long Clamp(long long x, long long lo, long long hi) {
		if (lo > hi)
			throw NativeError{ "clamp: low > high" };
		return x < lo ? lo : (x > hi ? hi : x);
	}

	inline double Clamp(double x, double lo, double hi) {
		if (lo > hi)
			throw NativeError{ "clamp: low > high" };
		return x < lo ? lo : (x > hi ? hi : x);
	}

	inline long long Min(long long a, long long b) { return a < b ? a : b; }
	inline long long Max(long long a, long long b) { return a > b ? a : b; }
	inline double Min(double a, double b) { return std::fmin(a, b); }
	inline double Max(double a, double b) { return std::fmax(a, b); }



	inline long long Gcd(long long a, long long b) {
		if (a == 0 && b == 0) return 0;
		long long aa = a < 0 ? -a : a;
		long long bb = b < 0 ? -b : b;
		return std::gcd<long long, long long>(aa, bb);
	}

	inline long long Lcm(long long a, long long b) {
		if (a == 0 || b == 0) return 0;
		long long aa = a < 0 ? -a : a;
		long long bb = b < 0 ? -b : b;
		return (aa / std::gcd<long long, long long>(aa, bb)) * bb;
	}

	inline long long Factorial(long long n) {
		if (n < 0) throw NativeError{ "factorial: argument must be non-negative" };
		if (n > 20) throw NativeError{ "factorial: argument too large (max 20)" };
		long long result = 1;
		for (long long i = 2; i <= n; ++i) result *= i;
		return result;
	}

	inline long long Midpoint(long long a, long long b) {
		return std::midpoint<long long>(a, b);
	}

	inline double Midpoint(double a, double b) {
		return std::midpoint<double>(a, b);
	}

	inline double Lerp(double a, double b, double t) {
		return std::lerp(a, b, t);
	}

	inline double DegToRad(double degrees) {
		return degrees * (std::numbers::pi_v<double> / 180.0);
	}

	inline double RadToDeg(double radians) {
		return radians * (180.0 / std::numbers::pi_v<double>);
	}

}  // namespace bytevite::math

#endif // !MATHNATIVE_H
