#include "engine.hpp"
#include "histogram.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <dlfcn.h>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

std::deque<std::string> symbols;
std::unordered_map<std::string, std::string_view> symbol_map;

namespace {

std::string_view get_symbol(const std::string& symbol) {
    auto it = symbol_map.find(symbol);
    if (it != symbol_map.end()) {
        return it->second;
    }

    symbols.push_back(symbol);
    const std::string_view view = symbols.back();
    symbol_map.emplace(symbols.back(), view);
    return view;
}

std::pair<std::size_t, std::size_t> field_bounds(const std::string& line, int field) {
    std::size_t start = 0;
    for (int i = 0; i < field; ++i) {
        const std::size_t comma = line.find(',', start);
        if (comma == std::string::npos) {
            throw std::runtime_error("CSV row has too few fields: " + line);
        }
        start = comma + 1;
    }
    const std::size_t end = line.find(',', start);
    if (end == std::string::npos) {
        return {start, line.size()};
    }
    return {start, end};
}

std::string field(const std::string& line, int index) {
    const auto [start, end] = field_bounds(line, index);
    return line.substr(start, end - start);
}

csot::Tick parse_row(const std::string& line) {
    csot::Tick tick{};
    tick.timestamp_ns = std::stoull(field(line, 0));
    tick.symbol       = get_symbol(field(line, 1));
    tick.bid_px       = std::stod(field(line, 2));
    tick.ask_px       = std::stod(field(line, 3));
    tick.bid_qty      = static_cast<std::uint32_t>(std::stoul(field(line, 4)));
    tick.ask_qty      = static_cast<std::uint32_t>(std::stoul(field(line, 5)));
    return tick;
}

using CreateStrategyFn = csot::Strategy* (*)();

}  // namespace

std::vector<csot::Tick> load_ticks(const std::string& path) {
    std::ifstream file(path);
    if (!file) {
        throw std::runtime_error("could not open tick file: " + path);
    }

    symbols.clear();
    symbol_map.clear();

    std::string line;
    if (!std::getline(file, line)) {
        return {};
    }

    std::vector<csot::Tick> ticks;
    while (std::getline(file, line)) {
        if (line.empty()) {
            continue;
        }
        ticks.push_back(parse_row(line));
    }
    return ticks;
}

void Engine::run_tick(csot::Strategy& strategy,
                      const csot::Tick& tick,
                      std::size_t tick_index,
                      csot::LatencyHistogram* hist,
                      bool print_orders) {
    const auto t0 = std::chrono::steady_clock::now();
    const std::vector<csot::Order> orders = strategy.on_tick(tick);
    const auto t1 = std::chrono::steady_clock::now();

    if (hist != nullptr) {
        const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count();
        hist->record(static_cast<std::uint64_t>(ns));
    }

    for (const csot::Order& order : orders) {
        if (print_orders) {
            const char* side = (order.side == csot::Order::Side::BUY) ? "BUY" : "SELL";
            std::cout << tick_index << ',' << tick.timestamp_ns << ','
                      << order.symbol << ',' << side << ','
                      << order.price << ',' << order.qty << '\n';
        }
        // Week-1 fill model: every valid order fills immediately.
        strategy.on_fill(order, order.price, order.qty);
    }
}

void Engine::run(const std::string& strategy_so, const std::string& csv_path) {
    const std::vector<csot::Tick> ticks = load_ticks(csv_path);

    void* handle = dlopen(strategy_so.c_str(), RTLD_NOW);
    if (!handle) {
        throw std::runtime_error(std::string("dlopen failed: ") + dlerror());
    }

    auto* create = reinterpret_cast<CreateStrategyFn>(dlsym(handle, "create_strategy"));
    if (!create) {
        dlclose(handle);
        throw std::runtime_error(std::string("dlsym(create_strategy) failed: ") + dlerror());
    }

    csot::Strategy* strategy = create();
    if (!strategy) {
        dlclose(handle);
        throw std::runtime_error("create_strategy returned null");
    }

    strategy->on_init();

    const bool print_orders = std::getenv("CSOT_PRINT_ORDERS") != nullptr;

    csot::LatencyHistogram hist;
    for (std::size_t tick_index = 0; tick_index < ticks.size(); ++tick_index) {
        run_tick(*strategy, ticks[tick_index], tick_index, &hist, print_orders);
    }

    std::cout << "ticks processed = " << ticks.size() << '\n';
    hist.print(std::cout);

    delete strategy;
    dlclose(handle);
}
