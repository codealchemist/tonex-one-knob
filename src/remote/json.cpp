#include "remote/json.h"

#include <cstdlib>
#include <cstring>

namespace json {
namespace {

constexpr int kMaxDepth = 16;

struct Parser {
  const char* p;
  const char* end;

  void ws() {
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) p++;
  }
  bool lit(const char* s) {
    const size_t n = strlen(s);
    if (static_cast<size_t>(end - p) < n || memcmp(p, s, n) != 0) return false;
    p += n;
    return true;
  }
  static void utf8(std::string& out, unsigned cp) {
    if (cp < 0x80) {
      out += static_cast<char>(cp);
    } else if (cp < 0x800) {
      out += static_cast<char>(0xC0 | (cp >> 6));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
      out += static_cast<char>(0xE0 | (cp >> 12));
      out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    }
  }
  bool string(std::string& out) {
    if (p >= end || *p != '"') return false;
    p++;
    while (p < end && *p != '"') {
      if (*p != '\\') {
        out += *p++;
        continue;
      }
      if (++p >= end) return false;
      const char e = *p++;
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
          if (end - p < 4) return false;
          char hex[5] = {p[0], p[1], p[2], p[3], 0};
          char* stop;
          const unsigned cp = static_cast<unsigned>(strtoul(hex, &stop, 16));
          if (stop != hex + 4) return false;
          p += 4;
          utf8(out, cp);
          break;
        }
        default: return false;
      }
    }
    if (p >= end) return false;
    p++;  // closing quote
    return true;
  }
  bool value(Value& v, int depth) {
    if (depth > kMaxDepth) return false;
    ws();
    if (p >= end) return false;
    const char c = *p;
    if (c == '{') {
      p++;
      v.type = Value::Object;
      ws();
      if (p < end && *p == '}') {
        p++;
        return true;
      }
      while (true) {
        ws();
        std::string key;
        if (!string(key)) return false;
        ws();
        if (p >= end || *p != ':') return false;
        p++;
        v.fields.emplace_back(std::move(key), Value());
        if (!value(v.fields.back().second, depth + 1)) return false;
        ws();
        if (p < end && *p == ',') {
          p++;
          continue;
        }
        if (p < end && *p == '}') {
          p++;
          return true;
        }
        return false;
      }
    }
    if (c == '[') {
      p++;
      v.type = Value::Array;
      ws();
      if (p < end && *p == ']') {
        p++;
        return true;
      }
      while (true) {
        v.items.emplace_back();
        if (!value(v.items.back(), depth + 1)) return false;
        ws();
        if (p < end && *p == ',') {
          p++;
          continue;
        }
        if (p < end && *p == ']') {
          p++;
          return true;
        }
        return false;
      }
    }
    if (c == '"') {
      v.type = Value::String;
      return string(v.s);
    }
    if (lit("true")) {
      v.type = Value::Bool;
      v.b = true;
      return true;
    }
    if (lit("false")) {
      v.type = Value::Bool;
      return true;
    }
    if (lit("null")) return true;
    // Number: copy the token so strtod can't run past the buffer.
    char buf[32];
    size_t n = 0;
    while (p < end && n < sizeof buf - 1 && strchr("+-0123456789.eE", *p)) buf[n++] = *p++;
    if (!n) return false;
    buf[n] = 0;
    char* stop;
    v.n = strtod(buf, &stop);
    if (stop != buf + n) return false;
    v.type = Value::Number;
    return true;
  }
};

}  // namespace

const Value& Value::null() {
  static const Value kNull;
  return kNull;
}

const Value& Value::operator[](const char* key) const {
  if (type == Object)
    for (const auto& f : fields)
      if (f.first == key) return f.second;
  return null();
}

const Value& Value::operator[](size_t i) const { return type == Array && i < items.size() ? items[i] : null(); }

bool parse(const char* text, size_t len, Value& out) {
  out = Value();
  Parser ps{text, text + len};
  if (!ps.value(out, 0)) return false;
  ps.ws();
  return ps.p == ps.end;
}

}  // namespace json
