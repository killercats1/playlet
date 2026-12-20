#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

// A small JSON DOM: enough for Innertube responses (which can be a few MB) and for
// building request bodies.
namespace json
{
enum class Type
{
    Null,
    Bool,
    Number,
    String,
    Array,
    Object
};

class Value
{
public:
    Value() = default;
    Value(bool b) : type_(Type::Bool), bool_(b) {}
    Value(int n) : type_(Type::Number), num_(n) {}
    Value(int64_t n) : type_(Type::Number), num_((double)n) {}
    Value(double n) : type_(Type::Number), num_(n) {}
    Value(const char* s) : type_(Type::String), str_(s) {}
    Value(const std::string& s) : type_(Type::String), str_(s) {}

    static Value Object();
    static Value Array();

    Type type() const { return type_; }
    bool isNull() const { return type_ == Type::Null; }
    bool isObject() const { return type_ == Type::Object; }
    bool isArray() const { return type_ == Type::Array; }
    bool isString() const { return type_ == Type::String; }
    bool isNumber() const { return type_ == Type::Number; }
    bool isBool() const { return type_ == Type::Bool; }

    // Lookups never fail: a missing key or index gives a null value.
    const Value& operator[](const char* key) const;
    const Value& operator[](const std::string& key) const { return (*this)[key.c_str()]; }
    const Value& operator[](size_t index) const;
    const Value& operator[](int index) const { return (*this)[(size_t)index]; }
    bool has(const char* key) const;
    size_t size() const;

    std::string str(const std::string& fallback = "") const;
    double num(double fallback = 0) const;
    int64_t i64(int64_t fallback = 0) const;
    bool boolean(bool fallback = false) const;

    const std::vector<Value>& items() const { return arr_; }
    const std::vector<std::pair<std::string, Value>>& members() const { return obj_; }

    // Builders
    Value& set(const std::string& key, Value v);
    Value& push(Value v);

    std::string dump() const;

private:
    friend class Parser;
    Type type_ = Type::Null;
    bool bool_ = false;
    double num_ = 0;
    std::string str_;
    std::vector<Value> arr_;
    std::vector<std::pair<std::string, Value>> obj_;
};

bool Parse(const std::string& text, Value& out, std::string* error = nullptr);
std::string Escape(const std::string& s);
} // namespace json
