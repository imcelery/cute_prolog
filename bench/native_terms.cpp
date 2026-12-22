#include "native_runtime.h"

#include <cmath>
#include <unordered_set>

namespace native {
namespace {
int compare_values(const auto& a, const auto& b) { return a < b ? -1 : b < a ? 1 : 0; }
int term_kind(Word word) {
    if (variable(word)) return 0;
    if (is_float(word)) return 1;
    if (is_integer(word)) return 2;
    if (is_atom(word)) return 3;
    return is_stream(word) ? 4 : 5;
}
}

[[noreturn]] void Context::predicate_error(std::string_view category, std::string_view expected, Word culprit) {
    const auto symbol = static_cast<Symbol>(intern_atom(category) >> 2);
    const auto type = intern_atom(expected);
    term_error(culprit == absent ? make(symbol, type) : make(symbol, type, culprit));
}

[[noreturn]] void Context::term_error(Word formal) {
    std::vector<Word> active;
    std::vector<Word> variables;
    auto term = store(make(error_symbol, formal, fresh()), active, variables);
    throw TermFault({std::move(term), variables.size()});
}

[[noreturn]] void Context::permission_error(std::string_view action, std::string_view object, Word culprit) {
    const auto symbol = static_cast<Symbol>(intern_atom("permission_error") >> 2);
    term_error(make(symbol, intern_atom(action), intern_atom(object), culprit));
}

int Context::compare_terms(Word a, Word b) const {
    if (a == b) return 0;
    if (is_integer(a) && is_integer(b)) return compare_values(integer(a), integer(b));
    std::vector<std::pair<Word, Word>> active;
    const auto compare = [&](const auto& self, Word left, Word right) -> int {
        left = root(left);
        right = root(right);
        if (left == right) return 0;
        const auto kind = term_kind(left);
        if (const int order = compare_values(kind, term_kind(right))) return order;
        switch (kind) {
        case 0: return compare_values(left, right);
        case 1: {
            const auto x = numeric_value(left);
            const auto y = numeric_value(right);
            if (const int order = compare_values(x, y)) return order;
            return compare_values(std::signbit(y), std::signbit(x));
        }
        case 2: return compare_values(integer(left), integer(right));
        case 3: return compare_values(symbols[left >> 2], symbols[right >> 2]);
        case 4: return compare_values(left, right);
        default: break;
        }
        const auto head_a = heap_[left >> 2];
        const auto head_b = heap_[right >> 2];
        const auto arity = static_cast<std::uint32_t>(head_a);
        if (const int order = compare_values(arity, static_cast<std::uint32_t>(head_b))) return order;
        if (const int order = compare_values(symbols[head_a >> 32], symbols[head_b >> 32])) return order;
        const auto pair = std::pair{left, right};
        if (std::find(active.begin(), active.end(), pair) != active.end()) return 0;
        active.push_back(pair);
        for (std::uint32_t i = 0; i < arity; ++i) {
            if (const int order = self(self, field(left, i), field(right, i))) {
                active.pop_back();
                return order;
            }
        }
        active.pop_back();
        return 0;
    };
    return compare(compare, a, b);
}

void Context::term_vars(Word term, std::vector<Word>& vars) const {
    term = root(term);
    if (variable(term)) {
        vars.push_back(term);
        return;
    }
    if (!compound(term)) return;
    std::array<Word, 8> recent;
    std::size_t count = 0;
    std::unordered_set<Word> large;
    const auto visit = [&](Word value) {
        if (!large.empty()) return large.insert(value).second;
        const auto end = recent.begin() + count;
        if (std::find(recent.begin(), end, value) != end) return false;
        if (count == recent.size()) {
            large.insert(recent.begin(), end);
            large.insert(value);
        } else {
            recent[count++] = value;
        }
        return true;
    };
    std::vector<Word> pending;
    pending.reserve(8);
    pending.push_back(term);
    while (!pending.empty()) {
        const Word value = root(pending.back());
        pending.pop_back();
        if (variable(value) && visit(value)) {
            vars.push_back(value);
        } else if (compound(value) && visit(value)) {
            for (auto i = static_cast<std::uint32_t>(heap_[value >> 2]); i > 0; --i) {
                pending.push_back(field(value, i - 1));
            }
        }
    }
}

bool Context::has_cycle(Word term) const {
    std::unordered_set<Word> active, complete;
    const auto visit = [&](const auto& self, Word value) -> bool {
        value = root(value);
        if (!compound(value) || complete.contains(value)) return false;
        if (!active.insert(value).second) return true;
        const auto arity = static_cast<std::uint32_t>(heap_[value >> 2]);
        for (std::uint32_t i = 0; i < arity; ++i) {
            if (self(self, field(value, i))) return true;
        }
        active.erase(value);
        complete.insert(value);
        return false;
    };
    return visit(visit, term);
}

bool Context::unify_checked(Word a, Word b) {
    std::vector<std::pair<Word, Word>> pending{{a, b}};
    std::vector<std::pair<Word, Word>> visited;
    std::vector<Word> variables;
    while (!pending.empty()) {
        auto [left, right] = pending.back();
        pending.pop_back();
        left = root(left);
        right = root(right);
        if (left == right) continue;
        if (variable(right)) std::swap(left, right);
        if (variable(left) && compound(right)) {
            variables.clear();
            term_vars(right, variables);
            if (std::find(variables.begin(), variables.end(), left) != variables.end()) return false;
        }
        const auto step = unify_pair(left, right);
        if (step == Step::failed) return false;
        if (step == Step::compound) {
            const auto pair = std::pair{std::min(left, right), std::max(left, right)};
            if (std::find(visited.begin(), visited.end(), pair) != visited.end()) continue;
            visited.push_back(pair);
            for (auto i = static_cast<std::uint32_t>(heap_[left >> 2]); i > 0; --i) {
                pending.emplace_back(field(left, i - 1), field(right, i - 1));
            }
        }
    }
    return true;
}

Word Context::make_list(std::span<const Word> elements) {
    auto list = empty_list;
    for (auto it = elements.rbegin(); it != elements.rend(); ++it) list = make(list_symbol, *it, list);
    return list;
}

bool Context::sort_list(Word list, Word sorted, bool keys) {
    auto values = list_elements(list);
    if (!variable(root(sorted)) && root(sorted) != empty_list) list_elements(sorted, true);
    if (keys) {
        const auto pair = header(static_cast<Symbol>(intern_atom("-") >> 2), 2);
        for (auto& value : values) {
            value = root(value);
            if (variable(value)) throw RuntimeFault(Fault::instantiation);
            if (!shape(value, pair)) predicate_error("type_error", "pair", value);
        }
        std::stable_sort(values.begin(), values.end(), [&](Word a, Word b) {
            return compare_terms(field(a, 0), field(b, 0)) < 0;
        });
    } else {
        std::sort(values.begin(), values.end(), [&](Word a, Word b) { return compare_terms(a, b) < 0; });
        values.erase(std::unique(values.begin(), values.end(), [&](Word a, Word b) {
            return compare_terms(a, b) == 0;
        }), values.end());
    }
    return unify(sorted, make_list(values));
}

std::vector<Word> Context::list_elements(Word list, bool partial) {
    const auto original = root(list);
    std::vector<Word> elements;
    std::unordered_set<Word> seen;
    for (list = original; list != empty_list; list = root(field(list, 1))) {
        if (variable(list)) {
            if (partial) return elements;
            throw RuntimeFault(Fault::instantiation);
        }
        if (!shape(list, header(list_symbol, 2)) || !seen.insert(list).second) {
            predicate_error("type_error", "list", original);
        }
        elements.push_back(field(list, 0));
    }
    return elements;
}

bool Context::term_functor(Word term, Word name, Word arity) {
    term = root(term);
    name = root(name);
    arity = root(arity);
    if (!variable(arity) && !is_integer(arity)) predicate_error("type_error", "integer", arity);
    if (is_integer(arity) && integer(arity) < 0) predicate_error("domain_error", "not_less_than_zero", arity);
    if (compound(name)) predicate_error("type_error", "atomic", name);
    if (compound(term)) {
        const auto tag = heap_[term >> 2];
        return unify(name, atom(static_cast<Symbol>(tag >> 32))) &&
               unify(arity, integer_word(static_cast<int>(static_cast<std::uint32_t>(tag))));
    }
    if (!variable(term)) return unify(name, term) && unify(arity, integer_word(0));
    if (variable(name) || variable(arity)) throw RuntimeFault(Fault::instantiation);
    const auto count = integer(arity);
    if (count == 0) return unify(term, name);
    if (!is_atom(name)) predicate_error("type_error", "atom", name);
    if (count > 65535) predicate_error("representation_error", "max_arity");
    std::vector<Word> fields(static_cast<std::size_t>(count));
    for (auto& field : fields) field = fresh();
    return unify(term, make_fields(static_cast<Symbol>(name >> 2), fields));
}

bool Context::term_arg(Word index, Word term, Word argument) {
    index = root(index);
    term = root(term);
    if (variable(index) || variable(term)) throw RuntimeFault(Fault::instantiation);
    if (!is_integer(index)) predicate_error("type_error", "integer", index);
    if (!compound(term)) predicate_error("type_error", "compound", term);
    const auto position = integer(index);
    if (position < 0) predicate_error("domain_error", "not_less_than_zero", index);
    const auto count = static_cast<std::uint32_t>(heap_[term >> 2]);
    return position > 0 && static_cast<std::uint32_t>(position) <= count &&
           unify(argument, field(term, static_cast<std::size_t>(position - 1)));
}

bool Context::term_univ(Word term, Word list) {
    term = root(term);
    if (!variable(term)) {
        list = root(list);
        if (!variable(list) && list != empty_list && !shape(list, header(list_symbol, 2))) {
            predicate_error("type_error", "list", list);
        }
        if (!compound(term)) return unify(list, make(list_symbol, term, empty_list));
        const auto tag = heap_[term >> 2];
        auto tail = empty_list;
        for (auto i = static_cast<std::uint32_t>(tag); i > 0; --i) {
            tail = make(list_symbol, field(term, i - 1), tail);
        }
        return unify(list, make(list_symbol, atom(static_cast<Symbol>(tag >> 32)), tail));
    }
    const auto parts = list_elements(list);
    if (parts.empty()) predicate_error("domain_error", "non_empty_list", empty_list);
    const auto name = root(parts.front());
    if (variable(name)) throw RuntimeFault(Fault::instantiation);
    if (parts.size() == 1) {
        if (compound(name)) predicate_error("type_error", "atomic", name);
        return unify(term, name);
    }
    if (!is_atom(name)) predicate_error("type_error", "atom", name);
    if (parts.size() > 65536) predicate_error("representation_error", "max_arity");
    return unify(term, make_fields(static_cast<Symbol>(name >> 2), std::span<const Word>(parts).subspan(1)));
}

void Context::declare_operator(Word priority, Word specifier, Word names, Symbol module) {
    const auto specs = operator_specs(priority, specifier, names);
    install_operators(module, specs);
}

std::vector<prolog::OperatorSpec> Context::operator_specs(Word priority, Word specifier, Word names) {
    priority = root(priority);
    specifier = root(specifier);
    names = root(names);
    if (variable(priority) || variable(specifier) || variable(names)) throw RuntimeFault(Fault::instantiation);
    if (!is_integer(priority)) predicate_error("type_error", "integer", priority);
    const auto prec = integer(priority);
    if (prec < 0 || prec > 1200) predicate_error("domain_error", "operator_priority", priority);
    if (!is_atom(specifier)) predicate_error("type_error", "atom", specifier);
    const auto mode = std::find(prolog::fixity_names.begin(), prolog::fixity_names.end(), atom_name(specifier));
    if (mode == prolog::fixity_names.end()) predicate_error("domain_error", "operator_specifier", specifier);
    const auto fixity = static_cast<prolog::Fixity>(mode - prolog::fixity_names.begin());
    const auto values = is_atom(names) && names != empty_list ? std::vector<Word>{names} : list_elements(names);
    std::vector<prolog::OperatorSpec> specs;
    specs.reserve(values.size());
    for (const auto value : values) {
        const Word name = root(value);
        if (variable(name)) throw RuntimeFault(Fault::instantiation);
        if (!is_atom(name)) predicate_error("type_error", "atom", name);
        specs.push_back({symbols[name >> 2], prec, fixity});
    }
    return specs;
}

void Context::install_operators(Symbol module, std::span<const prolog::OperatorSpec> specs) {
    if (specs.empty()) return;
    auto& table = operators(module);
    auto proposal = table;
    for (const auto& spec : specs) {
        if (prolog::reserved_operator(spec.name)) permission_error("modify", "operator", intern_atom(spec.name));
        if (prolog::invalid_bar_operator(spec) || proposal.conflicts(spec.name, spec.priority, spec.fixity)) {
            permission_error("create", "operator", intern_atom(spec.name));
        }
        proposal.set(spec.name, spec.priority, spec.fixity);
    }
    table = std::move(proposal);
}

bool Context::current_operator(Word priority, Word specifier, Word name, Continuation next, Symbol module) {
    priority = root(priority);
    specifier = root(specifier);
    name = root(name);
    if (!variable(priority)) {
        if (!is_integer(priority)) predicate_error("type_error", "integer", priority);
        if (integer(priority) < 0 || integer(priority) > 1200) predicate_error("domain_error", "operator_priority", priority);
    }
    if (!variable(specifier)) {
        const auto text = require_atom(specifier);
        if (std::find(prolog::fixity_names.begin(), prolog::fixity_names.end(), text) == prolog::fixity_names.end()) {
            predicate_error("domain_error", "operator_specifier", specifier);
        }
    }
    if (!variable(name)) require_atom(name);
    struct Row { std::string name; prolog::Operator op; };
    std::vector<Row> snapshot;
    const auto& entries = operators(module).entries();
    for (const auto& [text, forms] : entries) {
        for (const auto op : forms) if (op.priority != 0) snapshot.push_back({text, op});
    }
    for (const auto& row : snapshot) {
        const Scope undo(*this);
        if (unify(name, intern_atom(row.name)) && unify(priority, integer_word(row.op.priority)) &&
            unify(specifier, intern_atom(prolog::fixity_names[static_cast<std::size_t>(row.op.fixity)])) && next()) {
            return true;
        }
    }
    return false;
}
}
