#include "allocation_counter.h"

#include <cstdlib>
#include <new>

thread_local bool AllocationCounter::counting = false;
thread_local int AllocationCounter::count = 0;

void* operator new(std::size_t size) {
    if (AllocationCounter::counting) ++AllocationCounter::count;
    if (void* p = std::malloc(size ? size : 1)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
