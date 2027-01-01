// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAOPQ_TEST_FRAMEWORK_QT_CLEAN_REQUEST_HPP
#define TAOPQ_TEST_FRAMEWORK_QT_CLEAN_REQUEST_HPP

// Keep the test's entry point while exercising the single-file example.
#define main example_main
#include "../../../integration/qt_task_clean/main.cpp"
#undef main

using Request = TaskRunner;

#endif
