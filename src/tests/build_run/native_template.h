#pragma once
#include <string>

template <class T> T twice(T a) { return a + a; }

template <class T> T biggest(T a, T b) { return a > b ? a : b; }

template <class T> bool same(T a, T b) { return a == b; }
