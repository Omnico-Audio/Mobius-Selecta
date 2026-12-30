// Copyright (c) 2026 Omnico Audio. All rights reserved.
// Adapted from Nodal Selecta (same owner).
#pragma once
// Minimal JSON reader for the preset bank (objects, arrays, numbers, strings, true/false/null).
// Plain C++17, no dependencies. Not a general-purpose parser: \u escapes in the basic plane only.

#include <cstdlib>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace mobius::json
{
struct Value
{
    enum class Type { Null, Bool, Number, String, Array, Object } type = Type::Null;
    bool b = false;
    double n = 0;
    std::string s;
    std::vector<Value> a;
    std::vector<std::pair<std::string, Value>> o; // keeps key order

    bool isNull() const { return type == Type::Null; }
    bool isNumber() const { return type == Type::Number; }
    bool isString() const { return type == Type::String; }
    bool isArray() const { return type == Type::Array; }
    bool isObject() const { return type == Type::Object; }

    const Value* find (const std::string& key) const
    {
        for (auto& [k, v] : o) if (k == key) return &v;
        return nullptr;
    }
    bool has (const std::string& key) const { auto* v = find (key); return v && ! v->isNull(); }
    double num (const std::string& key, double def = 0) const { auto* v = find (key); return v && v->isNumber() ? v->n : (v && v->type == Type::Bool ? (v->b ? 1 : 0) : def); }
    std::string str (const std::string& key, const std::string& def = {}) const { auto* v = find (key); return v && v->isString() ? v->s : def; }
    const Value& operator[] (const std::string& key) const { static const Value nil; auto* v = find (key); return v ? *v : nil; }
    const Value& operator[] (size_t i) const { return a.at (i); }
    size_t size() const { return isArray() ? a.size() : o.size(); }
};

class Parser
{
public:
    explicit Parser (const std::string& text) : t (text) {}
    Value parse() { ws(); auto v = value(); ws(); if (i != t.size()) fail ("trailing text"); return v; }

private:
    const std::string& t;
    size_t i = 0;

    [[noreturn]] void fail (const char* what) { throw std::runtime_error (std::string ("JSON: ") + what + " at " + std::to_string (i)); }
    void ws() { while (i < t.size() && (t[i] == ' ' || t[i] == '\n' || t[i] == '\r' || t[i] == '\t')) ++i; }
    bool eat (char c) { ws(); if (i < t.size() && t[i] == c) { ++i; return true; } return false; }
    void expect (char c) { if (! eat (c)) fail ("unexpected character"); }

    Value value()
    {
        ws();
        if (i >= t.size()) fail ("unexpected end");
        const char c = t[i];
        Value v;
        if (c == '{')
        {
            ++i; v.type = Value::Type::Object;
            if (eat ('}')) return v;
            do { ws(); auto k = string(); expect (':'); v.o.emplace_back (std::move (k), value()); } while (eat (','));
            expect ('}');
        }
        else if (c == '[')
        {
            ++i; v.type = Value::Type::Array;
            if (eat (']')) return v;
            do v.a.push_back (value()); while (eat (','));
            expect (']');
        }
        else if (c == '"') { v.type = Value::Type::String; v.s = string(); }
        else if (t.compare (i, 4, "true") == 0) { i += 4; v.type = Value::Type::Bool; v.b = true; }
        else if (t.compare (i, 5, "false") == 0) { i += 5; v.type = Value::Type::Bool; }
        else if (t.compare (i, 4, "null") == 0) { i += 4; }
        else
        {
            char* end = nullptr;
            v.n = std::strtod (t.c_str() + i, &end);
            if (end == t.c_str() + i) fail ("bad value");
            i = (size_t) (end - t.c_str());
            v.type = Value::Type::Number;
        }
        return v;
    }

    std::string string()
    {
        if (t[i] != '"') fail ("expected string");
        ++i;
        std::string out;
        while (i < t.size() && t[i] != '"')
        {
            if (t[i] == '\\' && i + 1 < t.size())
            {
                const char e = t[++i];
                if (e == 'n') out += '\n'; else if (e == 't') out += '\t';
                else if (e == 'u' && i + 4 < t.size())
                {   // basic-plane code point to UTF-8 (presets only use a few symbols such as the middle dot)
                    const long cp = std::strtol (t.substr (i + 1, 4).c_str(), nullptr, 16); i += 4;
                    if (cp < 0x80) out += (char) cp;
                    else if (cp < 0x800) { out += (char) (0xC0 | (cp >> 6)); out += (char) (0x80 | (cp & 0x3F)); }
                    else { out += (char) (0xE0 | (cp >> 12)); out += (char) (0x80 | ((cp >> 6) & 0x3F)); out += (char) (0x80 | (cp & 0x3F)); }
                }
                else out += e;
                ++i;
            }
            else out += t[i++];
        }
        if (i >= t.size()) fail ("unterminated string");
        ++i;
        return out;
    }
};

inline Value parse (const std::string& text) { return Parser (text).parse(); }
} // namespace mobius::json
