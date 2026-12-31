#pragma once

#include <cstdlib>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>

// Keep checks active in Release builds and report the first failed expectation to CTest.
#define CHECK(expression) \
    do { \
        if (!(expression)) { \
            throw std::runtime_error(std::string(__FILE__) + ":" + std::to_string(__LINE__) + \
                                     ": " #expression); \
        } \
    } while (false)

template<class Test>
int run_test(Test test)
{
    try {
        test();
        return EXIT_SUCCESS;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
