#pragma once

#include <iostream>
#include <stdexcept>

#define CHECK(expr) do { if (!(expr)) throw std::runtime_error( \
    std::string(__FILE__) + "(" + std::to_string(__LINE__) + "): " #expr); } while (false)

template<class F>
void rejects(F&& call)
{
    try {
        call();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error("Expected operation to be rejected");
}

template<class F>
int runTests(F&& tests)
{
    try {
        tests();
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << '\n';
        return 1;
    }
}
