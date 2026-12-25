#include <cstdlib>
#include <cstring>
#include <iostream>
#include <setjmp.h>
#include "backend/runtime/Runtime.h"

namespace {

		struct NotFound {
				BlString* message;
				BlString* path;
		};

		struct AuthError {
				BlString* message;
				long long code;
		};

		[[noreturn]] void UncaughtString()
		{
				bl_throw_error(MakeString("disk on fire"));
		}

		[[noreturn]] void UncaughtCustom()
		{
				AuthError object;
				object.message = MakeString("auth needed");
				object.code = 401;
				bl_throw_value(&object, "AuthError", object.message);
		}

		[[noreturn]] void UncaughtBoxed()
		{
				NotFound value;
				value.message = MakeString("missing file");
				value.path = MakeString("/x");
				void* box = bl_alloc(sizeof(NotFound));
				std::memcpy(box, &value, sizeof(NotFound));
				bl_throw_value(box, "NotFound", value.message);
		}

		[[noreturn]] void UncaughtPanic()
		{
				bl_panic("division by zero", 7);
		}

		[[noreturn]] void UncaughtRethrow()
		{
				void* buffer = bl_push_jump();
				if (setjmp(*(jmp_buf*)buffer) == 0)
						bl_throw_error(MakeString("boom"));
				bl_pop_frames(1);
				bl_rethrow();
		}

		[[noreturn]] void UncaughtRethrownPanic()
		{
				void* buffer = bl_push_jump();
				if (setjmp(*(jmp_buf*)buffer) == 0) {
						bl_line = 9;
						bl_panic("boom", bl_line);
				}
				bl_pop_frames(1);
				bl_rethrow();
		}

		int FrameLimitCase()
		{
				void* buffers[70];
				volatile int stage = 0;
				volatile int i = 0;

				while (i < 66) {
						if (stage != 0)
								break;
						buffers[i] = bl_push_jump();
						if (setjmp(*(jmp_buf*)buffers[i]) != 0)
								stage = 1;
						i = i + 1;
				}

				bl_pop_frames(2000);
				const bool ok = bl_current_error() != nullptr &&
						ToStd(bl_current_error()->message) == "runtime error: try statements are nested too deeply";
				bl_clear_exception();
				bl_line = 0;
				std::cout << (ok ? "PASS" : "FAIL") << " frame limit\n";
				return ok ? 0 : 1;
		}

		int SequentialCase()
		{
				int ok = 1;

				{
						void* buffer = bl_push_jump();
						if (setjmp(*(jmp_buf*)buffer) == 0)
								bl_throw_error(MakeString("first"));
						else
								bl_pop_frames(1);
						ok = ok && ToStd(bl_current_error()->message) == "first";
						bl_clear_exception();
				}

				{
						void* buffer = bl_push_jump();
						if (setjmp(*(jmp_buf*)buffer) == 0) {
								AuthError object;
								object.message = MakeString("second");
								object.code = 500;
								bl_throw_value(&object, "AuthError", object.message);
						}
						else
								bl_pop_frames(1);
						ok = ok && bl_exception_matches("AuthError") &&
								ToStd(bl_current_error()->message) == "second";
						bl_clear_exception();
				}

				{
						void* buffer = bl_push_jump();
						if (setjmp(*(jmp_buf*)buffer) == 0)
								bl_throw_error(MakeString("third"));
						else
								bl_pop_frames(1);
						ok = ok && ToStd(bl_exception_text()) == "third";
						bl_clear_exception();
				}

				std::cout << (ok ? "PASS" : "FAIL") << " sequential throws\n";
				return ok ? 0 : 1;
		}
}

int main(int argc, char* argv[])
{
		if (argc != 2) {
				std::cerr << "usage: ErrorRuntimeTest <case 1..8>\n";
				return 2;
		}

		const int which = std::atoi(argv[1]);

		switch (which) {
		case 1: UncaughtString();
		case 2: UncaughtCustom();
		case 3: UncaughtPanic();
		case 4: UncaughtRethrow();
		case 5: UncaughtRethrownPanic();
		case 6: return FrameLimitCase();
		case 7: return SequentialCase();
		case 8: UncaughtBoxed();
		}

		std::cerr << "unknown case " << which << "\n";
		return 2;
}
