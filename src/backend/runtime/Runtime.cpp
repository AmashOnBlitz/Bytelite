#include "Runtime.h"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <setjmp.h>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <signal.h>
#include <sys/resource.h>
#include <unistd.h>
#endif

namespace {

	const char STACK_MESSAGE[] = "runtime error: stack overflow (recursion too deep)\n";

#ifdef _WIN32
	LONG CALLBACK OnStackOverflow(EXCEPTION_POINTERS* info)
	{
		if (info->ExceptionRecord->ExceptionCode != EXCEPTION_STACK_OVERFLOW)
			return EXCEPTION_CONTINUE_SEARCH;
		std::fflush(stdout);
		DWORD written = 0;
		WriteFile(GetStdHandle(STD_ERROR_HANDLE), STACK_MESSAGE, sizeof(STACK_MESSAGE) - 1, &written, nullptr);
		ExitProcess(70);
	}
#else
	char* gStackLow = nullptr;

	void OnSegfault(int number, siginfo_t* info, void*)
	{
		const char* at = static_cast<const char*>(info->si_addr);
		const long long reach = 1024 * 1024;
		if (at > gStackLow - reach && at < gStackLow + reach) {
			std::fflush(stdout);
			const ssize_t ignored = write(2, STACK_MESSAGE, sizeof(STACK_MESSAGE) - 1);
			(void)ignored;
			_exit(70);
		}
		signal(number, SIG_DFL);
	}
#endif

	std::string_view View(const BlString* text) {
		return std::string_view(text->data, static_cast<std::size_t>(text->length));
	}

	std::string_view Trimmed(std::string_view view)
	{
		while (!view.empty() && std::isspace(static_cast<unsigned char>(view.front())))
			view.remove_prefix(1);
		while (!view.empty() && std::isspace(static_cast<unsigned char>(view.back())))
			view.remove_suffix(1);
		return view;
	}

	std::atomic<const BlString*> gValidation = nullptr;

	void ReportValidation(std::string_view message)
	{
		const BlString* location = gValidation;
		if (location && !message.starts_with("validate failed"))
			std::cerr << "in validate at " << View(location) << "\n";
	}

	void WatchValidations()
	{
		std::this_thread::sleep_for(std::chrono::seconds(55));
		std::cerr << "validate timed out at " << View(gValidation) << "\n";
		std::_Exit(70);
	}

	BlString* FromView(std::string_view view) {
		return MakeString(std::string(view));
	}

	struct JumpFrame {
		void* value;
		jmp_buf buffer;
	};

	const int MAX_JUMP_FRAMES = 64;
	JumpFrame gFrames[MAX_JUMP_FRAMES];
	int gFrameCount = 0;

	BlException gException;
	BlException* gActive = nullptr;

		BlError* MakeError(BlString* message)
		{
				auto* error = static_cast<BlError*>(bl_alloc(static_cast<long long>(sizeof(BlError))));
				error->message = message;
				return error;
		}

		[[noreturn]] void RaiseException(void* value, BlError* error, const char* kind)
		{
				std::cout.flush();
				gException.value = value;
				gException.error = error;
				gException.kind = kind;
				gException.line = bl_line;
				gActive = &gException;
				bl_active_exception = &gException;
				if (gFrameCount == 0) {
						std::cerr << "uncaught exception: " << View(error->message) << "\n";
						ReportValidation(View(error->message));
						std::exit(70);
				}
				longjmp(gFrames[gFrameCount - 1].buffer, 1);
		}
}

extern "C" {

	int bl_line = 0;
	BlException* bl_active_exception = nullptr;

	[[noreturn]] void bl_panic(const char* message, int line)
	{
				if (gFrameCount == 0) {
		std::cout.flush();
		std::cerr << "runtime error: " << message << " (line " << line << ")\n";
		ReportValidation(message);
		std::exit(70);
	}

				BlString* text = MakeString(std::string("runtime error: ") + message);
				BlError* error = MakeError(text);
				RaiseException(error, error, "Error");
		}

	[[noreturn]] void bl_native_panic(const char* message)
	{
		bl_panic(message, bl_line);
	}

	void bl_validate(const BlString* location)
	{
		if (!gValidation.exchange(location))
			std::thread(WatchValidations).detach();
	}

	void bl_guard_stack()
	{
#ifdef _WIN32
		ULONG reserve = 64 * 1024;
		SetThreadStackGuarantee(&reserve);
		AddVectoredExceptionHandler(1, OnStackOverflow);
#else
		rlimit limit{};
		if (getrlimit(RLIMIT_STACK, &limit) != 0 || limit.rlim_cur == RLIM_INFINITY)
			return;
		char here = 0;
		gStackLow = &here - limit.rlim_cur;

		static char spare[64 * 1024];
		stack_t stack{};
		stack.ss_sp = spare;
		stack.ss_size = sizeof(spare);
		sigaltstack(&stack, nullptr);

		struct sigaction action {};
		action.sa_sigaction = OnSegfault;
		action.sa_flags = SA_SIGINFO | SA_ONSTACK;
		sigaction(SIGSEGV, &action, nullptr);
#ifdef __APPLE__
		sigaction(SIGBUS, &action, nullptr);
#endif
#endif
	}

	void* bl_alloc(long long bytes)
	{
		void* memory = std::calloc(1, static_cast<std::size_t>(bytes));
		if (!memory)
			bl_panic("out of memory", bl_line);
		return memory;
	}

	void* bl_ref_resolve(const BlRef* ref, int line)
	{
		if (!ref->array)
			return ref->base;
		if (ref->index >= ref->array->length)
			bl_panic("ref points past the end of its array", line);
		return static_cast<char*>(ref->array->data)
			+ static_cast<std::size_t>(ref->index * ref->stride + ref->offset);
	}

	void bl_ref_check(const BlRef* ref, const void* passed, int line)
	{
		if (ref->array && bl_ref_resolve(ref, line) != passed)
			bl_panic("array was resized while one of its elements was passed by ref", line);
	}

	BlString* bl_str_concat(const BlString* a, const BlString* b)
	{
		const long long length = a->length + b->length;
		auto* result = static_cast<BlString*>(bl_alloc(static_cast<long long>(sizeof(long long)) + length + 1));
		result->length = length;
		std::memcpy(result->data, a->data, static_cast<std::size_t>(a->length));
		std::memcpy(result->data + a->length, b->data, static_cast<std::size_t>(b->length));
		return result;
	}

	BlArray* bl_array_new(long long length, long long elementSize)
	{
		auto* array = static_cast<BlArray*>(bl_alloc(static_cast<long long>(sizeof(BlArray))));
		array->length = length;
		array->capacity = length;
		if (length > 0)
			array->data = bl_alloc(length * elementSize);
		return array;
	}

	void bl_array_reserve(BlArray* array, long long capacity, long long elementSize)
	{
		if (capacity <= array->capacity)
			return;
		long long grow = array->capacity * 2;
		if (grow < capacity) grow = capacity;
		if (grow < 8) grow = 8;
		void* fresh = bl_alloc(grow * elementSize);
		if (array->length > 0)
			std::memcpy(fresh, array->data, static_cast<std::size_t>(array->length * elementSize));
		array->data = fresh;
		array->capacity = grow;
	}

	void bl_array_push(BlArray* array, const void* element, long long elementSize)
	{
		bl_array_reserve(array, array->length + 1, elementSize);
		std::memcpy(static_cast<char*>(array->data) + static_cast<std::size_t>(array->length * elementSize),
				element, static_cast<std::size_t>(elementSize));
		array->length++;
	}

	void bl_array_pop(BlArray* array, void* out, long long elementSize)
	{
		if (array->length <= 0)
			bl_panic("pop on an empty array", bl_line);
		array->length--;
		std::memcpy(out,
			static_cast<char*>(array->data) + static_cast<std::size_t>(array->length * elementSize),
			static_cast<std::size_t>(elementSize));
	}

	void bl_array_insert(BlArray* array, long long index, const void* element, long long elementSize)
	{
		if (index < 0 || index > array->length)
			bl_panic("insert index out of range", bl_line);
		bl_array_reserve(array, array->length + 1, elementSize);
		char* base = static_cast<char*>(array->data);
		std::memmove(base + static_cast<std::size_t>((index + 1) * elementSize),
				base + static_cast<std::size_t>(index * elementSize),
				static_cast<std::size_t>((array->length - index) * elementSize));
		std::memcpy(base + static_cast<std::size_t>(index * elementSize),
				element, static_cast<std::size_t>(elementSize));
		array->length++;
	}

	void bl_array_remove(BlArray* array, long long index, long long elementSize)
	{
		if (index < 0 || index >= array->length)
			bl_panic("remove index out of range", bl_line);
		char* base = static_cast<char*>(array->data);
		std::memmove(base + static_cast<std::size_t>(index * elementSize),
				base + static_cast<std::size_t>((index + 1) * elementSize),
				static_cast<std::size_t>((array->length - index - 1) * elementSize));
		array->length--;
	}

	void bl_array_resize(BlArray* array, long long newLength, long long elementSize)
	{
		if (newLength < 0)
			bl_panic("negative array size", bl_line);
		if (newLength > array->capacity) {
			bl_array_reserve(array, newLength, elementSize);
			char* base = static_cast<char*>(array->data);
			std::memset(base + static_cast<std::size_t>(array->length * elementSize),
					0, static_cast<std::size_t>((newLength - array->length) * elementSize));
		}
		else if (newLength > array->length) {
			char* base = static_cast<char*>(array->data);
			std::memset(base + static_cast<std::size_t>(array->length * elementSize),
					0, static_cast<std::size_t>((newLength - array->length) * elementSize));
		}
		array->length = newLength;
	}

	BlArray* bl_array_concat(const BlArray* a, const BlArray* b, long long elementSize)
	{
		BlArray* result = bl_array_new(a->length + b->length, elementSize);
		if (a->length > 0)
			std::memcpy(result->data, a->data, static_cast<std::size_t>(a->length * elementSize));
		if (b->length > 0)
			std::memcpy(static_cast<char*>(result->data) + static_cast<std::size_t>(a->length * elementSize),
					b->data, static_cast<std::size_t>(b->length * elementSize));
		return result;
	}

	bool bl_str_eq(const BlString* a, const BlString* b)
	{
		return a->length == b->length
			&& std::memcmp(a->data, b->data, static_cast<std::size_t>(a->length)) == 0;
	}

	BlArray* bl_array_slice(const BlArray* array, long long start, long long end, long long elementSize)
	{
		if (start < 0 || end > array->length || start > end)
			bl_panic("slice out of range", bl_line);

		BlArray* result = bl_array_new(end - start, elementSize);
		if (end > start) {
			std::memcpy(result->data,
				static_cast<const char*>(array->data) + static_cast<std::size_t>(start * elementSize),
				static_cast<std::size_t>((end - start) * elementSize));
		}
		return result;
	}

	void bl_array_reverse(BlArray* array, long long elementSize)
	{
		char* base = static_cast<char*>(array->data);
		long long left = 0;
		long long right = array->length - 1;
		while (left < right) {
			char* a = base + static_cast<std::size_t>(left * elementSize);
			char* b = base + static_cast<std::size_t>(right * elementSize);
			std::swap_ranges(a, a + elementSize, b);
			left++;
			right--;
		}
	}

	void bl_array_sort_int(BlArray* array)
	{
		if (array->length < 2)
			return;

		long long* first = static_cast<long long*>(array->data);
		std::sort(first, first + array->length);
	}

	void bl_array_sort_float(BlArray* array)
	{
		if (array->length < 2)
			return;

		double* first = static_cast<double*>(array->data);
		std::sort(first, first + array->length, [](double x, double y) {
			if (std::isnan(x))
				return false;
			if (std::isnan(y))
				return true;
			return x < y;
		});
	}

	void bl_array_sort_str(BlArray* array)
	{
		if (array->length < 2) return;

		BlString** first = static_cast<BlString**>(array->data);
		std::stable_sort(first, first + array->length, [](const BlString* a, const BlString* b) {
			return bl_str_compare(a, b) < 0;
		});
	}

	long long bl_str_compare(const BlString* a, const BlString* b)
	{
		const int order = View(a).compare(View(b));
		if (order == 0)
			return 0;
		return order < 0 ? -1 : 1;
	}

	BlString* bl_str_at(const BlString* text, long long index)
	{
		if (index < 0 || index >= text->length)
			bl_panic("string index out of range", bl_line);

		return FromView(View(text).substr(static_cast<std::size_t>(index), 1));
	}

	BlString* bl_str_sub(const BlString* text, long long start, long long end)
	{
		if (start < 0 || end > text->length || start > end)
			bl_panic("substring out of range", bl_line);

		return FromView(View(text).substr(
			static_cast<std::size_t>(start),
			static_cast<std::size_t>(end - start)
		));
	}

	long long bl_str_index_of(const BlString* text, const BlString* part)
	{
		const std::size_t at = View(text).find(View(part));
		return at == std::string_view::npos ? -1 : static_cast<long long>(at);
	}

	bool bl_str_starts_with(const BlString* text, const BlString* part) {
		return View(text).starts_with(View(part));
	}

	bool bl_str_ends_with(const BlString* text, const BlString* part) {
		return View(text).ends_with(View(part));
	}

	BlString* bl_str_trim(const BlString* text)
	{
		return FromView(Trimmed(View(text)));
	}

	BlString* bl_str_upper(const BlString* text)
	{
		std::string out = ToStd(text);
		for (char& c : out)
			c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
		return MakeString(out);
	}

	BlString* bl_str_lower(const BlString* text)
	{
		std::string out = ToStd(text);
		for (char& c : out)
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		return MakeString(out);
	}

	BlString* bl_str_replace(const BlString* text, const BlString* from, const BlString* to)
	{
		std::string out = ToStd(text);
		const std::string oldPart = ToStd(from);
		const std::string newPart = ToStd(to);

		if (oldPart.empty())
			return MakeString(out);

		std::size_t at = out.find(oldPart);
		while (at != std::string::npos) {
			out.replace(at, oldPart.size(), newPart);
			at = out.find(oldPart, at + newPart.size());
		}
		return MakeString(out);
	}

	BlArray* bl_str_split(const BlString* text, const BlString* separator)
	{
		BlArray* result = bl_array_new(0, sizeof(BlString*));
		const std::string_view view = View(text);
		const std::string_view sep = View(separator);

		auto add = [&](std::string_view piece) {
			BlString* item = FromView(piece);
			bl_array_push(result, &item, sizeof(BlString*));
		};

		if (sep.empty()) {
			for (std::size_t i = 0; i < view.size(); i++)
				add(view.substr(i, 1));
			return result;
		}

		std::size_t start = 0;
		std::size_t at = view.find(sep);
		while (at != std::string_view::npos) {
			add(view.substr(start, at - start));
			start = at + sep.size();
			at = view.find(sep, start);
		}
		add(view.substr(start));
		return result;
	}

	BlString* bl_str_join(const BlArray* parts, const BlString* separator)
	{
		BlString** items = static_cast<BlString**>(parts->data);
		std::string out;
		for (long long i = 0; i < parts->length; i++) {
			if (i > 0) out += View(separator);
			out += View(items[i]);
		}
		return MakeString(out);
	}

	bool bl_try_parse_int(const BlString* text, long long* out)
	{
		std::string_view view = Trimmed(View(text));
		if (!view.empty() && view.front() == '+') {
			view.remove_prefix(1);
			if (!view.empty() && view.front() == '-')
				return false;
		}
		if (view.empty())
			return false;

		long long value = 0;
		const char* last = view.data() + view.size();
		auto result = std::from_chars(view.data(), last, value);
		if (result.ec != std::errc{} || result.ptr != last)
			return false;

		*out = value;
		return true;
	}

	bool bl_try_parse_float(const BlString* text, double* out)
	{
		std::string_view view = Trimmed(View(text));
		if (!view.empty() && view.front() == '+') {
			view.remove_prefix(1);
			if (!view.empty() && view.front() == '-')
				return false;
		}
		if (view.empty())
			return false;

		double value = 0.0;
		const char* last = view.data() + view.size();
		auto result = std::from_chars(view.data(), last, value);
		if (result.ec != std::errc{} || result.ptr != last || !std::isfinite(value))
			return false;

		*out = value;
		return true;
	}

	void* bl_push_jump()
	{
		if (gFrameCount >= MAX_JUMP_FRAMES)
			bl_panic("try statements are nested too deeply", bl_line);
		gFrameCount++;
		return &gFrames[gFrameCount - 1].buffer;
	}

	void bl_pop_frames(long long count)
	{
		gFrameCount -= static_cast<int>(count);
		if (gFrameCount < 0)
			gFrameCount = 0;
	}

		[[noreturn]] void bl_throw_error(BlString* message)
	{
				BlError* error = MakeError(message);
				RaiseException(error, error, "Error");
	}

		[[noreturn]] void bl_throw_value(void* value, const char* kind, BlString* message)
	{
				RaiseException(value, MakeError(message), kind);
	}

	[[noreturn]] void bl_rethrow()
	{
		std::cout.flush();
		if (gFrameCount == 0) {
						if (gActive)
								std::cerr << "uncaught exception: " << View(gActive->error->message) << "\n";
						else
				std::cerr << "uncaught exception\n";
			ReportValidation(gActive ? View(gActive->error->message) : std::string_view());
			std::exit(70);
		}
		longjmp(gFrames[gFrameCount - 1].buffer, 1);
	}

	void* bl_current_exception()
	{
		return gActive ? gActive->value : nullptr;
	}

		BlError* bl_current_error()
		{
				return gActive ? gActive->error : nullptr;
		}

	BlString* bl_exception_text()
	{
		if (!gActive)
			return MakeString("");
				return gActive->error->message;
	}

	bool bl_exception_matches(const char* kind)
	{
		if (!gActive)
			return false;
		if (kind == nullptr || kind[0] == '\0')
			return true;
		return std::strcmp(gActive->kind, kind) == 0;
	}

	void bl_clear_exception()
	{
		gActive = nullptr;
		bl_active_exception = nullptr;
	}

}

BlString* MakeString(const std::string& text)
{
	const long long length = static_cast<long long>(text.size());
	auto* result = static_cast<BlString*>(bl_alloc(static_cast<long long>(sizeof(long long)) + length + 1));
	result->length = length;
	std::memcpy(result->data, text.data(), text.size());
	return result;
}
