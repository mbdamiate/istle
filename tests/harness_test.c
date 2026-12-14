#include "test.h"

static void test_empty(void) {}

int main(void) {
    RUN(test_empty);
    return test_report("harness");
}
