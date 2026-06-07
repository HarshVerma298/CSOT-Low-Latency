#include "engine.hpp"
#include "strategy.hpp"

#include <benchmark/benchmark.h>

#include <cstdlib>
#include <cstdint>
#include <dlfcn.h>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using CreateStrategyFn = csot::Strategy* (*)();

class StrategyLoader {
public:
    explicit StrategyLoader(const char* path) {
        handle_ = dlopen(path, RTLD_NOW);
        if (handle_ == nullptr) {
            throw std::runtime_error(std::string("dlopen failed: ") + dlerror());
        }

        auto* create = reinterpret_cast<CreateStrategyFn>(dlsym(handle_, "create_strategy"));
        if (create == nullptr) {
            dlclose(handle_);
            handle_ = nullptr;
            throw std::runtime_error(std::string("dlsym(create_strategy) failed: ") + dlerror());
        }

        strategy_ = create();
        if (strategy_ == nullptr) {
            dlclose(handle_);
            handle_ = nullptr;
            throw std::runtime_error("create_strategy returned null");
        }

        strategy_->on_init();
    }

    StrategyLoader(const StrategyLoader&) = delete;
    StrategyLoader& operator=(const StrategyLoader&) = delete;

    ~StrategyLoader() {
        delete strategy_;
        if (handle_ != nullptr) {
            dlclose(handle_);
        }
    }

    csot::Strategy& strategy() { return *strategy_; }

private:
    void* handle_ = nullptr;
    csot::Strategy* strategy_ = nullptr;
};

const char* strategy_path() {
    if (const char* env = std::getenv("CSOT_STRATEGY_SO")) {
        return env;
    }
    return "build/spec_strategy.so";
}

const char* ticks_path() {
    if (const char* env = std::getenv("CSOT_TICKS_CSV")) {
        return env;
    }
    return "data/public.csv";
}

void BM_SpecStrategyRunTick(benchmark::State& state) {
    const std::vector<csot::Tick> ticks = load_ticks(ticks_path());
    StrategyLoader loader(strategy_path());
    Engine engine;

    for (auto _ : state) {
        loader.strategy().on_init();
        for (std::size_t i = 0; i < ticks.size(); ++i) {
            engine.run_tick(loader.strategy(), ticks[i], i);
            std::uint64_t ts = ticks[i].timestamp_ns;
            benchmark::DoNotOptimize(ts);
        }
        benchmark::ClobberMemory();
    }

    state.SetItemsProcessed(static_cast<int64_t>(state.iterations()) *
                            static_cast<int64_t>(ticks.size()));
}

BENCHMARK(BM_SpecStrategyRunTick)->Unit(benchmark::kNanosecond);

}  // namespace

BENCHMARK_MAIN();
