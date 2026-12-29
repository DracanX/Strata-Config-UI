// json.hpp — JSON minimo, sem dependencias externas.
// Objetos guardam a ordem de insercao (igual ao json do Python), o que importa
// porque os run configs sao lidos, editados e gravados de volta.
#pragma once

#include <cstdint>
#include <cstdio>
#include <charconv>
#include <string>
#include <vector>
#include <utility>
#include <cmath>
#include <stdexcept>

namespace sjson {

struct Json;
using Array = std::vector<Json>;
using Object = std::vector<std::pair<std::string, Json>>;

inline std::string dump(const Json& j, int indent = 0);   // definida abaixo
struct Json {
    enum class Type { Null, Bool, Int, Double, String, Array, Object };
    Type type = Type::Null;
    bool b = false;
    long long i = 0;
    double d = 0.0;
    std::string s;
    Array a;
    Object o;

    Json() = default;
    static Json null() { return Json(); }
    static Json boolean(bool v) { Json j; j.type = Type::Bool; j.b = v; return j; }
    static Json integer(long long v) { Json j; j.type = Type::Int; j.i = v; return j; }
    static Json real(double v) { Json j; j.type = Type::Double; j.d = v; return j; }
    static Json string(std::string v) { Json j; j.type = Type::String; j.s = std::move(v); return j; }
    static Json array(Array v = {}) { Json j; j.type = Type::Array; j.a = std::move(v); return j; }
    static Json object(Object v = {}) { Json j; j.type = Type::Object; j.o = std::move(v); return j; }

    bool is_null() const { return type == Type::Null; }
    bool is_bool() const { return type == Type::Bool; }
    bool is_int() const { return type == Type::Int; }
    bool is_double() const { return type == Type::Double; }
    bool is_number() const { return type == Type::Int || type == Type::Double; }
    bool is_string() const { return type == Type::String; }
    bool is_array() const { return type == Type::Array; }
    bool is_object() const { return type == Type::Object; }

    bool as_bool() const { return type == Type::Bool && b; }
    long long as_int() const {
        if (type == Type::Int) return i;
        if (type == Type::Double) return (long long)d;
        if (type == Type::Bool) return b ? 1 : 0;
        if (type == Type::String) { try { return std::stoll(s); } catch (...) { return 0; } }
        return 0;
    }
    double as_double() const {
        if (type == Type::Double) return d;
        if (type == Type::Int) return (double)i;
        if (type == Type::String) { try { return std::stod(s); } catch (...) { return 0.0; } }
        return 0.0;
    }
    const std::string& as_string() const { return s; }

    // --- acesso a objetos (ordem de insercao preservada) -------------------
    const Json* find(const std::string& key) const {
        if (type != Type::Object) return nullptr;
        for (const auto& kv : o)
            if (kv.first == key) return &kv.second;
        return nullptr;
    }
    bool has(const std::string& key) const { return find(key) != nullptr; }

    const Json& operator[](const std::string& key) const {
        static const Json kNull;
        const Json* p = find(key);
        return p ? *p : kNull;
    }

    void set(const std::string& key, Json value) {
        if (type != Type::Object) { type = Type::Object; o.clear(); }
        for (auto& kv : o) {
            if (kv.first == key) { kv.second = std::move(value); return; }
        }
        o.emplace_back(key, std::move(value));
    }
    void remove(const std::string& key) {
        if (type != Type::Object) return;
        for (size_t n = 0; n < o.size(); ++n) {
            if (o[n].first == key) { o.erase(o.begin() + (long)n); return; }
        }
    }
    // get como texto (para str(x) do Python em contextos simples)
    std::string to_display() const {
        switch (type) {
            case Type::Null: return "";
            case Type::Bool: return b ? "True" : "False";
            case Type::Int: return std::to_string(i);
            case Type::Double: return format_double(d);
            case Type::String: return s;
            default: return dump(*this, 0);
        }
    }
    static std::string format_double(double v) {
        char buf[64];
        auto res = std::to_chars(buf, buf + sizeof(buf), v);
        std::string out(buf, res.ptr);
        // Python escreve 1.0 como "1.0"; to_chars da "1"
        if (out.find('.') == std::string::npos && out.find('e') == std::string::npos
            && out.find('n') == std::string::npos && out.find('i') == std::string::npos)
            out += ".0";
        return out;
    }
};

// ---------------------------------------------------------------- serializar
namespace detail {

inline void escape_into(const std::string& in, std::string& out) {
    out += '"';
    for (unsigned char c : in) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out += (char)c;   // UTF-8 cru (ensure_ascii=False)
                }
        }
    }
    out += '"';
}

inline void dump_into(const Json& j, std::string& out, int indent, int cur) {
    auto pad = [&](int level) {
        if (indent > 0) { out += '\n'; out.append((size_t)(indent * level), ' '); }
    };
    switch (j.type) {
        case Json::Type::Null: out += "null"; break;
        case Json::Type::Bool: out += j.b ? "true" : "false"; break;
        case Json::Type::Int: out += std::to_string(j.i); break;
        case Json::Type::Double: out += Json::format_double(j.d); break;
        case Json::Type::String: escape_into(j.s, out); break;
        case Json::Type::Array: {
            if (j.a.empty()) { out += "[]"; break; }
            out += '[';
            bool first = true;
            for (const auto& item : j.a) {
                if (!first) out += ',';
                first = false;
                pad(cur + 1);
                dump_into(item, out, indent, cur + 1);
            }
            pad(cur);
            out += ']';
            break;
        }
        case Json::Type::Object: {
            if (j.o.empty()) { out += "{}"; break; }
            out += '{';
            bool first = true;
            for (const auto& kv : j.o) {
                if (!first) out += ',';
                first = false;
                pad(cur + 1);
                escape_into(kv.first, out);
                out += indent > 0 ? ": " : ":";
                dump_into(kv.second, out, indent, cur + 1);
            }
            pad(cur);
            out += '}';
            break;
        }
    }
}

}  // namespace detail

inline std::string dump(const Json& j, int indent) {
    std::string out;
    detail::dump_into(j, out, indent, 0);
    return out;
}

// ---------------------------------------------------------------- parsear
class Parser {
public:
    explicit Parser(const std::string& text) : t_(text) {}

    Json parse() {
        skip_ws();
        Json j = parse_value();
        skip_ws();
        return j;
    }

private:
    const std::string& t_;
    size_t p_ = 0;

    [[noreturn]] void fail(const std::string& msg) { throw std::runtime_error("json: " + msg); }

    void skip_ws() {
        while (p_ < t_.size()) {
            char c = t_[p_];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') { ++p_; continue; }
            break;
        }
    }
    char peek() {
        if (p_ >= t_.size()) fail("unexpected end");
        return t_[p_];
    }
    void expect(char c) {
        if (p_ >= t_.size() || t_[p_] != c) fail(std::string("expected ") + c);
        ++p_;
    }

    Json parse_value() {
        skip_ws();
        if (p_ >= t_.size()) fail("empty input");
        char c = t_[p_];
        switch (c) {
            case '{': return parse_object();
            case '[': return parse_array();
            case '"': return Json::string(parse_string());
            case 't': if (t_.compare(p_, 4, "true") == 0) { p_ += 4; return Json::boolean(true); } fail("true");
            case 'f': if (t_.compare(p_, 5, "false") == 0) { p_ += 5; return Json::boolean(false); } fail("false");
            case 'n': if (t_.compare(p_, 4, "null") == 0) { p_ += 4; return Json::null(); } fail("null");
            default: return parse_number();
        }
    }

    Json parse_object() {
        expect('{');
        Json obj = Json::object();
        skip_ws();
        if (peek() == '}') { ++p_; return obj; }
        while (true) {
            skip_ws();
            std::string key = parse_string();
            skip_ws();
            expect(':');
            Json value = parse_value();
            obj.set(key, std::move(value));
            skip_ws();
            char c = peek();
            if (c == ',') { ++p_; continue; }
            if (c == '}') { ++p_; break; }
            fail("object");
        }
        return obj;
    }

    Json parse_array() {
        expect('[');
        Json arr = Json::array();
        skip_ws();
        if (peek() == ']') { ++p_; return arr; }
        while (true) {
            arr.a.push_back(parse_value());
            skip_ws();
            char c = peek();
            if (c == ',') { ++p_; continue; }
            if (c == ']') { ++p_; break; }
            fail("array");
        }
        return arr;
    }

    std::string parse_string() {
        expect('"');
        std::string out;
        while (true) {
            if (p_ >= t_.size()) fail("unterminated string");
            char c = t_[p_++];
            if (c == '"') break;
            if (c != '\\') { out += c; continue; }
            if (p_ >= t_.size()) fail("unterminated escape");
            char e = t_[p_++];
            switch (e) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    unsigned cp = parse_hex4();
                    if (cp >= 0xD800 && cp <= 0xDBFF && p_ + 1 < t_.size()
                        && t_[p_] == '\\' && t_[p_ + 1] == 'u') {
                        size_t save = p_;
                        p_ += 2;
                        unsigned lo = parse_hex4();
                        if (lo >= 0xDC00 && lo <= 0xDFFF) cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        else p_ = save;
                    }
                    append_utf8(out, cp);
                    break;
                }
                default: fail("escape");
            }
        }
        return out;
    }

    unsigned parse_hex4() {
        if (p_ + 4 > t_.size()) fail("short \\u");
        unsigned v = 0;
        for (int n = 0; n < 4; ++n) {
            char c = t_[p_++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= (unsigned)(c - '0');
            else if (c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= (unsigned)(c - 'A' + 10);
            else fail("bad hex");
        }
        return v;
    }

    static void append_utf8(std::string& out, unsigned cp) {
        if (cp < 0x80) out += (char)cp;
        else if (cp < 0x800) {
            out += (char)(0xC0 | (cp >> 6));
            out += (char)(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out += (char)(0xE0 | (cp >> 12));
            out += (char)(0x80 | ((cp >> 6) & 0x3F));
            out += (char)(0x80 | (cp & 0x3F));
        } else {
            out += (char)(0xF0 | (cp >> 18));
            out += (char)(0x80 | ((cp >> 12) & 0x3F));
            out += (char)(0x80 | ((cp >> 6) & 0x3F));
            out += (char)(0x80 | (cp & 0x3F));
        }
    }

    Json parse_number() {
        size_t start = p_;
        if (p_ < t_.size() && (t_[p_] == '-' || t_[p_] == '+')) ++p_;
        bool is_float = false;
        while (p_ < t_.size()) {
            char c = t_[p_];
            if (c >= '0' && c <= '9') { ++p_; continue; }
            if (c == '.' || c == 'e' || c == 'E' || c == '+' || c == '-') { is_float = true; ++p_; continue; }
            break;
        }
        std::string num = t_.substr(start, p_ - start);
        if (num.empty()) fail("number");
        if (!is_float) {
            errno = 0;
            long long v = std::strtoll(num.c_str(), nullptr, 10);
            if (errno == 0) return Json::integer(v);
        }
        return Json::real(std::strtod(num.c_str(), nullptr));
    }
};

inline Json parse(const std::string& text) {
    Parser parser(text);
    return parser.parse();
}

// repr() do Python para strings (aspas simples; troca se contiver aspas simples)
inline std::string py_repr(const std::string& s) {
    if (s.find('\'') == std::string::npos) return "'" + s + "'";
    if (s.find('"') == std::string::npos) return "\"" + s + "\"";
    return "'" + s + "'";
}

}  // namespace sjson