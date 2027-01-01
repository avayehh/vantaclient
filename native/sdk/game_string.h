// SPDX-License-Identifier: GPL-3.0-or-later
// The memory layout of the game's std::string (MSVC x64 release). Writing one by hand lets its
// buffer come from the game's allocator, which is what will later free it.
#pragma once
#include <cstddef>
#include <cstring>

namespace vareon {
struct GameString {
    union { char local[16]; char* large; };
    size_t size, capacity;

    bool Empty() const { return size == 0 && capacity == 15; }

    // `allocate` must return memory the game can release. The string must be empty beforehand.
    template <class Allocate> bool Assign(const char* text, size_t length, Allocate allocate) {
        // at 4096 bytes MSVC switches to a different allocation scheme, so stay well below it
        if (!Empty() || length > 1024) return false;
        if (length <= 15) { memcpy(local, text, length); local[length] = 0; }
        else {
            char* memory = static_cast<char*>(allocate(length + 1));
            if (!memory) return false;
            memcpy(memory, text, length); memory[length] = 0;
            large = memory; capacity = length;
        }
        size = length; return true;
    }
};
static_assert(sizeof(GameString) == 32, "must match std::string");
}
