#ifndef B18_COURSE_CATALOG_H
#define B18_COURSE_CATALOG_H

#include <array>
#include <chrono>
#include <cstdint>

namespace b18 {

struct Course {
    std::uint64_t id;
    const char* name;
    std::chrono::milliseconds service;
};

inline constexpr std::array<Course, 4> courses{{
    {101, "CS-325L · Operating Systems Lab", std::chrono::milliseconds{40}},
    {102, "CS-313 · Database Systems", std::chrono::milliseconds{15}},
    {103, "CS-321 · Computer Networks", std::chrono::milliseconds{70}},
    {104, "CS-323 · Software Engineering", std::chrono::milliseconds{25}}
}};

} // namespace b18

#endif
