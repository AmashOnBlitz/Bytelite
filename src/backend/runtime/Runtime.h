#ifndef BL_RUNTIME_H
#define BL_RUNTIME_H
#include <string>

struct BlString {
	long long length;
	char data[1];
};

struct BlArray {
	long long length;
	long long capacity;
	void* data;
};

struct BlRef {
	void* base;
	BlArray* array;
	long long index;
	long long stride;
	long long offset;
};

struct BlError {
	BlString* message;
};

struct BlException {
	void* value;
	BlError* error;
	const char* kind;
	int line;
};

extern "C" {
	extern int bl_line;
	extern struct BlException* bl_active_exception;

	[[noreturn]] void bl_panic(const char* message, int line);
	[[noreturn]] void bl_native_panic(const char* message);
	void* bl_alloc(long long bytes);
	void bl_guard_stack();
	void bl_validate(const BlString* location);

	void* bl_push_jump();
	void bl_pop_frames(long long count);
	[[noreturn]] void bl_throw_error(BlString* message);
	[[noreturn]] void bl_throw_value(void* value, const char* kind, BlString* message);
	[[noreturn]] void bl_rethrow();
	void* bl_current_exception();
	BlError* bl_current_error();
	BlString* bl_exception_text();
	bool bl_exception_matches(const char* kind);
	void bl_clear_exception();

	BlString* bl_str_concat(const BlString* a, const BlString* b);
	bool bl_str_eq(const BlString* a, const BlString* b);

	void* bl_ref_resolve(const BlRef* ref, int line);
	void bl_ref_check(const BlRef* ref, const void* passed, int line);

	BlArray* bl_array_new(long long length, long long elementSize);
	void bl_array_reserve(BlArray* array, long long capacity, long long elementSize);
	void bl_array_push(BlArray* array, const void* element, long long elementSize);
	void bl_array_pop(BlArray* array, void* out, long long elementSize);
	void bl_array_insert(BlArray* array, long long index, const void* element, long long elementSize);
	void bl_array_remove(BlArray* array, long long index, long long elementSize);
	void bl_array_resize(BlArray* array, long long newLength, long long elementSize);
	BlArray* bl_array_concat(const BlArray* a, const BlArray* b, long long elementSize);
	BlArray* bl_array_slice(const BlArray* array, long long start, long long end, long long elementSize);
	void bl_array_reverse(BlArray* array, long long elementSize);
	void bl_array_sort_int(BlArray* array);
	void bl_array_sort_float(BlArray* array);
	void bl_array_sort_str(BlArray* array);

	long long bl_str_compare(const BlString* a, const BlString* b);
	BlString* bl_str_at(const BlString* text, long long index);
	BlString* bl_str_sub(const BlString* text, long long start, long long end);
	long long bl_str_index_of(const BlString* text, const BlString* part);
	bool bl_str_starts_with(const BlString* text, const BlString* part);
	bool bl_str_ends_with(const BlString* text, const BlString* part);
	BlString* bl_str_trim(const BlString* text);
	BlString* bl_str_upper(const BlString* text);
	BlString* bl_str_lower(const BlString* text);
	BlString* bl_str_replace(const BlString* text, const BlString* from, const BlString* to);
	BlArray* bl_str_split(const BlString* text, const BlString* separator);
	BlString* bl_str_join(const BlArray* parts, const BlString* separator);

	bool bl_try_parse_int(const BlString* text, long long* out);
	bool bl_try_parse_float(const BlString* text, double* out);
}

BlString* MakeString(const std::string& text);

inline std::string ToStd(const BlString* text)
{
	return std::string(text->data, static_cast<std::size_t>(text->length));
}

#endif // !BL_RUNTIME_H
