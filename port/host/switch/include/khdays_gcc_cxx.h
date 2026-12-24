/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The standard C++ headers, included before everything: several of the port's C++ sources
 * include their own headers inside `extern "C"` blocks -- MSVC takes templates with C linkage
 * where the standard (and GCC) does not, and an include guard already set makes the later
 * include a no-op, which is exactly what MSVC behaves as. Force-included for C++ only. */
#ifndef KHDAYS_SWITCH_CXX_PRELOAD_H
#define KHDAYS_SWITCH_CXX_PRELOAD_H

#include <algorithm>
#include <array>
#include <atomic>
#include <bitset>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <queue>
#include <set>
#include <span>
#include <stack>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#endif
