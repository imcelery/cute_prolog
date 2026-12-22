#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <unordered_map>
#include <vector>

class FactTable {
public:
    using Fact = std::array<int, 2>;
    using Query = std::array<std::optional<int>, 2>;

    explicit FactTable(std::vector<Fact> facts);

    const Fact* first(const Query& query, bool indexed) const;
    std::vector<Fact> all(const Query& query, bool indexed) const;

private:
    using PostingList = std::vector<std::size_t>;

    const PostingList* candidates(const Query& query) const;
    static bool matches(const Fact& fact, const Query& query);

    std::vector<Fact> facts_;
    std::array<std::unordered_map<int, PostingList>, 2> indexes_;
};
