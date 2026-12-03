#pragma once
#include <cstdio>

static int g_failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++g_failures; } } while (0)
#define RUN(fn) do { fn(); } while (0)
#define FINISH(name) do { if (g_failures) { std::printf("%d failure(s) in %s\n", g_failures, name); return 1; } std::printf("All %s tests passed\n", name); return 0; } while (0)
