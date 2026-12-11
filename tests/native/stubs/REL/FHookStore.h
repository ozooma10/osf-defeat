#pragma once
namespace REL {
    struct FHookStore {
        static FHookStore* GetSingleton() {
            static FHookStore instance;
            return &instance;
        }
    };
}
