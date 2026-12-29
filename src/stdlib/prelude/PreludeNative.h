
#ifndef PRELUDENATIVE_H
#define PRELUDENATIVE_H
#include <charconv>
#include <iostream>
#include <string>
#include <system_error>
#include "../../runtime/Value.h"

namespace bytevite::prelude {

    inline void print(long long x) {
        std::cout << x << '\n';
    }

    inline void print(double x) {
        std::cout << FormatFloat(x) << '\n';
    }

    inline void print(bool x) {
        std::cout << (x ? "true" : "false") << '\n';
    }

    inline void print(const std::string& s) {
        std::cout << s << '\n';
    }

    inline void print() {
        std::cout << '\n';
    }

    inline void write(long long x) {
        std::cout << x;
    }

    inline void write(double x) {
        std::cout << FormatFloat(x);
    }

    inline void write(bool x) {
        std::cout << (x ? "true" : "false");
    }

    inline void write(const std::string& s) {
        std::cout << s;
    }

    inline std::string readLine() {
        std::string line;
        if (!std::getline(std::cin, line)) {
            return "";
        }
        return line;
    }

    inline std::string trim(const std::string& s) {
        size_t start = 0;
        size_t end = s.size();

        while (start < end &&
               std::isspace(static_cast<unsigned char>(s[start]))) {
            ++start;
        }

        while (end > start &&
               std::isspace(static_cast<unsigned char>(s[end - 1]))) {
            --end;
        }

        return s.substr(start, end - start);
    }

	inline long long parseInt(const std::string& s) {
		long long value = 0;
		bool negative = false;
		bool foundDigit = false;

		for (char c : s) {
			if (c == '-' && !foundDigit && value == 0) {
				negative = true;
				continue;
			}

			if (c >= '0' && c <= '9') {
				foundDigit = true;
				int digit = c - '0';
				if (value > (LLONG_MAX - digit) / 10) {
					return 0;
				}

				value = value * 10 + digit;
			}
			else if (foundDigit) {
				break;
			}
		}

		if (!foundDigit) {
			return 0;
		}

		return negative ? -value : value;
	}

    inline double parseFloat(const std::string& s) {
        std::string extracted;
        bool foundDigit = false;
        bool negative = false;
        bool decimalFound = false;

        auto isDigit = [&](std::size_t at) {
            return at < s.size() && s[at] >= '0' && s[at] <= '9';
        };

        for (std::size_t i = 0; i < s.size(); i++) {
            const char c = s[i];
            if (c == '-' && !foundDigit && extracted.empty()) {
                negative = true;
                continue;
            }

            if (isDigit(i)) {
                extracted += c;
                foundDigit = true;
            }
            else if (c == '.' && !decimalFound) {
                extracted += '.';
                decimalFound = true;
            }
            else if ((c == 'e' || c == 'E') && foundDigit
                && (isDigit(i - 1) || s[i - 1] == '.')) {
                std::size_t at = i + 1;
                const bool sign = at < s.size() && (s[at] == '+' || s[at] == '-');
                if (sign) at++;
                if (!isDigit(at))
                    continue;
                extracted += 'e';
                if (sign) extracted += s[i + 1];
                while (isDigit(at)) extracted += s[at++];
                break;
            }
        }

        if (!foundDigit) {
            return 0.0;
        }

        double value = 0.0;
        auto result = std::from_chars(
            extracted.data(),
            extracted.data() + extracted.size(),
            value,
            std::chars_format::general
        );

        if (result.ec != std::errc{} ||
            result.ptr != extracted.data() + extracted.size()) {
            return 0.0;
        }

        return negative ? -value : value;
    }

    inline bool parseBool(const std::string& s) {
        const std::string input = trim(s);

        if (input == "true" || input == "1" ||
            input == "yes" || input == "y") {
            return true;
        }

        return false;
    }

    inline std::string ask() {
        return readLine();
    }

    inline std::string ask(const std::string& prompt) {
        std::cout << prompt;
        return readLine();
    }

    inline long long askInt() {
        return parseInt(readLine());
    }

    inline long long askInt(const std::string& prompt) {
        std::cout << prompt;
        return parseInt(readLine());
    }

    inline double askFloat() {
        return parseFloat(readLine());
    }

    inline double askFloat(const std::string& prompt) {
        std::cout << prompt;
        return parseFloat(readLine());
    }

    inline bool askBool() {
        return parseBool(readLine());
    }

    inline bool askBool(const std::string& prompt) {
        std::cout << prompt;
        return parseBool(readLine());
    }

    inline std::string toString(long long x) {
        return std::to_string(x);
    }

    inline std::string toString(double x) {
        return FormatFloat(x);
    }

    inline std::string toString(bool x) {
        return x ? "true" : "false";
    }

    inline std::string toString(const std::string& s) {
        return s;
    }

} // namespace bytevite::prelude

#endif // PRELUDENATIVE_H
