#pragma once

#include "logic.h"

#include <optional>

namespace logic {
// Native execution plans for recognized rules over ground integer data.
class CompiledQueries {
public:
    static std::optional<CompiledQueries> compile(const Program& program);
    bool query(std::string_view selector, std::vector<int>& answers);

private:
    struct Frame {
        const std::vector<int>* parents;
        std::size_t next = 0;
    };

    void graph(std::vector<int>& answers);
    std::unordered_map<int, std::vector<int>> parents_;
    std::unordered_map<int, std::size_t> accepted_;
    std::vector<int> input_;
    std::vector<Frame> stack_;
};
}
