/*
 * Copyright 2023 Magnopus LLC

 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
#pragma once

#include <chrono>
#include <fmt/format.h>
#include <random>
#include <string>

namespace csp
{

inline uint64_t RandInt()
{
    // Use this as rand() only offers 15 bits of randomness
    std::mt19937_64 Rand;
    auto CurrentTime = std::chrono::high_resolution_clock::now();
    auto CurrentNanoseconds = std::chrono::time_point_cast<std::chrono::nanoseconds>(CurrentTime);
    Rand.seed(CurrentNanoseconds.time_since_epoch().count());
    return Rand();
}

/// @brief Generates a uuid
/// @return std::string
inline std::string GenerateUUID()
{
    // Generate a random UUID (128 bit) by combining 2 64-bit unsigned integers
    // This gives us 32 hex characters.
    const uint64_t High = RandInt();
    const uint64_t Low = RandInt();

    // Print both High and Low next to eachother as uppercase hex (X), taking at least 16 characters, padding with 0's
    return fmt::format("{:016X}{:016X}", High, Low);
}
}; // namespace csp
