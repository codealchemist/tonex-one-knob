#pragma once

// A small JSON reader for the hub's messages (net/api.h): parses one message
// into a tree. Enough for what the hub sends (objects, arrays, numbers,
// strings with \" \\ \uXXXX escapes, true/false/null); nesting is capped.

#include <string>
#include <utility>
#include <vector>

namespace json {

struct Value {
  enum Type : uint8_t { Null, Bool, Number, String, Array, Object } type = Null;
  bool b = false;
  double n = 0;
  std::string s;
  std::vector<Value> items;                          // Array
  std::vector<std::pair<std::string, Value>> fields;  // Object

  // Missing keys and indexes give a shared Null, so lookups chain safely.
  const Value& operator[](const char* key) const;
  const Value& operator[](size_t i) const;
  const Value& operator[](int i) const { return i < 0 ? null() : (*this)[static_cast<size_t>(i)]; }
  bool has(const char* key) const { return &(*this)[key] != &null(); }
  size_t size() const { return type == Array ? items.size() : 0; }
  double num(double def = 0) const { return type == Number ? n : type == Bool ? b : def; }
  int integer(int def = 0) const { return type == Number ? static_cast<int>(n) : def; }
  bool boolean(bool def = false) const { return type == Bool ? b : type == Number ? n != 0 : def; }
  const char* str(const char* def = "") const { return type == String ? s.c_str() : def; }

  static const Value& null();
};

// False for malformed input (`out` is then unspecified).
bool parse(const char* text, size_t len, Value& out);

}  // namespace json
