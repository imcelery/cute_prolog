#include "native_runtime.h"
#include "prolog_syntax.h"

#include <charconv>
#include <deque>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <system_error>

namespace native {
namespace {
bool lower(int ch) { return ch >= 'a' && ch <= 'z'; }
bool upper(int ch) { return ch >= 'A' && ch <= 'Z'; }
bool alpha(int ch) { return lower(ch) || upper(ch); }
bool digit(int ch) { return ch >= '0' && ch <= '9'; }
bool identifier(int ch) { return alpha(ch) || digit(ch) || ch == '_'; }

struct ReadLimit : std::exception {
    explicit ReadLimit(std::string_view name) : flag(name) {}
    const char* what() const noexcept override { return "term exceeds an implementation limit"; }
    std::string_view flag;
};

class InputTerm {
public:
    explicit InputTerm(Context& context, bool report = false) : context_(context), report_(report) {}

    Word variable(std::string_view name) {
        if (name == "_") {
            const auto term = context_.fresh();
            if (report_) ordered_.push_back(term);
            return term;
        }
        if (!variables_) variables_.emplace();
        auto [it, inserted] = variables_->try_emplace(std::string(name), absent);
        if (inserted) it->second = context_.fresh();
        if (report_) {
            if (inserted) ordered_.push_back(it->second);
            if (!uses_) uses_.emplace();
            ++(*uses_)[it->second];
        }
        return it->second;
    }

    Word number(std::string_view text, bool floating) {
        if (floating) {
            double value;
            const auto error = prolog::parse_float(text, value);
            if (error == std::errc::result_out_of_range) throw RuntimeFault(Fault::float_overflow);
            if (error != std::errc{}) throw std::runtime_error("invalid floating-point literal");
            return context_.float_word(value);
        }
        int value;
        const auto error = prolog::parse_integer(text, value);
        if (error == std::errc::result_out_of_range) throw ReadLimit(text.starts_with('-') ? "min_integer" : "max_integer");
        if (error != std::errc{}) throw std::runtime_error("invalid integer literal");
        return integer_word(value);
    }

    Word make(std::string_view name, std::span<const Word> args) {
        if (args.size() > 65535) throw ReadLimit("max_arity");
        const auto symbol = context_.intern_atom(name);
        return args.empty() ? symbol : context_.make_fields(static_cast<Symbol>(symbol >> 2), args);
    }

    Word make(std::string_view name, std::initializer_list<Word> args) {
        return make(name, std::span<const Word>(args.begin(), args.size()));
    }

    const auto& variables() const {
        static const std::unordered_map<std::string, Word> empty;
        return variables_ ? *variables_ : empty;
    }
    const auto& ordered_variables() const { return ordered_; }
    std::size_t uses(Word value) const { return uses_->at(value); }
    Word double_quoted(std::string_view text) { return context_.double_quoted(text); }

private:
    Context& context_;
    std::optional<std::unordered_map<std::string, Word>> variables_;
    std::vector<Word> ordered_;
    std::optional<std::unordered_map<Word, std::size_t>> uses_;
    bool report_;
};

struct StreamSource {
    std::streambuf& buffer;
    int peek() { return buffer.sgetc(); }
    int get() { return buffer.sbumpc(); }
    int code(bool keep) { return keep ? peek() : get(); }
};

constexpr std::array encoding_names{"utf8", "iso_latin_1", "ascii", "unicode_le", "unicode_be", "octet"};

std::string_view bom_for(Encoding encoding) {
    switch (encoding) {
    case Encoding::utf8: return "\xef\xbb\xbf";
    case Encoding::utf16_le: return "\xff\xfe";
    case Encoding::utf16_be: return "\xfe\xff";
    default: return {};
    }
}

std::string encode_character(int code, Encoding encoding) {
    if (encoding == Encoding::utf8) return prolog::encode(code);
    if (encoding == Encoding::ascii || encoding == Encoding::latin1 || encoding == Encoding::octet) {
        return code <= (encoding == Encoding::ascii ? 127 : 255) ? std::string(1, static_cast<char>(code)) : std::string{};
    }
    std::string encoded;
    const auto append = [&](int unit) {
        const auto low = static_cast<char>(unit & 255), high = static_cast<char>(unit >> 8);
        if (encoding == Encoding::utf16_le) { encoded.push_back(low); encoded.push_back(high); }
        else { encoded.push_back(high); encoded.push_back(low); }
    };
    if (code < 0x10000) append(code);
    else {
        code -= 0x10000;
        append(0xd800 | (code >> 10));
        append(0xdc00 | (code & 1023));
    }
    return encoded;
}

class EncodingError : public std::runtime_error {
public:
    EncodingError() : std::runtime_error("invalid encoded character") {}
};

class TextSource {
public:
    TextSource(std::streambuf& buffer, TextLookahead& lookahead, Encoding encoding, bool positioned)
        : buffer_(buffer), lookahead_(lookahead), encoding_(encoding), positioned_(positioned) {}

    int peek() {
        if (lookahead_.bytes.empty()) {
            const auto first = buffer_.sgetc();
            if (first < 0 || (first < 128 && !wide())) return first;
            fill(first);
        }
        return static_cast<unsigned char>(lookahead_.bytes[lookahead_.offset]);
    }

    int get() {
        const auto byte = peek();
        if (lookahead_.bytes.empty()) return buffer_.sbumpc();
        if (++lookahead_.offset == lookahead_.bytes.size()) lookahead_ = {};
        return byte;
    }

    int code(bool keep) {
        const auto first = peek();
        if (lookahead_.bytes.empty()) return keep ? first : buffer_.sbumpc();
        const auto decoded = prolog::decode(lookahead_.bytes);
        if (!decoded) throw EncodingError();
        if (!keep) lookahead_ = {};
        return decoded->code;
    }

private:
    bool wide() const { return encoding_ == Encoding::utf16_le || encoding_ == Encoding::utf16_be; }
    int byte() {
        const auto value = buffer_.sbumpc();
        if (value < 0) throw EncodingError();
        return value;
    }
    int unit() {
        const auto first = byte(), second = byte();
        return encoding_ == Encoding::utf16_le ? first | (second << 8) : (first << 8) | second;
    }
    void fill(int first) {
        if (positioned_) lookahead_.position = buffer_.pubseekoff(0, std::ios::cur, std::ios::in);
        int code;
        if (wide()) {
            const auto high = unit();
            if (high >= 0xd800 && high <= 0xdbff) {
                const auto low = unit();
                if (low < 0xdc00 || low > 0xdfff) throw EncodingError();
                code = 0x10000 + ((high - 0xd800) << 10) + low - 0xdc00;
            } else code = high;
        } else if (encoding_ == Encoding::utf8) {
            const auto count = first >= 0xc2 && first <= 0xdf ? 2 : first <= 0xef && first >= 0xe0 ? 3 :
                               first <= 0xf4 && first >= 0xf0 ? 4 : 0;
            std::array<char, 4> utf8;
            utf8[0] = static_cast<char>(byte());
            for (int i = 1; i < count; ++i) utf8[i] = static_cast<char>(byte());
            const auto decoded = prolog::decode(std::string_view(utf8.data(), static_cast<std::size_t>(count)));
            if (!decoded) throw EncodingError();
            code = decoded->code;
        } else {
            code = byte();
            if (encoding_ == Encoding::ascii && code >= 128) throw EncodingError();
        }
        lookahead_.bytes = prolog::encode(code);
        if (lookahead_.bytes.empty()) throw EncodingError();
    }
    std::streambuf& buffer_;
    TextLookahead& lookahead_;
    Encoding encoding_;
    bool positioned_;
};

template <typename Source>
std::optional<std::string> read_source(Source& input, const prolog::LexicalFlags& flags) {
    std::string text;
    if (prolog::scan_source(input, text, flags, true)) return text;
    std::size_t offset = 0;
    prolog::skip_layout(text, offset);
    if (offset != text.size()) throw std::runtime_error("expected a full stop after input term");
    return std::nullopt;
}
void print_float(std::ostream& out, double value) {
    char buffer[48];
    const auto rendered = std::to_chars(buffer, buffer + sizeof(buffer), value);
    const std::string_view text(buffer, static_cast<std::size_t>(rendered.ptr - buffer));
    out << text;
    if (text.find_first_of(".eE") == std::string_view::npos) out << ".0";
}

void print_atom(std::ostream& out, std::string_view text, bool quote, bool escapes) {
    const bool simple = !text.empty() && lower(static_cast<unsigned char>(text.front())) &&
        std::all_of(text.begin(), text.end(), [](unsigned char ch) { return identifier(ch); });
    if (!quote || simple || text == "[]") {
        out << text;
        return;
    }
    out << '\'';
    for (const char ch : text) {
        if (!escapes) {
            if (ch == '\'') out << '\'';
            out << ch;
            continue;
        }
        switch (ch) {
        case '\n': out << "\\n"; break;
        case '\r': out << "\\r"; break;
        case '\t': out << "\\t"; break;
        case '\'': case '\\': out << '\\' << ch; break;
        default:
            if (static_cast<unsigned char>(ch) < 32 || ch == 127) {
                constexpr char hex[] = "0123456789abcdef";
                const auto code = static_cast<unsigned char>(ch);
                out << "\\x" << hex[code >> 4] << hex[code & 15] << '\\';
            } else out << ch;
        }
    }
    out << '\'';
}
}

Word Context::intern_atom(std::string_view text) {
    if (input_atoms_.empty()) {
        input_atoms_.reserve(symbols.size());
        std::sort(number_symbols.begin(), number_symbols.end());
        for (Symbol i = 0; i < symbols.size(); ++i) {
            if (!std::binary_search(number_symbols.begin(), number_symbols.end(), i)) {
                input_atoms_.emplace(symbols[i], i);
            }
        }
    }
    if (const auto found = input_atoms_.find(text); found != input_atoms_.end()) return atom(found->second);
    const auto [it, inserted] = input_atoms_.try_emplace(std::string(text), static_cast<Symbol>(symbols.size()));
    if (inserted) symbols.push_back(it->first);
    return atom(it->second);
}

std::string_view Context::atom_name(Word value) const {
    value = root(value);
    if (variable(value)) throw RuntimeFault(Fault::instantiation);
    if (!is_atom(value)) throw std::runtime_error("expected an atom");
    return symbols.at(value >> 2);
}

Word Context::stream_handle(Word value) {
    value = root(value);
    if (variable(value)) throw RuntimeFault(Fault::instantiation);
    if (is_stream(value)) {
        if (value == standard_input || value == standard_output || value == standard_error || streams_.contains(value)) {
            return value;
        }
    } else if (is_atom(value)) {
        const auto text = atom_name(value);
        if (text == "user_input") return standard_input;
        if (text == "user_output") return standard_output;
        if (text == "user_error") return standard_error;
        if (const auto alias = stream_aliases_.find(value); alias != stream_aliases_.end()) return alias->second;
    } else {
        predicate_error("domain_error", "stream_or_alias", value);
    }
    predicate_error("existence_error", "stream", value);
}

Word Context::selected_stream(Word value, bool reading) {
    return value == absent ? (reading ? input_stream_ : output_stream_) : stream_handle(value);
}

std::istream& Context::input(Word stream, std::optional<bool> binary) {
    if (stream == standard_input) {
        if (binary == true) permission_error("input", "text_stream", stream);
        return std::cin;
    }
    const auto entry = streams_.find(stream);
    if (entry == streams_.end() || !entry->second.readable) permission_error("input", "stream", stream);
    if (binary && entry->second.options.binary != *binary) {
        permission_error("input", *binary ? "text_stream" : "binary_stream", stream);
    }
    return entry->second.file;
}

std::ostream& Context::output(Word stream, std::optional<bool> binary) {
    if (stream == standard_output || stream == standard_error) {
        if (binary == true) permission_error("output", "text_stream", stream);
        return stream == standard_output ? std::cout : std::cerr;
    }
    const auto entry = streams_.find(stream);
    if (entry == streams_.end() || entry->second.readable) permission_error("output", "stream", stream);
    if (binary && entry->second.options.binary != *binary) {
        permission_error("output", *binary ? "text_stream" : "binary_stream", stream);
    }
    return entry->second.file;
}

Encoding Context::stream_encoding(Word handle) const {
    if (handle <= standard_error) return Encoding::utf8;
    return *streams_.at(handle).options.encoding;
}

TextLookahead& Context::stream_lookahead(Word handle) {
    return handle == standard_input ? standard_lookahead_ : streams_.at(handle).lookahead;
}

void Context::write_encoded(std::ostream& stream, Word handle, std::string_view text) {
    const auto encoding = stream_encoding(handle);
    if (encoding == Encoding::utf8) { stream << text; return; }
    std::string bytes;
    while (!text.empty()) {
        const auto character = prolog::decode(text);
        if (!character) predicate_error("representation_error", "character");
        const auto encoded = encode_character(character->code, encoding);
        if (encoded.empty()) predicate_error("representation_error", "character_code");
        bytes += encoded;
        text.remove_prefix(character->width);
    }
    stream << bytes;
}

Word Context::option_value(Word option, std::string_view& name, std::string_view domain) {
    option = root(option);
    if (variable(option)) throw RuntimeFault(Fault::instantiation);
    if (!compound(option) || static_cast<std::uint32_t>(heap_[option >> 2]) != 1) {
        predicate_error("domain_error", domain, option);
    }
    name = symbols[heap_[option >> 2] >> 32];
    return root(field(option, 0));
}

Context::StreamOptions Context::stream_options(Word options) {
    StreamOptions parsed;
    if (options == absent || root(options) == empty_list) return parsed;
    for (const auto option : list_elements(options)) {
        std::string_view key;
        const auto value = option_value(option, key);
        if (variable(value)) throw RuntimeFault(Fault::instantiation);
        if (!is_atom(value)) predicate_error("domain_error", "stream_option", option);
        const auto name = atom_name(value);
        if (key == "type" && (name == "text" || name == "binary")) parsed.binary = name == "binary";
        else if (key == "reposition" && (name == "true" || name == "false")) parsed.reposition = name == "true";
        else if (key == "alias") parsed.alias = value;
        else if (key == "bom" && (name == "true" || name == "false")) parsed.bom = name == "true";
        else if (key == "encoding") {
            const auto encoding = std::find(encoding_names.begin(), encoding_names.end(), name == "latin1" ? "iso_latin_1" : name);
            if (encoding == encoding_names.end()) predicate_error("domain_error", "stream_option", option);
            parsed.encoding = static_cast<Encoding>(encoding - encoding_names.begin());
        }
        else if (key == "eof_action" && name == "error") parsed.eof = EofAction::error;
        else if (key == "eof_action" && name == "eof_code") parsed.eof = EofAction::eof_code;
        else if (key == "eof_action" && name == "reset") parsed.eof = EofAction::reset;
        else predicate_error("domain_error", "stream_option", option);
    }
    return parsed;
}

bool Context::open_file(Word name, Word mode, Word stream, Word options) {
    const ProfileIO profile(*this);
    if (!variable(root(stream))) predicate_error("type_error", "variable", root(stream));
    name = root(name);
    mode = root(mode);
    const auto filename = require_atom(name);
    const auto access = require_atom(mode);
    const bool reading = access == "read";
    std::ios::openmode flags;
    if (reading) flags = std::ios::in;
    else if (access == "write") flags = std::ios::out | std::ios::trunc;
    else if (access == "append") flags = std::ios::out | std::ios::app;
    else predicate_error("domain_error", "io_mode", mode);
    auto config = stream_options(options);
    const bool specific_encoding = config.encoding.has_value();
    if (!config.encoding) config.encoding = config.binary ? Encoding::octet : Encoding::utf8;
    if (config.binary && (*config.encoding != Encoding::octet || config.bom == true)) {
        predicate_error("domain_error", "stream_option", options);
    }
    if (config.alias != absent) {
        const auto alias = atom_name(config.alias);
        if (alias == "user_input" || alias == "user_output" || alias == "user_error" ||
            stream_aliases_.contains(config.alias)) {
            permission_error("open", "source_sink", make(static_cast<Symbol>(intern_atom("alias") >> 2), config.alias));
        }
    }
    flags |= std::ios::binary;
    const auto path = std::filesystem::path(std::u8string(filename.begin(), filename.end()));
    FileStream opened{std::fstream(path, flags), name, mode, reading, config, EofState::normal, {}};
    auto& file = opened.file;
    if (!file) {
        std::error_code error;
        if (reading && !std::filesystem::exists(path, error) && !error) predicate_error("existence_error", "source_sink", name);
        permission_error("open", "source_sink", name);
    }
    if (!config.binary && reading && config.bom != false) {
        auto& buffer = *file.rdbuf();
        const auto byte = buffer.sgetc();
        if (byte == 0xef || byte == 0xff || byte == 0xfe) {
            std::array<char, 3> signature{};
            const auto needed = byte == 0xef ? 3 : 2;
            const auto size = buffer.sgetn(signature.data(), needed);
            const std::string_view header_bytes(signature.data(), static_cast<std::size_t>(size));
            const auto candidate = byte == 0xef ? Encoding::utf8 : byte == 0xff ? Encoding::utf16_le : Encoding::utf16_be;
            if ((!specific_encoding || config.encoding == candidate) && header_bytes == bom_for(candidate)) {
                config.encoding = candidate;
            } else {
                file.seekg(0);
            }
        }
    } else if (!reading && config.bom == true) {
        const auto signature = bom_for(*config.encoding);
        if (signature.empty()) predicate_error("domain_error", "stream_option", options);
        std::error_code error;
        if (access != "append" || std::filesystem::file_size(path, error) == 0) file << signature;
        if (error) permission_error("output", "stream", name);
        if (!file) permission_error("output", "stream", name);
    }
    const auto handle = next_stream_;
    next_stream_ += 4;
    opened.options = config;
    streams_.try_emplace(handle, std::move(opened));
    if (config.alias != absent) stream_aliases_.emplace(config.alias, handle);
    return unify(stream, handle);
}

void Context::close_file(Word stream, Word options) {
    const ProfileIO profile(*this);
    const auto handle = stream_handle(stream);
    bool force = false;
    if (options != absent && root(options) != empty_list) {
        for (const auto option : list_elements(options)) {
            std::string_view name;
            const auto value = option_value(option, name, "close_option");
            if (variable(value)) throw RuntimeFault(Fault::instantiation);
            if (name != "force" || !is_atom(value)) predicate_error("domain_error", "close_option", option);
            const auto action = atom_name(value);
            if (action != "true" && action != "false") predicate_error("domain_error", "close_option", option);
            force = action == "true";
        }
    }
    const auto found = streams_.find(handle);
    if (found == streams_.end()) {
        if (handle != standard_input && !output(handle, std::nullopt).flush() && !force) {
            permission_error("close", "stream", handle);
        }
        return;
    }
    const bool writable = !found->second.readable;
    found->second.file.close();
    const bool write_error = writable && !found->second.file;
    if (found->second.options.alias != absent) stream_aliases_.erase(found->second.options.alias);
    streams_.erase(found);
    if (input_stream_ == handle) input_stream_ = standard_input;
    if (output_stream_ == handle) output_stream_ = standard_output;
    if (write_error && !force) permission_error("close", "stream", handle);
}

void Context::set_input(Word stream) {
    const auto handle = stream_handle(stream);
    input(handle, std::nullopt);
    input_stream_ = handle;
}

void Context::set_output(Word stream) {
    const auto handle = stream_handle(stream);
    output(handle, std::nullopt);
    output_stream_ = handle;
}

Word Context::current_input() { return input_stream_; }
Word Context::current_output() { return output_stream_; }

void Context::check_eof(Word stream) {
    if (stream == standard_input) return;
    auto& file = streams_.at(stream);
    if (file.end == EofState::normal) return;
    if (file.options.eof == EofAction::error) permission_error("input", "past_end_of_stream", stream);
    if (file.options.eof == EofAction::reset) {
        file.file.clear();
        file.end = EofState::normal;
    }
}

void Context::note_eof(Word stream) {
    if (stream == standard_input) return;
    auto& state = streams_.at(stream).end;
    state = state == EofState::normal ? EofState::at : EofState::past;
}

bool Context::at_end(Word stream) {
    const auto handle = selected_stream(stream, true);
    auto& in = input(handle, std::nullopt);
    return stream_lookahead(handle).bytes.empty() && in.rdbuf()->sgetc() == EOF;
}

bool Context::stream_property(Word stream, Word property, Continuation next) {
    constexpr std::array unary{"mode", "file_name", "alias", "type", "encoding", "reposition", "eof_action",
                               "end_of_stream", "position"};
    const auto property_root = root(property);
    std::string requested;
    if (is_atom(property_root)) requested = atom_name(property_root);
    else if (compound(property_root)) requested = symbols[heap_[property_root >> 2] >> 32];
    else if (!variable(property_root)) predicate_error("domain_error", "stream_property", property_root);
    if (!variable(property_root)) {
        const bool direction = is_atom(property_root) && (requested == "input" || requested == "output");
        const bool detail = compound(property_root) && static_cast<std::uint32_t>(heap_[property_root >> 2]) == 1 &&
                            std::find(unary.begin(), unary.end(), requested) != unary.end();
        if (!direction && !detail) predicate_error("domain_error", "stream_property", property_root);
    }
    const auto include = [&](std::string_view name) { return variable(property_root) || requested == name; };
    const bool enumerate = variable(root(stream));
    Word selected;
    std::vector<Word> open_handles;
    std::span<const Word> handles;
    if (enumerate) {
        open_handles = {standard_input, standard_output, standard_error};
        for (const auto& entry : streams_) open_handles.push_back(entry.first);
        std::sort(open_handles.begin(), open_handles.end());
        handles = open_handles;
    } else {
        selected = stream_handle(stream);
        handles = {&selected, 1};
    }
    for (const auto handle : handles) {
        const auto entry = streams_.find(handle);
        if (entry == streams_.end() && handle > standard_error) continue;
        const auto* file = entry == streams_.end() ? nullptr : &entry->second;
        const auto reading = file ? file->readable : handle == standard_input;
        const Scope properties(*this);
        std::array<Word, unary.size() + 1> values;
        std::size_t count = 0;
        const auto add = [&](std::string_view name, Word value) {
            values[count++] = make(static_cast<Symbol>(intern_atom(name) >> 2), value);
        };
        if (include("mode")) add("mode", file ? file->mode : intern_atom(reading ? "read" : "write"));
        if (include("file_name") && file) add("file_name", file->name);
        const auto direction = reading ? "input" : "output";
        if (include(direction)) values[count++] = intern_atom(direction);
        if (include("alias")) {
            const auto alias = file ? file->options.alias :
                intern_atom(handle == standard_input ? "user_input" : handle == standard_output ? "user_output" : "user_error");
            if (alias != absent) add("alias", alias);
        }
        if (include("type")) add("type", intern_atom(file && file->options.binary ? "binary" : "text"));
        if (include("encoding")) add("encoding", intern_atom(encoding_names[static_cast<std::size_t>(stream_encoding(handle))]));
        if (include("reposition")) add("reposition", intern_atom(file && file->options.reposition ? "true" : "false"));
        if (include("eof_action")) {
            const auto action = file ? file->options.eof : EofAction::eof_code;
            add("eof_action", intern_atom(action == EofAction::error ? "error" : action == EofAction::reset ? "reset" : "eof_code"));
        }
        if (reading && include("end_of_stream")) {
            const auto state = file ? file->end : EofState::normal;
            add("end_of_stream", intern_atom(state == EofState::past ? "past" : state == EofState::at ? "at" : "not"));
        }
        if (file && include("position")) {
            auto& buffer = *entry->second.file.rdbuf();
            const auto position = static_cast<std::streamoff>(file->lookahead.bytes.empty() ?
                buffer.pubseekoff(0, std::ios::cur, reading ? std::ios::in : std::ios::out) : file->lookahead.position);
            if (position >= 0) {
                const auto bits = static_cast<std::uint64_t>(position);
                const auto high = integer_word(std::bit_cast<int>(static_cast<std::uint32_t>(bits >> 32)));
                const auto low = integer_word(std::bit_cast<int>(static_cast<std::uint32_t>(bits)));
                const auto symbol = static_cast<Symbol>(intern_atom("$stream_position") >> 2);
                add("position", make(symbol, handle, high, low));
            }
        }
        for (const auto value : std::span(values).first(count)) {
            const Scope attempt(*this);
            if ((!enumerate || unify(stream, handle)) && unify(property, value) && next()) return true;
        }
    }
    return false;
}

void Context::set_position(Word stream, Word position) {
    const auto handle = stream_handle(stream);
    position = root(position);
    if (variable(position)) throw RuntimeFault(Fault::instantiation);
    const auto symbol = static_cast<Symbol>(intern_atom("$stream_position") >> 2);
    if (!shape(position, header(symbol, 3)) || root(field(position, 0)) != handle ||
        !is_integer(root(field(position, 1))) || !is_integer(root(field(position, 2)))) {
        predicate_error("domain_error", "stream_position", position);
    }
    const auto found = streams_.find(handle);
    if (found == streams_.end() || !found->second.options.reposition) permission_error("reposition", "stream", handle);
    const auto high = std::bit_cast<std::uint32_t>(integer(root(field(position, 1))));
    const auto low = std::bit_cast<std::uint32_t>(integer(root(field(position, 2))));
    const auto offset = std::bit_cast<std::int64_t>((std::uint64_t{high} << 32) | low);
    auto& file = found->second;
    if (offset < 0 || file.file.rdbuf()->pubseekpos(static_cast<std::streamoff>(offset),
                                                   file.readable ? std::ios::in : std::ios::out) == std::streampos(-1)) {
        permission_error("reposition", "stream", handle);
    }
    file.file.clear();
    file.end = EofState::normal;
    file.lookahead = {};
}

void Context::write_term(Word value, bool quote, Word stream, Symbol module,
                         bool ignore_operators, bool number_variables) {
    const ProfileIO profile(*this);
    const auto handle = selected_stream(stream, false);
    auto& destination = output(handle);
    const auto encoding = stream_encoding(handle);
    std::optional<std::ostringstream> encoded;
    if (encoding != Encoding::utf8) encoded.emplace();
    auto& out = encoded ? static_cast<std::ostream&>(*encoded) : destination;
    std::vector<Word> active;
    const auto write = [&](const auto& self, Word word, int maximum) -> void {
        word = root(word);
        if (is_integer(word)) {
            out << integer(word);
        } else if (is_float(word)) {
            print_float(out, numeric_value(word));
        } else if (variable(word)) {
            out << "_G" << (word >> 2);
        } else if (is_stream(word)) {
            out << "<stream " << ((word & ~stream_tag) >> 2) << '>';
        } else if (!compound(word)) {
            print_atom(out, symbols.at(word >> 2), quote, lexical.escapes);
        } else {
            const auto depth = active.size();
            const auto enter = [&](Word node) {
                if (std::find(active.begin(), active.end(), node) != active.end()) {
                    throw std::runtime_error("cyclic output term");
                }
                active.push_back(node);
            };
            const auto list = header(list_symbol, 2);
            if (shape(word, list)) {
                out << '[';
                bool first = true;
                do {
                    enter(word);
                    if (!first) out << ',';
                    self(self, field(word, 0), 999);
                    word = root(field(word, 1));
                    first = false;
                } while (shape(word, list));
                if (word != empty_list) {
                    out << '|';
                    self(self, word, 999);
                }
                out << ']';
            } else {
                enter(word);
                const Word tag = heap_[word >> 2];
                const auto& name = symbols.at(tag >> 32);
                const auto arity = static_cast<std::uint32_t>(tag);
                if (number_variables && arity == 1 && name == "$VAR") {
                    const auto id = root(field(word, 0));
                    if (is_integer(id) && integer(id) >= 0) {
                        const auto index = integer(id);
                        out << static_cast<char>('A' + index % 26);
                        if (index >= 26) out << index / 26;
                        active.resize(depth);
                        return;
                    }
                }
                const bool token = !name.empty() &&
                    ((lower(static_cast<unsigned char>(name.front())) && std::all_of(name.begin(), name.end(), identifier)) ||
                     std::all_of(name.begin(), name.end(), prolog::graphic) || name == "," || name == ";");
                const auto* forms = !ignore_operators && token && arity <= 2 ? operators(module).find(name) : nullptr;
                if (forms) {
                    auto form = arity == 2 ? (*forms)[2] : (*forms)[0];
                    if (arity == 1 && form.priority == 0) form = (*forms)[1];
                    if (name == "-" && arity == 1) {
                        const auto arg = root(field(word, 0));
                        if (is_integer(arg) || is_float(arg)) form.priority = 0;
                    }
                    if (form.priority != 0) {
                        const bool wrap = form.priority > maximum;
                        if (wrap) out << '(';
                        if (!form.prefix()) self(self, field(word, 0), form.priority - !form.left_associative());
                        if (!form.prefix()) out << ' ';
                        out << name;
                        if (!form.postfix()) {
                            out << ' ';
                            self(self, field(word, arity - 1), form.priority - !form.right_associative());
                        }
                        if (wrap) out << ')';
                        active.resize(depth);
                        return;
                    }
                }
                print_atom(out, name, quote, lexical.escapes);
                out << '(';
                for (std::uint32_t i = 0; i < arity; ++i) {
                    if (i) out << ',';
                    self(self, field(word, i), 999);
                }
                out << ')';
            }
            active.resize(depth);
        }
    };
    write(write, value, 1200);
    if (encoded) write_encoded(destination, handle, encoded->view());
    if (!destination) permission_error("output", "stream", handle);
}

Word Context::read_term(Word stream, Symbol module) {
    return *read_with_options(stream, absent, module);
}

Word Context::parse_numeric_text(std::string_view text) {
    std::size_t offset = 0;
    InputTerm builder(*this);
    try {
        return prolog::TermParser<Word, InputTerm>(text, offset, operators(user_module), builder, lexical.escapes).number_only();
    } catch (const ReadLimit&) {
        throw RuntimeFault(Fault::int_overflow);
    } catch (const std::runtime_error&) {
        predicate_error("syntax_error", "number");
    }
}

std::optional<Word> Context::read_with_options(Word stream, Word options, Symbol module) {
    const ProfileIO profile(*this);
    enum class Report { variables, names, singletons };
    std::vector<std::pair<Report, Word>> reports;
    bool syntax_failure = false;
    if (options != absent && root(options) != empty_list) {
        for (const auto option : list_elements(options)) {
            std::string_view name;
            const auto value = option_value(option, name, "read_option");
            if (name == "variables") reports.emplace_back(Report::variables, value);
            else if (name == "variable_names") reports.emplace_back(Report::names, value);
            else if (name == "singletons") reports.emplace_back(Report::singletons, value);
            else if (name == "syntax_errors") {
                const auto action = require_atom(value);
                if (action != "error" && action != "quiet" && action != "fail") predicate_error("domain_error", "read_option", option);
                syntax_failure = action != "error";
            }
            else predicate_error("domain_error", "read_option", option);
        }
    }
    const auto handle = selected_stream(stream, true);
    auto& buffer = *input(handle).rdbuf();
    check_eof(handle);
    InputTerm builder(*this, !reports.empty());
    Word term = end_of_file;
    try {
        const auto encoding = stream_encoding(handle);
        auto& pending = stream_lookahead(handle);
        std::optional<std::string> text;
        if (encoding == Encoding::utf8 && pending.bytes.empty() && !lexical.convert) {
            StreamSource input_source{buffer};
            text = read_source(input_source, lexical);
            if (text) {
                for (std::size_t i = 0; i < text->size();) {
                    if (static_cast<unsigned char>((*text)[i]) < 128) { ++i; continue; }
                    const auto decoded = prolog::decode(std::string_view(*text).substr(i));
                    if (!decoded) throw EncodingError();
                    i += decoded->width;
                }
            }
        } else {
            TextSource input_source(buffer, pending, encoding, handle != standard_input);
            text = read_source(input_source, lexical);
        }
        if (!text) {
            note_eof(handle);
        } else {
            std::size_t offset = 0;
            term = prolog::TermParser<Word, InputTerm>(*text, offset, operators(module), builder, lexical.escapes).term();
            if (offset != text->size()) throw std::runtime_error("invalid input term");
        }
    } catch (const EncodingError&) {
        predicate_error("representation_error", "character_code");
    } catch (const ReadLimit& limit) {
        predicate_error("representation_error", limit.flag);
    } catch (const std::runtime_error&) {
        if (syntax_failure) return std::nullopt;
        predicate_error("syntax_error", "term");
    }
    for (const auto& [report, dest] : reports) {
        if (report == Report::variables) {
            if (!unify(dest, make_list(builder.ordered_variables()))) return std::nullopt;
            continue;
        }
        std::vector<std::pair<Word, Word>> names;
        for (const auto& [name, variable] : builder.variables()) {
            if (report == Report::names || builder.uses(variable) == 1) names.emplace_back(variable, intern_atom(name));
        }
        std::sort(names.begin(), names.end());
        std::vector<Word> pairs;
        pairs.reserve(names.size());
        for (const auto& [variable, name] : names) pairs.push_back(make(unify_symbol, name, variable));
        if (!unify(dest, make_list(pairs))) return std::nullopt;
    }
    return term;
}

void Context::write_with_options(Word value, Word stream, Word options, Symbol module) {
    bool quoted = false;
    bool ignore_operators = false;
    bool number_variables = false;
    if (root(options) != empty_list) {
        for (const auto option : list_elements(options)) {
            std::string_view name;
            const auto setting = option_value(option, name, "write_option");
            if (variable(setting)) throw RuntimeFault(Fault::instantiation);
            if (!is_atom(setting)) predicate_error("domain_error", "write_option", option);
            const auto flag = atom_name(setting);
            if (flag != "true" && flag != "false") predicate_error("domain_error", "write_option", option);
            if (name == "quoted") quoted = flag == "true";
            else if (name == "ignore_ops") ignore_operators = flag == "true";
            else if (name == "numbervars") number_variables = flag == "true";
            else predicate_error("domain_error", "write_option", option);
        }
    }
    write_term(value, quoted, stream, module, ignore_operators, number_variables);
}

void Context::report_exception(const TermSnapshot& snapshot) {
    std::vector<Word> slots(snapshot.variables, absent);
    std::cerr << "ERROR: ";
    write_term(materialize(snapshot.term, slots), true, standard_error);
    std::cerr << '\n';
}

bool Context::load_file(std::string_view path) {
    const Scope undo(*this);
    try {
        consult(intern_atom(path), user_module);
        return true;
    } catch (const TermFault& fault) {
        report_exception(fault.snapshot);
        return false;
    }
}

bool Context::query(std::string_view source) {
    const Scope undo(*this);
    std::string converted;
    if (lexical.convert) {
        prolog::StringSource raw{source};
        prolog::scan_source(raw, converted, lexical, false);
        source = converted;
    }
    std::size_t offset = 0;
    prolog::skip_layout(source, offset);
    if (source.substr(offset).starts_with("?-")) offset += 2;
    InputTerm builder(*this);
    const auto goal = prolog::TermParser<Word, InputTerm>(source, offset, operators(user_module), builder, lexical.escapes).term();
    if (offset < source.size() && source[offset] == '.') ++offset;
    prolog::skip_layout(source, offset);
    if (offset != source.size()) throw std::runtime_error("unexpected text after query");
    std::vector<std::pair<std::string_view, Word>> variables;
    for (const auto& [name, value] : builder.variables()) variables.emplace_back(name, value);
    std::sort(variables.begin(), variables.end());
    bool found = false;
    auto answer = [&] {
        found = true;
        if (variables.empty()) std::cout << "true";
        for (std::size_t i = 0; i < variables.size(); ++i) {
            if (i) std::cout << ", ";
            std::cout << variables[i].first << " = ";
            write_term(variables[i].second, true, standard_output);
        }
        std::cout << ".\n";
        return false;
    };
    try {
        control(goal, Continuation::from(answer));
    } catch (const TermFault& fault) {
        report_exception(fault.snapshot);
        return false;
    } catch (const RuntimeFault& fault) {
        std::cerr << "ERROR: ";
        write_term(fault_term(fault.reason), true, standard_error);
        std::cerr << '\n';
        return false;
    }
    if (raised_) {
        const auto snapshot = std::move(*raised_);
        raised_.reset();
        report_exception(snapshot);
        return false;
    }
    if (!found) std::cout << "false.\n";
    return found;
}

void Context::initialize(Word goal, Symbol module) {
    const Scope undo(*this);
    auto first = [] { return true; };
    const auto report = [&](Word error) {
        std::cerr << "Warning: initialization exception: ";
        write_term(error, true, standard_error, module);
        std::cerr << '\n';
    };
    const auto saved_error = [&](const TermSnapshot& snapshot) {
        std::vector<Word> slots(snapshot.variables, absent);
        report(materialize(snapshot.term, slots));
    };
    try {
        if (!control(goal, Continuation::from(first), module)) {
            std::cerr << "Warning: initialization goal failed\n";
        } else if (raised_) {
            const auto snapshot = std::move(*raised_);
            raised_.reset();
            saved_error(snapshot);
        }
    } catch (const TermFault& fault) {
        saved_error(fault.snapshot);
    } catch (const RuntimeFault& fault) {
        report(fault_term(fault.reason));
    }
}

void Context::consult(Word source, Symbol module, bool reload, bool require_module, Word imports, bool reexport) {
    struct Definition { Word key; std::optional<TermSnapshot> clause; };
    struct File {
        Symbol owner;
        Word path;
        Word origin = absent;
        bool named = false;
        std::vector<Word> exports;
        std::vector<Definition> definitions;
        std::vector<TermSnapshot> initializers;
    };
    struct Import { Symbol caller; Symbol provider; Word origin; std::optional<ModuleItems> requested; bool reexport; };
    std::deque<File> files;
    std::vector<Import> links;
    std::vector<File*> completed;
    std::unordered_map<Word, File*> staged;
    auto exports = module_exports;
    auto exported_operators = module_operator_exports;
    auto bindings = runtime_imports_;
    auto saved_operators = operators_;
    const auto saved_quotes = double_quotes;
    const auto saved_unknown = unknown;
    const auto saved_lexical = lexical;
    const Scope undo(*this);

    const auto symbol = [&](std::string_view text) { return static_cast<Symbol>(intern_atom(text) >> 2); };
    const auto rule = symbol(":-"), grammar = symbol("-->"), mod = symbol("module"), use = symbol("use_module");
    const auto ensure = symbol("ensure_loaded"), library = symbol("library"), dyn = symbol("dynamic");
    const auto relay = symbol("reexport"), init = symbol("initialization");
    const auto op = symbol("op"), flag = symbol("set_prolog_flag"), convert = symbol("char_conversion");
    const auto read_mode = intern_atom("read");
    const auto path_text = [](const std::filesystem::path& path) {
        const auto text = path.generic_u8string();
        return std::string(text.begin(), text.end());
    };
    const auto add_link = [&](Symbol caller, Symbol provider, Word origin, Word requested, bool publish) {
        if (caller == provider) return;
        if (publish && !exports.contains(caller)) permission_error("export", "module", atom(caller == user_module ? symbol("user") : caller));
        auto selection = requested == absent ? std::nullopt : std::optional(import_items(requested, caller));
        const auto published = exported_operators[provider];
        const auto& specs = selection ? selection->operators : published;
        for (const auto& spec : specs) {
            if (std::find(published.begin(), published.end(), spec) == published.end()) {
                predicate_error("existence_error", "operator", intern_atom(spec.name));
            }
        }
        install_operators(caller, specs);
        if (publish) {
            for (const auto& spec : specs) prolog::publish_operator(exported_operators[caller], spec);
        }
        links.push_back({caller, provider, origin, std::move(selection), publish});
    };

    const auto load = [&](const auto& self, Word file_spec, Symbol caller, const std::filesystem::path& directory,
                          bool force, bool named_only) -> Symbol {
        file_spec = root(file_spec);
        if (shape(file_spec, header(library, 1))) {
            if (require_atom(field(file_spec, 0)) == "lists") return symbol("native_lists");
#ifdef CUTE_PROLOG_GRAPHICS
            if (require_atom(field(file_spec, 0)) == "cute_graphics") {
                const auto graphics = symbol("cute_graphics");
                if (exports.contains(graphics)) return graphics;
            }
#endif
            predicate_error("existence_error", "source_sink", file_spec);
        }
        const std::string filename(require_atom(file_spec));
        auto path = directory / std::filesystem::path(std::u8string(filename.begin(), filename.end()));
        std::error_code error;
        if (!path.has_extension() && !std::filesystem::exists(path, error)) path += ".pl";
        const auto canonical = std::filesystem::weakly_canonical(path, error);
        if (!error) path = canonical;
        const auto text = path_text(path.lexically_normal());
        const auto path_atom = intern_atom(text);
        const auto plain_origin = intern_atom(std::to_string(caller) + ":" + text);
        if (const auto found = staged.find(path_atom); found != staged.end()) {
            if (named_only && !found->second->named) predicate_error("domain_error", "module_file", file_spec);
            return found->second->owner;
        }
        if (!force) {
            if (const auto loaded = loaded_modules_.find(path_atom); loaded != loaded_modules_.end()) return loaded->second;
            if (!named_only && loaded_files_.contains(plain_origin)) return caller;
        }
        const Scope stream_scope(*this);
        const auto stream = fresh();
        open_file(path_atom, read_mode, stream);
        files.push_back({caller, path_atom, plain_origin, false, {}, {}, {}});
        auto& current = files.back();
        staged.emplace(path_atom, &current);
        try {
            bool first = true;
            for (;;) {
                const Scope term_scope(*this);
                auto term = read_term(stream, current.owner);
                if (term == end_of_file) break;
                const auto directive = shape(term, header(rule, 1)) ? field(term, 0) : absent;
                if (first && shape(directive, header(mod, 2))) {
                    current.owner = module_name(field(directive, 0));
                    if (current.owner == user_module) predicate_error("domain_error", "module", field(directive, 0));
                    const auto previous = loaded_modules_.find(path_atom);
                    if (exports.contains(current.owner) &&
                        (previous == loaded_modules_.end() || previous->second != current.owner)) {
                        permission_error("load", "module", field(directive, 0));
                    }
                    if (previous != loaded_modules_.end() && previous->second != current.owner) {
                        permission_error("modify", "module", field(directive, 0));
                    }
                    current.named = true;
                    current.origin = intern_atom(std::to_string(current.owner) + ":" + text);
                    auto items = import_items(field(directive, 1), current.owner);
                    current.exports = std::move(items.predicates);
                    exports[current.owner] = current.exports;
                    install_operators(current.owner, items.operators);
                    exported_operators[current.owner] = std::move(items.operators);
                    first = false;
                    continue;
                }
                if (first && named_only) predicate_error("domain_error", "module_file", file_spec);
                first = false;
                if (directive != absent) {
                    if (shape(directive, header(init, 1)) || shape(directive, header(init, 2))) {
                        if (shape(directive, header(init, 2)) && require_atom(field(directive, 1)) != "after_load") {
                            predicate_error("domain_error", "initialization_type", field(directive, 1));
                        }
                        std::vector<Word> active, variables;
                        auto goal = store(field(directive, 0), active, variables);
                        current.initializers.push_back({std::move(goal), variables.size()});
                    } else if (shape(directive, header(op, 3))) {
                        declare_operator(field(directive, 0), field(directive, 1), field(directive, 2), current.owner);
                    } else if (shape(directive, header(flag, 2))) {
                        set_flag(field(directive, 0), field(directive, 1));
                    } else if (shape(directive, header(convert, 2))) {
                        char_conversion(field(directive, 0), field(directive, 1));
                    } else if (shape(directive, header(dyn, 1))) {
                        const auto add_dynamic = [&](const auto& add, Word indicator) -> void {
                            indicator = root(indicator);
                            if (shape(indicator, header(conjunction_symbol, 2))) {
                                add(add, field(indicator, 0));
                                add(add, field(indicator, 1));
                                return;
                            }
                            auto owner = current.owner;
                            const auto descriptor = inspect_indicator(indicator, owner, false);
                            if (owner != current.owner) predicate_error("domain_error", "directive", directive);
                            const auto key = predicate_key(static_cast<Symbol>(root(field(descriptor, 0)) >> 2),
                                static_cast<std::size_t>(integer(root(field(descriptor, 1)))));
                            database(key, owner, false);
                            current.definitions.push_back({key, std::nullopt});
                        };
                        add_dynamic(add_dynamic, field(directive, 0));
                    } else if (shape(directive, header(use, 1)) || shape(directive, header(use, 2)) ||
                               shape(directive, header(relay, 1)) || shape(directive, header(relay, 2)) ||
                               shape(directive, header(ensure, 1))) {
                        const auto provider = self(self, field(directive, 0), current.owner, path.parent_path(), false,
                                                   !shape(directive, header(ensure, 1)));
                        add_link(current.owner, provider, current.origin,
                                 shape(directive, header(use, 2)) || shape(directive, header(relay, 2)) ? field(directive, 1) : absent,
                                 shape(directive, header(relay, 1)) || shape(directive, header(relay, 2)));
                    } else {
                        predicate_error("domain_error", "directive", directive);
                    }
                    continue;
                }
                if (shape(term, header(grammar, 2))) {
                    auto head = callable(field(term, 0));
                    const std::array state{fresh(), fresh()};
                    head.append(state);
                    const auto expanded = expand_grammar(field(term, 1), state[0], state[1]);
                    const auto predicate = make_fields(static_cast<Symbol>(head.key >> 32), head.arguments());
                    term = make(rule, predicate, expanded);
                }
                const auto clause = clause_term(term, current.owner);
                if (clause.module != current.owner) predicate_error("domain_error", "clause", term);
                database(clause.head.key, current.owner, false);
                std::vector<Word> active, variables;
                auto copy = store(term, active, variables);
                current.definitions.push_back({clause.head.key, TermSnapshot{std::move(copy), variables.size()}});
            }
            if (named_only && !current.named) predicate_error("domain_error", "module_file", file_spec);
        } catch (...) {
            close_file(stream);
            throw;
        }
        close_file(stream);
        completed.push_back(&current);
        return current.owner;
    };

    try {
        const auto owner = load(load, source, module, std::filesystem::current_path(), reload, require_module);
        add_link(module, owner, absent, imports, reexport);
        bool changed;
        do {
            changed = false;
            for (const auto& link : links) {
                if (!link.reexport) continue;
                const auto available = exports.at(link.provider);
                const auto& keys = link.requested ? link.requested->predicates : available;
                auto& visible = exports.at(link.caller);
                for (const auto key : keys) {
                    if (std::find(available.begin(), available.end(), key) != available.end() &&
                        std::find(visible.begin(), visible.end(), key) == visible.end()) {
                        visible.push_back(key);
                        changed = true;
                    }
                }
            }
        } while (changed);
        for (const auto& file : files) {
            if (const auto existing = bindings.find(file.owner); existing != bindings.end()) {
                for (auto& entry : existing->second) std::erase(entry.second.origins, file.origin);
                std::erase_if(existing->second, [](const auto& entry) { return entry.second.origins.empty(); });
            }
            if (file.named) {
                const auto& available = exports.at(file.owner);
                for (auto& [consumer, visible] : bindings) {
                    std::erase_if(visible, [&](const auto& entry) {
                        return entry.second.provider == file.owner &&
                               std::find(available.begin(), available.end(), entry.first) == available.end();
                    });
                }
            }
        }
        for (const auto& link : links) {
            const auto published = exports.find(link.provider);
            if (published == exports.end()) continue;
            const auto& keys = link.requested ? link.requested->predicates : published->second;
            for (const auto key : keys) {
                if (std::find(published->second.begin(), published->second.end(), key) == published->second.end()) {
                    predicate_error("existence_error", "procedure", indication(key));
                }
                if (const auto compiled = resolve(key, link.caller); compiled && predicates.contains(*compiled)) {
                    if (resolve(key, link.provider) == compiled) continue;
                    permission_error("import", "procedure", indication(key));
                }
                if (const auto scope = runtime_predicates_.find(link.caller); scope != runtime_predicates_.end()) {
                    if (const auto existing = scope->second.find(key); existing != scope->second.end() && existing->second.defined()) {
                        permission_error("import", "procedure", indication(key));
                    }
                }
                for (const auto& file : files) {
                    if (file.owner == link.caller && std::any_of(file.definitions.begin(), file.definitions.end(),
                        [&](const auto& definition) { return definition.key == key; })) {
                        permission_error("import", "procedure", indication(key));
                    }
                }
                auto [binding, inserted] = bindings[link.caller].try_emplace(key, ImportBinding{link.provider, {}});
                if (!inserted && binding->second.provider != link.provider) permission_error("import", "procedure", indication(key));
                auto& origins = binding->second.origins;
                if (std::find(origins.begin(), origins.end(), link.origin) == origins.end()) origins.push_back(link.origin);
            }
        }
        for (const auto& file : files) {
            if (const auto visible = bindings.find(file.owner); visible != bindings.end()) {
                for (const auto& definition : file.definitions) {
                    if (visible->second.contains(definition.key)) permission_error("modify", "static_procedure", indication(definition.key));
                }
            }
        }
        const auto local = [&](Symbol owner, Word key) {
            if (const auto actual = resolve(key, owner); actual && predicates.contains(*actual)) return true;
            for (const auto& file : files) {
                if (file.owner == owner && std::any_of(file.definitions.begin(), file.definitions.end(),
                    [&](const auto& row) { return row.key == key; })) return true;
            }
            if (const auto scope = runtime_predicates_.find(owner); scope != runtime_predicates_.end()) {
                if (const auto table = scope->second.find(key); table != scope->second.end()) return table->second.defined();
            }
            return false;
        };
        for (const auto& [consumer, visible] : bindings) {
            for (const auto& [key, link] : visible) {
                std::unordered_set<Symbol> visited{consumer};
                auto provider = link.provider;
                while (!local(provider, key)) {
                    const auto scope = bindings.find(provider);
                    if (scope == bindings.end() || !visited.insert(provider).second) {
                        predicate_error("existence_error", "procedure", indication(key));
                    }
                    const auto next = scope->second.find(key);
                    if (next == scope->second.end()) predicate_error("existence_error", "procedure", indication(key));
                    provider = next->second.provider;
                }
            }
        }
        for (const auto& file : files) {
            if (!file.named) continue;
            for (const auto key : exports.at(file.owner)) {
                if (!local(file.owner, key) && !bindings[file.owner].contains(key)) {
                    predicate_error("existence_error", "procedure", indication(key));
                }
            }
        }
    } catch (...) {
        operators_ = std::move(saved_operators);
        double_quotes = saved_quotes;
        unknown = saved_unknown;
        lexical = saved_lexical;
        throw;
    }

    runtime_imports_ = std::move(bindings);
    for (const auto& file : files) {
        for (auto& table : dynamic) table.remove_source(file.origin);
        if (const auto scope = runtime_predicates_.find(file.owner); scope != runtime_predicates_.end()) {
            for (auto& entry : scope->second) entry.second.remove_source(file.origin);
        }
        for (const auto& entry : file.definitions) {
            const Scope term_scope(*this);
            auto* table = database(entry.key, file.owner, true);
            if (!entry.clause) { table->declare(); continue; }
            std::vector<Word> slots(entry.clause->variables, absent);
            const auto clause = clause_term(materialize(entry.clause->term, slots), file.owner);
            table->insert(*this, clause.head.arguments(), false, clause.body, file.owner, file.origin);
        }
        loaded_files_.insert_or_assign(file.origin, file.owner);
        if (file.named) loaded_modules_.insert_or_assign(file.path, file.owner);
    }
    module_exports = std::move(exports);
    module_operator_exports = std::move(exported_operators);
    for (const auto* file : completed) {
        for (const auto& initializer : file->initializers) {
            const Scope initializer_scope(*this);
            std::vector<Word> slots(initializer.variables, absent);
            initialize(materialize(initializer.term, slots), file->owner);
        }
    }
}

void Context::put_character(Word code, Word stream, bool binary) {
    code = root(code);
    if (variable(code)) throw RuntimeFault(Fault::instantiation);
    if (!is_integer(code)) predicate_error("type_error", "integer", code);
    const int value = integer(code);
    if (binary && (value < 0 || value > 255)) predicate_error("type_error", "byte", code);
    if (!binary && (value < 0 || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff))) {
        predicate_error("representation_error", "character_code");
    }
    const auto handle = selected_stream(stream, false);
    auto& destination = output(handle, binary);
    if (binary || (value < 128 && stream_encoding(handle) == Encoding::utf8)) destination.put(static_cast<char>(value));
    else {
        const auto bytes = encode_character(value, stream_encoding(handle));
        if (bytes.empty()) predicate_error("representation_error", "character_code");
        destination << bytes;
    }
    if (!destination) permission_error("output", "stream", handle);
}

Word Context::get_character(bool peek, Word stream, bool binary) {
    const auto handle = selected_stream(stream, true);
    auto* buffer = input(handle, binary).rdbuf();
    check_eof(handle);
    int value;
    if (binary) value = peek ? buffer->sgetc() : buffer->sbumpc();
    else {
        auto& pending = stream_lookahead(handle);
        const auto encoding = stream_encoding(handle);
        const auto first = buffer->sgetc();
        if (encoding == Encoding::utf8 && pending.bytes.empty() && first < 128) value = peek ? first : buffer->sbumpc();
        else {
            try {
                TextSource source(*buffer, pending, encoding, handle != standard_input);
                value = source.code(peek);
            } catch (const EncodingError&) { predicate_error("representation_error", "character_code"); }
        }
    }
    if (value == EOF && !peek) note_eof(handle);
    return integer_word(value == EOF ? -1 : value);
}

void Context::put_text_character(Word character, Word stream) {
    put_character(integer_word(character_code(character)), stream);
}

bool Context::match_code(Word expected, bool peek, Word stream, bool binary) {
    const auto value = root(expected);
    if (!variable(value)) {
        if (!is_integer(value)) predicate_error("type_error", "integer", value);
        const auto code = integer(value);
        if (binary && (code < -1 || code > 255)) predicate_error("type_error", "byte", value);
        if (!binary && (code < -1 || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff))) {
            predicate_error("representation_error", "character_code");
        }
    }
    return unify(expected, get_character(peek, stream, binary));
}

bool Context::match_text_character(Word expected, bool peek, Word stream) {
    const auto value = root(expected);
    if (!variable(value) && value != end_of_file) character_code(value);
    return unify(expected, get_text_character(peek, stream));
}

Word Context::get_text_character(bool peek, Word stream) {
    const auto code = integer(get_character(peek, stream));
    return code == -1 ? end_of_file : character_atom(code);
}

void Context::newline(Word stream) {
    put_character(integer_word('\n'), stream);
}
void Context::flush_output(Word stream) {
    const auto handle = selected_stream(stream, false);
    if (!output(handle, std::nullopt).flush()) permission_error("output", "stream", handle);
}
}
