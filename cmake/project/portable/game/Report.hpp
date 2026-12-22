#pragma once

#include <stdio.h>

inline int reportError(const char* operation, const char* message) {
    printf("%s - %s\n", operation, message);
    return 1;
}

template<class T>
int reportError(const char* operation, const T& result) {
    if constexpr (requires { result.error().c_str(); }) return reportError(operation, result.error().c_str());
    else return reportError(operation, result.error());
}
