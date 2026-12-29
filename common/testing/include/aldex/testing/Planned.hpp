#pragma once
// Marks a test whose feature does not exist yet. The test is listed as "Skipped" with the week it
// is due and the behaviour the spec asks for. Replace the macro with real checks when building it.

#include <gtest/gtest.h>

#define ALDEX_PLANNED(week, expected) GTEST_SKIP() << "[" week "] " expected
