#include "fact_table.h"

#include <algorithm>
#include <iterator>
#include <utility>

FactTable::FactTable(std::vector<Fact> facts) : facts_(std::move(facts)) {
    for (std::size_t column = 0; column < indexes_.size(); ++column) {
        for (std::size_t row = 0; row < facts_.size(); ++row) {
            indexes_[column][facts_[row][column]].push_back(row);
        }
    }
}

const FactTable::PostingList* FactTable::candidates(const Query& query) const {
    static const PostingList empty;
    const PostingList* smallest = nullptr;
    for (std::size_t column = 0; column < query.size(); ++column) {
        if (!query[column]) {
            continue;
        }
        const auto bucket = indexes_[column].find(*query[column]);
        if (bucket == indexes_[column].end()) {
            return &empty;
        }
        if (!smallest || bucket->second.size() < smallest->size()) {
            smallest = &bucket->second;
        }
    }
    return smallest;
}

bool FactTable::matches(const Fact& fact, const Query& query) {
    return (!query[0] || *query[0] == fact[0]) &&
           (!query[1] || *query[1] == fact[1]);
}

const FactTable::Fact* FactTable::first(const Query& query, bool indexed) const {
    if (const auto* rows = indexed ? candidates(query) : nullptr) {
        for (const auto row : *rows) {
            if (matches(facts_[row], query)) {
                return &facts_[row];
            }
        }
        return nullptr;
    }
    const auto found = std::find_if(facts_.begin(), facts_.end(),
                                    [&](const Fact& fact) { return matches(fact, query); });
    return found == facts_.end() ? nullptr : &*found;
}

std::vector<FactTable::Fact> FactTable::all(const Query& query, bool indexed) const {
    std::vector<Fact> answers;
    if (const auto* rows = indexed ? candidates(query) : nullptr) {
        for (const auto row : *rows) {
            if (matches(facts_[row], query)) {
                answers.push_back(facts_[row]);
            }
        }
        return answers;
    }
    std::copy_if(facts_.begin(), facts_.end(), std::back_inserter(answers),
                 [&](const Fact& fact) { return matches(fact, query); });
    return answers;
}
