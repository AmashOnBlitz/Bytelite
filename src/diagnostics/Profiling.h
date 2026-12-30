#ifndef PROFILING_H
#define PROFILING_H

#include <chrono>
#include <cstdlib>
#include <map>
#include <mutex>
#include <ostream>
#include <string>

namespace bytevite::profile {

inline std::mutex& Mutex() {
	static std::mutex m;
	return m;
}

struct StageData {
	std::chrono::steady_clock::duration total{};
	long long count = 0;
};

inline std::map<std::string, StageData>& Stages() {
	static std::map<std::string, StageData> s;
	return s;
}

inline bool& Enabled() {
	static bool e = false;
	return e;
}

inline std::string& Mode() {
	static std::string m;
	return m;
}

inline void EnableFromEnvironment() {
	static const bool done = [] {
		const char* env = std::getenv("BYTEVITE_PROFILE");
		Enabled() = env && *env && *env != '0';
		return true;
	}();
	(void)done;
}

inline void Add(const std::string& name, std::chrono::steady_clock::duration d) {
	if (!Enabled())
		return;
	std::lock_guard<std::mutex> lock(Mutex());
	StageData& s = Stages()[name];
	s.total += d;
	s.count++;
}

class Stage {
	std::string m_name;
	std::chrono::steady_clock::time_point m_start;
public:
	explicit Stage(const std::string& name)
		: m_name(name), m_start(std::chrono::steady_clock::now()) {}
	~Stage() {
		Add(m_name, std::chrono::steady_clock::now() - m_start);
	}
};

inline void Report(std::ostream& out) {
	if (!Enabled())
		return;
	std::lock_guard<std::mutex> lock(Mutex());
	using ms = std::chrono::duration<double, std::milli>;
	double total = 0;
	if (!Mode().empty())
		out << "profile mode " << Mode() << '\n';
	for (const auto& entry : Stages()) {
		const double v = ms(entry.second.total).count();
		if (entry.first == "total") {
			total = v;
			continue;
		}
		out << "profile " << entry.first << ' ' << v << " ms";
		if (entry.second.count > 1)
			out << " (" << entry.second.count << "x)";
		out << '\n';
	}
	out << "profile total " << total << " ms (wall clock)\n";
}

}

#define BYTEVITE_PROFILE_SCOPE(name) \
	bytevite::profile::Stage byteviteProfileScope_##__LINE__(name)

#endif // !PROFILING_H
