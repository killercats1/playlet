#include "json.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace json
{
static const Value kNull;

Value Value::Object()
{
    Value v;
    v.type_ = Type::Object;
    return v;
}

Value Value::Array()
{
    Value v;
    v.type_ = Type::Array;
    return v;
}

const Value& Value::operator[](const char* key) const
{
    if (type_ != Type::Object)
        return kNull;
    for (const auto& kv : obj_)
    {
        if (kv.first == key)
            return kv.second;
    }
    return kNull;
}

const Value& Value::operator[](size_t index) const
{
    if (type_ != Type::Array || index >= arr_.size())
        return kNull;
    return arr_[index];
}

bool Value::has(const char* key) const
{
    if (type_ != Type::Object)
        return false;
    for (const auto& kv : obj_)
    {
        if (kv.first == key)
            return true;
    }
    return false;
}

size_t Value::size() const
{
    if (type_ == Type::Array)
        return arr_.size();
    if (type_ == Type::Object)
        return obj_.size();
    return 0;
}

std::string Value::str(const std::string& fallback) const
{
    if (type_ == Type::String)
        return str_;
    if (type_ == Type::Number)
    {
        char buf[64];
        if (num_ == std::floor(num_) && std::fabs(num_) < 9e15)
            snprintf(buf, sizeof(buf), "%lld", (long long)num_);
        else
            snprintf(buf, sizeof(buf), "%g", num_);
        return buf;
    }
    return fallback;
}

double Value::num(double fallback) const
{
    if (type_ == Type::Number)
        return num_;
    if (type_ == Type::String && !str_.empty())
    {
        char* end = nullptr;
        double d = strtod(str_.c_str(), &end);
        if (end && *end == '\0')
            return d;
    }
    return fallback;
}

int64_t Value::i64(int64_t fallback) const
{
    return (int64_t)num((double)fallback);
}

bool Value::boolean(bool fallback) const
{
    if (type_ == Type::Bool)
        return bool_;
    return fallback;
}

Value& Value::set(const std::string& key, Value v)
{
    if (type_ != Type::Object)
    {
        *this = Object();
    }
    for (auto& kv : obj_)
    {
        if (kv.first == key)
        {
            kv.second = std::move(v);
            return kv.second;
        }
    }
    obj_.emplace_back(key, std::move(v));
    return obj_.back().second;
}

Value& Value::push(Value v)
{
    if (type_ != Type::Array)
    {
        *this = Array();
    }
    arr_.push_back(std::move(v));
    return arr_.back();
}

std::string Escape(const std::string& s)
{
    std::string out;
    out.reserve(s.size() + 2);
    out.push_back('"');
    for (unsigned char c : s)
    {
        switch (c)
        {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (c < 0x20)
            {
                char buf[8];
                snprintf(buf, sizeof(buf), "\\u%04x", c);
                out += buf;
            }
            else
            {
                out.push_back((char)c);
            }
        }
    }
    out.push_back('"');
    return out;
}

static void DumpTo(const Value& v, std::string& out)
{
    switch (v.type())
    {
    case Type::Null:
        out += "null";
        break;
    case Type::Bool:
        out += v.boolean() ? "true" : "false";
        break;
    case Type::Number:
        out += v.str();
        break;
    case Type::String:
        out += Escape(v.str());
        break;
    case Type::Array:
    {
        out.push_back('[');
        bool first = true;
        for (const auto& item : v.items())
        {
            if (!first)
                out.push_back(',');
            first = false;
            DumpTo(item, out);
        }
        out.push_back(']');
        break;
    }
    case Type::Object:
    {
        out.push_back('{');
        bool first = true;
        for (const auto& kv : v.members())
        {
            if (!first)
                out.push_back(',');
            first = false;
            out += Escape(kv.first);
            out.push_back(':');
            DumpTo(kv.second, out);
        }
        out.push_back('}');
        break;
    }
    }
}

std::string Value::dump() const
{
    std::string out;
    DumpTo(*this, out);
    return out;
}

class Parser
{
public:
    Parser(const std::string& text) : p_(text.c_str()), end_(text.c_str() + text.size()) {}

    bool ParseDocument(Value& out, std::string* error)
    {
        SkipWs();
        if (!ParseValue(out, 0))
        {
            if (error)
                *error = error_.empty() ? "Invalid JSON" : error_;
            return false;
        }
        SkipWs();
        if (p_ != end_)
        {
            if (error)
                *error = "Trailing characters after JSON";
            return false;
        }
        return true;
    }

private:
    const char* p_;
    const char* end_;
    std::string error_;

    void SkipWs()
    {
        while (p_ < end_ && (*p_ == ' ' || *p_ == '\n' || *p_ == '\r' || *p_ == '\t'))
            p_++;
    }

    bool Fail(const char* msg)
    {
        if (error_.empty())
            error_ = msg;
        return false;
    }

    bool ParseValue(Value& out, int depth)
    {
        if (depth > 512)
            return Fail("JSON too deep");
        if (p_ >= end_)
            return Fail("Unexpected end of JSON");
        char c = *p_;
        if (c == '{')
            return ParseObject(out, depth);
        if (c == '[')
            return ParseArray(out, depth);
        if (c == '"')
        {
            out.type_ = Type::String;
            return ParseString(out.str_);
        }
        if (c == 't' && end_ - p_ >= 4 && memcmp(p_, "true", 4) == 0)
        {
            p_ += 4;
            out = Value(true);
            return true;
        }
        if (c == 'f' && end_ - p_ >= 5 && memcmp(p_, "false", 5) == 0)
        {
            p_ += 5;
            out = Value(false);
            return true;
        }
        if (c == 'n' && end_ - p_ >= 4 && memcmp(p_, "null", 4) == 0)
        {
            p_ += 4;
            out = Value();
            return true;
        }
        if (c == '-' || (c >= '0' && c <= '9'))
            return ParseNumber(out);
        return Fail("Unexpected character in JSON");
    }

    bool ParseNumber(Value& out)
    {
        const char* start = p_;
        if (*p_ == '-')
            p_++;
        while (p_ < end_ && ((*p_ >= '0' && *p_ <= '9') || *p_ == '.' || *p_ == 'e' || *p_ == 'E' || *p_ == '+' || *p_ == '-'))
            p_++;
        std::string num(start, p_ - start);
        char* endp = nullptr;
        double d = strtod(num.c_str(), &endp);
        if (!endp || *endp != '\0')
            return Fail("Invalid number");
        out = Value(d);
        return true;
    }

    static void AppendUtf8(std::string& s, uint32_t cp)
    {
        if (cp < 0x80)
        {
            s.push_back((char)cp);
        }
        else if (cp < 0x800)
        {
            s.push_back((char)(0xC0 | (cp >> 6)));
            s.push_back((char)(0x80 | (cp & 0x3F)));
        }
        else if (cp < 0x10000)
        {
            s.push_back((char)(0xE0 | (cp >> 12)));
            s.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
            s.push_back((char)(0x80 | (cp & 0x3F)));
        }
        else
        {
            s.push_back((char)(0xF0 | (cp >> 18)));
            s.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
            s.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
            s.push_back((char)(0x80 | (cp & 0x3F)));
        }
    }

    bool ParseHex4(uint32_t& out)
    {
        if (end_ - p_ < 4)
            return Fail("Bad unicode escape");
        out = 0;
        for (int i = 0; i < 4; i++)
        {
            char c = *p_++;
            out <<= 4;
            if (c >= '0' && c <= '9')
                out |= c - '0';
            else if (c >= 'a' && c <= 'f')
                out |= c - 'a' + 10;
            else if (c >= 'A' && c <= 'F')
                out |= c - 'A' + 10;
            else
                return Fail("Bad unicode escape");
        }
        return true;
    }

    bool ParseString(std::string& out)
    {
        p_++; // opening quote
        out.clear();
        while (p_ < end_)
        {
            // Copy plain runs in one go
            const char* run = p_;
            while (p_ < end_ && *p_ != '"' && *p_ != '\\')
                p_++;
            out.append(run, p_ - run);
            if (p_ >= end_)
                break;
            if (*p_ == '"')
            {
                p_++;
                return true;
            }
            // escape
            p_++;
            if (p_ >= end_)
                break;
            char e = *p_++;
            switch (e)
            {
            case '"':
                out.push_back('"');
                break;
            case '\\':
                out.push_back('\\');
                break;
            case '/':
                out.push_back('/');
                break;
            case 'b':
                out.push_back('\b');
                break;
            case 'f':
                out.push_back('\f');
                break;
            case 'n':
                out.push_back('\n');
                break;
            case 'r':
                out.push_back('\r');
                break;
            case 't':
                out.push_back('\t');
                break;
            case 'u':
            {
                uint32_t cp;
                if (!ParseHex4(cp))
                    return false;
                if (cp >= 0xD800 && cp <= 0xDBFF && end_ - p_ >= 6 && p_[0] == '\\' && p_[1] == 'u')
                {
                    p_ += 2;
                    uint32_t lo;
                    if (!ParseHex4(lo))
                        return false;
                    if (lo >= 0xDC00 && lo <= 0xDFFF)
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    else
                    {
                        AppendUtf8(out, 0xFFFD);
                        cp = lo;
                    }
                }
                else if (cp >= 0xD800 && cp <= 0xDFFF)
                {
                    cp = 0xFFFD;
                }
                AppendUtf8(out, cp);
                break;
            }
            default:
                return Fail("Bad escape in string");
            }
        }
        return Fail("Unterminated string");
    }

    bool ParseArray(Value& out, int depth)
    {
        p_++;
        out = Value::Array();
        SkipWs();
        if (p_ < end_ && *p_ == ']')
        {
            p_++;
            return true;
        }
        while (true)
        {
            SkipWs();
            out.arr_.emplace_back();
            if (!ParseValue(out.arr_.back(), depth + 1))
                return false;
            SkipWs();
            if (p_ >= end_)
                return Fail("Unterminated array");
            if (*p_ == ',')
            {
                p_++;
                continue;
            }
            if (*p_ == ']')
            {
                p_++;
                return true;
            }
            return Fail("Expected , or ] in array");
        }
    }

    bool ParseObject(Value& out, int depth)
    {
        p_++;
        out = Value::Object();
        SkipWs();
        if (p_ < end_ && *p_ == '}')
        {
            p_++;
            return true;
        }
        while (true)
        {
            SkipWs();
            if (p_ >= end_ || *p_ != '"')
                return Fail("Expected key in object");
            std::string key;
            if (!ParseString(key))
                return false;
            SkipWs();
            if (p_ >= end_ || *p_ != ':')
                return Fail("Expected : in object");
            p_++;
            SkipWs();
            out.obj_.emplace_back(std::move(key), Value());
            if (!ParseValue(out.obj_.back().second, depth + 1))
                return false;
            SkipWs();
            if (p_ >= end_)
                return Fail("Unterminated object");
            if (*p_ == ',')
            {
                p_++;
                continue;
            }
            if (*p_ == '}')
            {
                p_++;
                return true;
            }
            return Fail("Expected , or } in object");
        }
    }
};

bool Parse(const std::string& text, Value& out, std::string* error)
{
    Parser parser(text);
    out = Value();
    return parser.ParseDocument(out, error);
}
} // namespace json
