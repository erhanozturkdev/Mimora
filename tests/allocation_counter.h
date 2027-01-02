#pragma once

// Counts `operator new` calls made by the current thread while `counting` is true.
struct AllocationCounter {
    static thread_local bool counting;
    static thread_local int count;
};
