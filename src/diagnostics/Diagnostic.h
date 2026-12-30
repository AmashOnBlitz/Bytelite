#ifndef DIAGNOSTIC_H
#define DIAGNOSTIC_H
#include <map>
#include <mutex>
#include <ostream>
#include <string>
#include <vector>

enum class Stage { 
	Lexer,
	Parser,
	Semantic,
	Codegen,
	Runtime 
};

const char* StageName(Stage stage);

struct Diagnostic {
	Stage stage;
	std::string file;
	int line;
	int column;
	std::string message;
	bool isWarning = false;
};

class DiagnosticList {
public:
	void Add(
		Stage stage,
		const std::string& file,
		int line,
		int column,
		const std::string& message
	);
	void AddWarning(
		Stage stage,
		const std::string& file,
		int line,
		int column,
		const std::string& message
	);
	void AddSource(
		const std::string& file,
		const std::string& text
	);
	bool HasErrors() const {
		for (const Diagnostic& item : mItems) {
			if (!item.isWarning)
				return true;
		}
		return false;
	}
	std::size_t Count() const { 
		return mItems.size(); 
	}
	const std::vector<Diagnostic>& Items() const {
		return mItems; 
	}
	void Print(
		std::ostream& out,
		const std::string& source
	) const;

private:
	mutable std::mutex mMutex;
	std::vector<Diagnostic> mItems;
	std::map<std::string, std::string> mSources;
};

#endif // !DIAGNOSTIC_H