#pragma once

#include "prolog_operators.h"
#include "prolog_text.h"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <limits>
#include <map>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace native {
using Word = std::uint64_t;
using Symbol = std::uint32_t;
constexpr Symbol user_module = ~Symbol{0};
constexpr Word absent = ~Word{0};
constexpr Word float_tag = Word{1} << 63;
constexpr Word stream_tag = Word{1} << 62;
constexpr Word special_tags = float_tag | stream_tag;
constexpr Word atom(Symbol id) { return Word{id} << 2; }
constexpr bool is_float(Word value) { return (value & (special_tags | 3)) == float_tag; }
constexpr bool is_stream(Word value) { return (value & (special_tags | 3)) == stream_tag; }
constexpr bool is_atom(Word value) { return (value & (special_tags | 3)) == 0; }
constexpr Word integer_word(int value) { return (Word{std::bit_cast<std::uint32_t>(value)} << 2) | 3; }
constexpr bool is_integer(Word value) { return (value & 3) == 3 && value != absent; }
constexpr int integer(Word value) {
    if (!is_integer(value)) {
        throw std::runtime_error("answer is not an integer");
    }
    return std::bit_cast<int>(static_cast<std::uint32_t>(value >> 2));
}
constexpr bool variable(Word value) { return (value & 3) == 1; }
constexpr bool compound(Word value) { return (value & 3) == 2; }
constexpr Word header(Symbol symbol, std::size_t arity) { return (Word{symbol} << 32) | arity; }

struct Continuation {
    void* state;
    bool (*resume)(void*);

    template <typename Function>
    static Continuation from(Function& function) {
        return {&function, [](void* state) { return (*static_cast<Function*>(state))(); }};
    }

    bool operator()() const { return resume(state); }
};

class Context;
#ifdef CUTE_PROLOG_GRAPHICS
struct GraphicsSession;
void register_graphics(Context& context);
#endif

enum class Arithmetic { invalid, add, sub, mul, quot, floor_div, mod, rem, absolute,
                        bit_and, bit_or, bit_xor, shift_left, shift_right, minimum, maximum, divide, power, integral_power,
                        to_float, floor, ceiling, truncate, round, integer_part, fractional_part,
                        square_root, sine, cosine, arctangent, exponential, logarithm, sign, bit_not };
enum class GoalOp {
    call, conjunction, rule, cut, truth, fail, unify, evaluate,
    less, less_equal, greater, greater_equal, equal, unequal,
    asserta, assertz, retract, retractall, disjunction, if_then, meta_call, catch_goal, raise,
    qualify, is_variable, is_integer,
    write, writeq, newline, put_code, get_code, peek_code, flush, read,
    open_stream, close_stream, set_input, set_output, current_input, current_output,
    phrase, braces, negation, once, not_unifiable, findall, copy_term,
    is_float, is_number, is_atom, is_atomic, is_compound, is_callable, nonvar, ground, acyclic, term_variables,
    identical, not_identical, term_less, term_less_equal, term_greater, term_greater_equal,
    compare, functor, arg, univ, occurs_check, bagof, setof, existential, op, current_op,
    atom_length, atom_concat, sub_atom, atom_chars, atom_codes, char_code, number_chars, number_codes,
    stream_property, set_stream_position, at_end_of_stream, get_byte, peek_byte, put_byte,
    get_char, peek_char, put_char, clause, abolish, current_predicate, consult,
    read_term_options, write_term_options, write_canonical, sort, keysort, repeat,
    set_flag, current_flag, halt, char_conversion, current_char_conversion, use_module, ensure_loaded, reexport
};
using RuntimeCall = bool (*)(Context&, std::span<const Word>, Continuation);

constexpr Word predicate_key(Symbol symbol, std::size_t arity) { return header(symbol, arity); }

enum class Fault { instantiation, zero_divisor, int_overflow, float_overflow, undefined };

struct RuntimeFault : std::exception {
    explicit RuntimeFault(Fault reason) : reason(reason) {}
    const char* what() const noexcept override { return "Prolog runtime error"; }
    Fault reason;
};

struct Halt { int status; };

enum class Encoding { utf8, latin1, ascii, utf16_le, utf16_be, octet };
struct TextLookahead {
    std::string bytes;
    std::size_t offset = 0;
    std::streampos position{-1};
};

inline int checked(std::int64_t result) {
    if (result < std::numeric_limits<int>::min() || result > std::numeric_limits<int>::max()) {
        throw RuntimeFault(Fault::int_overflow);
    }
    return static_cast<int>(result);
}

inline int calculate(Arithmetic op, std::int64_t a, std::int64_t b) {
    switch (op) {
    case Arithmetic::add: return checked(a + b);
    case Arithmetic::sub: return checked(a - b);
    case Arithmetic::mul: return checked(a * b);
    case Arithmetic::absolute: return checked(a < 0 ? -a : a);
    case Arithmetic::bit_and: return static_cast<int>(a & b);
    case Arithmetic::bit_or: return static_cast<int>(a | b);
    case Arithmetic::bit_xor: return static_cast<int>(a ^ b);
    case Arithmetic::minimum: return static_cast<int>(std::min(a, b));
    case Arithmetic::maximum: return static_cast<int>(std::max(a, b));
    case Arithmetic::shift_left:
        if (b < 0) throw RuntimeFault(Fault::undefined);
        if (a == 0) return 0;
        if (b > 31) throw RuntimeFault(Fault::int_overflow);
        return checked(a * (std::int64_t{1} << b));
    case Arithmetic::shift_right:
        if (b < 0) throw RuntimeFault(Fault::undefined);
        return static_cast<int>(a >> std::min(b, std::int64_t{31}));
    case Arithmetic::invalid: throw std::runtime_error("unknown arithmetic operation");
    default: break;
    }
    if (b == 0) {
        throw RuntimeFault(Fault::zero_divisor);
    }
    auto quotient = a / b;
    auto remainder = a % b;
    if (op == Arithmetic::quot) return checked(quotient);
    if (op == Arithmetic::rem) return checked(remainder);
    if (remainder != 0 && ((remainder < 0) != (b < 0))) {
        --quotient;
        remainder += b;
    }
    return checked(op == Arithmetic::mod ? remainder : quotient);
}

struct Relation {
    using Rows = std::vector<std::size_t>;
    std::vector<Word> words;
    std::vector<std::unordered_map<Word, Rows>> indexes;
    std::size_t arity = 0;

    void build(const Context& context, std::size_t width, std::initializer_list<Word> facts);
    bool call(Context& context, const Word* args, Continuation next) const;
};

struct StoredTerm {
    Word value;
    std::vector<StoredTerm> fields;
};

struct TermSnapshot {
    StoredTerm term;
    std::size_t variables;
};

struct TermFault : std::exception {
    explicit TermFault(TermSnapshot snapshot) : snapshot(std::move(snapshot)) {}
    const char* what() const noexcept override { return "Prolog predicate error"; }
    TermSnapshot snapshot;
};

class DynamicRelation {
public:
    explicit DynamicRelation(bool defined = true) : defined_(defined) {}
    void insert(Context& context, std::span<const Word> args, bool front,
                std::optional<Word> body = std::nullopt, Symbol module = user_module, Word source = absent);
    bool call(Context& context, std::span<const Word> args, Continuation next);
    bool clauses(Context& context, std::span<const Word> args, Word body, Continuation next);
    bool retract(Context& context, std::span<const Word> args, Continuation next,
                 std::optional<Word> body = std::nullopt);
    void retract_all(Context& context, std::span<const Word> args);
    void abolish();
    void remove_source(Word source);
    void declare() { defined_ = true; }
    bool defined() const { return defined_; }
    void set_key(Word key, Symbol module) { key_ = key; module_ = module; }

private:
    struct Row {
        std::vector<StoredTerm> head;
        std::optional<StoredTerm> body;
        std::size_t variables = 0;
        Symbol module = user_module;
        Word source = absent;
    };
    using RowHandle = std::shared_ptr<const Row>;
    using Rows = std::vector<RowHandle>;
    bool match(Context& context, std::span<const Word> args, const Row& row, std::span<Word> slots);
    Rows& edit();
    void erase(const RowHandle& row);
    std::shared_ptr<Rows> rows_ = std::make_shared<Rows>();
    bool defined_ = true;
    Word key_ = absent;
    Symbol module_ = user_module;
};

class Context {
#ifdef CUTE_PROLOG_GRAPHICS
    friend void register_graphics(Context& context);
    friend struct GraphicsSession;
    std::shared_ptr<GraphicsSession> graphics_;
#endif
    struct ProfileRow {
        std::uint64_t calls = 0, answers = 0, total_ns = 0, self_ns = 0;
        std::uint64_t clauses = 0, unifications = 0, dispatches = 0;
        std::uint64_t unify_ns = 0, io_ns = 0;
    };
public:
    struct Mark { std::size_t heap, variables, trail; };

    class Scope {
    public:
        explicit Scope(Context& context) : context_(context), mark_(context.mark()) {}
        ~Scope() { context_.rewind(mark_); }
        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;

    private:
        Context& context_;
        Mark mark_;
    };

    class ProfileIO;
    class ProfileScope {
    public:
        ProfileScope(Context& context, Symbol module, Word key, bool compiled) : context_(context) {
            if (context.profiling_) enter(module, key, compiled);
        }
        ~ProfileScope() { if (row_) suspend(Clock::now()); }
        ProfileScope(const ProfileScope&) = delete;
        ProfileScope& operator=(const ProfileScope&) = delete;
        Continuation wrap(Continuation next) {
            if (!row_) return next;
            next_ = next;
            return {this, [](void* scope) { return static_cast<ProfileScope*>(scope)->answer(); }};
        }

    private:
        using Clock = std::chrono::steady_clock;
        friend class Context;
        friend class ProfileIO;
        void enter(Symbol module, Word key, bool compiled);
        void start(Clock::time_point now);
        void suspend(Clock::time_point now);
        bool answer();
        Context& context_;
        ProfileRow* row_ = nullptr;
        ProfileScope* parent_ = nullptr;
        Clock::time_point segment_, self_;
        Continuation next_{};
    };

    class ProfileIO {
    public:
        explicit ProfileIO(Context& context);
        ~ProfileIO();
        ProfileIO(const ProfileIO&) = delete;
        ProfileIO& operator=(const ProfileIO&) = delete;
    private:
        ProfileRow* row_;
        std::chrono::steady_clock::time_point start_;
    };

    void enable_profile() { profiling_ = true; }
    void write_profile(std::ostream& out) const;
    void profile_clause() { if (active_profile_) ++active_profile_->row_->clauses; }
    std::uint64_t profile_load_ns = 0, profile_query_ns = 0;

    Context() {
        variables_.reserve(128);
        trail_.reserve(128);
    }

    Mark mark() const { return {heap_size_, variables_.size(), trail_.size()}; }

    void rewind(Mark mark) {
        for (std::size_t end = trail_.size(); end > mark.trail;) {
            const Word value = trail_[--end];
            variables_[value >> 2] = value;
        }
        trail_.resize(mark.trail);
        heap_size_ = mark.heap;
        variables_.resize(mark.variables);
    }

    Word fresh() {
        const Word value = (Word{variables_.size()} << 2) | 1;
        variables_.push_back(value);
        return value;
    }

    Word ensure(Word& value) {
        if (value == absent) {
            value = fresh();
        }
        return value;
    }

    template <typename... Args>
    Word make(Symbol symbol, Args... args) {
        const auto start = heap_size_;
        constexpr auto words = sizeof...(Args) + 1;
        if (words > heap_capacity_ - start) {
            grow_heap(words);
        }
        auto* write = heap_.get() + start;
        *write++ = header(symbol, sizeof...(Args));
        ((*write++ = args), ...);
        heap_size_ += words;
        return (Word{start} << 2) | 2;
    }

    Word make_fields(Symbol symbol, std::span<const Word> args);
    Word evaluate(Word value) {
        value = root(value);
        if (is_integer(value) || is_float(value)) return value;
        return evaluate_expression(value);
    }
    double numeric_value(Word value) const {
        if (is_integer(value)) return integer(value);
        return floats_[(value & ~float_tag) >> 2];
    }
    Word float_word(double value);
    Word calculate_number(Arithmetic op, Word a, Word b) {
        if (is_integer(a) && is_integer(b) && op < Arithmetic::divide) {
            return integer_word(calculate(op, integer(a), integer(b)));
        }
        return floating_operation(op, a, b);
    }
    Word unary_number(Arithmetic op, Word value);
    bool term_functor(Word term, Word name, Word arity);
    bool term_arg(Word index, Word term, Word argument);
    bool term_univ(Word term, Word list);
    bool atom_length(Word name, Word length);
    bool atom_concat(Word prefix, Word suffix, Word whole, Continuation next);
    bool sub_atom(std::span<const Word> args, Continuation next);
    void assert_clause(Word clause, bool front, Symbol module = user_module);
    bool retract_clause(Word clause, Continuation next, Symbol module = user_module);
    void retract_all(Word head, Symbol module = user_module);
    bool execute(Word goal, std::size_t& cuts, Continuation next, Symbol module = user_module);
    bool control(Word goal, Continuation next, Symbol module = user_module) {
        std::size_t cuts = 0;
        return execute(goal, cuts, next, module);
    }
    bool raised() const { return raised_.has_value(); }

    Word root(Word value) const {
        while (variable(value)) {
            const Word bound = variables_[value >> 2];
            if (value == bound) {
                break;
            }
            value = bound;
        }
        return value;
    }

    bool shape(Word value, Word expected) const {
        return compound(value) && heap_[value >> 2] == expected;
    }

    bool may_be_atom(Word value, Word expected) const {
        value = root(value);
        return value == expected || variable(value);
    }

    bool may_have_shape(Word value, Word expected) const {
        value = root(value);
        return variable(value) || shape(value, expected);
    }

    Word field(Word value, std::size_t i) const {
        return heap_[(value >> 2) + 1 + i];
    }

    Word key(Word value) const {
        return compound(value) ? ((heap_[value >> 2] << 2) | 2) : value;
    }

    bool capture(Word& slot, Word value) {
        if (slot == absent) {
            slot = value;
            return true;
        }
        return unify(slot, value);
    }

    bool unify(Word a, Word b) {
        if (active_profile_) return profile_unify(a, b);
        return unify_words(a, b);
    }

    bool unify_words(Word a, Word b) {
        const auto step = unify_pair(a, b);
        if (step != Step::compound) {
            return step == Step::done;
        }
        return unify_compounds(a, b);
    }

    void seal() { permanent_ = heap_size_; }

    std::vector<Word> ground;
    std::vector<Relation> relations;
    std::vector<DynamicRelation> dynamic;
    std::vector<Arithmetic> arithmetic;
    std::vector<GoalOp> operations;
    std::unordered_map<Word, RuntimeCall> predicates;
    std::unordered_set<Word> builtins;
    std::unordered_map<Word, std::size_t> dynamic_ids;
    std::unordered_map<Symbol, std::unordered_map<Word, Word>> module_targets;
    std::unordered_map<Symbol, std::vector<Word>> module_exports;
    std::unordered_map<Symbol, std::vector<prolog::OperatorSpec>> module_operator_exports;
    std::vector<std::string> symbols;
    std::vector<Word> float_literals;
    std::vector<Symbol> number_symbols;
    Symbol list_symbol = 0;
    Symbol unify_symbol = 0;
    Symbol conjunction_symbol = 0;
    Symbol phrase_symbol = 0;
    Word empty_list = absent;
    Word end_of_file = absent;
    void write_term(Word value, bool quote, Word stream = absent, Symbol module = user_module,
                    bool ignore_operators = false, bool number_variables = false);
    Word read_term(Word stream = absent, Symbol module = user_module);
    void put_character(Word code, Word stream = absent, bool binary = false);
    Word get_character(bool peek, Word stream = absent, bool binary = false);
    bool match_code(Word expected, bool peek, Word stream = absent, bool binary = false);
    void newline(Word stream = absent);
    void flush_output(Word stream = absent);
    bool open_file(Word path, Word mode, Word stream, Word options = absent);
    void close_file(Word stream, Word options = absent);
    void set_input(Word stream);
    void set_output(Word stream);
    Word current_input();
    Word current_output();
    Word intern_atom(std::string_view text);
    bool load_file(std::string_view path);
    bool query(std::string_view source);
    void initialize(Word goal, Symbol module);
    Word double_quoted(std::string_view text);
    prolog::DoubleQuotes double_quotes = prolog::DoubleQuotes::codes;
    prolog::Unknown unknown = prolog::Unknown::error;
    prolog::LexicalFlags lexical;
    prolog::OperatorTable& operators(Symbol module) { return operators_[module]; }
    Word truth = absent;
    Symbol error_symbol = 0;
    Symbol evaluation_error_symbol = 0;
    Word instantiation_error = absent;
    Word zero_divisor = absent;
    Word int_overflow = absent;
    Word float_overflow = absent;
    Word undefined = absent;

private:
    bool profiling_ = false;
    ProfileScope* active_profile_ = nullptr;
    std::map<std::tuple<Symbol, Word, bool>, ProfileRow> profile_rows_;
    friend class DynamicRelation;
    enum class Step { done, compound, failed };
    struct Call {
        Word key;
        std::array<Word, 4> small{};
        std::vector<Word> large;

        std::span<const Word> arguments() const {
            const auto count = static_cast<std::uint32_t>(key);
            return count <= small.size() ? std::span<const Word>(small.data(), count) : std::span<const Word>(large);
        }
        void append(std::span<const Word> extra);
    };
    struct ClauseTerm { Call head; std::optional<Word> body; Symbol module; };

    Step unify_pair(Word& a, Word& b) {
        a = root(a);
        b = root(b);
        if (a == b) {
            return Step::done;
        }
        if (variable(b) && (!variable(a) || a < b)) {
            std::swap(a, b);
        }
        if (variable(a)) {
            trail_.push_back(a);
            variables_[a >> 2] = b;
            return Step::done;
        }
        if (!(compound(a) && compound(b))) {
            return Step::failed;
        }
        // The generator emits each immutable ground term only once.
        if (((a >> 2) < permanent_ && (b >> 2) < permanent_) || heap_[a >> 2] != heap_[b >> 2]) {
            return Step::failed;
        }
        return Step::compound;
    }

    bool unify_compounds(Word a, Word b);
    bool profile_unify(Word a, Word b);
    bool unify_checked(Word a, Word b);
    void grow_heap(std::size_t extra);
    Word evaluate_expression(Word value);
    Word evaluate_compound(Word value, std::vector<Word>& active);
    Word floating_operation(Arithmetic op, Word a, Word b);
    Arithmetic arithmetic_operation(Word tag);
    Word evaluate_stored(const StoredTerm& term, std::span<Word> slots);
    StoredTerm store(Word value, std::vector<Word>& active, std::vector<Word>& slots) const;
    Word materialize(const StoredTerm& term, std::span<Word> slots);
    void report_exception(const TermSnapshot& snapshot);
    bool execute_stored(const StoredTerm& goal, std::span<Word> slots, std::size_t& cuts, Continuation next,
                        Symbol module);
    bool execute_call(const Call& call, std::size_t& cuts, Continuation next, Symbol module);
    bool disjoin(Word left, Word right, std::size_t& cuts, Continuation next, Symbol module);
    bool condition(Word when, Word yes, std::optional<Word> no, std::size_t& cuts, Continuation next, Symbol module);
    bool first_solution(Word goal, Continuation next, Symbol module);
    enum class Collection { all, bag, set };
    bool collect(Word value, Word goal, Word list, Continuation next, Symbol module, Collection mode = Collection::all);
    bool collect_grouped(Word value, Word goal, Word list, bool unique, Continuation next, Symbol module);
    int compare_terms(Word a, Word b) const;
    void term_vars(Word term, std::vector<Word>& vars) const;
    bool has_cycle(Word term) const;
    Word make_list(std::span<const Word> elements);
    std::vector<Word> list_elements(Word list, bool partial = false);
    void declare_operator(Word priority, Word specifier, Word names, Symbol module);
    std::vector<prolog::OperatorSpec> operator_specs(Word priority, Word specifier, Word names);
    void install_operators(Symbol module, std::span<const prolog::OperatorSpec> specs);
    bool current_operator(Word priority, Word specifier, Word name, Continuation next, Symbol module);
    [[noreturn]] void predicate_error(std::string_view category, std::string_view expected, Word culprit = absent);
    [[noreturn]] void term_error(Word formal);
    [[noreturn]] void permission_error(std::string_view action, std::string_view object, Word culprit);
    bool atom_text(Word name, Word text, bool codes);
    bool number_text(Word number, Word text, bool codes);
    Word parse_numeric_text(std::string_view text);
    bool char_code(Word character, Word code);
    std::string_view require_atom(Word value);
    std::string text_from_list(Word list, bool codes);
    Word text_to_list(std::string_view text, bool codes);
    Word character_atom(int code);
    int character_code(Word character);
    bool catch_goal(Word goal, Word catcher, Word recovery, Continuation next, Symbol module);
    bool raise(Word ball);
    Word fault_term(Fault reason);
    Call callable(Word goal);
    ClauseTerm clause_term(Word clause, Symbol module);
    DynamicRelation* database(Word key, Symbol module, bool create, bool inspect = false);
    std::optional<Word> resolve(Word key, Symbol module) const;
    Word indication(Word key);
    Word inspect_indicator(Word value, Symbol& module, bool partial);
    bool clauses(Word head, Word body, Continuation next, Symbol module);
    void abolish(Word indicator, Symbol module);
    bool current_predicate(Word indicator, Continuation next, Symbol module);
    void consult(Word source, Symbol module, bool reload = true, bool require_module = false, Word imports = absent,
                 bool reexport = false);
    struct ModuleItems { std::vector<Word> predicates; std::vector<prolog::OperatorSpec> operators; };
    ModuleItems import_items(Word list, Symbol owner);
    bool sort_list(Word list, Word sorted, bool keys);
    std::optional<Word> read_with_options(Word stream, Word options, Symbol module);
    void write_with_options(Word value, Word stream, Word options, Symbol module);
    void set_flag(Word name, Word value);
    bool current_flag(Word name, Word value, Continuation next);
    void char_conversion(Word from, Word to);
    bool current_char_conversion(Word from, Word to, Continuation next);
    bool undefined_goal(Word key);
    Symbol module_name(Word name);
    GoalOp operation(Word key) const;
    enum class EofAction { error, eof_code, reset };
    enum class EofState { normal, at, past };
    struct StreamOptions {
        bool binary = false;
        bool reposition = true;
        EofAction eof = EofAction::eof_code;
        Word alias = absent;
        std::optional<Encoding> encoding;
        std::optional<bool> bom;
    };
    struct FileStream {
        std::fstream file;
        Word name;
        Word mode;
        bool readable;
        StreamOptions options;
        EofState end = EofState::normal;
        TextLookahead lookahead;
    };
    static constexpr Word standard_input = stream_tag;
    static constexpr Word standard_output = stream_tag | 4;
    static constexpr Word standard_error = stream_tag | 8;
    std::string_view atom_name(Word value) const;
    Word stream_handle(Word value);
    Word selected_stream(Word value, bool reading);
    std::istream& input(Word stream, std::optional<bool> binary = false);
    std::ostream& output(Word stream, std::optional<bool> binary = false);
    Encoding stream_encoding(Word handle) const;
    TextLookahead& stream_lookahead(Word handle);
    void write_encoded(std::ostream& stream, Word handle, std::string_view text);
    void check_eof(Word stream);
    void note_eof(Word stream);
    bool at_end(Word stream);
    bool stream_property(Word stream, Word property, Continuation next);
    void set_position(Word stream, Word position);
    StreamOptions stream_options(Word options);
    Word option_value(Word option, std::string_view& name, std::string_view domain = "stream_option");
    void put_text_character(Word character, Word stream);
    Word get_text_character(bool peek, Word stream);
    bool match_text_character(Word expected, bool peek, Word stream);
    bool invoke_extra(Word closure, std::span<const Word> extra, std::size_t& cuts, Continuation next,
                      Symbol module);
    bool phrase(Word grammar, Word input, Word output, Continuation next, Symbol module);
    Word expand_grammar(Word grammar, Word input, Word output);

    std::size_t permanent_ = 0;
    std::size_t heap_size_ = 0;
    std::size_t heap_capacity_ = 4096;
    std::unique_ptr<Word[]> heap_ = std::make_unique_for_overwrite<Word[]>(heap_capacity_);
    std::vector<Word> variables_;
    std::vector<Word> trail_;
    std::vector<std::pair<Word, Word>> pending_;
    std::vector<std::pair<Word, Word>> visited_;
    std::optional<TermSnapshot> raised_;
    struct AtomHash {
        using is_transparent = void;
        std::size_t operator()(std::string_view text) const { return std::hash<std::string_view>{}(text); }
    };
    std::unordered_map<std::string, Symbol, AtomHash, std::equal_to<>> input_atoms_;
    std::unordered_map<Word, Word> float_ids_;
    std::vector<double> floats_;
    std::unordered_map<Symbol, prolog::OperatorTable> operators_;
    std::unordered_map<Symbol, std::unordered_map<Word, DynamicRelation>> runtime_predicates_;
    struct ImportBinding { Symbol provider; std::vector<Word> origins; };
    std::unordered_map<Symbol, std::unordered_map<Word, ImportBinding>> runtime_imports_;
    std::unordered_map<Word, Symbol> loaded_modules_;
    std::unordered_map<Word, Symbol> loaded_files_;
    std::unordered_map<Word, FileStream> streams_;
    TextLookahead standard_lookahead_;
    std::unordered_map<Word, Word> stream_aliases_;
    Word next_stream_ = stream_tag | 12;
    Word input_stream_ = standard_input;
    Word output_stream_ = standard_output;
};

using Entry = bool (*)(Context&, std::array<Word, 2>, Continuation);
void load(Context& context);
Entry entry(std::string_view predicate);
Word constant(std::string_view selector);
}
