#include "MathLibrary.h"
#include "MathNative.h"
#include "../../runtime/NativeLibrary.h"
#include "../../semantic/TypeTable.h"
#include "../../runtime/Value.h"
#include "../../runtime/NativeRegistry.h"

void RegisterMathLibrary(NativeRegistry& registry, TypeTable& types) {
	NativeLibrary math(registry, types, "math", "<cmath>;\"stdlib/maths/MathNative.h\"", "std::");
	const Type* F = types.Float();

	math.Constant("pi", F, Value::Float(std::numbers::pi_v<double>), "std::numbers::pi");
	math.Constant("e", F, Value::Float(std::numbers::e_v<double>), "std::numbers::e");
	math.Constant("tau", F, Value::Float(2.0 * std::numbers::pi_v<double>), "(2.0 * std::numbers::pi)");
	math.Constant("phi", F, Value::Float(std::numbers::phi_v<double>), "std::numbers::phi");
	math.Constant("sqrt2", F, Value::Float(std::numbers::sqrt2_v<double>), "std::numbers::sqrt2");
	math.Constant("sqrt3", F, Value::Float(std::numbers::sqrt3_v<double>), "std::numbers::sqrt3");
	math.Constant("inv_sqrt3", F, Value::Float(std::numbers::inv_sqrt3_v<double>), "std::numbers::inv_sqrt3");
	math.Constant("inv_pi", F, Value::Float(std::numbers::inv_pi_v<double>), "std::numbers::inv_pi");
	math.Constant("inv_sqrtpi", F, Value::Float(std::numbers::inv_sqrtpi_v<double>), "std::numbers::inv_sqrtpi");
	math.Constant("ln2", F, Value::Float(std::numbers::ln2_v<double>), "std::numbers::ln2");
	math.Constant("ln10", F, Value::Float(std::numbers::ln10_v<double>), "std::numbers::ln10");
	math.Constant("log2e", F, Value::Float(std::numbers::log2e_v<double>), "std::numbers::log2e");
	math.Constant("log10e", F, Value::Float(std::numbers::log10e_v<double>), "std::numbers::log10e");
	math.Constant("egamma", F, Value::Float(std::numbers::egamma_v<double>), "std::numbers::egamma");
	math.Constant("inf", F, Value::Float(std::numeric_limits<double>::infinity()), "std::numeric_limits<double>::infinity()");
	math.Constant("nan", F, Value::Float(std::numeric_limits<double>::quiet_NaN()), "std::numeric_limits<double>::quiet_NaN()");

	math.Function("sin", static_cast<double(*)(double)>(std::sin));
	math.Function("cos", static_cast<double(*)(double)>(std::cos));
	math.Function("tan", static_cast<double(*)(double)>(std::tan));
	math.Function("asin", static_cast<double(*)(double)>(std::asin));
	math.Function("acos", static_cast<double(*)(double)>(std::acos));
	math.Function("atan", static_cast<double(*)(double)>(std::atan));
	math.Function("atan2", static_cast<double(*)(double, double)>(std::atan2));

	math.Function("sinh", static_cast<double(*)(double)>(std::sinh));
	math.Function("cosh", static_cast<double(*)(double)>(std::cosh));
	math.Function("tanh", static_cast<double(*)(double)>(std::tanh));
	math.Function("asinh", static_cast<double(*)(double)>(std::asinh));
	math.Function("acosh", static_cast<double(*)(double)>(std::acosh));
	math.Function("atanh", static_cast<double(*)(double)>(std::atanh));

	math.Function("pow", static_cast<double(*)(double, double)>(std::pow));
	math.Function("sqrt", static_cast<double(*)(double)>(std::sqrt));
	math.Function("cbrt", static_cast<double(*)(double)>(std::cbrt));
	math.Function("exp", static_cast<double(*)(double)>(std::exp));
	math.Function("exp2", static_cast<double(*)(double)>(std::exp2));
	math.Function("expm1", static_cast<double(*)(double)>(std::expm1));
	math.Function("log", static_cast<double(*)(double)>(std::log));
	math.Function("log2", static_cast<double(*)(double)>(std::log2));
	math.Function("log10", static_cast<double(*)(double)>(std::log10));
	math.Function("log1p", static_cast<double(*)(double)>(std::log1p));
	math.Function("hypot", static_cast<double(*)(double, double)>(std::hypot));
	math.FunctionAs("hypot3", "std::hypot", static_cast<double(*)(double, double, double)>(std::hypot));

	math.Function("ceil", static_cast<double(*)(double)>(std::ceil));
	math.Function("floor", static_cast<double(*)(double)>(std::floor));
	math.Function("trunc", static_cast<double(*)(double)>(std::trunc));
	math.Function("round", static_cast<double(*)(double)>(std::round));
	math.Function("nearbyint", static_cast<double(*)(double)>(std::nearbyint));
	math.Function("rint", static_cast<double(*)(double)>(std::rint));
	math.FunctionAs("roundToInt", "bytevite::math::RoundToInt", bytevite::math::RoundToInt);
	math.FunctionAs("rintToInt", "bytevite::math::RintToInt", bytevite::math::RintToInt);
	math.FunctionAs("llround", "bytevite::math::RoundToInt", bytevite::math::RoundToInt);
	math.FunctionAs("llrint", "bytevite::math::RintToInt", bytevite::math::RintToInt);

	math.Function("fabs", static_cast<double(*)(double)>(std::fabs));
	math.Function("fmod", static_cast<double(*)(double, double)>(std::fmod));
	math.Function("remainder", static_cast<double(*)(double, double)>(std::remainder));
	math.Function("fma", static_cast<double(*)(double, double, double)>(std::fma));
	math.Function("fmin", static_cast<double(*)(double, double)>(std::fmin));
	math.Function("fmax", static_cast<double(*)(double, double)>(std::fmax));
	math.Function("fdim", static_cast<double(*)(double, double)>(std::fdim));
	math.Function("copysign", static_cast<double(*)(double, double)>(std::copysign));
	math.Function("nextafter", static_cast<double(*)(double, double)>(std::nextafter));
	math.FunctionAs("ldexp", "bytevite::math::Ldexp", bytevite::math::Ldexp);
	math.Function("scalbn", static_cast<double(*)(double, int)>(std::scalbn));

	math.Function("isnan", static_cast<bool(*)(double)>(std::isnan));
	math.Function("isinf", static_cast<bool(*)(double)>(std::isinf));
	math.Function("isfinite", static_cast<bool(*)(double)>(std::isfinite));
	math.Function("isnormal", static_cast<bool(*)(double)>(std::isnormal));
	math.Function("signbit", static_cast<bool(*)(double)>(std::signbit));

	math.Function("erf", static_cast<double(*)(double)>(std::erf));
	math.Function("erfc", static_cast<double(*)(double)>(std::erfc));
	math.Function("tgamma", static_cast<double(*)(double)>(std::tgamma));
	math.Function("lgamma", static_cast<double(*)(double)>(std::lgamma));

	math.FunctionAs("abs", "bytevite::math::Abs", static_cast<long long(*)(long long)>(bytevite::math::Abs));
	math.FunctionAs("gcd", "bytevite::math::Gcd", bytevite::math::Gcd);
	math.FunctionAs("lcm", "bytevite::math::Lcm", bytevite::math::Lcm);
	math.FunctionAs("factorial", "bytevite::math::Factorial", bytevite::math::Factorial);
	math.FunctionAs("clamp", "bytevite::math::Clamp", static_cast<long long(*)(long long, long long, long long)>(bytevite::math::Clamp));
	math.FunctionAs("min", "bytevite::math::Min", static_cast<long long(*)(long long, long long)>(bytevite::math::Min));
	math.FunctionAs("max", "bytevite::math::Max", static_cast<long long(*)(long long, long long)>(bytevite::math::Max));
	math.FunctionAs("midpoint", "bytevite::math::Midpoint", static_cast<long long(*)(long long, long long)>(bytevite::math::Midpoint));

	math.FunctionAs("abs", "bytevite::math::Abs", static_cast<double(*)(double)>(bytevite::math::Abs));
	math.FunctionAs("min", "bytevite::math::Min", static_cast<double(*)(double, double)>(bytevite::math::Min));
	math.FunctionAs("max", "bytevite::math::Max", static_cast<double(*)(double, double)>(bytevite::math::Max));
	math.FunctionAs("clamp", "bytevite::math::Clamp", static_cast<double(*)(double, double, double)>(bytevite::math::Clamp));
	math.FunctionAs("midpoint", "bytevite::math::Midpoint", static_cast<double(*)(double, double)>(bytevite::math::Midpoint));

	math.FunctionAs("lerp", "bytevite::math::Lerp", bytevite::math::Lerp);
	math.FunctionAs("deg_to_rad", "bytevite::math::DegToRad", bytevite::math::DegToRad);
	math.FunctionAs("rad_to_deg", "bytevite::math::RadToDeg", bytevite::math::RadToDeg);
}