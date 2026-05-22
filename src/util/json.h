// A minimal hand-written JSON encoder/decoder used to persist the connection
// list. We deliberately avoid a third-party dep so the build stays trivial.
#pragma once

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace pancakes::json {

enum class Type { Null, Bool, Number, String, Array, Object };

class Value {
public:
    Value() : type_(Type::Null) {}
    Value(bool b) : type_(Type::Bool), bool_(b) {}
    Value(int n) : type_(Type::Number), num_(n) {}
    Value(double n) : type_(Type::Number), num_(n) {}
    Value(const char* s) : type_(Type::String), str_(s) {}
    Value(std::string s) : type_(Type::String), str_(std::move(s)) {}

    Type type() const { return type_; }
    bool is_null() const { return type_ == Type::Null; }
    bool is_bool() const { return type_ == Type::Bool; }
    bool is_number() const { return type_ == Type::Number; }
    bool is_string() const { return type_ == Type::String; }
    bool is_array() const { return type_ == Type::Array; }
    bool is_object() const { return type_ == Type::Object; }

    bool as_bool(bool def = false) const { return type_ == Type::Bool ? bool_ : def; }
    double as_number(double def = 0) const { return type_ == Type::Number ? num_ : def; }
    int as_int(int def = 0) const { return type_ == Type::Number ? (int)num_ : def; }
    const std::string& as_string() const {
        static std::string empty;
        return type_ == Type::String ? str_ : empty;
    }
    std::string as_string_or(const std::string& def) const {
        return type_ == Type::String ? str_ : def;
    }

    // Object helpers.
    static Value make_object() {
        Value v;
        v.type_ = Type::Object;
        return v;
    }
    static Value make_array() {
        Value v;
        v.type_ = Type::Array;
        return v;
    }
    Value& operator[](const std::string& key);
    const Value& at(const std::string& key) const;
    bool has(const std::string& key) const;
    const std::map<std::string, Value>& object() const { return obj_; }
    std::map<std::string, Value>& object() { return obj_; }

    // Array helpers.
    void push_back(Value v);
    const std::vector<Value>& array() const { return arr_; }
    std::vector<Value>& array() { return arr_; }
    size_t size() const;

private:
    Type type_;
    bool bool_ = false;
    double num_ = 0;
    std::string str_;
    std::vector<Value> arr_;
    std::map<std::string, Value> obj_;
};

std::string encode(const Value& v, bool pretty = true);
bool decode(const std::string& src, Value& out, std::string* err = nullptr);

}  // namespace pancakes::json
