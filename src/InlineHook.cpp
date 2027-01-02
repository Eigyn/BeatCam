// beatsaber-hook 6 compiles And64InlineHook into every mod. When another mod hooked a function first, the library takes
// the address in that mod's jump for instructions. One that reads as a load from nearby makes it read unmapped memory,
// which crashes the game at start. So Qamera2 copies such a jump as it is, and never leaves an address like that behind
// for the other mods' copies of the library.
#define A64HookFunction LibraryHookFunction
#include "beatsaber-hook/shared/inline-hook/And64InlineHook.cpp"
#undef A64HookFunction

namespace {
    struct Jump {
        uint32_t load = 0x58000051, branch = 0xd61f0220;  // ldr x17, #8; br x17
        void* target = nullptr;
    };

    void Write(void* place, Jump const& jump) {
        memcpy(place, &jump, sizeof(jump));
        __flush_cache(place, sizeof(jump));
    }

    bool ReadsAsLoad(void* address) { return (reinterpret_cast<uintptr_t>(address) & 0x3b000000) == 0x18000000; }

    // The hook itself, or a jump to it from an address that is safe to leave behind.
    void* Landing(void* hook) {
        static Jump* next = nullptr;
        static size_t left = 0;
        if (!ReadsAsLoad(hook)) return hook;
        for (uintptr_t wish = 1ull << 37; !left && wish < 1ull << 38; wish += 1ull << 32) {  // far from the crowded libraries
            void* const page = mmap(reinterpret_cast<void*>(wish), __page_size, PROT_READ | PROT_WRITE | PROT_EXEC,
                                    MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            if (page == MAP_FAILED) break;
            if (ReadsAsLoad(page)) {
                munmap(page, __page_size);
                continue;
            }
            next = static_cast<Jump*>(page);
            left = __page_size / sizeof(Jump);
        }
        if (!left) return hook;
        --left;
        Write(next, {.target = hook});
        return next++;
    }
}

extern "C" void A64HookFunction(void* const function, void* const hook, void** original) {
    auto const words = static_cast<uint32_t*>(function);
    bool const padded = reinterpret_cast<uintptr_t>(function) % 8 != 0;  // a nop then keeps the jump's address aligned
    Jump earlier;
    memcpy(&earlier, words + padded, sizeof(earlier));
    bool const hooked = earlier.load == Jump{}.load && earlier.branch == Jump{}.branch && (!padded || *words == A64_NOP);

    uint32_t* const copy = hooked && original ? FastAllocateTrampoline() : nullptr;
    if (!copy) return LibraryHookFunction(function, Landing(hook), original);
    Write(copy, earlier);
    *original = copy;
    A64HookFunctionV(function, Landing(hook), nullptr, 0);
}
