#pragma once
#include <string>

struct Box
{
    long long width;
    long long height;
};

inline void bump(long long& value)
{
    value += 1;
}

inline void addInto(long long& total, long long amount)
{
    total += amount;
}

inline long long readRef(const long long& value)
{
    return value * 10;
}

inline void bumpCopy(long long value)
{
    value += 1000;
}

inline std::string label(std::string& text)
{
    text += "!";
    return text;
}

inline std::string tag(const std::string& text)
{
    return "[" + text + "]";
}

inline void grow(Box& box, long long amount)
{
    box.width += amount;
    box.height += amount;
}

inline long long areaOf(const Box& box)
{
    return box.width * box.height;
}
