#pragma once

#include "prolog_operators.h"
#include "prolog_text.h"

#include <cctype>
#include <charconv>
#include <cstdint>
#include <locale>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>
#ifdef __APPLE__
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <locale.h>
#endif

namespace prolog {
inline std::errc parse_float(std::string_view text, double& value) {
#ifdef __APPLE__
    // Apple libc++ does not provide floating-point from_chars on all supported SDKs.
    struct NumericLocale {
        locale_t handle = newlocale(LC_NUMERIC_MASK, "C", nullptr);
        ~NumericLocale() { if (handle) freelocale(handle); }
    };
    static const NumericLocale locale;
    if (!locale.handle) throw std::runtime_error("cannot initialize the numeric locale");
    const std::string input(text);
    char* end = nullptr;
    errno = 0;
    value = strtod_l(input.c_str(), &end, locale.handle);
    const int error = errno;
    if (end == input.data() || end != input.data() + input.size()) return std::errc::invalid_argument;
    if (error == ERANGE && (value == 0.0 || !std::isfinite(value))) return std::errc::result_out_of_range;
    return {};
#else
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    return result.ptr == text.data() + text.size() ? result.ec : std::errc::invalid_argument;
#endif
}

inline bool digit(char ch) { return ch >= '0' && ch <= '9'; }
inline bool alpha(char ch) { return std::isalpha(static_cast<unsigned char>(ch)) != 0; }
inline bool graphic(char ch) {
    return ch != '\0' && std::string_view("#$&*+-./:<=>?@\\^~").find(ch) != std::string_view::npos;
}

inline int digit_value(char ch) {
    if (digit(ch)) return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return 16;
}

inline int integer_base(std::string_view text) {
    if (text.starts_with("0b")) return 2;
    if (text.starts_with("0o")) return 8;
    if (text.starts_with("0x")) return 16;
    return 10;
}

inline std::errc parse_integer(std::string_view text, int& value) {
    const bool negative = text.starts_with('-');
    auto digits = negative ? text.substr(1) : text;
    const auto base = integer_base(digits);
    if (base == 10) {
        const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
        return result.ptr == text.data() + text.size() ? result.ec : std::errc::invalid_argument;
    }
    digits.remove_prefix(2);
    std::uint64_t magnitude;
    const auto parsed = std::from_chars(digits.data(), digits.data() + digits.size(), magnitude, base);
    if (parsed.ec != std::errc{}) return parsed.ec;
    if (parsed.ptr != digits.data() + digits.size()) return std::errc::invalid_argument;
    const auto limit = static_cast<std::uint64_t>(std::numeric_limits<int>::max()) + negative;
    if (magnitude > limit) return std::errc::result_out_of_range;
    value = static_cast<int>(negative ? -static_cast<std::int64_t>(magnitude) : static_cast<std::int64_t>(magnitude));
    return {};
}

struct StringSource {
    std::string_view text;
    std::size_t offset = 0;
    int peek() const { return offset < text.size() ? static_cast<unsigned char>(text[offset]) : -1; }
    int get() { const auto ch = peek(); if (ch >= 0) ++offset; return ch; }
    int code(bool keep) {
        if (offset >= text.size()) return -1;
        const auto value = decode(text.substr(offset));
        if (!value) throw std::runtime_error("invalid UTF-8 source character");
        if (!keep) offset += value->width;
        return value->code;
    }
};

using SourceOffsets = std::vector<std::pair<std::size_t, std::size_t>>;

// Copy one lexical unit or a complete remainder. Report where conversion changes byte offsets.
template <typename Source>
bool scan_source(Source& source, std::string& result, const LexicalFlags& flags, bool stop_at_dot,
                 SourceOffsets* offsets = nullptr) {
    char quoted = '\0';
    bool line_comment = false, block_comment = false, character_prefix = false;
    int previous = 0;
    const auto offsets_after = [&] {
        if constexpr (requires { source.offset; }) {
            if (offsets) {
                const auto [out, in] = offsets->back();
                if (result.size() - out != source.offset - in) offsets->emplace_back(result.size(), source.offset);
            }
        }
    };
    const auto outside = [&](bool keep) {
        return flags.convert ? flags.character(source.code(keep)) : keep ? source.peek() : source.get();
    };
    const auto copy_character = [&] {
        const auto first = source.get();
        if (first < 0) return;
        result.push_back(static_cast<char>(first));
        if (first != '\\' || !flags.escapes) {
            if (first >= 0xc2 && first <= 0xf4) {
                const int width = first < 0xe0 ? 2 : first < 0xf0 ? 3 : 4;
                for (int i = 1; i < width && source.peek() >= 0; ++i) result.push_back(static_cast<char>(source.get()));
            }
            return;
        }
        const int escape = source.get();
        if (escape < 0) return;
        result.push_back(static_cast<char>(escape));
        const int base = escape == 'x' ? 16 : escape >= '0' && escape <= '7' ? 8 : 0;
        if (base) {
            while (source.peek() >= 0 && digit_value(static_cast<char>(source.peek())) < base) {
                result.push_back(static_cast<char>(source.get()));
            }
            if (source.peek() == '\\') result.push_back(static_cast<char>(source.get()));
        } else if (escape == 'u' || escape == 'U') {
            for (int i = 0; i < (escape == 'u' ? 4 : 8) && source.peek() >= 0 &&
                            digit_value(static_cast<char>(source.peek())) < 16; ++i) {
                result.push_back(static_cast<char>(source.get()));
            }
        }
    };
    while (source.peek() >= 0) {
        if (quoted && flags.escapes && source.peek() == '\\') {
            copy_character();
            continue;
        }
        const bool converted = !quoted && !line_comment && !block_comment && flags.convert;
        const int ch = converted ? outside(false) : source.get();
        if (quoted) {
            if (ch == quoted) {
                if (source.peek() == quoted) result.push_back(static_cast<char>(source.get()));
                else quoted = '\0';
            }
        } else if (line_comment) {
            if (ch == '\n') line_comment = false;
        } else if (block_comment) {
            if (ch == '*' && source.peek() == '/') {
                result += "*/";
                source.get();
                block_comment = false;
                previous = ' ';
                continue;
            }
        } else if (ch == '%') {
            line_comment = true;
        } else if (ch == '/' && outside(true) == '*') {
            result += "/*";
            outside(false);
            offsets_after();
            block_comment = true;
            continue;
        } else if (ch == '\'' && character_prefix) {
            result.push_back(static_cast<char>(ch));
            offsets_after();
            copy_character();
            character_prefix = false;
            previous = '0';
            continue;
        } else if (ch == '\'' || ch == '"') {
            quoted = static_cast<char>(ch);
        } else if (stop_at_dot && ch == '.' && !(previous < 128 && graphic(static_cast<char>(previous)))) {
            const auto after = outside(true);
            if (after < 0 || after == '%' || (after < 128 && std::isspace(static_cast<unsigned char>(after)))) return true;
        }
        character_prefix = !quoted && !line_comment && !block_comment && ch == '0' &&
                           previous < 128 && !alpha(static_cast<char>(previous)) && !digit(static_cast<char>(previous)) && previous != '_';
        previous = ch;
        if (converted && ch >= 128) result += encode(ch);
        else result.push_back(static_cast<char>(ch));
        if (converted) offsets_after();
    }
    return false;
}

inline void skip_layout(std::string_view text, std::size_t& offset) {
    while (offset < text.size()) {
        if (std::isspace(static_cast<unsigned char>(text[offset]))) {
            ++offset;
        } else if (text[offset] == '%') {
            const auto end = text.find('\n', offset);
            offset = end == std::string_view::npos ? text.size() : end + 1;
        } else if (text.substr(offset).starts_with("/*")) {
            const auto end = text.find("*/", offset + 2);
            if (end == std::string_view::npos) throw std::runtime_error("unterminated block comment");
            offset = end + 2;
        } else {
            return;
        }
    }
}

template <typename Word, typename Builder>
class TermParser {
public:
    TermParser(std::string_view text, std::size_t& offset, const OperatorTable& operators, Builder& builder,
               bool escapes = true)
        : text_(text), offset_(offset), operators_(operators), builder_(builder), escapes_(escapes) {}

    Word term(int maximum = 1200) { return expression(maximum).word; }
    Word number_only() {
        std::string sign;
        const auto first = token();
        if (first.kind == Kind::atom && (first.name == "+" || first.name == "-")) {
            if (first.name == "-") sign = "-";
            offset_ = first.end;
        }
        const auto& number = token();
        if ((number.kind != Kind::integer && number.kind != Kind::floating) || number.end != text_.size()) {
            error("expected a number");
        }
        offset_ = number.end;
        return builder_.number(sign + number.name, number.kind == Kind::floating);
    }

private:
    enum class Kind { end, punctuation, atom, quoted, string, variable, integer, floating };
    struct Token { Kind kind; std::string name; std::size_t end; };
    struct Expr { Word word; int priority; };
    class Terms {
    public:
        void push(Word word) {
            if (size_ < small_.size()) small_[size_] = word;
            else {
                if (large_.empty()) large_.assign(small_.begin(), small_.end());
                large_.push_back(word);
            }
            ++size_;
        }
        std::span<const Word> view() const {
            return large_.empty() ? std::span<const Word>(small_.data(), size_) : std::span<const Word>(large_);
        }
    private:
        std::array<Word, 8> small_;
        std::vector<Word> large_;
        std::size_t size_ = 0;
    };

    [[noreturn]] void error(std::string_view reason) const {
        throw std::runtime_error(std::string(reason) + " at byte " + std::to_string(offset_));
    }

    char at(std::size_t position) const { return position < text_.size() ? text_[position] : '\0'; }

    Character identifier_character(std::size_t position) const {
        const auto decoded = decode(text_.substr(position));
        if (!decoded) error("invalid UTF-8 identifier");
        return *decoded;
    }

    static bool upper_letter(int code) {
        if (code < 128) return std::isupper(static_cast<unsigned char>(code)) != 0;
        static const auto locale = [] {
            try { return std::locale(".UTF-8"); }
            catch (const std::runtime_error&) {
                try { return std::locale("C.UTF-8"); }
                catch (const std::runtime_error&) { return std::locale::classic(); }
            }
        }();
        return code <= 0xffff && std::isupper(static_cast<wchar_t>(code), locale);
    }

    int literal_character(std::size_t& pos) const {
        if (at(pos) != '\\' || !escapes_) {
            const auto decoded = decode(text_.substr(pos));
            if (!decoded) error("invalid character literal");
            pos += decoded->width;
            return decoded->code;
        }
        ++pos;
        const auto escape = at(pos++);
        switch (escape) {
        case 'a': return '\a'; case 'b': return '\b'; case 'f': return '\f';
        case 'n': return '\n'; case 'r': return '\r'; case 't': return '\t'; case 'v': return '\v';
        case '\\': case '\'': case '"': case '`': return escape;
        case '\n': return -1;
        default: break;
        }
        const auto width = escape == 'u' ? 4 : escape == 'U' ? 8 : 0;
        const auto base = width || escape == 'x' ? 16 : 8;
        if (base == 8) {
            if (digit_value(escape) >= 8) error("unknown character escape");
            --pos;
        }
        const auto start = pos;
        while (digit_value(at(pos)) < base && (!width || pos - start < static_cast<std::size_t>(width))) ++pos;
        unsigned value = 0;
        const auto parsed = std::from_chars(text_.data() + start, text_.data() + pos, value, base);
        if (parsed.ec != std::errc{} || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff)) {
            error("invalid character escape");
        }
        if (width ? pos - start != static_cast<std::size_t>(width) : at(pos++) != '\\') error("incomplete character escape");
        return static_cast<int>(value);
    }

    const Token& token() {
        skip_layout(text_, offset_);
        if (!lookahead_ || cached_at_ != offset_) {
            lookahead_ = scan();
            cached_at_ = offset_;
        }
        return *lookahead_;
    }

    Token scan() const {
        auto pos = offset_;
        const char ch = at(pos++);
        if (ch == '\0') return {Kind::end, {}, offset_};
        if (std::string_view("()[]{},|;").find(ch) != std::string_view::npos ||
            (ch == '.' && !graphic(at(pos)))) {
            return {Kind::punctuation, std::string(1, ch), pos};
        }
        if (ch == '\'' || ch == '"') {
            std::string name;
            for (;;) {
                char next = at(pos++);
                if (next == '\0') error("unterminated quoted atom");
                if (next == ch) {
                    if (at(pos) != ch) return {ch == '\'' ? Kind::quoted : Kind::string, std::move(name), pos};
                    ++pos;
                } else if (next == '\\' && escapes_) {
                    --pos;
                    const auto code = literal_character(pos);
                    if (code >= 0) name += encode(code);
                    continue;
                }
                name.push_back(next);
            }
        }
        Kind kind = Kind::atom;
        if (digit(ch)) {
            kind = Kind::integer;
            if (ch == '0' && at(pos) == '\'') {
                ++pos;
                const auto code = literal_character(pos);
                if (code < 0) error("invalid character literal");
                return {kind, std::to_string(code), pos};
            }
            const auto base = integer_base(text_.substr(offset_));
            if (base != 10) {
                const auto start = ++pos;
                while (digit_value(at(pos)) < base) ++pos;
                if (pos == start || alpha(at(pos)) || digit(at(pos)) || at(pos) == '_') error("invalid based integer");
                return {kind, std::string(text_.substr(offset_, pos - offset_)), pos};
            }
            while (digit(at(pos))) ++pos;
            if (at(pos) == '.' && digit(at(pos + 1))) {
                kind = Kind::floating;
                pos += 2;
                while (digit(at(pos))) ++pos;
            }
            if (at(pos) == 'e' || at(pos) == 'E') {
                auto exponent = pos + 1;
                if (at(exponent) == '+' || at(exponent) == '-') ++exponent;
                if (digit(at(exponent))) {
                    kind = Kind::floating;
                    pos = exponent + 1;
                    while (digit(at(pos))) ++pos;
                }
            }
        } else if (alpha(ch) || ch == '_' || static_cast<unsigned char>(ch) >= 128) {
            const auto first = static_cast<unsigned char>(ch) < 128 ? Character{ch, 1} : identifier_character(offset_);
            if (ch == '_' || upper_letter(first.code)) kind = Kind::variable;
            pos = offset_ + first.width;
            for (;;) {
                const auto next = at(pos);
                if (alpha(next) || digit(next) || next == '_') ++pos;
                else if (static_cast<unsigned char>(next) >= 128) pos += identifier_character(pos).width;
                else break;
            }
        } else if (graphic(ch)) {
            while (graphic(at(pos))) ++pos;
        } else if (ch != '!') {
            error("unexpected character in term");
        }
        return {kind, std::string(text_.substr(offset_, pos - offset_)), pos};
    }

    bool take(std::string_view name) {
        const auto& next = token();
        if (next.kind == Kind::quoted || next.kind == Kind::string || next.name != name) return false;
        offset_ = next.end;
        return true;
    }

    void require(std::string_view name) {
        if (!take(name)) error("expected " + std::string(name));
    }

    const OperatorTable::Forms* forms(const Token& item) const {
        if (item.kind == Kind::atom || (item.kind == Kind::punctuation &&
                                        (item.name == "," || item.name == ";" || item.name == "|"))) {
            return operators_.find(item.name);
        }
        return nullptr;
    }

    bool starts_term(const Token& item) const {
        return item.kind != Kind::end && (item.kind != Kind::punctuation ||
               item.name == "(" || item.name == "[" || item.name == "{");
    }

    Expr primary(int maximum) {
        const auto item = token();
        offset_ = item.end;
        if (item.kind == Kind::variable) return {builder_.variable(item.name), 0};
        if (item.kind == Kind::string) return {builder_.double_quoted(item.name), 0};
        if (item.kind == Kind::integer || item.kind == Kind::floating) {
            return {builder_.number(item.name, item.kind == Kind::floating), 0};
        }
        if (item.kind == Kind::punctuation) {
            if (item.name == "(") {
                const auto inner = term();
                require(")");
                return {inner, 0};
            }
            if (item.name == "[") {
                if (take("]")) return {builder_.make("[]", {}), 0};
                Terms items;
                do { items.push(term(999)); } while (take(","));
                auto tail = take("|") ? term(999) : builder_.make("[]", {});
                require("]");
                const auto elements = items.view();
                for (auto it = elements.rbegin(); it != elements.rend(); ++it) tail = builder_.make(".", {*it, tail});
                return {tail, 0};
            }
            if (item.name == "{") {
                if (take("}")) return {builder_.make("{}", {}), 0};
                const auto inner = term();
                require("}");
                return {builder_.make("{}", {inner}), 0};
            }
        }
        if (item.kind != Kind::atom && item.kind != Kind::quoted) error("expected term");
        if (at(offset_) == '(') {
            ++offset_;
            Terms args;
            do { args.push(term(999)); } while (take(","));
            require(")");
            return {builder_.make(item.name, args.view()), 0};
        }
        const auto* ops = forms(item);
        if (ops && (*ops)[0].priority != 0 && (*ops)[0].priority <= maximum) {
            const auto op = (*ops)[0];
            const auto& next = token();
            if (item.name == "-" && (next.kind == Kind::integer || next.kind == Kind::floating)) {
                offset_ = next.end;
                return {builder_.number("-" + next.name, next.kind == Kind::floating), 0};
            }
            if (starts_term(next)) {
                const auto right = term(op.priority - !op.right_associative());
                return {builder_.make(item.name, {right}), op.priority};
            }
        }
        return {builder_.make(item.name, {}), 0};
    }

    Expr expression(int maximum) {
        auto left = primary(maximum);
        for (;;) {
            const auto item = token();
            if (maximum < 1000 && item.name == ",") return left;
            const auto* ops = forms(item);
            if (!ops) return left;
            const auto accepts = [&](Operator op) {
                return op.priority != 0 && op.priority <= maximum &&
                       left.priority <= op.priority - !op.left_associative();
            };
            if (const auto op = (*ops)[2]; accepts(op)) {
                offset_ = item.end;
                const auto right = term(op.priority - !op.right_associative());
                left = {builder_.make(item.name, {left.word, right}), op.priority};
            } else if (const auto postfix = (*ops)[1]; accepts(postfix)) {
                offset_ = item.end;
                left = {builder_.make(item.name, {left.word}), postfix.priority};
            } else {
                return left;
            }
        }
    }

    std::string_view text_;
    std::size_t& offset_;
    const OperatorTable& operators_;
    Builder& builder_;
    bool escapes_;
    std::optional<Token> lookahead_;
    std::size_t cached_at_ = 0;
};
}
