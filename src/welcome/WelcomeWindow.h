#ifndef WELCOME_WINDOW_H
#define WELCOME_WINDOW_H
#ifdef _WIN32
#include <filesystem>
#include <string>

namespace bytelite::welcome {
	struct WelcomeInfo {
		std::string languageName;
		std::string cliName;
		std::string version;
		std::string fileExtension;
		std::filesystem::path binDir;
		std::filesystem::path rootDir;
	};

	bool IsStandaloneLaunch();
	int Show(const WelcomeInfo& info);
}
#endif // _WIN32
#endif // !WELCOME_WINDOW_H