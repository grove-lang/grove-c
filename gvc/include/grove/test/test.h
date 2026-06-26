#ifndef GROVE_TEST_TEST_H
#define GROVE_TEST_TEST_H

#include <grove/base/types.h>
#include <grove/support/vec.h>

typedef struct GroveCompiler GroveCompiler;

typedef struct GroveTestSummary {
    size_t passed;
    size_t failed;
    size_t skipped;
} GroveTestSummary;

bool grove_test_discover(const char *directory, GroveVec *out_files);
void grove_test_report(const GroveTestSummary *summary, bool color);
int grove_test_package(GroveCompiler *compiler, const char *argv0);

#endif
