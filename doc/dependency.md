# Dependency

## [Google Test](https://github.com/google/googletest)

### Version

[v1.18.0](https://github.com/google/googletest/releases/tag/v1.18.0)

### Why do we need it?

Because it's the most popular and well-supported unit testing library and mocking framework for C++.
At the moment, competitors don't have any advantages for us.

## [Abseil](https://github.com/abseil/abseil-cpp)

### Version

[20260817.0](https://github.com/abseil/abseil-cpp/releases/tag/20260817.0), on toolchains at or above
[Google's support floor](https://github.com/google/oss-policies-info/blob/main/foundational-cxx-support-matrix.md)

### Why do we need it?

Only to test `yaclib_ext/absl/status_or.hpp`, the `absl::StatusOr` integration.
