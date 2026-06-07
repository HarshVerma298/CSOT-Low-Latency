#include "strategy.hpp"

#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

namespace {

inline constexpr std::size_t WINDOW = 64;
inline constexpr double ENTRY_Z = 2.0;
inline constexpr double EXIT_Z = 0.5;
inline constexpr double ENTRY_Z_SQ = ENTRY_Z * ENTRY_Z;
inline constexpr double EXIT_Z_SQ = EXIT_Z * EXIT_Z;
inline constexpr double EPSILON_STDDEV = 1e-9;
inline constexpr double EPSILON_VAR = EPSILON_STDDEV * EPSILON_STDDEV;

struct SymbolState {
    double mids[WINDOW]{};
    std::uint32_t count = 0;
    std::uint32_t head = 0;
    std::int32_t position = 0;
    double rolling_sum = 0.0;
    double rolling_sum_sq = 0.0;
};

class SpecStrategy : public csot::Strategy {
public:
    void on_init() override {
        states_.fill({});
        slot_ptrs_.fill(nullptr);
        num_slots_ = 0;
    }

    std::vector<csot::Order> on_tick(const csot::Tick& t) override {
        SymbolState& st = state_for(t.symbol);

        const double mid = (t.bid_px + t.ask_px) * 0.5;

        // Step 2: append to rolling window (always, before warm-up check).
        if (st.count == WINDOW) {
            const double old = st.mids[st.head];
            st.rolling_sum -= old;
            st.rolling_sum_sq -= old * old;
        }

        st.mids[st.head] = mid;
        st.rolling_sum += mid;
        st.rolling_sum_sq += mid * mid;

        if (st.count < WINDOW) {
            ++st.count;
        }

        st.head = (st.head + 1) & (WINDOW - 1);

        // Step 3: warm-up — no trading until 64 mids collected.
        if (st.count < WINDOW) {
            return {};
        }

        const double inv_window = 1.0 / static_cast<double>(WINDOW);
        const double mean = st.rolling_sum * inv_window;
        const double variance = st.rolling_sum_sq * inv_window - mean * mean;

        // stddev < EPSILON  ⟺  variance < EPSILON^2
        if (variance < EPSILON_VAR) {
            return {};
        }

        const double diff = mid - mean;
        const double diff_sq = diff * diff;

        if (st.position == 0) {
            const double entry_threshold_sq = ENTRY_Z_SQ * variance;
            if (diff >= 0.0 && diff_sq >= entry_threshold_sq) {
                return {csot::Order{csot::Order::Side::SELL, t.symbol, t.bid_px, 1}};
            }
            if (diff <= 0.0 && diff_sq >= entry_threshold_sq) {
                return {csot::Order{csot::Order::Side::BUY, t.symbol, t.ask_px, 1}};
            }
            return {};
        }

        const double exit_threshold_sq = EXIT_Z_SQ * variance;
        if (st.position > 0 && diff_sq <= exit_threshold_sq) {
            return {csot::Order{
                csot::Order::Side::SELL, t.symbol, t.bid_px,
                static_cast<std::uint32_t>(st.position)}};
        }

        if (st.position < 0 && diff_sq <= exit_threshold_sq) {
            return {csot::Order{
                csot::Order::Side::BUY, t.symbol, t.ask_px,
                static_cast<std::uint32_t>(-st.position)}};
        }

        return {};
    }

    void on_fill(const csot::Order& o, double, std::uint32_t fill_qty) override {
        SymbolState& st = state_for(o.symbol);
        if (o.side == csot::Order::Side::BUY) {
            st.position += static_cast<std::int32_t>(fill_qty);
        } else {
            st.position -= static_cast<std::int32_t>(fill_qty);
        }
    }

private:
    // tick.symbol is a string_view into engine-interned storage — stable for the
    // whole replay. Compare interned pointers; no std::string per tick.
    SymbolState& state_for(std::string_view sym) {
        const char* key = sym.data();
        for (std::uint32_t i = 0; i < num_slots_; ++i) {
            if (slot_ptrs_[i] == key) {
                return states_[i];
            }
        }

        if (num_slots_ >= WINDOW) {
            return states_[0];  // spec allows at most 64 symbols
        }

        slot_ptrs_[num_slots_] = key;
        return states_[num_slots_++];
    }

    std::array<SymbolState, WINDOW> states_{};
    std::array<const char*, WINDOW> slot_ptrs_{};
    std::uint32_t num_slots_ = 0;
};

}  // namespace

extern "C" csot::Strategy* create_strategy() {
    return new SpecStrategy();
}
