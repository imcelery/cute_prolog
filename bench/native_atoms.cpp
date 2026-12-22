#include "native_runtime.h"
#include "prolog_text.h"

#include <charconv>
#include <cmath>

namespace native {
namespace {
using prolog::decode;
using prolog::encode;

std::vector<std::size_t> offsets(std::string_view text) {
    std::vector<std::size_t> result;
    result.reserve(text.size() + 1);
    for (std::size_t i = 0; i < text.size();) {
        const auto character = decode(text.substr(i));
        if (!character) return {};
        result.push_back(i);
        i += character->width;
    }
    result.push_back(text.size());
    return result;
}

bool ascii(std::string_view text) {
    return std::all_of(text.begin(), text.end(), [](unsigned char ch) { return ch < 0x80; });
}
}

std::string_view Context::require_atom(Word value) {
    value = root(value);
    if (variable(value)) throw RuntimeFault(Fault::instantiation);
    if (!is_atom(value)) predicate_error("type_error", "atom", value);
    return symbols[value >> 2];
}

Word Context::character_atom(int code) {
    const auto text = encode(code);
    if (text.empty()) predicate_error("representation_error", "character_code");
    return intern_atom(text);
}

int Context::character_code(Word character) {
    character = root(character);
    if (variable(character)) throw RuntimeFault(Fault::instantiation);
    if (!is_atom(character)) predicate_error("type_error", "character", character);
    const auto& text = symbols[character >> 2];
    const auto decoded = decode(text);
    if (!decoded || decoded->width != text.size()) predicate_error("type_error", "character", character);
    return decoded->code;
}

bool Context::char_code(Word character, Word code) {
    character = root(character);
    code = root(code);
    if (!variable(code)) {
        if (!is_integer(code)) predicate_error("type_error", "integer", code);
        if (variable(character)) return unify(character, character_atom(integer(code)));
        if (encode(integer(code)).empty()) predicate_error("representation_error", "character_code");
    }
    return unify(code, integer_word(character_code(character)));
}

bool Context::atom_length(Word name, Word length) {
    const auto text = require_atom(name);
    length = root(length);
    if (!variable(length)) {
        if (!is_integer(length)) predicate_error("type_error", "integer", length);
        if (integer(length) < 0) predicate_error("domain_error", "not_less_than_zero", length);
    }
    if (ascii(text)) return unify(length, integer_word(checked(static_cast<std::int64_t>(text.size()))));
    std::size_t count = 0;
    for (std::size_t i = 0; i < text.size(); ++count) {
        const auto character = decode(text.substr(i));
        if (!character) predicate_error("representation_error", "character");
        i += character->width;
    }
    return unify(length, integer_word(checked(static_cast<std::int64_t>(count))));
}

bool Context::atom_concat(Word prefix, Word suffix, Word whole, Continuation next) {
    prefix = root(prefix);
    suffix = root(suffix);
    whole = root(whole);
    const auto part = [&](Word value) -> std::optional<std::string_view> {
        return variable(value) ? std::nullopt : std::optional(require_atom(value));
    };
    const auto left = part(prefix), right = part(suffix), all = part(whole);
    if (!all) {
        if (!left || !right) throw RuntimeFault(Fault::instantiation);
        std::string joined(*left);
        joined.append(*right);
        return unify(whole, intern_atom(joined)) && next();
    }
    if (left && right) {
        return all->starts_with(*left) && all->substr(left->size()) == *right && next();
    }
    if (left) return all->starts_with(*left) && unify(suffix, intern_atom(all->substr(left->size()))) && next();
    if (right) {
        return all->ends_with(*right) && unify(prefix, intern_atom(all->substr(0, all->size() - right->size()))) && next();
    }
    const std::string owned(*all);
    const std::string_view text(owned);
    for (std::size_t split = 0;;) {
        const Scope undo(*this);
        if (unify(prefix, intern_atom(text.substr(0, split))) && unify(suffix, intern_atom(text.substr(split))) && next()) {
            return true;
        }
        if (split == text.size()) break;
        const auto character = decode(text.substr(split));
        if (!character) predicate_error("representation_error", "character");
        split += character->width;
    }
    return false;
}

bool Context::sub_atom(std::span<const Word> args, Continuation next) {
    const std::string owned(require_atom(args[0]));
    const std::string_view text(owned);
    const bool simple = ascii(text);
    const auto splits = simple ? std::vector<std::size_t>{} : offsets(text);
    if (!simple && splits.empty()) predicate_error("representation_error", "character");
    const auto count = simple ? text.size() : splits.size() - 1;
    const auto byte = [&](std::size_t position) { return simple ? position : splits[position]; };
    const auto index = [&](Word value) -> std::optional<std::size_t> {
        value = root(value);
        if (variable(value)) return std::nullopt;
        if (!is_integer(value)) predicate_error("type_error", "integer", value);
        if (integer(value) < 0) predicate_error("domain_error", "not_less_than_zero", value);
        return static_cast<std::size_t>(integer(value));
    };
    const auto before = index(args[1]), length = index(args[2]), after = index(args[3]);
    const auto part = root(args[4]);
    std::optional<std::string> expected;
    auto width = length;
    if (!variable(part)) {
        expected = std::string(require_atom(part));
        auto part_count = expected->size();
        if (!ascii(*expected)) {
            const auto units = offsets(*expected);
            if (units.empty()) predicate_error("representation_error", "character");
            part_count = units.size() - 1;
        }
        if (width && *width != part_count) return false;
        width = part_count;
    }
    if (before.value_or(0) > count || width.value_or(0) > count || after.value_or(0) > count) return false;
    const auto end = count - after.value_or(0);
    for (auto start = before.value_or(0); start <= before.value_or(end) && start <= end; ++start) {
        const auto remaining = end - start;
        if (width && (*width > remaining || (after && *width != remaining))) continue;
        const auto first = width.value_or(after ? remaining : 0);
        for (auto size = first; size <= width.value_or(remaining); ++size) {
            const auto view = text.substr(byte(start), byte(start + size) - byte(start));
            if (expected && view != *expected) continue;
            const Scope undo(*this);
            if (unify(args[1], integer_word(checked(static_cast<std::int64_t>(start)))) &&
                unify(args[2], integer_word(checked(static_cast<std::int64_t>(size)))) &&
                unify(args[3], integer_word(checked(static_cast<std::int64_t>(count - start - size)))) &&
                (expected || unify(args[4], intern_atom(view))) && next()) return true;
        }
    }
    return false;
}

std::string Context::text_from_list(Word list, bool codes) {
    const auto items = list_elements(list);
    std::string text;
    text.reserve(items.size());
    for (const auto item : items) {
        const auto value = root(item);
        if (variable(value)) throw RuntimeFault(Fault::instantiation);
        if (codes && !is_integer(value)) predicate_error("type_error", "integer", value);
        const auto encoded = encode(codes ? integer(value) : character_code(value));
        if (encoded.empty()) predicate_error("representation_error", "character_code");
        text += encoded;
    }
    return text;
}

Word Context::text_to_list(std::string_view text, bool codes) {
    std::vector<Word> terms;
    terms.reserve(text.size());
    while (!text.empty()) {
        const auto decoded = decode(text);
        if (!decoded) predicate_error("representation_error", "character");
        terms.push_back(codes ? integer_word(decoded->code) : intern_atom(text.substr(0, decoded->width)));
        text.remove_prefix(decoded->width);
    }
    return make_list(terms);
}

bool Context::atom_text(Word name, Word text, bool codes) {
    name = root(name);
    if (variable(name)) return unify(name, intern_atom(text_from_list(text, codes)));
    const std::string owned(require_atom(name));
    return unify(text, text_to_list(owned, codes));
}

Word Context::double_quoted(std::string_view text) {
    if (double_quotes == prolog::DoubleQuotes::atom) return intern_atom(text);
    return text_to_list(text, double_quotes == prolog::DoubleQuotes::codes);
}

bool Context::number_text(Word number, Word text, bool codes) {
    number = root(number);
    if (!variable(number)) {
        if (!is_integer(number) && !is_float(number)) predicate_error("type_error", "number", number);
        char buffer[48];
        const auto rendered = is_float(number) ? std::to_chars(buffer, buffer + sizeof(buffer), numeric_value(number)) :
            std::to_chars(buffer, buffer + sizeof(buffer), integer(number));
        std::string spelling(buffer, rendered.ptr);
        if (is_float(number) && spelling.find_first_of(".eE") == std::string::npos) spelling += ".0";
        return unify(text, text_to_list(spelling, codes));
    }
    return unify(number, parse_numeric_text(text_from_list(text, codes)));
}
}
