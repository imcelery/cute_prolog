#include "native_runtime.h"

#include <cmath>
#include <iostream>
#include <limits>

namespace native {
namespace {
std::uint64_t elapsed_ns(auto from, auto to) {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(to - from).count());
}
}

Context::ProfileScope::ProfileScope(Context& context, Symbol module, Word key, bool compiled)
    : context_(context) {
    if (!context.profiling_) return;
    row_ = &context.profile_rows_[{module, key, compiled}];
    parent_ = context.active_profile_;
    ++row_->calls;
    start(Clock::now());
}

void Context::ProfileScope::start(Clock::time_point now) {
    if (parent_) parent_->row_->self_ns += elapsed_ns(parent_->self_, now);
    segment_ = self_ = now;
    context_.active_profile_ = this;
}

void Context::ProfileScope::suspend(Clock::time_point now) {
    row_->self_ns += elapsed_ns(self_, now);
    row_->total_ns += elapsed_ns(segment_, now);
    context_.active_profile_ = parent_;
    if (parent_) parent_->self_ = now;
}

Context::ProfileScope::~ProfileScope() {
    if (row_) suspend(Clock::now());
}

Continuation Context::ProfileScope::wrap(Continuation next) {
    if (!row_) return next;
    next_ = next;
    return {this, [](void* scope) { return static_cast<ProfileScope*>(scope)->answer(); }};
}

bool Context::ProfileScope::answer() {
    ++row_->answers;
    suspend(Clock::now());
    try {
        const bool stop = next_();
        start(Clock::now());
        return stop;
    } catch (...) {
        start(Clock::now());
        throw;
    }
}

Context::ProfileIO::ProfileIO(Context& context)
    : row_(context.active_profile_ ? context.active_profile_->row_ : nullptr) {
    if (row_) start_ = std::chrono::steady_clock::now();
}

Context::ProfileIO::~ProfileIO() {
    if (row_) row_->io_ns += elapsed_ns(start_, std::chrono::steady_clock::now());
}

bool Context::profile_unify(Word a, Word b) {
    const auto start = std::chrono::steady_clock::now();
    auto& row = *active_profile_->row_;
    ++row.unifications;
    const bool matched = unify_words(a, b);
    row.unify_ns += elapsed_ns(start, std::chrono::steady_clock::now());
    return matched;
}

void Context::write_profile(std::ostream& out) const {
    const auto quote = [&](std::string_view text) {
        out << '"';
        for (const char ch : text) { if (ch == '"') out << '"'; out << ch; }
        out << '"';
    };
    out << "module,predicate,arity,engine,calls,answers,self_ns,total_ns,clause_attempts,unifications,interpreted_dispatches,unify_ns,io_ns\n";
    out << ",load,0,phase,1,0," << profile_load_ns << ',' << profile_load_ns << ",0,0,0,0,0\n";
    out << ",query,0,phase,1,0," << profile_query_ns << ',' << profile_query_ns << ",0,0,0,0,0\n";
    for (const auto& [key, row] : profile_rows_) {
        const auto [module, predicate, compiled] = key;
        quote(module == user_module ? "user" : symbols.at(module));
        out << ',';
        quote(symbols.at(predicate >> 32));
        out << ',' << static_cast<std::uint32_t>(predicate) << ',' << (compiled ? "native" : "dynamic")
            << ',' << row.calls << ',' << row.answers << ',' << row.self_ns << ',' << row.total_ns
            << ',' << row.clauses << ',' << row.unifications << ',' << row.dispatches
            << ',' << row.unify_ns << ',' << row.io_ns << '\n';
    }
}

void Context::grow_heap(std::size_t extra) {
    const auto limit = std::numeric_limits<std::size_t>::max() / sizeof(Word);
    if (extra > limit - heap_size_) {
        throw std::length_error("term arena exhausted");
    }
    const auto capacity = std::max(heap_size_ + extra, std::min(heap_capacity_ * 2, limit));
    auto storage = std::make_unique_for_overwrite<Word[]>(capacity);
    std::copy_n(heap_.get(), heap_size_, storage.get());
    heap_ = std::move(storage);
    heap_capacity_ = capacity;
}

Word Context::make_fields(Symbol symbol, std::span<const Word> args) {
    const auto start = heap_size_;
    const auto words = args.size() + 1;
    if (words > heap_capacity_ - start) grow_heap(words);
    heap_[start] = header(symbol, args.size());
    std::copy(args.begin(), args.end(), heap_.get() + start + 1);
    heap_size_ += words;
    return (Word{start} << 2) | 2;
}

Word Context::float_word(double value) {
    if (std::isnan(value)) throw RuntimeFault(Fault::undefined);
    if (!std::isfinite(value)) throw RuntimeFault(Fault::float_overflow);
    const auto bits = std::bit_cast<Word>(value);
    const auto word = float_tag | (Word{floats_.size()} << 2);
    const auto [it, inserted] = float_ids_.try_emplace(bits, word);
    if (inserted) floats_.push_back(value);
    return it->second;
}

Word Context::floating_operation(Arithmetic op, Word a, Word b) {
    if (op == Arithmetic::integral_power && is_integer(a) && is_integer(b) && integer(b) >= 0) {
        auto base = integer(a);
        auto exponent = integer(b);
        int result = 1;
        while (exponent != 0) {
            if (exponent & 1) result = checked(static_cast<std::int64_t>(result) * base);
            exponent >>= 1;
            if (exponent != 0) base = checked(static_cast<std::int64_t>(base) * base);
        }
        return integer_word(result);
    }
    const double x = numeric_value(a);
    const double y = numeric_value(b);
    switch (op) {
    case Arithmetic::add: return float_word(x + y);
    case Arithmetic::sub: return float_word(x - y);
    case Arithmetic::mul: return float_word(x * y);
    case Arithmetic::minimum: return float_word(std::min(x, y));
    case Arithmetic::maximum: return float_word(std::max(x, y));
    case Arithmetic::divide:
        if (y == 0) throw RuntimeFault(Fault::zero_divisor);
        return float_word(x / y);
    case Arithmetic::power:
    case Arithmetic::integral_power:
        if (x == 0 && y < 0) throw RuntimeFault(Fault::zero_divisor);
        return float_word(std::pow(x, y));
    default: predicate_error("type_error", "integer", is_float(a) ? a : b);
    }
}

Word Context::unary_number(Arithmetic op, Word value) {
    if (op == Arithmetic::add) return value;
    if (is_integer(value)) {
        const auto n = integer(value);
        if (op == Arithmetic::sub) return integer_word(checked(-static_cast<std::int64_t>(n)));
        if (op == Arithmetic::absolute) return integer_word(calculate(op, n, 0));
        if (op == Arithmetic::bit_not) return integer_word(~n);
        if (op == Arithmetic::sign) return integer_word((n > 0) - (n < 0));
        if (op == Arithmetic::floor || op == Arithmetic::ceiling ||
            op == Arithmetic::round || op == Arithmetic::truncate) return value;
    }
    const auto x = numeric_value(value);
    const auto integral = [](double number) {
        if (number < std::numeric_limits<int>::min() || number > std::numeric_limits<int>::max()) {
            throw RuntimeFault(Fault::int_overflow);
        }
        return integer_word(static_cast<int>(number));
    };
    switch (op) {
    case Arithmetic::sub: return float_word(-x);
    case Arithmetic::absolute: return float_word(std::abs(x));
    case Arithmetic::to_float: return float_word(x);
    case Arithmetic::floor: return integral(std::floor(x));
    case Arithmetic::ceiling: return integral(std::ceil(x));
    case Arithmetic::truncate: return integral(std::trunc(x));
    case Arithmetic::round: return integral(std::round(x));
    case Arithmetic::integer_part: return float_word(std::trunc(x));
    case Arithmetic::fractional_part: return float_word(x - std::trunc(x));
    case Arithmetic::square_root: return float_word(std::sqrt(x));
    case Arithmetic::sine: return float_word(std::sin(x));
    case Arithmetic::cosine: return float_word(std::cos(x));
    case Arithmetic::arctangent: return float_word(std::atan(x));
    case Arithmetic::exponential: return float_word(std::exp(x));
    case Arithmetic::logarithm:
        if (x <= 0) throw RuntimeFault(Fault::undefined);
        return float_word(std::log(x));
    case Arithmetic::sign: return float_word((x > 0) - (x < 0));
    case Arithmetic::bit_not: predicate_error("type_error", "integer", value);
    default: throw std::runtime_error("invalid unary arithmetic operation");
    }
}

Word Context::evaluate_expression(Word value) {
    std::vector<Word> active;
    return evaluate_compound(value, active);
}

Arithmetic Context::arithmetic_operation(Word tag) {
    const auto symbol = tag >> 32;
    const auto count = static_cast<std::uint32_t>(tag);
    const auto op = symbol < arithmetic.size() ? arithmetic[symbol] : Arithmetic::invalid;
    const bool unary = op == Arithmetic::add || op == Arithmetic::sub || op == Arithmetic::absolute ||
                       op >= Arithmetic::to_float;
    const bool binary = op >= Arithmetic::add && op <= Arithmetic::integral_power && op != Arithmetic::absolute;
    if (!(count == 1 && unary) && !(count == 2 && binary)) predicate_error("type_error", "evaluable", indication(tag));
    return op;
}

Word Context::evaluate_compound(Word value, std::vector<Word>& active) {
    value = root(value);
    if (is_integer(value) || is_float(value)) return value;
    if (variable(value)) throw RuntimeFault(Fault::instantiation);
    if (is_atom(value) && symbols[value >> 2] == "pi") return float_word(std::acos(-1.0));
    if (!compound(value)) predicate_error("type_error", "evaluable", is_atom(value) ?
        indication(predicate_key(static_cast<Symbol>(value >> 2), 0)) : value);
    const auto tag = heap_[value >> 2];
    const auto op = arithmetic_operation(tag);
    if (std::find(active.begin(), active.end(), value) != active.end()) throw RuntimeFault(Fault::undefined);
    active.push_back(value);
    const auto a = evaluate_compound(field(value, 0), active);
    const auto result = static_cast<std::uint32_t>(tag) == 1 ? unary_number(op, a) :
        calculate_number(op, a, evaluate_compound(field(value, 1), active));
    active.pop_back();
    return result;
}

Word Context::evaluate_stored(const StoredTerm& term, std::span<Word> slots) {
    // A stored expression is finite. A variable can still be bound to a cyclic runtime term.
    if (term.fields.empty()) return evaluate(materialize(term, slots));
    const auto op = arithmetic_operation(term.value);
    const auto left = evaluate_stored(term.fields[0], slots);
    if (term.fields.size() == 1) return unary_number(op, left);
    return calculate_number(op, left, evaluate_stored(term.fields[1], slots));
}

StoredTerm Context::store(Word value, std::vector<Word>& active, std::vector<Word>& slots) const {
    value = root(value);
    if (variable(value)) {
        const auto position = std::find(slots.begin(), slots.end(), value);
        const auto index = static_cast<std::size_t>(position - slots.begin());
        if (position == slots.end()) slots.push_back(value);
        return {(Word{index} << 2) | 1, {}};
    }
    if (std::find(active.begin(), active.end(), value) != active.end()) {
        throw std::runtime_error("expected a finite term");
    }
    if (!compound(value)) return {value, {}};
    active.push_back(value);
    const auto tag = heap_[value >> 2];
    const auto arity = static_cast<std::uint32_t>(tag);
    StoredTerm term{tag, {}};
    term.fields.reserve(arity);
    for (std::size_t i = 0; i < arity; ++i) {
        term.fields.push_back(store(field(value, i), active, slots));
    }
    active.pop_back();
    return term;
}

Word Context::materialize(const StoredTerm& term, std::span<Word> slots) {
    if (term.fields.empty()) {
        return variable(term.value) ? ensure(slots[term.value >> 2]) : term.value;
    }
    std::array<Word, 4> small;
    std::vector<Word> large;
    const auto count = term.fields.size();
    if (count > small.size()) large.resize(count);
    auto* fields = count <= small.size() ? small.data() : large.data();
    for (std::size_t i = 0; i < count; ++i) {
        fields[i] = materialize(term.fields[i], slots);
    }
    return make_fields(static_cast<Symbol>(term.value >> 32), {fields, count});
}

DynamicRelation::Rows& DynamicRelation::edit() {
    if (rows_.use_count() != 1) {
        rows_ = std::make_shared<Rows>(*rows_);
    }
    return *rows_;
}

void DynamicRelation::insert(Context& context, std::span<const Word> args, bool front,
                             std::optional<Word> body, Symbol module, Word source) {
    if (body) {
        const auto goal = context.root(*body);
        if (!variable(goal) && !is_atom(goal) && !compound(goal)) context.predicate_error("type_error", "callable", goal);
    }
    auto data = std::make_shared<Row>();
    std::vector<Word> active;
    std::vector<Word> slots;
    data->head.reserve(args.size());
    for (const Word arg : args) data->head.push_back(context.store(arg, active, slots));
    if (body) data->body = context.store(*body, active, slots);
    data->variables = slots.size();
    data->module = module;
    data->source = source;
    auto& rows = edit();
    if (front) rows.insert(rows.begin(), std::move(data));
    else rows.push_back(std::move(data));
    defined_ = true;
}

void DynamicRelation::erase(const RowHandle& row) {
    auto& rows = edit();
    const auto found = std::find(rows.begin(), rows.end(), row);
    if (found != rows.end()) rows.erase(found);
}

bool DynamicRelation::match(Context& context, std::span<const Word> args, const Row& row,
                            std::span<Word> slots) {
    if (args.size() != row.head.size()) throw std::runtime_error("incorrect dynamic predicate arity");
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (!context.unify(args[i], context.materialize(row.head[i], slots))) return false;
    }
    return true;
}

bool DynamicRelation::call(Context& context, std::span<const Word> args, Continuation next) {
    if (!defined_) return context.undefined_goal(key_);
    Context::ProfileScope profile(context, module_, key_, false);
    next = profile.wrap(next);
    const auto view = rows_;
    std::size_t cuts = 0;
    std::array<Word, 8> local_slots;
    std::vector<Word> large_slots;
    for (const auto& row : *view) {
        context.profile_clause();
        const Context::Scope undo(context);
        std::span<Word> slots(local_slots);
        if (row->variables > slots.size()) {
            large_slots.resize(row->variables);
            slots = large_slots;
        }
        slots = slots.first(row->variables);
        std::fill(slots.begin(), slots.end(), absent);
        if (match(context, args, *row, slots)) {
            if (row->body ? context.execute_stored(*row->body, slots, cuts, next, row->module) : next()) {
                return true;
            }
            if (cuts != 0) break;
        }
    }
    return false;
}

bool DynamicRelation::clauses(Context& context, std::span<const Word> args, Word body, Continuation next) {
    const auto view = rows_;
    std::vector<Word> slots;
    for (const auto& row : *view) {
        const Context::Scope undo(context);
        slots.assign(row->variables, absent);
        if (match(context, args, *row, slots) &&
            context.unify(body, row->body ? context.materialize(*row->body, slots) : context.truth) && next()) return true;
    }
    return false;
}

void DynamicRelation::abolish() {
    rows_ = std::make_shared<Rows>();
    defined_ = false;
}

void DynamicRelation::remove_source(Word source) {
    const auto from_source = [&](const RowHandle& row) { return row->source == source; };
    if (std::any_of(rows_->begin(), rows_->end(), from_source)) std::erase_if(edit(), from_source);
}

bool DynamicRelation::retract(Context& context, std::span<const Word> args, Continuation next,
                              std::optional<Word> body) {
    const auto view = rows_;
    std::vector<Word> slots;
    for (const auto& row : *view) {
        if (!body && row->body) continue;
        const Context::Scope undo(context);
        slots.assign(row->variables, absent);
        if (match(context, args, *row, slots) &&
            (!body || context.unify(*body, row->body ? context.materialize(*row->body, slots) : context.truth))) {
            erase(row);
            if (next()) return true;
        }
    }
    return false;
}

void DynamicRelation::retract_all(Context& context, std::span<const Word> args) {
    defined_ = true;
    if (rows_->empty()) return;
    std::vector<Word> slots;
    std::erase_if(edit(), [&](const RowHandle& row) {
        const Context::Scope undo(context);
        slots.assign(row->variables, absent);
        return match(context, args, *row, slots);
    });
}

Context::Call Context::callable(Word goal) {
    goal = root(goal);
    if (variable(goal)) throw RuntimeFault(Fault::instantiation);
    if (is_integer(goal) || is_float(goal) || is_stream(goal) || goal == absent) {
        predicate_error("type_error", "callable", goal);
    }
    if (!compound(goal)) return {predicate_key(static_cast<Symbol>(goal >> 2), 0), {}, {}};
    const Word key = heap_[goal >> 2];
    const auto arity = static_cast<std::uint32_t>(key);
    Call call{key, {}, {}};
    if (arity <= call.small.size()) {
        for (std::size_t i = 0; i < arity; ++i) call.small[i] = field(goal, i);
    } else {
        call.large.reserve(arity);
        for (std::size_t i = 0; i < arity; ++i) call.large.push_back(field(goal, i));
    }
    return call;
}

void Context::Call::append(std::span<const Word> extra) {
    const auto count = static_cast<std::uint32_t>(key);
    const auto arity = count + extra.size();
    if (arity <= small.size()) {
        std::copy(extra.begin(), extra.end(), small.begin() + count);
    } else {
        if (count <= small.size()) large.assign(small.begin(), small.begin() + count);
        large.insert(large.end(), extra.begin(), extra.end());
    }
    key = predicate_key(static_cast<Symbol>(key >> 32), arity);
}

bool Context::invoke_extra(Word closure, std::span<const Word> extra, std::size_t& cuts,
                           Continuation next, Symbol module) {
    auto call = callable(closure);
    const auto args = call.arguments();
    if (args.size() == 2 && operation(call.key) == GoalOp::qualify) {
        return invoke_extra(args[1], extra, cuts, next, module_name(args[0]));
    }
    call.append(extra);
    return execute_call(call, cuts, next, module);
}

Word Context::expand_grammar(Word grammar, Word input, Word output) {
    grammar = root(grammar);
    if (variable(grammar)) return make(phrase_symbol, grammar, input, output);
    if (grammar == empty_list || shape(grammar, header(list_symbol, 2))) {
        std::vector<Word> items;
        std::vector<Word> seen;
        while (shape(grammar, header(list_symbol, 2))) {
            if (std::find(seen.begin(), seen.end(), grammar) != seen.end()) {
                throw std::runtime_error("cyclic DCG terminal list");
            }
            seen.push_back(grammar);
            items.push_back(field(grammar, 0));
            grammar = root(field(grammar, 1));
        }
        if (grammar != empty_list) throw std::runtime_error("DCG terminals require a proper list");
        for (auto item = items.rbegin(); item != items.rend(); ++item) {
            output = make(list_symbol, *item, output);
        }
        return make(unify_symbol, input, output);
    }
    auto call = callable(grammar);
    const auto symbol = static_cast<Symbol>(call.key >> 32);
    const auto op = operation(call.key);
    const auto args = call.arguments();
    if (args.size() == 2 && (op == GoalOp::conjunction || op == GoalOp::if_then)) {
        const auto middle = fresh();
        const auto first = expand_grammar(args[0], input, middle);
        const auto last = expand_grammar(args[1], middle, output);
        return make(symbol, first, last);
    }
    if (args.size() == 2 && op == GoalOp::disjunction) {
        const auto left = expand_grammar(args[0], input, output);
        const auto right = expand_grammar(args[1], input, output);
        return make(symbol, left, right);
    }
    if (args.size() == 2 && op == GoalOp::qualify) {
        return make(symbol, args[0], expand_grammar(args[1], input, output));
    }
    if ((args.empty() && op == GoalOp::cut) || (args.size() == 1 && op == GoalOp::braces)) {
        return make(conjunction_symbol, args.empty() ? grammar : args[0], make(unify_symbol, input, output));
    }
    if (args.size() == 1 && op == GoalOp::negation) {
        const Word probe = expand_grammar(args[0], input, fresh());
        return make(conjunction_symbol, make(symbol, probe), make(unify_symbol, input, output));
    }
    const std::array state{input, output};
    call.append(state);
    return make_fields(symbol, call.arguments());
}

bool Context::phrase(Word grammar, Word input, Word output, Continuation next, Symbol module) {
    const Scope undo(*this);
    grammar = root(grammar);
    if (variable(grammar)) throw RuntimeFault(Fault::instantiation);
    for (const Word arg : {input, output}) {
        const Word state = root(arg);
        if (!variable(state) && state != empty_list && !shape(state, header(list_symbol, 2))) {
            throw std::runtime_error("phrase expects a list or variable");
        }
    }
    if (grammar == empty_list || shape(grammar, header(list_symbol, 2))) {
        return control(expand_grammar(grammar, input, output), next, module);
    }
    const auto call = callable(grammar);
    const auto op = operation(call.key);
    if (op == GoalOp::conjunction || op == GoalOp::disjunction || op == GoalOp::if_then ||
        op == GoalOp::qualify || op == GoalOp::cut || op == GoalOp::braces || op == GoalOp::negation) {
        return control(expand_grammar(grammar, input, output), next, module);
    }
    std::size_t cuts = 0;
    const std::array state{input, output};
    return invoke_extra(grammar, state, cuts, next, module);
}

GoalOp Context::operation(Word key) const {
    const auto symbol = key >> 32;
    return symbol < operations.size() ? operations[symbol] : GoalOp::call;
}

Symbol Context::module_name(Word name) {
    name = root(name);
    if (variable(name)) throw RuntimeFault(Fault::instantiation);
    if (!is_atom(name)) predicate_error("type_error", "atom", name);
    const auto id = static_cast<Symbol>(name >> 2);
    if (id < symbols.size() && symbols[id] == "user") return user_module;
    return id;
}

std::optional<Word> Context::resolve(Word key, Symbol module) const {
    if (const auto scope = module_targets.find(module); scope != module_targets.end()) {
        if (const auto target = scope->second.find(key); target != scope->second.end()) return target->second;
    }
    if (module == user_module) return key;
    return std::nullopt;
}

Context::ClauseTerm Context::clause_term(Word clause, Symbol module) {
    auto call = callable(clause);
    const auto args = call.arguments();
    if (operation(call.key) == GoalOp::qualify && args.size() == 2) {
        return clause_term(args[1], module_name(args[0]));
    }
    if (operation(call.key) == GoalOp::rule && args.size() == 2) {
        auto term = clause_term(args[0], module);
        if (term.body) predicate_error("type_error", "callable", args[0]);
        term.body = args[1];
        return term;
    }
    return {std::move(call), std::nullopt, module};
}

DynamicRelation* Context::database(Word key, Symbol module, bool create, bool inspect) {
    if (const auto target = resolve(key, module)) {
        if (const auto found = dynamic_ids.find(*target); found != dynamic_ids.end()) return &dynamic[found->second];
        if (predicates.contains(*target)) {
            permission_error(inspect ? "access" : "modify", inspect ? "private_procedure" : "static_procedure", indication(key));
        }
    }
    if (builtins.contains(key) || (operation(key) == GoalOp::meta_call && static_cast<std::uint32_t>(key) > 0)) {
        permission_error(inspect ? "access" : "modify", inspect ? "private_procedure" : "static_procedure", indication(key));
    }
    if (create) {
        if (const auto imports = runtime_imports_.find(module); imports != runtime_imports_.end() && imports->second.contains(key)) {
            permission_error("modify", "static_procedure", indication(key));
        }
        auto& table = runtime_predicates_[module].try_emplace(key, false).first->second;
        table.set_key(key, module);
        return &table;
    }
    if (const auto scope = runtime_predicates_.find(module); scope != runtime_predicates_.end()) {
        if (const auto found = scope->second.find(key); found != scope->second.end()) return &found->second;
    }
    return nullptr;
}

void Context::assert_clause(Word clause, bool front, Symbol module) {
    const auto term = clause_term(clause, module);
    database(term.head.key, term.module, true)->insert(*this, term.head.arguments(), front, term.body, term.module);
}

bool Context::retract_clause(Word clause, Continuation next, Symbol module) {
    const auto term = clause_term(clause, module);
    const auto table = database(term.head.key, term.module, false);
    return table && table->retract(*this, term.head.arguments(), next, term.body);
}

void Context::retract_all(Word head, Symbol module) {
    const auto term = clause_term(head, module);
    if (term.body) predicate_error("type_error", "callable", head);
    database(term.head.key, term.module, true)->retract_all(*this, term.head.arguments());
}

Word Context::indication(Word key) {
    const auto symbol = static_cast<Symbol>(intern_atom("/") >> 2);
    return make(symbol, atom(static_cast<Symbol>(key >> 32)),
                integer_word(static_cast<int>(static_cast<std::uint32_t>(key))));
}

Word Context::inspect_indicator(Word value, Symbol& module, bool partial) {
    value = root(value);
    if (compound(value) && static_cast<std::uint32_t>(heap_[value >> 2]) == 2 &&
        operation(heap_[value >> 2]) == GoalOp::qualify) {
        module = module_name(field(value, 0));
        value = root(field(value, 1));
    }
    if (variable(value) && partial) return value;
    if (variable(value)) throw RuntimeFault(Fault::instantiation);
    const auto symbol = static_cast<Symbol>(intern_atom("/") >> 2);
    if (!shape(value, header(symbol, 2))) predicate_error("type_error", "predicate_indicator", value);
    const auto name = root(field(value, 0));
    const auto arity = root(field(value, 1));
    if (!partial && (variable(name) || variable(arity))) throw RuntimeFault(Fault::instantiation);
    if (!variable(name) && !is_atom(name)) predicate_error("type_error", "atom", name);
    if (!variable(arity) && !is_integer(arity)) predicate_error("type_error", "integer", arity);
    if (is_integer(arity) && integer(arity) < 0) predicate_error("domain_error", "not_less_than_zero", arity);
    return value;
}

bool Context::clauses(Word head, Word body, Continuation next, Symbol module) {
    const auto term = clause_term(head, module);
    if (term.body) predicate_error("type_error", "callable", head);
    const auto table = database(term.head.key, term.module, false, true);
    return table && table->clauses(*this, term.head.arguments(), body, next);
}

void Context::abolish(Word indicator, Symbol module) {
    const auto value = inspect_indicator(indicator, module, false);
    const auto name = static_cast<Symbol>(root(field(value, 0)) >> 2);
    const auto arity = static_cast<std::size_t>(integer(root(field(value, 1))));
    if (const auto table = database(predicate_key(name, arity), module, false)) table->abolish();
}

bool Context::current_predicate(Word indicator, Continuation next, Symbol module) {
    const auto requested = inspect_indicator(indicator, module, true);
    std::vector<Word> keys;
    if (const auto scope = module_targets.find(module); scope != module_targets.end()) {
        for (const auto& [logical, target] : scope->second) {
            const auto idx = dynamic_ids.find(target);
            if (idx == dynamic_ids.end() || dynamic[idx->second].defined()) keys.push_back(logical);
        }
    }
    if (const auto scope = runtime_predicates_.find(module); scope != runtime_predicates_.end()) {
        for (const auto& [key, table] : scope->second) if (table.defined()) keys.push_back(key);
    }
    if (const auto scope = runtime_imports_.find(module); scope != runtime_imports_.end()) {
        for (const auto& [key, binding] : scope->second) keys.push_back(key);
    }
    std::sort(keys.begin(), keys.end());
    keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
    for (const auto key : keys) {
        const Scope undo(*this);
        if (unify(requested, indication(key)) && next()) return true;
    }
    return false;
}

Context::ModuleItems Context::import_items(Word list, Symbol owner) {
    ModuleItems items;
    const auto dcg = header(static_cast<Symbol>(intern_atom("//") >> 2), 2);
    const auto op = header(static_cast<Symbol>(intern_atom("op") >> 2), 3);
    for (auto item : list_elements(list)) {
        item = root(item);
        if (shape(item, op)) {
            const auto specs = operator_specs(field(item, 0), field(item, 1), field(item, 2));
            items.operators.insert(items.operators.end(), specs.begin(), specs.end());
            continue;
        }
        Symbol scope = owner;
        const bool grammar = shape(item, dcg);
        const auto indicator = grammar ? make(static_cast<Symbol>(intern_atom("/") >> 2), field(item, 0), field(item, 1)) : item;
        const auto descriptor = inspect_indicator(indicator, scope, false);
        if (scope != owner) predicate_error("type_error", "predicate_indicator", item);
        const auto name = static_cast<Symbol>(root(field(descriptor, 0)) >> 2);
        const auto arity = static_cast<std::size_t>(integer(root(field(descriptor, 1)))) + (grammar ? 2 : 0);
        if (arity > 65535) predicate_error("representation_error", "max_arity");
        items.predicates.push_back(predicate_key(name, arity));
    }
    return items;
}

bool Context::undefined_goal(Word key) {
    if (unknown == prolog::Unknown::error) predicate_error("existence_error", "procedure", indication(key));
    if (unknown == prolog::Unknown::warning) {
        std::cerr << "Warning: undefined predicate " << symbols[key >> 32] << '/' << static_cast<std::uint32_t>(key) << '\n';
    }
    return false;
}

void Context::set_flag(Word name, Word value) {
    if (variable(root(name)) || variable(root(value))) throw RuntimeFault(Fault::instantiation);
    const auto flag = require_atom(name);
    const auto setting = is_atom(root(value)) ? atom_name(value) : std::string_view{};
    if (flag == "double_quotes") {
        const auto found = std::find(prolog::double_quotes_names.begin(), prolog::double_quotes_names.end(), setting);
        if (found != prolog::double_quotes_names.end()) {
            double_quotes = static_cast<prolog::DoubleQuotes>(found - prolog::double_quotes_names.begin());
            return;
        }
    } else if (flag == "unknown") {
        const auto found = std::find(prolog::unknown_names.begin(), prolog::unknown_names.end(), setting);
        if (found != prolog::unknown_names.end()) {
            unknown = static_cast<prolog::Unknown>(found - prolog::unknown_names.begin());
            return;
        }
    } else if (flag == "char_conversion" || flag == "character_escapes") {
        if (setting == "on" || setting == "off" || setting == "true" || setting == "false") {
            const bool enabled = setting == "on" || setting == "true";
            if (flag == "char_conversion") lexical.convert = enabled;
            else lexical.escapes = enabled;
            return;
        }
    } else if (flag == "debug") {
        if (setting == "off" || setting == "false") return;
        if (setting == "on" || setting == "true") permission_error("modify", "flag", root(name));
    } else if (flag == "bounded" || flag == "min_integer" || flag == "max_integer" ||
               flag == "max_arity" || flag == "max_char" || flag == "integer_rounding_function") {
        value = root(value);
        const bool valid = flag == "bounded" ? (setting == "true" || setting == "false") :
            flag == "integer_rounding_function" ? (setting == "toward_zero" || setting == "down") :
            flag == "max_arity" ? (setting == "unbounded" || (is_integer(value) && integer(value) >= 0)) :
            flag == "max_char" ? (is_integer(value) && integer(value) >= 0) : is_integer(value);
        if (valid) permission_error("modify", "flag", root(name));
    } else {
        predicate_error("domain_error", "prolog_flag", root(name));
    }
    const auto plus = static_cast<Symbol>(intern_atom("+") >> 2);
    predicate_error("domain_error", "flag_value", make(plus, root(name), root(value)));
}

bool Context::current_flag(Word name, Word value, Continuation next) {
    name = root(name);
    if (!variable(name)) require_atom(name);
    const std::array flags{
        std::pair{intern_atom("double_quotes"), intern_atom(prolog::double_quotes_names[static_cast<std::size_t>(double_quotes)])},
        std::pair{intern_atom("unknown"), intern_atom(prolog::unknown_names[static_cast<std::size_t>(unknown)])},
        std::pair{intern_atom("char_conversion"), intern_atom(lexical.convert ? "on" : "off")},
        std::pair{intern_atom("character_escapes"), intern_atom(lexical.escapes ? "true" : "false")},
        std::pair{intern_atom("debug"), intern_atom("off")},
        std::pair{intern_atom("bounded"), intern_atom("true")},
        std::pair{intern_atom("min_integer"), integer_word(std::numeric_limits<int>::min())},
        std::pair{intern_atom("max_integer"), integer_word(std::numeric_limits<int>::max())},
        std::pair{intern_atom("max_arity"), integer_word(65535)},
        std::pair{intern_atom("max_char"), integer_word(0x10ffff)},
        std::pair{intern_atom("integer_rounding_function"), intern_atom("toward_zero")}
    };
    for (const auto& [flag, setting] : flags) {
        if (!variable(name) && flag != name) continue;
        const Scope undo(*this);
        if (unify(name, flag) && unify(value, setting) && next()) return true;
        if (!variable(name)) return false;
    }
    if (!variable(name)) predicate_error("domain_error", "prolog_flag", name);
    return false;
}

void Context::char_conversion(Word from, Word to) {
    const int input = character_code(from);
    const int output = character_code(to);
    lexical.set_conversion(input, output);
}

bool Context::current_char_conversion(Word from, Word to, Continuation next) {
    const int source = variable(root(from)) ? -1 : character_code(from);
    const int target = variable(root(to)) ? -1 : character_code(to);
    const auto entries = lexical.conversions();
    for (const auto& [i, mapped] : entries) {
        if ((source >= 0 && source != i) || (target >= 0 && target != mapped)) continue;
        const Scope undo(*this);
        if (unify(from, character_atom(i)) && unify(to, character_atom(mapped)) && next()) return true;
    }
    return false;
}

bool Context::execute(Word goal, std::size_t& cuts, Continuation next, Symbol module) {
    return execute_call(callable(goal), cuts, next, module);
}

bool Context::disjoin(Word left, Word right, std::size_t& cuts, Continuation next, Symbol module) {
    left = root(left);
    if (compound(left)) {
        const Word key = heap_[left >> 2];
        if (static_cast<std::uint32_t>(key) == 2 && operation(key) == GoalOp::if_then) {
            return condition(field(left, 0), field(left, 1), right, cuts, next, module);
        }
    }
    const Scope undo(*this);
    const auto checkpoint = mark();
    const auto before = cuts;
    if (execute(left, cuts, next, module)) return true;
    if (cuts != before) return false;
    rewind(checkpoint);
    return execute(right, cuts, next, module);
}

bool Context::condition(Word when, Word yes, std::optional<Word> no, std::size_t& cuts, Continuation next,
                        Symbol module) {
    const Scope undo(*this);
    const auto checkpoint = mark();
    bool matched = false;
    bool stop = false;
    auto first = [&] {
        matched = true;
        stop = execute(yes, cuts, next, module);
        return true;
    };
    std::size_t condition_cuts = 0;
    execute(when, condition_cuts, Continuation::from(first), module);
    if (raised()) return true;
    if (matched) return stop;
    rewind(checkpoint);
    return no && execute(*no, cuts, next, module);
}

bool Context::first_solution(Word goal, Continuation next, Symbol module) {
    const Scope undo(*this);
    bool stop = false;
    auto first = [&] {
        stop = next();
        return true;
    };
    control(goal, Continuation::from(first), module);
    return stop || raised();
}

bool Context::collect(Word value, Word goal, Word list, Continuation next, Symbol module, Collection mode) {
    if (!variable(root(list)) && root(list) != empty_list) list_elements(list, true);
    const auto callable = root(goal);
    if (!variable(callable) && !is_atom(callable) && !compound(callable)) {
        predicate_error("type_error", "callable", callable);
    }
    std::array<Word, 8> atomic;
    std::size_t atomic_count = 0;
    std::vector<TermSnapshot> answers;
    std::vector<Word> active;
    std::vector<Word> slots;
    {
        const Scope discard_bindings(*this);
        auto capture = [&] {
            const auto term = root(value);
            const bool scalar = is_integer(term) || is_float(term) || is_atom(term);
            if (answers.empty() && scalar && atomic_count < atomic.size()) {
                atomic[atomic_count++] = term;
                return false;
            }
            if (answers.empty()) {
                answers.reserve(atomic.size() + 1);
                for (std::size_t i = 0; i < atomic_count; ++i) {
                    answers.push_back({{atomic[i], {}}, 0});
                }
            }
            slots.clear();
            auto answer = scalar ? StoredTerm{term, {}} : store(term, active, slots);
            answers.push_back({std::move(answer), slots.size()});
            return false;
        };
        control(goal, Continuation::from(capture), module);
    }
    if (raised()) return true;
    if (mode != Collection::all && answers.empty() && atomic_count == 0) return false;
    const Scope undo(*this);
    const auto set = [&](std::span<Word> terms) {
        std::sort(terms.begin(), terms.end(), [&](Word a, Word b) { return compare_terms(a, b) < 0; });
        const auto end = std::unique(terms.begin(), terms.end(), [&](Word a, Word b) {
            return compare_terms(a, b) == 0;
        });
        return terms.first(static_cast<std::size_t>(end - terms.begin()));
    };
    if (answers.empty()) {
        auto terms = std::span(atomic).first(atomic_count);
        if (mode == Collection::set) terms = set(terms);
        return unify(list, make_list(terms)) && next();
    }
    if (mode == Collection::set) {
        std::vector<Word> terms;
        terms.reserve(answers.size());
        for (const auto& answer : answers) {
            slots.assign(answer.variables, absent);
            terms.push_back(materialize(answer.term, slots));
        }
        return unify(list, make_list(set(terms))) && next();
    }
    Word result = empty_list;
    for (auto answer = answers.rbegin(); answer != answers.rend(); ++answer) {
        slots.assign(answer->variables, absent);
        result = make(list_symbol, materialize(answer->term, slots), result);
    }
    return unify(list, result) && next();
}

bool Context::collect_grouped(Word value, Word goal, Word list, bool unique, Continuation next, Symbol module) {
    std::vector<Word> excluded;
    term_vars(value, excluded);
    std::vector<Word> wrappers;
    for (goal = root(goal); compound(goal);) {
        const auto key = heap_[goal >> 2];
        if (static_cast<std::uint32_t>(key) != 2) break;
        const auto op = operation(key);
        if (std::find(wrappers.begin(), wrappers.end(), goal) != wrappers.end()) {
            throw std::runtime_error("cyclic outer goal in bagof/setof");
        }
        if (op == GoalOp::qualify) module = module_name(field(goal, 0));
        else if (op == GoalOp::existential) term_vars(field(goal, 0), excluded);
        else break;
        wrappers.push_back(goal);
        goal = root(field(goal, 1));
    }
    std::vector<Word> free;
    term_vars(goal, free);
    std::erase_if(free, [&](Word variable) {
        return std::find(excluded.begin(), excluded.end(), variable) != excluded.end();
    });
    if (free.empty()) return collect(value, goal, list, next, module, unique ? Collection::set : Collection::bag);
    if (!variable(root(list)) && root(list) != empty_list) list_elements(list, true);

    struct Row {
        StoredTerm key;
        StoredTerm value;
        std::size_t variables;
        Word normalized_key = absent;
    };
    std::vector<Row> rows;
    std::vector<Word> slots, active;
    {
        const Scope discard_bindings(*this);
        const auto key = make_list(free);
        auto capture = [&] {
            slots.clear();
            auto saved_key = store(key, active, slots);
            auto saved_value = store(value, active, slots);
            rows.push_back({std::move(saved_key), std::move(saved_value), slots.size()});
            return false;
        };
        control(goal, Continuation::from(capture), module);
    }
    if (raised()) return true;
    if (rows.empty()) return false;

    const Scope undo(*this);
    slots.clear();
    const auto order = [&](Word a, Word b) { return compare_terms(a, b) < 0; };
    for (auto& row : rows) {
        if (slots.size() < row.variables) slots.resize(row.variables, absent);
        row.normalized_key = materialize(row.key, slots);
    }
    std::stable_sort(rows.begin(), rows.end(), [&](const Row& a, const Row& b) {
        return order(a.normalized_key, b.normalized_key);
    });
    const Word free_list = make_list(free);
    std::vector<Word> answers;
    for (auto first = rows.begin(); first != rows.end();) {
        const Scope group(*this);
        const auto last = std::find_if(first + 1, rows.end(), [&](const Row& row) {
            return compare_terms(first->normalized_key, row.normalized_key) != 0;
        });
        slots.assign(first->variables, absent);
        const Word key = materialize(first->key, slots);
        const auto last_variable = std::find(slots.begin(), slots.end(), absent);
        const std::vector<Word> key_slots(slots.begin(), last_variable);
        if (unify(free_list, key)) {
            answers.clear();
            for (auto row = first; row != last; ++row) {
                slots.assign(row->variables, absent);
                std::copy(key_slots.begin(), key_slots.end(), slots.begin());
                answers.push_back(materialize(row->value, slots));
            }
            if (unique) {
                std::sort(answers.begin(), answers.end(), order);
                answers.erase(std::unique(answers.begin(), answers.end(), [&](Word a, Word b) {
                    return compare_terms(a, b) == 0;
                }), answers.end());
            }
            if (unify(list, make_list(answers)) && next()) return true;
        }
        first = last;
    }
    return false;
}

bool Context::raise(Word ball) {
    if (variable(root(ball))) throw RuntimeFault(Fault::instantiation);
    std::vector<Word> active;
    std::vector<Word> slots;
    auto copy = store(ball, active, slots);
    raised_.emplace(TermSnapshot{std::move(copy), slots.size()});
    return true;
}

Word Context::fault_term(Fault reason) {
    Word name = int_overflow;
    if (reason == Fault::zero_divisor) name = zero_divisor;
    else if (reason == Fault::float_overflow) name = float_overflow;
    else if (reason == Fault::undefined) name = undefined;
    const Word category = reason == Fault::instantiation ? instantiation_error : make(evaluation_error_symbol, name);
    return make(error_symbol, category, fresh());
}

bool Context::catch_goal(Word goal, Word catcher, Word recovery, Continuation next, Symbol module) {
    const Scope undo(*this);
    const auto checkpoint = mark();
    bool in_continuation = false;
    auto after = [&] {
        in_continuation = true;
        const bool stop = next();
        if (!raised()) in_continuation = false;
        return stop;
    };
    bool stop;
    try {
        stop = control(goal, Continuation::from(after), module);
    } catch (const RuntimeFault& exception) {
        if (in_continuation) throw;
        rewind(checkpoint);
        if (!unify(catcher, fault_term(exception.reason))) throw;
        return control(recovery, next, module);
    } catch (const TermFault& exception) {
        if (in_continuation) throw;
        rewind(checkpoint);
        std::vector<Word> slots(exception.snapshot.variables, absent);
        if (!unify(catcher, materialize(exception.snapshot.term, slots))) throw;
        return control(recovery, next, module);
    }
    if (!raised() || in_continuation) return stop;
    auto exception = std::move(*raised_);
    raised_.reset();
    rewind(checkpoint);
    std::vector<Word> slots(exception.variables, absent);
    if (!unify(catcher, materialize(exception.term, slots))) {
        raised_.emplace(std::move(exception));
        return true;
    }
    return control(recovery, next, module);
}

bool Context::execute_stored(const StoredTerm& goal, std::span<Word> slots, std::size_t& cuts,
                             Continuation next, Symbol module) {
    if (goal.fields.empty()) return execute(materialize(goal, slots), cuts, next, module);
    const auto op = operation(goal.value);
    if (goal.fields.size() == 2 && op == GoalOp::evaluate) {
        const auto result = materialize(goal.fields[0], slots);
        return unify(result, evaluate_stored(goal.fields[1], slots)) && next();
    }
    if (goal.fields.size() == 2 && op == GoalOp::conjunction) {
        const auto before = cuts;
        bool stop = false;
        auto rest = [&] {
            stop = execute_stored(goal.fields[1], slots, cuts, next, module);
            return stop || cuts != before;
        };
        execute_stored(goal.fields[0], slots, cuts, Continuation::from(rest), module);
        return stop || raised();
    }
    Call call{goal.value, {}, {}};
    if (goal.fields.size() <= call.small.size()) {
        for (std::size_t i = 0; i < goal.fields.size(); ++i) {
            call.small[i] = materialize(goal.fields[i], slots);
        }
    } else {
        call.large.reserve(goal.fields.size());
        for (const auto& arg : goal.fields) call.large.push_back(materialize(arg, slots));
    }
    return execute_call(call, cuts, next, module);
}

bool Context::execute_call(const Call& call, std::size_t& cuts, Continuation next, Symbol module) {
    if (active_profile_) ++active_profile_->row_->dispatches;
    const auto op = operation(call.key);
    const auto args = call.arguments();
    if (op == GoalOp::meta_call && !args.empty()) {
        const Scope undo(*this);
        std::size_t inner_cuts = 0;
        return invoke_extra(args[0], args.subspan(1), inner_cuts, next, module);
    }
    if (op == GoalOp::phrase && (args.size() == 2 || args.size() == 3)) {
        return phrase(args[0], args[1], args.size() == 3 ? args[2] : empty_list, next, module);
    }
    if (args.empty()) {
        switch (op) {
        case GoalOp::cut: ++cuts; return next();
        case GoalOp::truth: return next();
        case GoalOp::fail: return false;
        case GoalOp::newline: newline(); return next();
        case GoalOp::flush: flush_output(); return next();
        case GoalOp::halt: throw Halt{0};
        case GoalOp::at_end_of_stream: return at_end(absent) && next();
        case GoalOp::repeat: {
            for (;;) {
                const Scope undo(*this);
                if (next()) return true;
            }
        }
        default: break;
        }
    } else if (args.size() == 1) {
        switch (op) {
        case GoalOp::raise: return raise(args[0]);
        case GoalOp::once: return first_solution(args[0], next, module);
        case GoalOp::negation: {
            bool succeeded;
            {
                const Scope undo(*this);
                auto first = [] { return true; };
                succeeded = control(args[0], Continuation::from(first), module);
            }
            return raised() || (!succeeded && next());
        }
        case GoalOp::asserta: assert_clause(args[0], true, module); return next();
        case GoalOp::assertz: assert_clause(args[0], false, module); return next();
        case GoalOp::retract: return retract_clause(args[0], next, module);
        case GoalOp::retractall: retract_all(args[0], module); return next();
        case GoalOp::is_variable: return variable(root(args[0])) && next();
        case GoalOp::nonvar: return !variable(root(args[0])) && next();
        case GoalOp::is_integer: return is_integer(root(args[0])) && next();
        case GoalOp::is_float: return is_float(root(args[0])) && next();
        case GoalOp::is_number: {
            const auto term = root(args[0]);
            return (is_integer(term) || is_float(term)) && next();
        }
        case GoalOp::is_atom: return is_atom(root(args[0])) && next();
        case GoalOp::is_atomic: {
            const auto term = root(args[0]);
            return !variable(term) && !compound(term) && next();
        }
        case GoalOp::is_compound: return compound(root(args[0])) && next();
        case GoalOp::is_callable: {
            const auto term = root(args[0]);
            return (is_atom(term) || compound(term)) && next();
        }
        case GoalOp::ground: {
            std::vector<Word> variables;
            term_vars(args[0], variables);
            return variables.empty() && next();
        }
        case GoalOp::acyclic: return !has_cycle(args[0]) && next();
        case GoalOp::write: write_term(args[0], false, absent, module); return next();
        case GoalOp::writeq: write_term(args[0], true, absent, module); return next();
        case GoalOp::put_code: put_character(args[0]); return next();
        case GoalOp::get_code: return match_code(args[0], false) && next();
        case GoalOp::peek_code: return match_code(args[0], true) && next();
        case GoalOp::read: return unify(args[0], read_term(absent, module)) && next();
        case GoalOp::close_stream: close_file(args[0]); return next();
        case GoalOp::set_input: set_input(args[0]); return next();
        case GoalOp::set_output: set_output(args[0]); return next();
        case GoalOp::current_input: return unify(args[0], current_input()) && next();
        case GoalOp::current_output: return unify(args[0], current_output()) && next();
        case GoalOp::newline: newline(args[0]); return next();
        case GoalOp::flush: flush_output(args[0]); return next();
        case GoalOp::at_end_of_stream: return at_end(args[0]) && next();
        case GoalOp::get_byte: return match_code(args[0], false, absent, true) && next();
        case GoalOp::peek_byte: return match_code(args[0], true, absent, true) && next();
        case GoalOp::put_byte: put_character(args[0], absent, true); return next();
        case GoalOp::get_char: return match_text_character(args[0], false, absent) && next();
        case GoalOp::peek_char: return match_text_character(args[0], true, absent) && next();
        case GoalOp::put_char: put_text_character(args[0], absent); return next();
        case GoalOp::abolish: abolish(args[0], module); return next();
        case GoalOp::current_predicate: return current_predicate(args[0], next, module);
        case GoalOp::consult: consult(args[0], module); return next();
        case GoalOp::ensure_loaded: consult(args[0], module, false); return next();
        case GoalOp::use_module: consult(args[0], module, false, true); return next();
        case GoalOp::reexport: consult(args[0], module, false, true, absent, true); return next();
        case GoalOp::halt: {
            const auto code = root(args[0]);
            if (variable(code)) throw RuntimeFault(Fault::instantiation);
            if (!is_integer(code)) predicate_error("type_error", "integer", code);
            throw Halt{integer(code)};
        }
        case GoalOp::write_canonical: write_term(args[0], true, absent, module, true); return next();
        default: break;
        }
    } else if (args.size() == 2) {
        switch (op) {
        case GoalOp::disjunction: return disjoin(args[0], args[1], cuts, next, module);
        case GoalOp::if_then: return condition(args[0], args[1], std::nullopt, cuts, next, module);
        case GoalOp::qualify: return execute(args[1], cuts, next, module_name(args[0]));
        case GoalOp::conjunction: {
            const auto before = cuts;
            bool stop = false;
            auto rest = [&] {
                stop = execute(args[1], cuts, next, module);
                return stop || cuts != before;
            };
            execute(args[0], cuts, Continuation::from(rest), module);
            return stop || raised();
        }
        case GoalOp::unify: return unify(args[0], args[1]) && next();
        case GoalOp::occurs_check: {
            const Scope undo(*this);
            return unify_checked(args[0], args[1]) && next();
        }
        case GoalOp::identical: return compare_terms(args[0], args[1]) == 0 && next();
        case GoalOp::not_identical: return compare_terms(args[0], args[1]) != 0 && next();
        case GoalOp::term_less: return compare_terms(args[0], args[1]) < 0 && next();
        case GoalOp::term_less_equal: return compare_terms(args[0], args[1]) <= 0 && next();
        case GoalOp::term_greater: return compare_terms(args[0], args[1]) > 0 && next();
        case GoalOp::term_greater_equal: return compare_terms(args[0], args[1]) >= 0 && next();
        case GoalOp::univ: return term_univ(args[0], args[1]) && next();
        case GoalOp::term_variables: {
            const Scope undo(*this);
            std::vector<Word> variables;
            term_vars(args[0], variables);
            return unify(args[1], make_list(variables)) && next();
        }
        case GoalOp::not_unifiable: {
            bool unifiable;
            {
                const Scope undo(*this);
                unifiable = unify(args[0], args[1]);
            }
            return !unifiable && next();
        }
        case GoalOp::copy_term: {
            const Scope undo(*this);
            std::vector<Word> active;
            std::vector<Word> slots;
            const auto term = store(args[0], active, slots);
            slots.assign(slots.size(), absent);
            return unify(args[1], materialize(term, slots)) && next();
        }
        case GoalOp::evaluate: return unify(args[0], evaluate(args[1])) && next();
        case GoalOp::less: return numeric_value(evaluate(args[0])) < numeric_value(evaluate(args[1])) && next();
        case GoalOp::less_equal: return numeric_value(evaluate(args[0])) <= numeric_value(evaluate(args[1])) && next();
        case GoalOp::greater: return numeric_value(evaluate(args[0])) > numeric_value(evaluate(args[1])) && next();
        case GoalOp::greater_equal: return numeric_value(evaluate(args[0])) >= numeric_value(evaluate(args[1])) && next();
        case GoalOp::equal: return numeric_value(evaluate(args[0])) == numeric_value(evaluate(args[1])) && next();
        case GoalOp::unequal: return numeric_value(evaluate(args[0])) != numeric_value(evaluate(args[1])) && next();
        case GoalOp::write: write_term(args[1], false, args[0], module); return next();
        case GoalOp::writeq: write_term(args[1], true, args[0], module); return next();
        case GoalOp::put_code: put_character(args[1], args[0]); return next();
        case GoalOp::get_code: return match_code(args[1], false, args[0]) && next();
        case GoalOp::peek_code: return match_code(args[1], true, args[0]) && next();
        case GoalOp::read: return unify(args[1], read_term(args[0], module)) && next();
        case GoalOp::atom_length: return atom_length(args[0], args[1]) && next();
        case GoalOp::char_code: return char_code(args[0], args[1]) && next();
        case GoalOp::atom_chars: return atom_text(args[0], args[1], false) && next();
        case GoalOp::atom_codes: return atom_text(args[0], args[1], true) && next();
        case GoalOp::number_chars: return number_text(args[0], args[1], false) && next();
        case GoalOp::number_codes: return number_text(args[0], args[1], true) && next();
        case GoalOp::stream_property: return stream_property(args[0], args[1], next);
        case GoalOp::set_stream_position: set_position(args[0], args[1]); return next();
        case GoalOp::close_stream: close_file(args[0], args[1]); return next();
        case GoalOp::get_byte: return match_code(args[1], false, args[0], true) && next();
        case GoalOp::peek_byte: return match_code(args[1], true, args[0], true) && next();
        case GoalOp::put_byte: put_character(args[1], args[0], true); return next();
        case GoalOp::get_char: return match_text_character(args[1], false, args[0]) && next();
        case GoalOp::peek_char: return match_text_character(args[1], true, args[0]) && next();
        case GoalOp::put_char: put_text_character(args[1], args[0]); return next();
        case GoalOp::clause: return clauses(args[0], args[1], next, module);
        case GoalOp::sort: return sort_list(args[0], args[1], false) && next();
        case GoalOp::keysort: return sort_list(args[0], args[1], true) && next();
        case GoalOp::read_term_options: {
            const auto term = read_with_options(absent, args[1], module);
            return term && unify(args[0], *term) && next();
        }
        case GoalOp::write_term_options: write_with_options(args[0], absent, args[1], module); return next();
        case GoalOp::write_canonical: write_term(args[1], true, args[0], module, true); return next();
        case GoalOp::set_flag: set_flag(args[0], args[1]); return next();
        case GoalOp::current_flag: return current_flag(args[0], args[1], next);
        case GoalOp::char_conversion: char_conversion(args[0], args[1]); return next();
        case GoalOp::current_char_conversion: return current_char_conversion(args[0], args[1], next);
        case GoalOp::use_module: consult(args[0], module, false, true, args[1]); return next();
        case GoalOp::reexport: consult(args[0], module, false, true, args[1], true); return next();
        default: break;
        }
    } else if (args.size() == 3) {
        switch (op) {
        case GoalOp::catch_goal: return catch_goal(args[0], args[1], args[2], next, module);
        case GoalOp::open_stream: return open_file(args[0], args[1], args[2]) && next();
        case GoalOp::findall: return collect(args[0], args[1], args[2], next, module);
        case GoalOp::bagof: return collect_grouped(args[0], args[1], args[2], false, next, module);
        case GoalOp::setof: return collect_grouped(args[0], args[1], args[2], true, next, module);
        case GoalOp::compare: {
            const int order = compare_terms(args[1], args[2]);
            return unify(args[0], intern_atom(order < 0 ? "<" : order == 0 ? "=" : ">")) && next();
        }
        case GoalOp::functor: return term_functor(args[0], args[1], args[2]) && next();
        case GoalOp::arg: return term_arg(args[0], args[1], args[2]) && next();
        case GoalOp::op: declare_operator(args[0], args[1], args[2], module); return next();
        case GoalOp::current_op: return current_operator(args[0], args[1], args[2], next, module);
        case GoalOp::atom_concat: return atom_concat(args[0], args[1], args[2], next);
        case GoalOp::read_term_options: {
            const auto term = read_with_options(args[0], args[2], module);
            return term && unify(args[1], *term) && next();
        }
        case GoalOp::write_term_options: write_with_options(args[1], args[0], args[2], module); return next();
        default: break;
        }
    } else if (args.size() == 4 && op == GoalOp::open_stream) {
        return open_file(args[0], args[1], args[2], args[3]) && next();
    } else if (args.size() == 5 && op == GoalOp::sub_atom) {
        return sub_atom(args, next);
    }
    if (const auto target = resolve(call.key, module)) {
        if (const auto found = predicates.find(*target); found != predicates.end()) return found->second(*this, args, next);
    }
    if (const auto scope = runtime_predicates_.find(module); scope != runtime_predicates_.end()) {
        if (const auto found = scope->second.find(call.key); found != scope->second.end() && found->second.defined()) {
            return found->second.call(*this, args, next);
        }
    }
    if (const auto scope = runtime_imports_.find(module); scope != runtime_imports_.end()) {
        if (const auto found = scope->second.find(call.key); found != scope->second.end()) {
            return execute_call(call, cuts, next, found->second.provider);
        }
    }
    return undefined_goal(call.key);
}

bool Context::unify_compounds(Word a, Word b) {
    pending_.clear();
    visited_.clear();
    using Pair = std::pair<Word, Word>;
    auto hash_pair = [](const Pair& pair) {
        return std::hash<Word>{}(pair.first ^
            (pair.second + Word{0x9e3779b97f4a7c15} + (pair.first << 6) + (pair.first >> 2)));
    };
    std::optional<std::unordered_set<Pair, decltype(hash_pair)>> many_pairs;
    const auto first_visit = [&](const Pair& pair) {
        if (!many_pairs && visited_.size() == 32) {
            many_pairs.emplace(visited_.begin(), visited_.end());
        }
        if (many_pairs) return many_pairs->insert(pair).second;
        if (std::find(visited_.begin(), visited_.end(), pair) != visited_.end()) return false;
        visited_.push_back(pair);
        return true;
    };
    auto step = Step::compound;
    for (;;) {
        if (step == Step::compound) {
            const auto pair = std::pair{std::min(a, b), std::max(a, b)};
            if (first_visit(pair)) {
                for (auto i = static_cast<std::uint32_t>(heap_[a >> 2]); i > 0; --i) {
                    pending_.emplace_back(field(a, i - 1), field(b, i - 1));
                }
            }
        }
        if (pending_.empty()) {
            return true;
        }
        const auto [left, right] = pending_.back();
        pending_.pop_back();
        a = left;
        b = right;
        step = unify_pair(a, b);
        if (step == Step::failed) {
            return false;
        }
    }
}

void Relation::build(const Context& context, std::size_t width, std::initializer_list<Word> facts) {
    arity = width;
    words = facts;
    indexes.resize(arity);
    for (std::size_t pos = 0; pos < words.size(); pos += arity) {
        for (std::size_t i = 0; i < arity; ++i) {
            indexes[i][context.key(words[pos + i])].push_back(pos);
        }
    }
}

bool Relation::call(Context& context, const Word* args, Continuation next) const {
    const Rows* candidates = nullptr;
    for (std::size_t i = 0; i < arity; ++i) {
        const auto value = context.root(args[i]);
        if (variable(value)) {
            continue;
        }
        const auto bucket = indexes[i].find(context.key(value));
        if (bucket == indexes[i].end()) {
            return false;
        }
        if (!candidates || bucket->second.size() < candidates->size()) {
            candidates = &bucket->second;
        }
    }
    const auto attempt = context.mark();
    const auto row = [&](std::size_t pos) {
        context.profile_clause();
        std::size_t i = 0;
        while (i < arity && context.unify(args[i], words[pos + i])) {
            ++i;
        }
        const bool finished = i == arity && next();
        context.rewind(attempt);
        return finished;
    };
    if (candidates) {
        for (const auto pos : *candidates) {
            if (row(pos)) {
                return true;
            }
        }
    } else {
        for (std::size_t pos = 0; pos < words.size(); pos += arity) {
            if (row(pos)) {
                return true;
            }
        }
    }
    return false;
}
}
