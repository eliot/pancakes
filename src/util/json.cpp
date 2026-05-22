#include "json.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <sstream>
#include <stdexcept>

namespace pancakes::json {

Value& Value::operator[](const std::string& key) {
    if (type_ != Type::Object) {
        type_ = Type::Object;
        obj_.clear();
    }
    return obj_[key];
}

const Value& Value::at(const std::string& key) const {
    static Value null_value;
    if (type_ != Type::Object) return null_value;
    auto it = obj_.find(key);
    return it == obj_.end() ? null_value : it->second;
}

bool Value::has(const std::string& key) const {
    return type_ == Type::Object && obj_.find(key) != obj_.end();
}

void Value::push_back(Value v) {
    if (type_ != Type::Array) {
        type_ = Type::Array;
        arr_.clear();
    }
    arr_.emplace_back(std::move(v));
}

size_t Value::size() const {
    if (type_ == Type::Array) return arr_.size();
    if (type_ == Type::Object) return obj_.size();
    return 0;
}

namespace {

void escape_string(std::ostringstream& os, const std::string& s) {
    os << '"';
    for (unsigned char c : s) {
        switch (c) {
            case '"':  os << "\\\""; break;
            case '\\': os << "\\\\"; break;
            case '\b': os << "\\b";  break;
            case '\f': os << "\\f";  break;
            case '\n': os << "\\n";  break;
            case '\r': os << "\\r";  break;
            case '\t': os << "\\t";  break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    os << buf;
                } else {
                    os << (char)c;
                }
        }
    }
    os << '"';
}

void encode_value(std::ostringstream& os, const Value& v, bool pretty, int depth) {
    auto indent = [&](int d) {
        if (pretty) {
            os << '\n';
            for (int i = 0; i < d; ++i) os << "  ";
        }
    };
    switch (v.type()) {
        case Type::Null:   os << "null"; break;
        case Type::Bool:   os << (v.as_bool() ? "true" : "false"); break;
        case Type::Number: {
            double n = v.as_number();
            if (std::floor(n) == n && std::isfinite(n) && std::abs(n) < 1e15) {
                os << (long long)n;
            } else {
                char buf[32];
                std::snprintf(buf, sizeof(buf), "%g", n);
                os << buf;
            }
            break;
        }
        case Type::String: escape_string(os, v.as_string()); break;
        case Type::Array: {
            os << '[';
            const auto& a = v.array();
            for (size_t i = 0; i < a.size(); ++i) {
                if (i) os << ",";
                indent(depth + 1);
                encode_value(os, a[i], pretty, depth + 1);
            }
            if (!a.empty()) indent(depth);
            os << ']';
            break;
        }
        case Type::Object: {
            os << '{';
            const auto& m = v.object();
            size_t i = 0;
            for (const auto& [k, val] : m) {
                if (i++) os << ",";
                indent(depth + 1);
                escape_string(os, k);
                os << (pretty ? ": " : ":");
                encode_value(os, val, pretty, depth + 1);
            }
            if (!m.empty()) indent(depth);
            os << '}';
            break;
        }
    }
}

class Parser {
public:
    Parser(const std::string& s) : s_(s) {}

    bool parse(Value& out, std::string* err) {
        try {
            skip_ws();
            out = parse_value();
            skip_ws();
            if (i_ != s_.size()) throw std::runtime_error("trailing data");
            return true;
        } catch (const std::exception& e) {
            if (err) *err = e.what();
            return false;
        }
    }

private:
    const std::string& s_;
    size_t i_ = 0;

    void skip_ws() {
        while (i_ < s_.size() && std::isspace((unsigned char)s_[i_])) ++i_;
    }

    char peek() {
        if (i_ >= s_.size()) throw std::runtime_error("unexpected eof");
        return s_[i_];
    }

    Value parse_value() {
        skip_ws();
        char c = peek();
        if (c == '{') return parse_object();
        if (c == '[') return parse_array();
        if (c == '"') return Value(parse_string());
        if (c == 't' || c == 'f') return parse_bool();
        if (c == 'n') return parse_null();
        return parse_number();
    }

    Value parse_object() {
        Value v = Value::make_object();
        ++i_;  // consume {
        skip_ws();
        if (i_ < s_.size() && s_[i_] == '}') { ++i_; return v; }
        for (;;) {
            skip_ws();
            std::string key = parse_string();
            skip_ws();
            if (i_ >= s_.size() || s_[i_] != ':')
                throw std::runtime_error("expected ':'");
            ++i_;
            v[key] = parse_value();
            skip_ws();
            if (i_ < s_.size() && s_[i_] == ',') { ++i_; continue; }
            if (i_ < s_.size() && s_[i_] == '}') { ++i_; return v; }
            throw std::runtime_error("expected ',' or '}'");
        }
    }

    Value parse_array() {
        Value v = Value::make_array();
        ++i_;  // consume [
        skip_ws();
        if (i_ < s_.size() && s_[i_] == ']') { ++i_; return v; }
        for (;;) {
            v.push_back(parse_value());
            skip_ws();
            if (i_ < s_.size() && s_[i_] == ',') { ++i_; continue; }
            if (i_ < s_.size() && s_[i_] == ']') { ++i_; return v; }
            throw std::runtime_error("expected ',' or ']'");
        }
    }

    std::string parse_string() {
        if (peek() != '"') throw std::runtime_error("expected '\"'");
        ++i_;
        std::string out;
        while (i_ < s_.size()) {
            char c = s_[i_++];
            if (c == '"') return out;
            if (c == '\\') {
                if (i_ >= s_.size()) throw std::runtime_error("bad escape");
                char e = s_[i_++];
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
                        if (i_ + 4 > s_.size()) throw std::runtime_error("bad \\u");
                        unsigned cp = 0;
                        for (int k = 0; k < 4; ++k) {
                            cp <<= 4;
                            char h = s_[i_++];
                            if (h >= '0' && h <= '9') cp |= h - '0';
                            else if (h >= 'a' && h <= 'f') cp |= 10 + h - 'a';
                            else if (h >= 'A' && h <= 'F') cp |= 10 + h - 'A';
                            else throw std::runtime_error("bad hex");
                        }
                        if (cp < 0x80) out += (char)cp;
                        else if (cp < 0x800) {
                            out += (char)(0xC0 | (cp >> 6));
                            out += (char)(0x80 | (cp & 0x3F));
                        } else {
                            out += (char)(0xE0 | (cp >> 12));
                            out += (char)(0x80 | ((cp >> 6) & 0x3F));
                            out += (char)(0x80 | (cp & 0x3F));
                        }
                        break;
                    }
                    default: throw std::runtime_error("bad escape");
                }
            } else {
                out += c;
            }
        }
        throw std::runtime_error("unterminated string");
    }

    Value parse_bool() {
        if (s_.compare(i_, 4, "true") == 0) { i_ += 4; return Value(true); }
        if (s_.compare(i_, 5, "false") == 0) { i_ += 5; return Value(false); }
        throw std::runtime_error("bad bool");
    }

    Value parse_null() {
        if (s_.compare(i_, 4, "null") == 0) { i_ += 4; return Value(); }
        throw std::runtime_error("bad null");
    }

    Value parse_number() {
        size_t start = i_;
        if (i_ < s_.size() && s_[i_] == '-') ++i_;
        while (i_ < s_.size() && (std::isdigit((unsigned char)s_[i_]) ||
                                  s_[i_] == '.' || s_[i_] == 'e' ||
                                  s_[i_] == 'E' || s_[i_] == '+' ||
                                  s_[i_] == '-')) {
            ++i_;
        }
        if (i_ == start) throw std::runtime_error("bad number");
        return Value(std::stod(s_.substr(start, i_ - start)));
    }
};

}  // namespace

std::string encode(const Value& v, bool pretty) {
    std::ostringstream os;
    encode_value(os, v, pretty, 0);
    return os.str();
}

bool decode(const std::string& src, Value& out, std::string* err) {
    return Parser(src).parse(out, err);
}

}  // namespace pancakes::json
