#include "Diagnostic.h"

const char* StageName(Stage stage)
{
	if (stage == Stage::Lexer)
		return "lexer";
	if (stage == Stage::Parser)
		return "parser";
	if (stage == Stage::Semantic)
		return "semantic";
	if (stage == Stage::Codegen)
		return "codegen";

	return "runtime";
}

void DiagnosticList::Add(Stage stage, const std::string& file, int line, int column, const std::string& message)
{
	const std::lock_guard<std::mutex> guard(mMutex);
	mItems.push_back(
		{ stage,
		file,
		line,
		column,
		message
		});
}

void DiagnosticList::AddWarning(Stage stage, const std::string& file, int line, int column, const std::string& message)
{
	const std::lock_guard<std::mutex> guard(mMutex);
	mItems.push_back({ stage, file, line, column, message, true });
}

void DiagnosticList::AddSource(const std::string& file, const std::string& text)
{
	const std::lock_guard<std::mutex> guard(mMutex);
	mSources[file] = text;
}

static std::string GetSourceLine(const std::string& source, int lineNumber)
{
	std::size_t start = 0;
	for (int current = 1; current < lineNumber; current++) {
		std::size_t newline = source.find('\n', start);
		if (newline == std::string::npos) return "";
		start = newline + 1;
	}
	std::size_t end = source.find('\n', start);
	if (end == std::string::npos) end = source.size();

	std::string line = source.substr(start, end - start);
	if (!line.empty() && line.back() == '\r') line.pop_back();
	return line;
}

void DiagnosticList::Print(std::ostream& out, const std::string& source) const
{
	for (const Diagnostic& d : mItems) {
		out << d.file << ":" << d.line << ":" << d.column
			<< (d.isWarning ? ": warning [" : ": error [") << StageName(d.stage) << "]: " << d.message << "\n";

		auto found = mSources.find(d.file);
		std::string text = GetSourceLine(found != mSources.end() ? found->second : source, d.line);
		if (text.empty()) continue;

		out << "  " << text << "\n  ";
		for (int i = 0; i < d.column - 1 && i < static_cast<int>(text.size()); i++) {
			out << (text[i] == '\t' ? '\t' : ' ');
		}
		out << "^\n";
	}
}