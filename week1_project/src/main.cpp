#include "engine.hpp"

#include <iostream>

int main(int argc, char* argv[]) {
    if (argc != 3) {
        std::cerr << "usage: " << argv[0] << " <strategy.so> <ticks.csv>\n";
        return 1;
    }

    try {
        Engine engine;
        engine.run(argv[1], argv[2]);
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << '\n';
        return 1;
    }

    return 0;
}
