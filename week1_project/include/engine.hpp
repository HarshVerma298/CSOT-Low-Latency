#pragma once

#include "strategy.hpp"

#include <cstddef>
#include <deque>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// Owns interned symbol strings for the lifetime of a load_ticks() call.
// Ticks' string_views point into symbols; keep this alive while replaying.
extern std::deque<std::string> symbols;
extern std::unordered_map<std::string, std::string_view> symbol_map;

namespace csot {
class LatencyHistogram;
}

std::vector<csot::Tick> load_ticks(const std::string& path);

class Engine {
public:
    // strategy_so: path to .so exporting create_strategy()
    // csv_path:    tick file to replay
    void run(const std::string& strategy_so, const std::string& csv_path);

    // Hot path: one tick — on_tick timing, optional histogram sample, immediate fills.
    void run_tick(csot::Strategy& strategy,
                  const csot::Tick& tick,
                  std::size_t tick_index,
                  csot::LatencyHistogram* hist = nullptr,
                  bool print_orders = false);
};
