// 270101 WAVE-D: AppContext — the single owner of main.cpp's former globals.
//
// The aggregate's construction/destruction stays exactly where it always was:
// main.cpp declares `AppContext g_ctx;` at namespace scope, so the object is
// built before wWinMain and torn down after it returns, in member-declaration
// order (the historical definition order). This TU exists so the constructor
// lives beside the registry declaration instead of being implicitly inlined at
// every construction site; it performs no work of its own.

#include "app_context.hpp"

namespace emebalachat {

AppContext::AppContext() = default;

} // namespace emebalachat
